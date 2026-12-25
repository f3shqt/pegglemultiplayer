// One-peer TCP connection.
//
// Each Host()/Join() creates a Session with its own thread. The thread owns
// every socket and does all the slow work (DNS, bind, connect, flush), so the
// main thread only ever takes a short lock. Close() just tells the session to
// stop and forgets it; the thread finishes on its own, holding a shared_ptr.
// (The CRT keeps this module loaded until a std::thread started from it ends.)
//
// State meanings:
//   Idle    nothing started, or closed by us
//   Failed  never got connected; Error() says why
//   Closed  was connected and the connection ended; Error() says why
// Messages received before the connection ended can still be polled.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "pvp.h"

#include <algorithm>
#include <atomic>
#include <deque>
#include <mutex>
#include <thread>

#pragma comment(lib, "ws2_32.lib")

namespace pvp {
namespace {

constexpr size_t kMaxInMessages = 1024;
constexpr size_t kMaxInBytes = 4 * 1024 * 1024;
constexpr size_t kMaxOutBytes = 1024 * 1024;
constexpr size_t kPongRoom = 64 * 1024;     // no pongs while this much is unsent
constexpr DWORD kTickMs = 250;

struct Options {
    bool loopbackOnly = false;              // tests only
    uint32_t pingMs = 2000;
    uint32_t silenceMs = 10000;
    uint32_t handshakeMs = 5000;
    uint32_t resolveMs = 10000;
    uint32_t connectMs = 8000;              // per address
    uint32_t bindRetryMs = 3000;            // lets a just-closed session free the port
    uint32_t flushMs = 1000;
};

class Socket {
public:
    Socket() = default;
    explicit Socket(SOCKET s) : s_(s) {}
    Socket(Socket&& o) noexcept : s_(o.s_) { o.s_ = INVALID_SOCKET; }
    Socket& operator=(Socket&& o) noexcept { std::swap(s_, o.s_); return *this; }
    ~Socket() { Reset(); }
    void Reset() { if (s_ != INVALID_SOCKET) closesocket(s_); s_ = INVALID_SOCKET; }
    SOCKET Get() const { return s_; }
    explicit operator bool() const { return s_ != INVALID_SOCKET; }
private:
    SOCKET s_ = INVALID_SOCKET;
};

class Event {
public:
    explicit Event(bool manual) : h_(CreateEventW(nullptr, manual, FALSE, nullptr)) {}
    ~Event() { if (h_) CloseHandle(h_); }
    Event(const Event&) = delete;
    Event& operator=(const Event&) = delete;
    HANDLE Get() const { return h_; }
private:
    HANDLE h_;
};

struct Session {
    Options opt;
    Event wake{false};
    std::atomic<bool> stop{false};

    std::mutex mu;                          // guards everything below
    NetState state = NetState::Idle;
    std::string error;
    std::deque<std::pair<Message, size_t>> in;
    size_t inBytes = 0;
    bool readPaused = false;
    std::vector<uint8_t> out;               // whole encoded frames
    bool outOverflow = false;

    void Set(NetState s, std::string e = {}) {
        std::lock_guard<std::mutex> l(mu);
        state = s;
        error = std::move(e);
    }
};

struct WinsockScope {
    bool ok;
    WinsockScope() { WSADATA d; ok = WSAStartup(MAKEWORD(2, 2), &d) == 0; }
    ~WinsockScope() { if (ok) WSACleanup(); }
};

// Waits for the session to be woken or for `ev`. The caller rechecks everything.
void Wait(Session& ss, HANDLE ev, DWORD ms) {
    HANDLE h[2] = {ss.wake.Get(), ev};
    WaitForMultipleObjects(2, h, FALSE, ms);
}

// ------------------------------------------------------------ connected peer
struct PeerEnd {
    bool connected = false;                 // got at least one valid frame
    const char* why = "";
};

class Peer {
public:
    Peer(Session& ss, Socket s, Socket* listener) : ss_(ss), s_(std::move(s)), listener_(listener) {}

    PeerEnd Run() {
        BOOL on = TRUE;
        setsockopt(s_.Get(), IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof on);
        if (WSAEventSelect(s_.Get(), ev_.Get(), FD_READ | FD_WRITE | FD_CLOSE) != 0)
            return {false, "The connection failed."};

        const uint64_t start = GetTickCount64();
        lastRecv_ = start;
        uint64_t lastPing = start;
        Queue(MsgType::Ping);               // proves to the other side that we speak the protocol

        while (!ss_.stop) {
            bool overflow = false;
            {
                std::lock_guard<std::mutex> l(ss_.mu);
                overflow = ss_.outOverflow;
                if (tx_.empty()) tx_.swap(ss_.out);
            }
            if (overflow) return End("The connection is too slow to keep up.");
            if (!Write()) return End("The other player disconnected.");

            const Read r = ReadSome();
            if (r == Read::Bad) return End("Received invalid data from the other player.");
            if (r == Read::Gone) return End("The other player disconnected.");

            const uint64_t now = GetTickCount64();
            if (r == Read::Paused) lastRecv_ = now;   // we stopped reading, so silence means nothing
            if (now - lastRecv_ >= ss_.opt.silenceMs) return End("Lost connection to the other player.");
            if (!connected_ && now - start >= ss_.opt.handshakeMs) return End("");
            if (now - lastPing >= ss_.opt.pingMs) {
                lastPing = now;
                if (tx_.size() - off_ < kPongRoom) Queue(MsgType::Ping);
            }
            if (off_ < tx_.size() && !writeBlocked_) continue;
            if (r == Read::More) continue;
            Wait(ss_, ev_.Get(), std::min<DWORD>(kTickMs, std::max<DWORD>(ss_.opt.pingMs / 4, 1)));
            WSANETWORKEVENTS ne;
            WSAEnumNetworkEvents(s_.Get(), ev_.Get(), &ne);
        }
        if (connected_) FlushAndClose();
        return End("");
    }

private:
    enum class Read { Idle, More, Paused, Gone, Bad };

    PeerEnd End(const char* why) const { return {connected_, why}; }

    void Queue(MsgType t) {
        Message m;
        m.type = t;
        const std::vector<uint8_t> f = Encode(m);
        tx_.insert(tx_.end(), f.begin(), f.end());
    }

    bool Write() {
        writeBlocked_ = false;
        while (off_ < tx_.size()) {
            const int n = send(s_.Get(), reinterpret_cast<const char*>(tx_.data() + off_), int(tx_.size() - off_), 0);
            if (n == SOCKET_ERROR) {
                if (WSAGetLastError() != WSAEWOULDBLOCK) return false;
                writeBlocked_ = true;
                return true;
            }
            off_ += size_t(n);
        }
        tx_.clear();
        off_ = 0;
        return true;
    }

    // Moves complete frames from rx_ to the inbox.
    Read Drain() {
        for (;;) {
            {
                std::lock_guard<std::mutex> l(ss_.mu);
                ss_.readPaused = ss_.in.size() >= kMaxInMessages || ss_.inBytes >= kMaxInBytes;
                if (ss_.readPaused) return Read::Paused;
            }
            Message m;
            const size_t before = rx_.size();
            const DecodeResult d = Decode(rx_, m);
            if (d == DecodeResult::Bad) return Read::Bad;
            if (d == DecodeResult::NeedMore) return Read::Idle;
            if (!connected_) {
                connected_ = true;
                if (listener_) listener_->Reset();    // one opponent only
                ss_.Set(NetState::Connected);
            }
            if (m.type == MsgType::Ping) {
                if (tx_.size() - off_ < kPongRoom) Queue(MsgType::Pong);
            } else if (m.type != MsgType::Pong) {
                const size_t bytes = before - rx_.size();
                std::lock_guard<std::mutex> l(ss_.mu);
                ss_.in.emplace_back(std::move(m), bytes);
                ss_.inBytes += bytes;
            }
        }
    }

    Read ReadSome() {
        for (int i = 0; i < 16; ++i) {
            const Read d = Drain();
            if (d != Read::Idle) return d;
            char tmp[16 * 1024];
            const int n = recv(s_.Get(), tmp, sizeof tmp, 0);
            if (n == 0) return Read::Gone;
            if (n == SOCKET_ERROR) return WSAGetLastError() == WSAEWOULDBLOCK ? Read::Idle : Read::Gone;
            lastRecv_ = GetTickCount64();
            rx_.insert(rx_.end(), tmp, tmp + n);
        }
        return Read::More;
    }

    // Lets a final Bye arrive before the socket goes away.
    void FlushAndClose() {
        const uint64_t deadline = GetTickCount64() + ss_.opt.flushMs;
        bool sentAll = false;
        char tmp[4096];
        for (;;) {
            if (!sentAll) {
                if (tx_.empty()) {
                    std::lock_guard<std::mutex> l(ss_.mu);
                    tx_.swap(ss_.out);
                }
                if (!Write()) return;
                if (tx_.empty()) {
                    std::lock_guard<std::mutex> l(ss_.mu);
                    sentAll = ss_.out.empty();
                }
                if (sentAll) shutdown(s_.Get(), SD_SEND);
            }
            for (int i = 0; i < 64; ++i) {
                const int n = recv(s_.Get(), tmp, sizeof tmp, 0);
                if (n == 0) return;
                if (n == SOCKET_ERROR) {
                    if (WSAGetLastError() != WSAEWOULDBLOCK) return;
                    break;
                }
            }
            const uint64_t now = GetTickCount64();
            if (now >= deadline) return;
            WaitForSingleObject(ev_.Get(), DWORD(std::min<uint64_t>(deadline - now, 50)));
            ResetEvent(ev_.Get());
        }
    }

    Session& ss_;
    Socket s_;
    Socket* listener_;
    Event ev_{true};
    std::vector<uint8_t> rx_, tx_;
    size_t off_ = 0;
    uint64_t lastRecv_ = 0;
    bool connected_ = false;
    bool writeBlocked_ = false;
};

// ------------------------------------------------------------ hosting
// Returns 0 on success, otherwise a Winsock error.
int Listen(const Options& opt, uint16_t port, Socket& out) {
    int err = 0;
    if (!opt.loopbackOnly) {
        // IPv6 socket that also takes IPv4, where the system has IPv6.
        Socket s(socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP));
        DWORD off = 0;
        if (s && setsockopt(s.Get(), IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&off), sizeof off) == 0) {
            sockaddr_in6 a{};
            a.sin6_family = AF_INET6;
            a.sin6_port = htons(port);
            if (bind(s.Get(), reinterpret_cast<sockaddr*>(&a), sizeof a) == 0 && listen(s.Get(), 4) == 0) {
                out = std::move(s);
                return 0;
            }
            err = WSAGetLastError();
            if (err == WSAEADDRINUSE || err == WSAEACCES) return err;
        }
    }
    Socket s(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (!s) return WSAGetLastError();
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(opt.loopbackOnly ? INADDR_LOOPBACK : INADDR_ANY);
    if (bind(s.Get(), reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || listen(s.Get(), 4) != 0)
        return WSAGetLastError();
    out = std::move(s);
    return 0;
}

void RunHost(Session& ss, uint16_t port) {
    Socket listener;
    const uint64_t giveUp = GetTickCount64() + ss.opt.bindRetryMs;
    for (;;) {
        if (ss.stop) return;
        const int err = Listen(ss.opt, port, listener);
        if (err == 0) break;
        if (err != WSAEADDRINUSE || GetTickCount64() >= giveUp) {
            ss.Set(NetState::Failed, err == WSAEADDRINUSE
                ? "Port " + std::to_string(port) + " is already in use on this PC."
                : "Couldn't open port " + std::to_string(port) + " for hosting.");
            return;
        }
        WaitForSingleObject(ss.wake.Get(), 50);
    }

    Event ev(true);
    if (WSAEventSelect(listener.Get(), ev.Get(), FD_ACCEPT) != 0) {
        ss.Set(NetState::Failed, "Couldn't open port " + std::to_string(port) + " for hosting.");
        return;
    }
    while (!ss.stop) {
        ResetEvent(ev.Get());
        Socket s(accept(listener.Get(), nullptr, nullptr));
        if (!s) {
            Wait(ss, ev.Get(), kTickMs);
            continue;
        }
        const PeerEnd end = Peer(ss, std::move(s), &listener).Run();
        if (end.connected) {
            ss.Set(NetState::Closed, end.why);
            return;
        }
        // Something else poked the port (a scanner, a browser): keep waiting.
    }
}

// ------------------------------------------------------------ joining
struct AddrList {
    ADDRINFOEXW* p = nullptr;
    ~AddrList() { if (p) FreeAddrInfoExW(p); }
};

bool Resolve(Session& ss, const std::wstring& host, uint16_t port, AddrList& out) {
    ADDRINFOEXW hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    Event done(true);
    OVERLAPPED ov{};
    ov.hEvent = done.Get();
    HANDLE cancel = nullptr;
    const std::wstring service = std::to_wstring(port);
    int rc = GetAddrInfoExW(host.c_str(), service.c_str(), NS_DNS, nullptr, &hints, &out.p, nullptr, &ov, nullptr, &cancel);
    if (rc == WSA_IO_PENDING) {
        const uint64_t deadline = GetTickCount64() + ss.opt.resolveMs;
        while (WaitForSingleObject(done.Get(), 0) != WAIT_OBJECT_0) {
            if (ss.stop || GetTickCount64() >= deadline) {
                GetAddrInfoExCancel(&cancel);
                WaitForSingleObject(done.Get(), INFINITE);  // ov must outlive the request
                break;
            }
            Wait(ss, done.Get(), kTickMs);
        }
        rc = GetAddrInfoExOverlappedResult(&ov);
    }
    return rc == NO_ERROR && out.p;
}

// Returns 0 when connected, otherwise a Winsock error.
int Connect(Session& ss, const ADDRINFOEXW& a, Socket& out) {
    Socket s(socket(a.ai_family, SOCK_STREAM, IPPROTO_TCP));
    if (!s) return WSAGetLastError();
    Event ev(true);
    if (WSAEventSelect(s.Get(), ev.Get(), FD_CONNECT) != 0) return WSAGetLastError();
    if (connect(s.Get(), a.ai_addr, int(a.ai_addrlen)) != 0) {
        const int err = WSAGetLastError();
        if (err != WSAEWOULDBLOCK) return err;
        const uint64_t deadline = GetTickCount64() + ss.opt.connectMs;
        for (;;) {
            if (ss.stop) return WSAECANCELLED;
            WSANETWORKEVENTS ne{};
            if (WSAEnumNetworkEvents(s.Get(), ev.Get(), &ne) != 0) return WSAGetLastError();
            if (ne.lNetworkEvents & FD_CONNECT) {
                if (ne.iErrorCode[FD_CONNECT_BIT] != 0) return ne.iErrorCode[FD_CONNECT_BIT];
                break;
            }
            if (GetTickCount64() >= deadline) return WSAETIMEDOUT;
            Wait(ss, ev.Get(), kTickMs);
        }
    }
    out = std::move(s);
    return 0;
}

const char* ConnectErrorText(int err) {
    switch (err) {
    case WSAECONNREFUSED: return "No match is being hosted at that address.";
    case WSAETIMEDOUT: return "No answer. Check the address, and the host's firewall and port forwarding.";
    case WSAENETUNREACH:
    case WSAEHOSTUNREACH:
    case WSAEADDRNOTAVAIL: return "That address can't be reached from this network.";
    default: return "Couldn't connect to that address.";
    }
}

void RunJoin(Session& ss, const std::wstring& host, uint16_t port) {
    AddrList addrs;
    if (!Resolve(ss, host, port, addrs)) {
        ss.Set(NetState::Failed, "Couldn't find that address. Check the spelling.");
        return;
    }
    Socket s;
    int err = WSAEHOSTUNREACH;
    for (const ADDRINFOEXW* a = addrs.p; a && !ss.stop; a = a->ai_next) {
        const int e = Connect(ss, *a, s);
        if (e == 0) { err = 0; break; }
        // Prefer reporting an address that answered over one that has no route.
        if (err == WSAEHOSTUNREACH || e == WSAECONNREFUSED) err = e;
    }
    if (ss.stop) return;
    if (err != 0) {
        ss.Set(NetState::Failed, ConnectErrorText(err));
        return;
    }
    const PeerEnd end = Peer(ss, std::move(s), nullptr).Run();
    if (end.connected) ss.Set(NetState::Closed, end.why);
    else ss.Set(NetState::Failed, "The host isn't accepting players right now.");
}

// ------------------------------------------------------------ INet
class Net final : public INet {
public:
    explicit Net(const Options& o) : opt_(o) {}
    ~Net() override { Close(); }

    bool Host(uint16_t port) override {
        if (port == 0) return Reject("Pick a port between 1 and 65535.");
        return Launch(NetState::Listening, [port](Session& ss) { RunHost(ss, port); });
    }

    bool Join(const std::string& host, uint16_t port) override {
        if (port == 0) return Reject("Pick a port between 1 and 65535.");
        const size_t a = host.find_first_not_of(" \t\r\n");
        if (a == std::string::npos) return Reject("Enter the host's address.");
        const std::string h = host.substr(a, host.find_last_not_of(" \t\r\n") - a + 1);
        wchar_t w[256];
        const int n = h.size() > 255 ? 0
            : MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, h.data(), int(h.size()), w, 255);
        if (n <= 0) return Reject("That address isn't valid.");
        return Launch(NetState::Connecting, [name = std::wstring(w, size_t(n)), port](Session& ss) { RunJoin(ss, name, port); });
    }

    void Send(const Message& m) override {
        if (!ss_) return;
        const std::vector<uint8_t> f = Encode(m);
        {
            std::lock_guard<std::mutex> l(ss_->mu);
            if (ss_->state != NetState::Connected) return;
            if (ss_->out.size() + f.size() > kMaxOutBytes) ss_->outOverflow = true;
            else ss_->out.insert(ss_->out.end(), f.begin(), f.end());
        }
        SetEvent(ss_->wake.Get());
    }

    bool Poll(Message& out) override {
        if (!ss_) return false;
        bool resume = false;
        {
            std::lock_guard<std::mutex> l(ss_->mu);
            if (ss_->in.empty()) return false;
            out = std::move(ss_->in.front().first);
            ss_->inBytes -= ss_->in.front().second;
            ss_->in.pop_front();
            resume = ss_->readPaused && ss_->in.size() <= kMaxInMessages / 2;
        }
        if (resume) SetEvent(ss_->wake.Get());
        return true;
    }

    NetState State() const override {
        if (!ss_) return NetState::Idle;
        std::lock_guard<std::mutex> l(ss_->mu);
        return ss_->state;
    }

    std::string Error() const override {
        if (!ss_) return {};
        std::lock_guard<std::mutex> l(ss_->mu);
        return ss_->error;
    }

    void Close() override {
        if (!ss_) return;
        ss_->stop = true;
        SetEvent(ss_->wake.Get());
        ss_.reset();
    }

private:
    bool Reject(const char* why) {
        Close();
        ss_ = std::make_shared<Session>();
        ss_->Set(NetState::Failed, why);
        return false;
    }

    template <class F>
    bool Launch(NetState first, F run) {
        Close();
        auto ss = std::make_shared<Session>();
        ss->opt = opt_;
        ss->state = first;
        try {
            std::thread([ss, run] {
                try {
                    WinsockScope ws;
                    if (ws.ok) run(*ss);
                    else ss->Set(NetState::Failed, "Windows networking isn't available.");
                } catch (...) {
                    ss->Set(NetState::Failed, "The connection failed.");
                }
            }).detach();
        } catch (...) {
            return Reject("Couldn't start networking.");
        }
        ss_ = std::move(ss);
        return true;
    }

    Options opt_;
    std::shared_ptr<Session> ss_;
};

} // namespace

std::unique_ptr<INet> CreateNet() { return std::make_unique<Net>(Options{}); }

// Internal hook for tests/test_net.cpp: listens on 127.0.0.1 only (so Windows
// shows no firewall prompt) and allows short timeouts. Not declared in pvp.h.
std::unique_ptr<INet> CreateNetForTest(uint32_t pingMs, uint32_t silenceMs, uint32_t handshakeMs) {
    Options o;
    o.loopbackOnly = true;
    o.pingMs = pingMs;
    o.silenceMs = silenceMs;
    o.handshakeMs = handshakeMs;
    return std::make_unique<Net>(o);
}

} // namespace pvp
