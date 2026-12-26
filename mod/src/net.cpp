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
//
// A lobby on a server (Lobby) uses the same Peer, but its bytes go through lobby::Line.
// Join codes (optional, for hosting through a public tunnel): see "join codes".
#include "socket.h"
#include "lobby.h"
#include <bcrypt.h>

#include "pvp.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <deque>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <unordered_map>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "bcrypt.lib")

namespace pvp {
namespace {

constexpr size_t kMaxInMessages = 1024;
constexpr size_t kMaxInBytes = 4 * 1024 * 1024;
constexpr size_t kMaxOutBytes = 1024 * 1024;
constexpr uint64_t kSlowPingMs = 1000;      // no answer for so long: send no ball positions
constexpr size_t kPongRoom = 64 * 1024;     // no pongs while this much is unsent
constexpr DWORD kTickMs = 250;

struct Options {
    bool loopbackOnly = false;              // for a tunnel program on this PC, and tests
    bool internet = true;                   // anyone can knock: see "Hosting on the open internet"
    uint32_t pingMs = 2000;
    uint32_t silenceMs = 10000;
    uint32_t handshakeMs = 5000;
    uint32_t resolveMs = 10000;
    uint32_t connectMs = 8000;              // per address
    uint32_t bindRetryMs = 3000;            // lets a just-closed session free the port
    uint32_t flushMs = 1000;
    double checksPerSecond = 0.25;          // see kCheckBurst
    int maxWrong = 200;                     // wrong codes on the open internet before hosting ends:
                                            // by then a stranger has had a 1 in 70,000 chance
};

struct Session {
    Options opt;
    std::string code;                       // normalized join code, or empty
    Event wake{false};
    std::atomic<bool> stop{false};

    std::mutex mu;                          // guards everything below
    NetState state = NetState::Idle;
    std::string error;
    std::deque<std::pair<Message, size_t>> in;
    size_t inBytes = 0;
    bool readPaused = false;
    std::vector<uint8_t> out;               // whole encoded frames
    bool behind = false;                    // the other side is not keeping up with what we send
    bool outOverflow = false;
    uint32_t guests = 0;                    // how often someone has connected
    // The game thread can run a frame behind the connection. Keep this
    // number across NextGuest so a new arrival's hello waits in the queue.
    std::optional<uint32_t> accepted;
    bool CurrentGuest() const { return !accepted || *accepted == guests; } // with mu held

    // For the one who created a lobby
    std::atomic<LobbyGame> game{LobbyGame::Later};
    std::atomic<bool> keep{false};          // stays open when the guest goes
    enum { Nobody, This, ForGood };
    std::atomic<int> sendAway{Nobody};
    std::atomic<bool> mine{false};          // this is one, so all of that is possible

    // Waits for the next guest. What the last one said or was to hear is over. With mu held.
    void NextGuest() {
        in.clear();
        out.clear();
        inBytes = 0;
        readPaused = behind = outOverflow = false;
        state = NetState::Listening;
        error.clear();
    }
    void Set(NetState s, std::string e = {}) {
        std::lock_guard<std::mutex> l(mu);
        state = s;
        error = std::move(e);
    }
};

// Waits for the session to be woken or for `ev`. The caller rechecks everything.
void Wait(Session& ss, HANDLE ev, DWORD ms) {
    HANDLE h[2] = {ss.wake.Get(), ev};
    WaitForMultipleObjects(2, h, FALSE, ms);
}

// ------------------------------------------------------------ join codes
// With a code set, this exchange comes before any game message:
//
//   host -> joiner   Hello   salt, host nonce
//   joiner -> host   Proof   joiner nonce, HMAC(key, "joiner" + Hello + nonce)
//   host -> joiner   Accept  HMAC(key, "host" + Hello + Proof), or Wrong, or Busy
//
// key = PBKDF2(code, salt). The joiner proves itself first, so a stranger who
// connects to the host never gets anything to test guesses against offline, and
// has to guess at the pace the host allows. That pace is what protects a short code.
// Whoever runs the address the joiner connects to (a tunnel service) does get such
// a proof. A code this short can then be found offline: in minutes on a fast
// graphics card, in spite of the slow key derivation.
//
// Hosting on the open internet (Options::internet) has more limits, as there an address tells
// strangers apart: how many connections and how many wrong codes each one gets, and how many wrong
// codes there may be in all before hosting ends. Behind a tunnel everyone is 127.0.0.1.
//
// This only decides who gets the seat. Game messages are not encrypted or
// signed, so whoever carries the traffic (a tunnel service) can read and change
// them after the exchange.
constexpr uint8_t kMagic[4] = {'P', 'G', 'J', 'C'};     // as a frame length this is far too big
constexpr uint8_t kCodeVersion = 2;         // 1 had longer codes and no Busy
constexpr size_t kHeaderSize = 6, kNonceSize = 16, kMacSize = 32;
constexpr size_t kHelloSize = kHeaderSize + 2 * kNonceSize;
constexpr size_t kProofSize = kHeaderSize + kNonceSize + kMacSize;
constexpr size_t kAcceptSize = kHeaderSize + kMacSize;
enum Kind : uint8_t { kHello = 1, kProof = 2, kAccept = 3, kWrong = 4, kBusy = 5 };

constexpr ULONGLONG kKdfRounds = 600000;
constexpr size_t kMaxPending = 256;         // connections that haven't sent a proof yet
constexpr size_t kMaxQueued = 64;           // and those whose proof waits to be checked
// Over all connections, since behind a tunnel they all come from 127.0.0.1. There are 27^5
// (14 million) codes, so three hours of guessing at this pace has a 1 in 5,000 chance.
// The first few checks are immediate, so without a flood nobody notices the limit.
constexpr double kCheckBurst = 10;
// In a flood the next proof to check is picked at random, and those not picked in this
// time are told to come back. Short, so a flood can't fill the queue with old connections.
constexpr uint64_t kQueueMs = 2000;
constexpr int kTellHostAfter = 10;          // wrong codes
constexpr uint64_t kLingerMs = 1000;
// For each address, on the open internet. A friend who mistypes has a few tries, and a joiner that
// was dropped knocks about ten times a second for a moment.
constexpr int kAtOnce = 4;                  // connections without the right code
constexpr double kKnocks = 30, kKnocksPerSecond = 2;
constexpr double kWrongTries = 5, kWrongTriesPerSecond = 1.0 / 60;
constexpr size_t kMaxAddresses = 4096;      // remembered
constexpr uint64_t kKnockAgainMs = 6000;    // how long a joiner retries after being dropped
constexpr uint64_t kBusyMs = 90000;         // and after the host said it is busy

// No 0 O 1 I L, and none of the pairs 2 Z, 5 S, 8 B, U V.
constexpr char kAlphabet[] = "23456789ACDEFGHJKMNPQRTVWXY";
constexpr size_t kCodeLength = 5;

using Key = std::array<uint8_t, kMacSize>;
using Mac = std::array<uint8_t, kMacSize>;
using Bytes = std::vector<uint8_t>;

// Upper case, no spaces or dashes. Empty if it can't be a code.
std::string NormalizeCode(const std::string& in) {
    std::string out;
    for (char c : in) {
        if (c == ' ' || c == '-' || c == '\t' || c == '\r' || c == '\n') continue;
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
        switch (c) {                        // look-alikes that no code contains
        case 'Z': c = '2'; break;
        case 'S': c = '5'; break;
        case 'B': c = '8'; break;
        case 'U': c = 'V'; break;
        }
        if (c == 0 || !std::strchr(kAlphabet, c) || out.size() == kCodeLength) return {};
        out += c;
    }
    return out.size() == kCodeLength ? out : std::string();
}

bool RandomBytes(uint8_t* p, size_t n) {
    return BCryptGenRandom(nullptr, p, ULONG(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}
size_t RandomBelow(size_t n) {              // n is small, so the slight unevenness doesn't matter
    uint32_t r = 0;
    RandomBytes(reinterpret_cast<uint8_t*>(&r), sizeof r);
    return r % n;
}

class HmacSha256 {
public:
    HmacSha256() {
        if (BCryptOpenAlgorithmProvider(&alg_, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0)
            throw std::runtime_error("no HMAC");
    }
    ~HmacSha256() { BCryptCloseAlgorithmProvider(alg_, 0); }
    HmacSha256(const HmacSha256&) = delete;
    HmacSha256& operator=(const HmacSha256&) = delete;

    Key Derive(const std::string& code, const uint8_t* salt) const {
        Key k;
        if (BCryptDeriveKeyPBKDF2(alg_, PUCHAR(code.data()), ULONG(code.size()), PUCHAR(salt), ULONG(kNonceSize),
                                  kKdfRounds, k.data(), ULONG(k.size()), 0) != 0)
            throw std::runtime_error("key derivation failed");
        return k;
    }
    Mac Sign(const Key& key, const char* label, const Bytes& a, const Bytes& b) const {
        BCRYPT_HASH_HANDLE h = nullptr;
        Mac m;
        if (BCryptCreateHash(alg_, &h, nullptr, 0, PUCHAR(key.data()), ULONG(key.size()), 0) != 0)
            throw std::runtime_error("HMAC failed");
        // The label's terminating zero is included, so labels can't run into data.
        const bool ok = BCryptHashData(h, PUCHAR(label), ULONG(std::strlen(label) + 1), 0) == 0 &&
                        BCryptHashData(h, PUCHAR(a.data()), ULONG(a.size()), 0) == 0 &&
                        BCryptHashData(h, PUCHAR(b.data()), ULONG(b.size()), 0) == 0 &&
                        BCryptFinishHash(h, m.data(), ULONG(m.size()), 0) == 0;
        BCryptDestroyHash(h);
        if (!ok) throw std::runtime_error("HMAC failed");
        return m;
    }
private:
    BCRYPT_ALG_HANDLE alg_ = nullptr;
};

constexpr char kJoinerLabel[] = "PegglePvP join code v2 joiner";
constexpr char kHostLabel[] = "PegglePvP join code v2 host";

bool SameMac(const uint8_t* a, const uint8_t* b) {
    volatile uint8_t diff = 0;
    for (size_t i = 0; i < kMacSize; ++i) diff = uint8_t(diff | (a[i] ^ b[i]));
    return diff == 0;
}

Bytes Header(Kind k) {
    Bytes b(kMagic, kMagic + sizeof kMagic);
    b.push_back(kCodeVersion);
    b.push_back(k);
    return b;
}
bool HasMagic(const Bytes& b) { return b.size() >= sizeof kMagic && std::memcmp(b.data(), kMagic, sizeof kMagic) == 0; }

// For the tiny exchange messages on a fresh socket, which always fit its buffer.
bool SendAll(SOCKET s, const Bytes& b) {
    return send(s, reinterpret_cast<const char*>(b.data()), int(b.size()), 0) == int(b.size());
}
// Appends what has arrived. False if the connection is gone or sent more than `max`.
bool Receive(SOCKET s, Bytes& rx, size_t max) {
    char tmp[256];
    for (;;) {
        const int n = recv(s, tmp, sizeof tmp, 0);
        if (n == 0) return false;
        if (n == SOCKET_ERROR) return WSAGetLastError() == WSAEWOULDBLOCK;
        rx.insert(rx.end(), tmp, tmp + n);
        if (rx.size() > max) return false;
    }
}

// The host's side. Talks to many connections at once, so one that stays silent
// or keeps guessing doesn't hold up the others.
class Doorman {
public:
    explicit Doorman(Session& ss) : ss_(ss), salt_(kNonceSize) {
        if (!RandomBytes(salt_.data(), salt_.size())) throw std::runtime_error("no random numbers");
        key_ = hmac_.Derive(ss.code, salt_.data());
        lastRefill_ = GetTickCount64();
    }
    ~Doorman() { SecureZeroMemory(key_.data(), key_.size()); }

    // Runs until someone proves they have the code. Returns no socket when stopped.
    Socket Admit(Socket& listener, HANDLE ev) {
        while (!ss_.stop) {
            ResetEvent(ev);
            for (int i = 0; i < 16; ++i) {
                sockaddr_storage from{};
                int size = sizeof from;
                Socket s(accept(listener.Get(), reinterpret_cast<sockaddr*>(&from), &size));
                if (!s) break;
                const uint32_t who = from.ss_family == AF_INET ? ntohl(reinterpret_cast<sockaddr_in&>(from).sin_addr.s_addr) : 0;
                if (!ss_.opt.internet || MayKnock(who)) Greet(std::move(s), ev, who);
            }
            queued_ = CountQueued();
            for (Visitor& v : visitors_) Listen(v);
            Socket friendly = CheckProofs();
            Sweep();
            if (ss_.opt.internet && wrong_ >= ss_.opt.maxWrong) {
                visitors_.clear();
                ss_.Set(NetState::Failed, "Too many wrong codes from strangers, so hosting has stopped. Host again with a new code.");
                return {};
            }
            if (friendly) {
                visitors_.clear();
                return friendly;
            }
            Wait(ss_, ev, CountQueued() ? 50 : kTickMs);
        }
        return {};
    }

private:
    enum class Stage { Waiting, Queued, Leaving, Gone };
    struct Visitor {
        Socket s;
        Stage stage = Stage::Waiting;
        uint64_t since = 0;                 // when this stage began
        uint32_t who = 0;                   // IPv4 address, on the open internet
        Bytes hello, rx;
    };

    size_t CountQueued() const {
        return size_t(std::count_if(visitors_.begin(), visitors_.end(), [](const Visitor& v) { return v.stage == Stage::Queued; }));
    }

    // What an address may still do. Both numbers fill up again with time.
    struct Allowance { double knocks = kKnocks, tries = kWrongTries; uint64_t since = 0; };
    Allowance& Refilled(uint32_t who) {
        const uint64_t now = GetTickCount64();
        const auto refill = [now](Allowance& a) {
            const double seconds = double(now - a.since) / 1000;
            a.knocks = std::min(kKnocks, a.knocks + seconds * kKnocksPerSecond);
            a.tries = std::min(kWrongTries, a.tries + seconds * kWrongTriesPerSecond);
            a.since = now;
        };
        if (allowed_.size() >= kMaxAddresses && !allowed_.count(who)) {     // forget who has done nothing wrong lately
            for (auto i = allowed_.begin(); i != allowed_.end();) {
                refill(i->second);
                i = i->second.tries >= kWrongTries ? allowed_.erase(i) : std::next(i);
            }
            if (allowed_.size() >= kMaxAddresses) allowed_.erase(allowed_.begin());
        }
        Allowance& a = allowed_.try_emplace(who, Allowance{kKnocks, kWrongTries, now}).first->second;
        refill(a);
        return a;
    }
    bool MayKnock(uint32_t who) {
        Allowance& a = Refilled(who);
        if (a.knocks < 1) return false;
        a.knocks -= 1;
        return a.tries >= 1 && std::count_if(visitors_.begin(), visitors_.end(), [who](const Visitor& v) {
            return v.who == who && v.stage != Stage::Gone;
        }) < kAtOnce;
    }

    void Greet(Socket s, HANDLE ev, uint32_t who) {
        if (visitors_.size() - CountQueued() >= kMaxPending) MakeRoom();
        Visitor v;
        v.who = who;
        v.hello = Header(kHello);
        v.hello.insert(v.hello.end(), salt_.begin(), salt_.end());
        v.hello.resize(kHelloSize);
        if (!RandomBytes(v.hello.data() + kHelloSize - kNonceSize, kNonceSize)) return;
        if (WSAEventSelect(s.Get(), ev, FD_READ | FD_CLOSE) != 0) return;
        BOOL on = TRUE;
        setsockopt(s.Get(), IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof on);
        if (!SendAll(s.Get(), v.hello)) return;
        v.s = std::move(s);
        v.since = GetTickCount64();
        visitors_.push_back(std::move(v));
    }

    // Drops someone who is leaving, or else a random one who hasn't sent a proof
    // (dropping the oldest would let a steady stream push out every slow friend).
    // Never someone whose proof is waiting to be checked.
    void MakeRoom() {
        const size_t first = RandomBelow(visitors_.size());
        for (Stage stage : {Stage::Leaving, Stage::Waiting}) {
            for (size_t i = 0; i < visitors_.size(); ++i) {
                const size_t at = (first + i) % visitors_.size();
                if (visitors_[at].stage != stage) continue;
                visitors_.erase(visitors_.begin() + ptrdiff_t(at));
                return;
            }
        }
    }

    void Listen(Visitor& v) {
        if (v.stage == Stage::Leaving) {
            Bytes ignored;
            if (!Receive(v.s.Get(), ignored, 4096)) v.stage = Stage::Gone;
            return;
        }
        if (!Receive(v.s.Get(), v.rx, kProofSize)) { v.stage = Stage::Gone; return; }
        if (v.stage != Stage::Waiting || v.rx.size() < sizeof kMagic) return;
        // Usually a player without a code. Our Hello tells their mod what is missing.
        if (!HasMagic(v.rx)) { Leave(v); return; }
        if (v.rx.size() < kProofSize) return;
        if (v.rx[4] != kCodeVersion || v.rx[5] != kProof) { Leave(v); return; }
        if (queued_ >= kMaxQueued) { Refuse(v, kBusy); return; }
        ++queued_;
        v.stage = Stage::Queued;
        v.since = GetTickCount64();
    }

    Socket CheckProofs() {
        const uint64_t now = GetTickCount64();
        checks_ = std::min(kCheckBurst, checks_ + double(now - lastRefill_) * ss_.opt.checksPerSecond / 1000);
        lastRefill_ = now;
        while (checks_ >= 1) {
            const size_t queued = CountQueued();
            if (!queued) break;
            size_t skip = RandomBelow(queued);
            auto next = visitors_.begin();
            while (next->stage != Stage::Queued || skip--) ++next;
            checks_ -= 1;
            const Bytes nonce(next->rx.begin(), next->rx.begin() + kHeaderSize + kNonceSize);
            const Mac expected = hmac_.Sign(key_, kJoinerLabel, next->hello, nonce);
            if (SameMac(expected.data(), next->rx.data() + kHeaderSize + kNonceSize)) {
                const Mac mine = hmac_.Sign(key_, kHostLabel, next->hello, next->rx);
                Bytes accept = Header(kAccept);
                accept.insert(accept.end(), mine.begin(), mine.end());
                if (SendAll(next->s.Get(), accept)) return std::move(next->s);
                next->stage = Stage::Gone;
            } else {
                Refuse(*next, kWrong);
                if (ss_.opt.internet) Refilled(next->who).tries -= 1;
                if (++wrong_ >= kTellHostAfter)
                    ss_.Set(NetState::Listening, "Wrong codes tried so far: " + std::to_string(wrong_) +
                                                 ". If that isn't your friend, cancel and host again with a new code.");
            }
        }
        return {};
    }

    void Refuse(Visitor& v, Kind why) {
        SendAll(v.s.Get(), Header(why));
        Leave(v);
    }

    // Closing at once could throw away what we just sent.
    void Leave(Visitor& v) {
        shutdown(v.s.Get(), SD_SEND);
        v.stage = Stage::Leaving;
        v.since = GetTickCount64();
    }

    void Sweep() {
        const uint64_t now = GetTickCount64();
        for (Visitor& v : visitors_)
            if (v.stage == Stage::Queued && now - v.since >= kQueueMs) Refuse(v, kBusy);
        visitors_.erase(std::remove_if(visitors_.begin(), visitors_.end(), [&](const Visitor& v) {
            return v.stage == Stage::Gone || !v.s ||
                   (v.stage == Stage::Leaving && now - v.since >= kLingerMs) ||
                   (v.stage == Stage::Waiting && now - v.since >= ss_.opt.handshakeMs);
        }), visitors_.end());
    }

    Session& ss_;
    HmacSha256 hmac_;
    Bytes salt_;
    Key key_{};
    std::vector<Visitor> visitors_;
    std::unordered_map<uint32_t, Allowance> allowed_;
    size_t queued_ = 0;
    int wrong_ = 0;
    double checks_ = kCheckBurst;
    uint64_t lastRefill_ = 0;
};

// The joiner's side.
struct Knock {
    enum Result { Ok, Dropped, Busy, Failed } result = Dropped;
    const char* why = "Connected, but the host didn't answer. Check that they are hosting and that their tunnel is running.";
    Bytes rest;                             // game data that arrived right after the Accept
};

// The slow part of the exchange, kept for when we have to try again: the host uses
// one salt for as long as it is hosting.
struct KeyCache {
    Bytes salt;
    Key key{};
    ~KeyCache() { SecureZeroMemory(key.data(), key.size()); }
};

Knock ShowCode(Session& ss, const Socket& s, KeyCache& cache) {
    Knock k;
    const auto fail = [&k](const char* why) { k.result = Knock::Failed; k.why = why; };
    Event ev(true);
    if (WSAEventSelect(s.Get(), ev.Get(), FD_READ | FD_CLOSE) != 0) return k;
    BOOL on = TRUE;
    setsockopt(s.Get(), IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof on);

    Bytes rx;
    // Reads until rx holds `size` bytes or an answer of another kind.
    const auto readUntil = [&](size_t size, uint64_t ms) {
        const uint64_t deadline = GetTickCount64() + ms;
        for (;;) {
            ResetEvent(ev.Get());
            const bool open = Receive(s.Get(), rx, 64 * 1024);
            if (rx.size() >= size || (rx.size() >= sizeof kMagic && !HasMagic(rx)) || (rx.size() >= kHeaderSize && (rx[5] == kWrong || rx[5] == kBusy)))
                return true;
            if (!open || ss.stop) return false;
            if (GetTickCount64() >= deadline) { k.result = Knock::Failed; return false; }
            Wait(ss, ev.Get(), 50);
        }
    };

    if (!readUntil(kHelloSize, ss.opt.handshakeMs)) return k;
    if (!HasMagic(rx)) {
        const uint8_t ping[4] = {1, 0, 0, 0};           // how a game without a code starts
        fail(std::memcmp(rx.data(), ping, sizeof ping) == 0
            ? "The host isn't using a join code, or has an older version of the mod. Clear the code or ask them to update."
            : "That address isn't a Peggle match.");
        return k;
    }
    if (rx[4] != kCodeVersion) { fail("The host has a different version of the mod. Use the same version on both PCs."); return k; }
    if (rx.size() != kHelloSize || rx[5] != kHello) { fail("The host sent an invalid answer."); return k; }

    const Bytes hello = rx;
    const HmacSha256 hmac;
    const Bytes salt(hello.begin() + kHeaderSize, hello.begin() + kHeaderSize + kNonceSize);
    if (cache.salt != salt) {
        cache.key = hmac.Derive(ss.code, salt.data());
        cache.salt = salt;
    }
    Bytes proof = Header(kProof);
    proof.resize(kHeaderSize + kNonceSize);
    if (!RandomBytes(proof.data() + kHeaderSize, kNonceSize)) throw std::runtime_error("no random numbers");
    const Mac mine = hmac.Sign(cache.key, kJoinerLabel, hello, proof);
    proof.insert(proof.end(), mine.begin(), mine.end());
    const Mac expected = hmac.Sign(cache.key, kHostLabel, hello, proof);
    if (!SendAll(s.Get(), proof)) return k;

    rx.clear();
    if (!readUntil(kAcceptSize, ss.opt.handshakeMs + kQueueMs)) return k;
    if (!HasMagic(rx) || rx[4] != kCodeVersion) { fail("The host sent an invalid answer."); return k; }
    if (rx[5] == kBusy) { k.result = Knock::Busy; return k; }
    if (rx[5] == kWrong) { fail("That join code isn't right. Check it with the host."); return k; }
    if (rx[5] != kAccept || !SameMac(expected.data(), rx.data() + kHeaderSize)) {
        fail("The host couldn't prove it has the same join code. Check the address and the code.");
        return k;
    }
    k.result = Knock::Ok;
    k.rest.assign(rx.begin() + kAcceptSize, rx.end());
    return k;
}

// ------------------------------------------------------------ connected peer
struct PeerEnd {
    bool connected = false;                 // got at least one valid frame
    const char* why = "";
    bool needsCode = false;                 // the other side asked for a join code
};

class Peer {
public:
    Peer(Session& ss, Socket s, Socket* listener, Bytes received = {}, lobby::Line* line = nullptr)
        : ss_(ss), s_(std::move(s)), listener_(listener), line_(line), rx_(std::move(received)) {}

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
                // Windows and tunnels can hold a lot, so an unanswered Ping counts too.
                ss_.behind = writeBlocked_ || (pingAt_ && GetTickCount64() - pingAt_ > kSlowPingMs);
                if (tx_.empty()) tx_.swap(ss_.out);
            }
            if (ss_.sendAway != Session::Nobody) return End("");
            if (line_) line_->Tell(ss_.game);
            if (overflow) return End("The connection is too slow to keep up.");
            if (!Write()) return End("The other player disconnected.");

            const Read r = ReadSome();
            if (r == Read::NeedsCode) return {false, "", true};
            if (r == Read::Bad) return End("Received invalid data from the other player.");
            if (r == Read::Gone) return End("The other player disconnected.");

            const uint64_t now = GetTickCount64();
            if (r == Read::Paused) lastRecv_ = now;   // we stopped reading, so silence means nothing
            if (now - lastRecv_ >= ss_.opt.silenceMs) return End("Lost connection to the other player.");
            if (!connected_ && now - start >= ss_.opt.handshakeMs) return End("");
            if (now - lastPing >= ss_.opt.pingMs) {
                lastPing = now;
                if (tx_.size() - off_ < kPongRoom) {
                    Queue(MsgType::Ping);
                    if (!pingAt_) pingAt_ = now;
                }
            }
            if (off_ < tx_.size() && !writeBlocked_) continue;
            if (r == Read::More) continue;
            if (tx_.empty()) {              // queued while the last piece was stuck: its wake-up is used up
                std::lock_guard<std::mutex> l(ss_.mu);
                if (!ss_.out.empty()) continue;
            }
            Wait(ss_, ev_.Get(), std::min<DWORD>(kTickMs, std::max<DWORD>(ss_.opt.pingMs / 4, 1)));
            WSANETWORKEVENTS ne;
            WSAEnumNetworkEvents(s_.Get(), ev_.Get(), &ne);
        }
        if (connected_) FlushAndClose();
        return End("");
    }
    Socket Back() { return std::move(s_); }     // a lobby's server is still there when the guest is not

private:
    enum class Read { Idle, More, Paused, Gone, Bad, NeedsCode };

    PeerEnd End(const char* why) const { return {connected_, why}; }

    void Queue(MsgType t) {
        Message m;
        m.type = t;
        const std::vector<uint8_t> f = Encode(m);
        tx_.insert(tx_.end(), f.begin(), f.end());
    }

    int Give(const char* data, int n) { return line_ ? line_->Send(data, n) : send(s_.Get(), data, n, 0); }
    int Take(char* to, int n) { return line_ ? line_->Receive(to, n) : recv(s_.Get(), to, n, 0); }

    bool Write() {
        if (line_ && !line_->Flush()) return false;
        writeBlocked_ = false;
        while (off_ < tx_.size()) {
            const int n = Give(reinterpret_cast<const char*>(tx_.data() + off_), int(tx_.size() - off_));
            if (n == SOCKET_ERROR) {
                if (WSAGetLastError() != WSAEWOULDBLOCK) return false;
                writeBlocked_ = true;
                return true;
            }
            off_ += size_t(n);
        }
        tx_.clear();
        off_ = 0;
        writeBlocked_ = line_ && line_->Waiting();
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
            if (!connected_ && HasMagic(rx_)) return Read::NeedsCode;
            Message m;
            const size_t before = rx_.size();
            const DecodeResult d = Decode(rx_, m);
            if (d == DecodeResult::Bad) return Read::Bad;
            if (d == DecodeResult::NeedMore) return Read::Idle;
            if (!connected_) {
                connected_ = true;
                if (listener_) listener_->Reset();    // one opponent only
                std::lock_guard<std::mutex> l(ss_.mu);
                ++ss_.guests;
                ss_.state = NetState::Connected;
                ss_.error.clear();
            }
            if (m.type == MsgType::Ping) {
                if (tx_.size() - off_ < kPongRoom) Queue(MsgType::Pong);
            } else if (m.type == MsgType::Pong) {
                pingAt_ = 0;
            } else {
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
            const int n = Take(tmp, sizeof tmp);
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
                if (tx_.empty() && !writeBlocked_) {
                    std::lock_guard<std::mutex> l(ss_.mu);
                    sentAll = ss_.out.empty();
                }
                if (sentAll) shutdown(s_.Get(), SD_SEND);
            }
            for (int i = 0; i < 64; ++i) {
                const int n = Take(tmp, sizeof tmp);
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
    lobby::Line* line_;                     // in a lobby everything goes through this
    Event ev_{true};
    std::vector<uint8_t> rx_, tx_;
    size_t off_ = 0;
    uint64_t lastRecv_ = 0;
    uint64_t pingAt_ = 0;                   // the oldest Ping without an answer, or 0
    bool connected_ = false;
    bool writeBlocked_ = false;
};

// ------------------------------------------------------------ hosting
// Returns 0 on success, otherwise a Winsock error.
int Listen(const Options& opt, uint16_t port, Socket& out) {     // IPv4: the limits for each address are for that
    Socket s(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (!s) return WSAGetLastError();
    // Else another program on this PC could share the port, and get those who mean us.
    BOOL alone = TRUE;
    if (opt.internet && setsockopt(s.Get(), SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&alone), sizeof alone) != 0)
        return WSAGetLastError();
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(opt.loopbackOnly ? INADDR_LOOPBACK : INADDR_ANY);
    if (bind(s.Get(), reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || listen(s.Get(), SOMAXCONN) != 0)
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
        const bool taken = err == WSAEADDRINUSE || (ss.opt.internet && err == WSAEACCES);   // also with "alone"
        if (!taken || GetTickCount64() >= giveUp) {
            ss.Set(NetState::Failed, taken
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
    if (!ss.code.empty()) {
        Doorman door(ss);
        if (ss.opt.internet) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);   // a flood must not slow the game down
        while (!ss.stop) {
            Socket s = door.Admit(listener, ev.Get());
            if (!s) return;
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
            const PeerEnd end = Peer(ss, std::move(s), &listener).Run();
            if (end.connected) {
                ss.Set(NetState::Closed, end.why);
                return;
            }
            if (ss.opt.internet) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        }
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
    case WSAETIMEDOUT: return "No answer. Ask the host whether they are still hosting, and for the current address.";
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
    // With a code, a host flooded with guesses may drop us or say it is busy, so keep
    // trying. A wrong code is final: trying it again would only use up the host's checks.
    const uint64_t start = GetTickCount64();
    bool busy = false;
    const auto tryAgain = [&] {
        if (GetTickCount64() - start >= (busy ? kBusyMs : kKnockAgainMs)) return false;
        const uint64_t until = GetTickCount64() + (busy ? 200 + RandomBelow(400) : 100);
        while (!ss.stop && GetTickCount64() < until) WaitForSingleObject(ss.wake.Get(), 50);
        return true;
    };
    const char* const kBusyText = "Too many other people are trying codes on this match. Try again, or ask the host for a new address.";
    KeyCache cache;
    for (;;) {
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
            if (busy && tryAgain()) continue;
            ss.Set(NetState::Failed, busy ? kBusyText : ConnectErrorText(err));
            return;
        }
        Bytes rest;
        if (!ss.code.empty()) {
            Knock k = ShowCode(ss, s, cache);
            if (ss.stop) return;
            if (k.result == Knock::Busy && !busy) {
                busy = true;
                ss.Set(NetState::Connecting, "The host is getting a lot of wrong codes from others. Still trying...");
            }
            if (k.result == Knock::Busy || k.result == Knock::Dropped) {
                s.Reset();
                if (tryAgain()) continue;
            }
            if (k.result != Knock::Ok) {
                ss.Set(NetState::Failed, busy && k.result != Knock::Failed ? kBusyText : k.why);
                return;
            }
            rest = std::move(k.rest);
        }
        const PeerEnd end = Peer(ss, std::move(s), nullptr, std::move(rest)).Run();
        if (end.connected) ss.Set(NetState::Closed, end.why);
        else if (end.needsCode) ss.Set(NetState::Failed, "This match needs a join code. Ask the host for it.");
        else ss.Set(NetState::Failed, "The host isn't accepting players right now.");
        return;
    }
}

// ------------------------------------------------------------ a lobby on a server
// Both players run this: they connect to the server, find each other there, prove to each other
// that they have the same password, and then a Peer goes on as with any other connection.
enum Said : uint8_t { kIAm = 1, kProves = 2, kWrongPassword = 3 };  // first byte of what they say before that
constexpr size_t kEcho = 8;
constexpr uint64_t kAnswerMs = 10000;       // the server's, and each of the other player's
constexpr uint64_t kLobbyPingMs = 10000, kLobbySilenceMs = 30000;
constexpr const char* kLostServer = "The connection to the lobby server was lost.";

std::string LobbyConnectText(int err) {
    switch (err) {
    case WSAECONNREFUSED: return "The lobby server isn't running, or the port is wrong.";
    case WSAETIMEDOUT: return "The lobby server doesn't answer. Try again later.";
    default: return "Couldn't reach the lobby server. Check your internet connection.";
    }
}

constexpr const char* kNoAnswer = "The lobby server hung up. Try again.";
constexpr const char* kNotThere = "That isn't a lobby server. Check the address and the port.";
constexpr const char* kOddAnswer = "The lobby server doesn't answer as it should. Check the address and the port.";

// Connects to the server. Returns why not, or nothing; also nothing if it was stopped.
std::string Reach(Session& ss, const std::wstring& server, uint16_t port, Socket& s, Event& ev) {
    AddrList addrs;
    if (!Resolve(ss, server, port, addrs)) return "Couldn't find the lobby server. Check its address.";
    int err = WSAEHOSTUNREACH;
    for (const ADDRINFOEXW* a = addrs.p; a && err && !ss.stop; a = a->ai_next) err = Connect(ss, *a, s);
    if (ss.stop) return {};
    if (err) return LobbyConnectText(err);
    BOOL on = TRUE;
    setsockopt(s.Get(), IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof on);
    return WSAEventSelect(s.Get(), ev.Get(), FD_READ | FD_WRITE | FD_CLOSE) != 0 ? kLostServer : std::string();
}

// Asks for the public list. Returns why there is none, or nothing.
std::string RunList(Session& ss, const std::wstring& server, uint16_t port, std::vector<ListedLobby>& out) {
    Socket s;
    Event ev(true);
    const std::string why = Reach(ss, server, port, s, ev);
    if (!why.empty() || ss.stop) return why;
    lobby::Wire wire(s.Get());
    wire.Greet(lobby::kList, {});
    bool in = false;
    for (const uint64_t start = GetTickCount64(); !ss.stop; Wait(ss, ev.Get(), kTickMs)) {
        ResetEvent(ev.Get());
        if (!wire.Flush()) return kLostServer;
        using Got = lobby::Wire::Got;
        if (!in) {
            uint8_t answer = 0;
            const Got got = wire.ReadAnswer(answer);
            if (got == Got::NotAServer) return kNotThere;
            if (got == Got::Gone) return kNoAnswer;
            if (got == Got::Some && answer == lobby::kTooMany) return "Too many refreshes. Wait a minute.";
            if (got == Got::Some && answer != lobby::kYes) return lobby::AnswerText(answer);
            in = got == Got::Some;
        }
        if (in) {
            uint8_t kind = 0;
            Bytes said;
            const Got got = wire.Read(kind, said);
            if (got == Got::Some && kind == lobby::kLobbies && lobby::ReadList(said, out)) return {};
            if (got != Got::Nothing) return got == Got::Gone ? kLostServer : "The lobby server sent a damaged list.";
        }
        if (GetTickCount64() - start >= kAnswerMs) return kOddAnswer;
    }
    return {};
}

// `place` has been checked: clean words, and a password if it isn't open.
void RunLobby(Session& ss, bool host, const std::wstring& server, const LobbyPlace& place) {
    const auto fail = [&ss](const std::string& why) { ss.Set(NetState::Failed, why); };
    const lobby::Secret secret(place.name, place.password);
    if (ss.stop) return;
    Socket s;
    Event ev(true);
    const std::string unreached = Reach(ss, server, place.port, s, ev);
    if (ss.stop) return;
    if (!unreached.empty()) { fail(unreached); return; }
    ss.mine = host;
    lobby::Wire wire(s.Get());
    ListedLobby shown;
    shown.name = place.name;
    shown.password = !place.open;
    shown.game = ss.game;
    wire.Greet(host ? lobby::kOpen : lobby::kJoin, secret.id, host && place.listed ? &shown : nullptr);

    const uint64_t start = GetTickCount64();
    uint64_t heard = start, pinged = start, since = 0;      // since: this attempt began. 0: nobody is there
    bool in = false;                        // the server has said yes
    int wrong = 0;
    std::unique_ptr<lobby::Exchange> exchange;
    bool met = false;                       // the other one's half is here
    const auto say = [&wire](Said what, const uint8_t* data, size_t n, const uint8_t* more = nullptr, size_t m = 0) {
        Bytes b{uint8_t(what)};
        if (what == kIAm) b.push_back(lobby::kVersion);
        b.insert(b.end(), data, data + n);
        if (more) b.insert(b.end(), more, more + m);
        wire.Put(lobby::kData, b);
    };
    const auto greet = [&] {
        exchange = std::make_unique<lobby::Exchange>(secret, host);
        met = false;
        since = GetTickCount64();
        if (!host) say(kIAm, exchange->Public().data(), lobby::kGroupBytes);
    };
    const auto sendAway = [&] { wire.Put(lobby::kSendAway, {}); exchange.reset(); since = 0; };
    // The game itself, once both have proved themselves. True: the guest is gone, and the lobby waits for the next.
    const auto play = [&] {
        lobby::Line line(wire, *exchange);
        Peer peer(ss, std::move(s), nullptr, {}, &line);
        const PeerEnd end = peer.Run();
        int away = Session::Nobody;
        {
            std::lock_guard<std::mutex> l(ss.mu);
            away = ss.sendAway.exchange(Session::Nobody);
            // A guest who proves himself and then says nothing useful must not be able to close the lobby.
            if (host && !ss.stop && !line.Lost() && (away != Session::Nobody || ss.keep || !end.connected)) {
                ss.NextGuest();
                if (away == Session::Nobody) ss.error = line.Why();
            } else {
                away = -1;
            }
        }
        if (away < 0) {
            ss.Set(NetState::Closed, !line.Why().empty() ? line.Why() : end.connected ? end.why : "The other player disconnected.");
            return false;
        }
        s = peer.Back();
        if (WSAEventSelect(s.Get(), ev.Get(), FD_READ | FD_WRITE | FD_CLOSE) != 0) { fail(kLostServer); return false; }
        if (!line.Left()) wire.Put(lobby::kSendAway, away == Session::ForGood ? Bytes{1} : Bytes{});
        exchange.reset();
        since = 0;
        heard = pinged = GetTickCount64();
        return true;
    };

    while (!ss.stop) {
        ResetEvent(ev.Get());
        for (;;) {
            if (!in) {
                uint8_t answer = 0;
                const auto got = wire.ReadAnswer(answer);
                if (got == lobby::Wire::Got::Nothing) break;
                if (got == lobby::Wire::Got::NotAServer) { fail(kNotThere); return; }
                if (got == lobby::Wire::Got::Gone) { fail(kNoAnswer); return; }
                if (answer != lobby::kYes) { fail(lobby::AnswerText(answer)); return; }
                in = true;
                heard = GetTickCount64();
                if (host) ss.Set(NetState::Listening);
                else greet();
                continue;
            }
            uint8_t kind = 0;
            Bytes said;
            const auto got = wire.Read(kind, said);
            if (got == lobby::Wire::Got::Nothing) break;
            if (got != lobby::Wire::Got::Some) { fail(kLostServer); return; }
            heard = GetTickCount64();
            if (kind == lobby::kEnd) { fail(lobby::EndText(said.empty() ? uint8_t(0) : said[0])); return; }
            if (kind == lobby::kCame && host) greet();
            if (kind == lobby::kLeft) {
                if (!host) { fail("The lobby was closed."); return; }
                exchange.reset();
                since = 0;
            }
            if (kind != lobby::kData || !exchange || said.empty()) continue;

            // From the other player, who may be anyone until the proof.
            const auto bad = [&] {
                if (host) { sendAway(); return false; }
                fail("The host's game didn't answer as it should. Use the same version of the mod.");
                return true;
            };
            if (said[0] == kIAm && !met) {
                if (said.size() >= 2 && said[1] != lobby::kVersion) {
                    if (host) say(kIAm, nullptr, 0);        // so that they see it too
                    const char* why = "The other player has a different version of the mod. Use the same one.";
                    if (!host) { fail(why); return; }
                    sendAway();
                    ss.Set(NetState::Listening, why);
                    continue;
                }
                if (said.size() != 2 + lobby::kGroupBytes + (host ? 0 : kEcho)) { if (bad()) return; continue; }
                // An answer that the host gave to somebody before us.
                if (!host && std::memcmp(said.data() + 2 + lobby::kGroupBytes, exchange->Public().data(), kEcho) != 0) continue;
                const Bytes theirs(said.begin() + 2, said.begin() + 2 + lobby::kGroupBytes);
                if (!exchange->Meet(theirs)) { if (bad()) return; continue; }
                met = true;
                if (host) say(kIAm, exchange->Public().data(), lobby::kGroupBytes, theirs.data(), kEcho);
                else say(kProves, exchange->MyProof().data(), 32);
            } else if (said[0] == kProves && met && said.size() == 1 + 32) {
                const bool right = exchange->Proves(said.data() + 1);
                if (right) {
                    if (host) say(kProves, exchange->MyProof().data(), 32);
                    if (play()) continue;
                    return;
                }
                if (!host) {
                    fail(place.open ? "The encrypted connection didn't work. Try again."
                                    : "The host doesn't know the password, so this is somebody else's lobby.");
                    return;
                }
                const uint8_t none = 1;         // they typed a password, and there is none
                say(kWrongPassword, &none, place.open ? 1 : 0);
                sendAway();
                if (place.open) continue;       // nothing to guess here
                if (++wrong >= lobby::kMaxWrong) {
                    wire.Flush();
                    fail("Too many wrong passwords, so the lobby was closed. Create it again with a new name and password.");
                    return;
                }
                ss.Set(NetState::Listening, "Wrong passwords so far: " + std::to_string(wrong) +
                                            ". If it goes on, choose a new name and password.");
            } else if (said[0] == kWrongPassword && !host && met) {
                fail(place.open ? "This lobby needs a password. Type it."
                     : said.size() == 2 && said[1] == 1 ? "This lobby has no password. Leave that empty."
                     : "Wrong password. Spaces count, capital letters don't.");
                return;
            } else if (bad()) {
                return;
            }
        }

        const uint64_t now = GetTickCount64();
        if (in && host) wire.Tell(ss.game);
        if (!in && now - start >= kAnswerMs) { fail(kOddAnswer); return; }
        if (since && now - since >= kAnswerMs) {
            if (!host) { fail("The host's game doesn't answer. Try again."); return; }
            sendAway();
        }
        if (in && now - heard >= kLobbySilenceMs) { fail(kLostServer); return; }
        if (in && now - pinged >= kLobbyPingMs) { pinged = now; wire.Put(lobby::kPing, {}); }
        if (!wire.Flush()) { fail(kLostServer); return; }
        Wait(ss, ev.Get(), kTickMs);
    }
    wire.Flush();
}

// An address as Windows wants it, without spaces around it. Empty if it can't be one.
std::wstring Wide(const std::string& typed) {
    const size_t a = typed.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    const std::string h = typed.substr(a, typed.find_last_not_of(" \t\r\n") - a + 1);
    wchar_t w[256];
    const int n = h.size() > 255 ? 0 : MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, h.data(), int(h.size()), w, 255);
    return std::wstring(w, size_t(std::max(n, 0)));
}

class LobbyBrowser final : public ILobbyBrowser {
public:
    ~LobbyBrowser() override { Forget(); }

    void Ask(const std::string& typed, uint16_t port) override {
        const std::wstring server = Wide(typed);
        if (look_ && server == server_ && port == port_) {
            if (Get().asking) return;
        } else {                            // another server: nothing of the last one counts
            Forget();
            look_ = std::make_shared<Look>();
            server_ = server;
            port_ = port;
        }
        Look& look = *look_;
        std::lock_guard<std::mutex> l(look.ss.mu);
        if (server.empty() || !port) { look.list.error = "Enter the address of the lobby server."; return; }
        try {
            std::thread([look = look_, server, port] {
                std::vector<ListedLobby> lobbies;
                std::string why = "The connection failed.";
                try {
                    WinsockScope ws;
                    why = ws.ok ? RunList(look->ss, server, port, lobbies) : "Windows networking isn't available.";
                } catch (...) {}
                std::lock_guard<std::mutex> done(look->ss.mu);
                look->list.asking = false;
                look->list.known = why.empty();
                look->list.lobbies = std::move(lobbies);
                look->list.error = why;
            }).detach();
            look.list.asking = true;
        } catch (...) {
            look.list.error = "Couldn't start networking.";
        }
    }

    LobbyList Get() const override {
        if (!look_) return {};
        std::lock_guard<std::mutex> l(look_->ss.mu);
        return look_->list;
    }

private:
    struct Look { Session ss; LobbyList list; };        // ss only to stop it, and for its lock
    void Forget() {
        if (!look_) return;
        look_->ss.stop = true;
        SetEvent(look_->ss.wake.Get());
        look_.reset();
    }
    std::shared_ptr<Look> look_;
    std::wstring server_;
    uint16_t port_ = 0;
};

// ------------------------------------------------------------ INet
class Net final : public INet {
public:
    explicit Net(const Options& o, std::shared_ptr<Session> initial = {}) : opt_(o), ss_(std::move(initial)) {}
    ~Net() override { Close(); }

    bool SetJoinCode(const std::string& code) override {
        const bool blank = code.find_first_not_of(" \t\r\n-") == std::string::npos;
        code_ = blank ? std::string() : NormalizeCode(code);
        badCode_ = !blank && code_.empty();
        return !badCode_;
    }
    void SetLocalOnly(bool on) override { opt_.loopbackOnly = on; opt_.internet = !on; }

    bool Host(uint16_t port) override {
        if (port == 0) return Reject("Pick a port between 1 and 65535.");
        if (opt_.internet && code_.empty() && !badCode_) return Reject("Hosting for other PCs needs a join code.");
        return Launch(NetState::Listening, [port](Session& ss) { RunHost(ss, port); });
    }

    bool Join(const std::string& host, uint16_t port) override {
        if (port == 0) return Reject("Pick a port between 1 and 65535.");
        if (host.find_first_not_of(" \t\r\n") == std::string::npos) return Reject("Enter the host's address.");
        const std::wstring name = Wide(host);
        if (name.empty()) return Reject("That address isn't valid.");
        return Launch(NetState::Connecting, [name, port](Session& ss) { RunJoin(ss, name, port); });
    }

    bool Lobby(bool create, const LobbyPlace& p) override {
        const std::wstring server = Wide(p.server);
        if (server.empty() || p.port == 0) return Reject("Enter the address of the lobby server.");
        LobbyPlace place = p;
        place.name = lobby::CleanName(p.name);
        place.password = p.open ? std::string() : lobby::CleanPassword(p.password);
        if (place.name.empty()) return Reject("Enter a name for the lobby.");
        if (create && p.listed && lobby::ListName(p.name).empty()) return Reject("A name in the list can only have letters, digits, spaces and simple signs like - . ! ?");
        // Never open to anyone just because the password was forgotten.
        if (place.password.empty() && !p.open) return Reject("The password needs at least " + std::to_string(lobby::kMinPassword) + " characters.");
        badCode_ = false;                               // no code here
        return Launch(NetState::Connecting, [=](Session& ss) {
            try { RunLobby(ss, create, server, place); }
            catch (const std::runtime_error&) { ss.Set(NetState::Failed, "Windows refused a part of the encryption, so the lobby can't be used on this PC."); }
        });
    }

    void SetLobbyGame(LobbyGame game) override {
        game_ = game;
        if (ss_ && ss_->game.exchange(game) != game) SetEvent(ss_->wake.Get());
    }
    void KeepLobby(bool on) override {
        if (!ss_ || ss_->keep == on) return;
        std::lock_guard<std::mutex> l(ss_->mu);
        if (on || !ss_->accepted || (ss_->state == NetState::Connected && ss_->CurrentGuest()))
            ss_->keep = on;
    }
    void SendAway(uint32_t guest, bool forGood) override {
        if (!ss_) return;
        {
            std::lock_guard<std::mutex> l(ss_->mu);
            if (ss_->state != NetState::Connected || !ss_->mine || ss_->guests != guest) return;    // gone already
            ss_->sendAway = forGood ? Session::ForGood : Session::This;
            ss_->NextGuest();
        }
        SetEvent(ss_->wake.Get());
    }
    uint32_t Guests() const override {
        if (!ss_) return 0;
        std::lock_guard<std::mutex> l(ss_->mu);
        return ss_->guests;
    }
    uint32_t AcceptGuest() override {
        if (!ss_) return 0;
        std::lock_guard<std::mutex> l(ss_->mu);
        ss_->accepted = ss_->guests;
        return ss_->guests;
    }

    void Send(const Message& m) override {
        if (!ss_) return;
        const std::vector<uint8_t> f = Encode(m);
        {
            std::lock_guard<std::mutex> l(ss_->mu);
            if (ss_->state != NetState::Connected || !ss_->CurrentGuest()) return;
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
            if (ss_->in.empty() || !ss_->CurrentGuest()) return false;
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
    bool Reject(const std::string& why) {
        Close();
        ss_ = std::make_shared<Session>();
        ss_->Set(NetState::Failed, why);
        return false;
    }

    template <class F>
    bool Launch(NetState first, F run) {
        // Never fall back to an open match because of a typing mistake.
        if (badCode_) return Reject("A join code has exactly 5 letters and digits, like K7PM4.");
        Close();
        auto ss = std::make_shared<Session>();
        ss->opt = opt_;
        ss->code = code_;
        ss->game = game_;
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
    std::string code_;
    bool badCode_ = false;
    LobbyGame game_ = LobbyGame::Later;
    std::shared_ptr<Session> ss_;
};

} // namespace

std::unique_ptr<ILobbyBrowser> CreateLobbyBrowser() { return std::make_unique<LobbyBrowser>(); }
std::unique_ptr<INet> CreateNet() { return std::make_unique<Net>(Options{}); }

std::string FormatJoinCode(const std::string& code) { return NormalizeCode(code); }

std::string GenerateJoinCode() {
    constexpr size_t n = sizeof kAlphabet - 1;
    std::string code;
    while (code.size() < kCodeLength) {
        uint8_t b;
        if (!RandomBytes(&b, 1)) return {};
        if (b < 256 / n * n) code += kAlphabet[b % n];      // skip the uneven tail
    }
    return code;
}

// Internal hook for tests/test_net.cpp: listens on 127.0.0.1 only (so Windows
// shows no firewall prompt) and allows short timeouts. Not declared in pvp.h.
std::unique_ptr<INet> CreateNetForTest(uint32_t pingMs, uint32_t silenceMs, uint32_t handshakeMs) {
    Options o;
    o.loopbackOnly = true;
    o.internet = false;
    o.pingMs = pingMs;
    o.silenceMs = silenceMs;
    o.handshakeMs = handshakeMs;
    return std::make_unique<Net>(o);
}
// The same for hosting on the open internet, still on 127.0.0.1 only.
std::unique_ptr<INet> CreateInternetNetForTest(double checksPerSecond, int maxWrong, uint32_t handshakeMs) {
    Options o;
    o.loopbackOnly = o.internet = true;
    o.checksPerSecond = checksPerSecond;
    o.maxWrong = maxWrong;
    o.handshakeMs = handshakeMs;
    return std::make_unique<Net>(o);
}

} // namespace pvp
