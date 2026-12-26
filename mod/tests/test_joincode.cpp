// Console test for the join codes in net.cpp. Everything stays on 127.0.0.1.
// "test_joincode measure T G" instead times T joins, side by side, that each have
// G strangers' guesses a minute coming in through the same address.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>

#include "../src/pvp.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <mutex>
#include <random>
#include <set>
#include <thread>

namespace pvp {
std::unique_ptr<INet> CreateNetForTest(uint32_t pingMs, uint32_t silenceMs, uint32_t handshakeMs);
std::unique_ptr<INet> CreateInternetNetForTest(double checksPerSecond, int maxWrong, uint32_t handshakeMs);
}
using namespace pvp;
using Clock = std::chrono::steady_clock;
using Bytes = std::vector<uint8_t>;

static std::atomic<int> g_checks{0}, g_failed{0};
#define CHECK(x) do { ++g_checks; if (!(x)) { ++g_failed; std::printf("  FAILED line %d: %s\n", __LINE__, #x); } } while (0)

static const char kCode[] = "K7PM4";
static const char kOther[] = "K7PM5";
constexpr size_t kHello = 38, kProof = 54;      // sizes on the wire

static double MsSince(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }
static void SleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static bool WaitFor(int ms, const std::function<bool()>& f) {
    const auto t = Clock::now();
    while (!f()) {
        if (MsSince(t) > ms) return false;
        SleepMs(2);
    }
    return true;
}
static std::unique_ptr<INet> Net(const char* code, uint32_t handshakeMs = 5000) {
    auto n = CreateNetForTest(500, 5000, handshakeMs);
    CHECK(n->SetJoinCode(code));
    return n;
}
static bool Reaches(INet& n, NetState s, int ms) { return WaitFor(ms, [&] { return n.State() == s; }); }
static bool Connected(INet& a, INet& b, int ms = 8000) {
    return WaitFor(ms, [&] { return a.State() == NetState::Connected && b.State() == NetState::Connected; });
}
// Both directions carry real messages after the exchange.
static bool Talks(INet& a, INet& b, int count) {
    for (int i = 0; i < count; ++i) {
        Message m;
        m.type = MsgType::Pool;
        m.data = {uint8_t(i), uint8_t(i >> 8)};
        a.Send(m);
        b.Send(m);
    }
    int gotA = 0, gotB = 0;
    bool ordered = true;
    const auto next = [](const Message& m, int& got) {
        const int n = got++;
        return m.type == MsgType::Pool && m.data == Bytes{uint8_t(n), uint8_t(n >> 8)};
    };
    const bool all = WaitFor(15000, [&] {
        Message m;
        while (a.Poll(m)) ordered &= next(m, gotA);
        while (b.Poll(m)) ordered &= next(m, gotB);
        return gotA == count && gotB == count;
    });
    return all && ordered;
}

// ---------------------------------------------------------------- raw sockets
static sockaddr_in Local(uint16_t port) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return a;
}
static SOCKET RawListen(uint16_t& port) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a = Local(0);
    int n = sizeof a;
    bind(s, reinterpret_cast<sockaddr*>(&a), n);
    getsockname(s, reinterpret_cast<sockaddr*>(&a), &n);
    listen(s, 16);
    port = ntohs(a.sin_port);
    return s;
}
static uint16_t FreePort() {
    uint16_t port;
    closesocket(RawListen(port));
    return port;
}
static SOCKET RawConnect(uint16_t port, int from = 1) {         // from 127.0.0.<from>
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in me = Local(0);
    me.sin_addr.s_addr = htonl(0x7F000000u + uint32_t(from));
    if (from != 1) bind(s, reinterpret_cast<sockaddr*>(&me), sizeof me);
    sockaddr_in a = Local(port);
    DWORD ms = 6000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&ms), sizeof ms);
    for (int i = 0; i < 5; ++i)
        if (connect(s, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0) return s;
    closesocket(s);
    return INVALID_SOCKET;
}
static void RawSend(SOCKET s, const Bytes& b) { send(s, reinterpret_cast<const char*>(b.data()), int(b.size()), 0); }
static Bytes RawRead(SOCKET s, size_t want) {       // less if the connection ends first
    Bytes b(want);
    size_t got = 0;
    while (got < want) {
        const int n = recv(s, reinterpret_cast<char*>(b.data() + got), int(want - got), 0);
        if (n <= 0) break;
        got += size_t(n);
    }
    b.resize(got);
    return b;
}
static bool IsWrong(const Bytes& b) { return b.size() == 6 && std::memcmp(b.data(), "PGJC\x02\x04", 6) == 0; }
static Bytes FakeProof(std::mt19937& rng) {
    Bytes b = {'P', 'G', 'J', 'C', 2, 2};
    while (b.size() < kProof) b.push_back(uint8_t(rng()));
    return b;
}

// Stands in for a tunnel: delays traffic and cuts it into odd pieces.
class Forwarder {
public:
    explicit Forwarder(uint16_t target) : target_(target) {
        listener_ = RawListen(port);
        thread_ = std::thread([this] {
            for (;;) {
                SOCKET in = accept(listener_, nullptr, nullptr);
                if (in == INVALID_SOCKET) return;
                SOCKET out = RawConnect(target_);
                if (out == INVALID_SOCKET) { closesocket(in); continue; }
                DWORD none = 0;
                setsockopt(out, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&none), sizeof none);
                BOOL on = TRUE;
                for (SOCKET s : {in, out}) {
                    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof on);
                    sockets_.push_back(s);
                }
                pumps_.emplace_back([=] { Pump(in, out, up); });
                pumps_.emplace_back([=] { Pump(out, in, down); });
            }
        });
    }
    ~Forwarder() {
        closesocket(listener_);
        thread_.join();
        for (SOCKET s : sockets_) shutdown(s, SD_BOTH);
        for (std::thread& t : pumps_) t.join();
        for (SOCKET s : sockets_) closesocket(s);
    }
    Bytes Seen(const Bytes& which) { std::lock_guard<std::mutex> l(mu_); return which; }

    uint16_t port = 0;
    Bytes up, down;                             // everything carried; read through Seen()

private:
    void Pump(SOCKET from, SOCKET to, Bytes& seen) {
        std::mt19937 rng{uint32_t(from)};
        char buf[2048];
        for (;;) {
            const int n = recv(from, buf, sizeof buf, 0);
            if (n <= 0) break;
            { std::lock_guard<std::mutex> l(mu_); seen.insert(seen.end(), buf, buf + n); }
            SleepMs(20 + int(rng() % 30));
            for (int at = 0; at < n;) {
                const int piece = std::min(n - at, 1 + int(rng() % (n > 200 ? 400 : 9)));
                if (send(to, buf + at, piece, 0) <= 0) return;
                at += piece;
                if (n <= 200) SleepMs(1);
            }
        }
        shutdown(to, SD_SEND);
    }
    uint16_t target_;
    SOCKET listener_ = INVALID_SOCKET;
    std::thread thread_;
    std::vector<std::thread> pumps_;
    std::vector<SOCKET> sockets_;
    std::mutex mu_;
};

// ---------------------------------------------------------------- tests
static void TestCodes() {
    std::set<std::string> seen;
    bool good = true;
    std::set<char> letters;
    for (int i = 0; i < 5000; ++i) {
        const std::string c = GenerateJoinCode();
        good &= c.size() == 5 && c.find_first_of("01OILZSBU") == std::string::npos && FormatJoinCode(c) == c;
        letters.insert(c.begin(), c.end());
        seen.insert(c);
    }
    CHECK(good);
    CHECK(seen.size() > 4980 && letters.size() == 27);      // a repeat or two is normal
    CHECK(FormatJoinCode("k7pm4") == kCode);
    CHECK(FormatJoinCode("  K7 - p M-4\r\n") == kCode);
    CHECK(FormatJoinCode("zsb-u3") == "258V3");       // look-alikes
    for (const char* bad : {"", "-----", "K7PM", "K7PM44", "K7PM0", "K7PM!", "K7_PM4", "K7PM\xC3\xA9", "K7PM4-XQD9R"})
        CHECK(FormatJoinCode(bad).empty());

    auto n = CreateNetForTest(500, 5000, 5000);
    CHECK(n->SetJoinCode("") && n->SetJoinCode(" - "));
    for (const char* bad : {"K7PM", "K7PM44", "K7PM4-XQD9R"}) {  // a typing mistake must not open the match
        CHECK(!n->SetJoinCode(bad));
        CHECK(!n->Host(FreePort()) && n->State() == NetState::Failed && !n->Error().empty());
        CHECK(!n->Join("127.0.0.1", 1234) && n->State() == NetState::Failed);
    }
    CHECK(n->SetJoinCode("") && n->Host(FreePort()));
}

static void TestRightCode() {
    const uint16_t port = FreePort();
    auto host = Net(kCode), friendly = Net(" k7-pm 4 ");
    host->Host(port);
    const auto t = Clock::now();
    friendly->Join("127.0.0.1", port);
    CHECK(Connected(*host, *friendly));
    std::printf("  connected in %.0f ms\n", MsSince(t));
    CHECK(Talks(*host, *friendly, 1000));

    auto late = Net(kCode);                                  // the seat is taken
    late->Join("127.0.0.1", port);
    CHECK(Reaches(*late, NetState::Failed, 10000));
    CHECK(host->State() == NetState::Connected);

    friendly->Close();
    CHECK(Reaches(*host, NetState::Closed, 3000));
    host->Host(port);                                        // same object, code still set
    friendly->Join("127.0.0.1", port);
    CHECK(Connected(*host, *friendly));

    // The public way to listen on this PC only, as a tunnel needs.
    const uint16_t port2 = FreePort();
    auto real = CreateNet(), friend2 = CreateNet();
    real->SetLocalOnly(true);
    CHECK(real->SetJoinCode(kCode) && friend2->SetJoinCode(kCode));
    real->Host(port2);
    friend2->Join("localhost", port2);
    CHECK(Connected(*real, *friend2));
}

static void TestMismatches() {
    const uint16_t port = FreePort();
    auto host = Net(kCode);
    host->Host(port);
    auto wrong = Net(kOther);
    wrong->Join("127.0.0.1", port);
    CHECK(Reaches(*wrong, NetState::Failed, 8000));
    CHECK(wrong->Error() == "That join code isn't right. Check it with the host.");
    auto without = Net("");
    without->Join("127.0.0.1", port);
    CHECK(Reaches(*without, NetState::Failed, 8000));
    CHECK(without->Error() == "This match needs a join code. Ask the host for it.");
    CHECK(host->State() == NetState::Listening);
    auto friendly = Net(kCode);
    friendly->Join("127.0.0.1", port);
    CHECK(Connected(*host, *friendly));

    // A host without a code behaves on the wire like one from before codes existed.
    const uint16_t port2 = FreePort();
    auto open = Net("");
    open->Host(port2);
    auto with = Net(kCode);
    with->Join("127.0.0.1", port2);
    CHECK(Reaches(*with, NetState::Failed, 8000));
    CHECK(with->Error().find("isn't using a join code, or has an older version") != std::string::npos);
    CHECK(open->State() == NetState::Listening);
    without->Join("127.0.0.1", port2);
    CHECK(Connected(*open, *without));
}

// Someone else answers at the address the friend was given.
static std::string JoinFakeHost(const std::function<void(SOCKET)>& serve) {
    uint16_t port;
    SOCKET l = RawListen(port);
    std::thread t([&] {
        for (int i = 0; i < 4; ++i) {                        // the joiner may retry when dropped
            SOCKET s = accept(l, nullptr, nullptr);
            if (s == INVALID_SOCKET) return;
            serve(s);
            closesocket(s);
        }
    });
    auto n = Net(kCode, 1000);
    n->Join("127.0.0.1", port);
    CHECK(Reaches(*n, NetState::Failed, 12000));
    closesocket(l);
    t.join();
    return n->Error();
}

static void TestFakeHosts() {
    std::mt19937 rng(1);
    const auto hello = [&](uint8_t version) {
        Bytes b = {'P', 'G', 'J', 'C', version, 1};
        while (b.size() < kHello) b.push_back(uint8_t(rng()));
        return b;
    };
    CHECK(JoinFakeHost([&](SOCKET s) {
        RawSend(s, hello(2));
        const Bytes proof = RawRead(s, kProof);
        CHECK(proof.size() == kProof);
        Bytes accept = {'P', 'G', 'J', 'C', 2, 3};           // our own proof, sent back
        accept.insert(accept.end(), proof.end() - 32, proof.end());
        RawSend(s, accept);
        RawRead(s, 1);
    }).find("couldn't prove it has the same join code") != std::string::npos);
    CHECK(JoinFakeHost([&](SOCKET s) { RawSend(s, hello(1)); RawRead(s, 1); }).find("different version") != std::string::npos);
    CHECK(JoinFakeHost([&](SOCKET s) { RawSend(s, {'H', 'T', 'T', 'P', '/'}); RawRead(s, 1); }) == "That address isn't a Peggle match.");
    CHECK(JoinFakeHost([](SOCKET) {}).find("the host didn't answer") != std::string::npos);     // tunnel up, no host
    CHECK(JoinFakeHost([](SOCKET s) { RawRead(s, 1); }).find("the host didn't answer") != std::string::npos);   // silence

    int knocks = 0;                                          // "busy" means come back, "wrong" doesn't
    CHECK(JoinFakeHost([&](SOCKET s) {
        if (knocks == 3) return;                             // JoinFakeHost closing up
        RawSend(s, hello(2));
        CHECK(RawRead(s, kProof).size() == kProof);
        RawSend(s, {'P', 'G', 'J', 'C', 2, uint8_t(++knocks < 3 ? 5 : 4)});
        RawRead(s, 1);
    }) == "That join code isn't right. Check it with the host.");
    CHECK(knocks == 3);
}

static void TestTunnelAndReplay() {
    const uint16_t port = FreePort();
    auto host = Net(kCode);
    host->Host(port);
    Bytes proof;
    {
        Forwarder tunnel(port);
        auto friendly = Net(kCode);
        const auto t = Clock::now();
        friendly->Join("127.0.0.1", tunnel.port);
        CHECK(Connected(*host, *friendly));
        std::printf("  connected through the forwarder in %.0f ms\n", MsSince(t));
        CHECK(Talks(*host, *friendly, 300));
        const Bytes up = tunnel.Seen(tunnel.up), down = tunnel.Seen(tunnel.down);
        proof.assign(up.begin(), up.begin() + kProof);
        const std::string plain = "K7PM4";                     // the code never crosses the wire
        for (const Bytes& b : {up, down})
            CHECK(std::search(b.begin(), b.end(), plain.begin(), plain.end()) == b.end());
        auto wrong = Net(kOther);
        const uint16_t port2 = FreePort();
        auto host2 = Net(kCode);
        host2->Host(port2);
        Forwarder tunnel2(port2);
        wrong->Join("127.0.0.1", tunnel2.port);
        CHECK(Reaches(*wrong, NetState::Failed, 8000));
        CHECK(wrong->Error() == "That join code isn't right. Check it with the host.");
        friendly->Close();
        CHECK(Reaches(*host, NetState::Closed, 5000));
    }
    host->Host(port);
    SOCKET s = RawConnect(port);
    CHECK(RawRead(s, kHello).size() == kHello);
    RawSend(s, proof);                                       // the real friend's proof, recorded earlier
    CHECK(IsWrong(RawRead(s, 6)));
    CHECK(host->State() == NetState::Listening);
    closesocket(s);
}

static void TestGarbage() {
    const uint16_t port = FreePort();
    auto host = Net(kCode, 1000);
    host->Host(port);
    std::mt19937 rng(7);
    for (int i = 0; i < 150; ++i) {
        SOCKET s = RawConnect(port);
        if (s == INVALID_SOCKET) { CHECK(!"connect"); continue; }
        Bytes b = FakeProof(rng);
        if (i % 3 == 0) for (uint8_t& c : b) c = uint8_t(rng());
        if (i % 3 == 1) b[4 + i % 2] = uint8_t(rng());
        if (i % 3 == 2) b.resize(rng() % 200);               // short, or too long
        RawSend(s, b);
        closesocket(s);
    }
    SOCKET ping = RawConnect(port);                          // a full game greeting is no way in
    Message m;
    m.type = MsgType::Hello;
    Bytes g = Encode(m);
    RawSend(ping, g);
    CHECK(RawRead(ping, 1000).size() == kHello);             // our Hello, then a clean end
    Message out;
    CHECK(host->State() == NetState::Listening && !host->Poll(out));
    auto friendly = Net(kCode);
    friendly->Join("127.0.0.1", port);
    CHECK(Connected(*host, *friendly));
    closesocket(ping);
}

static void TestSilentStrangers() {
    const uint16_t port = FreePort();
    auto host = Net(kCode);
    host->Host(port);
    std::vector<SOCKET> silent;
    for (int i = 0; i < 100; ++i) silent.push_back(RawConnect(port));   // more than the host keeps
    CHECK(std::count(silent.begin(), silent.end(), INVALID_SOCKET) == 0);
    auto friendly = Net(kCode);
    const auto t = Clock::now();
    friendly->Join("127.0.0.1", port);
    CHECK(Connected(*host, *friendly, 3000));
    std::printf("  joined past 100 silent strangers in %.0f ms\n", MsSince(t));
    CHECK(Talks(*host, *friendly, 100));
    for (SOCKET s : silent) closesocket(s);
}

// Strangers who keep connecting with wrong proofs, or silently, until stopped.
class Flood {
public:
    Flood(uint16_t port, uint32_t guessers, uint32_t silent, int pauseMs) {
        for (uint32_t i = 0; i < guessers + silent; ++i) threads_.emplace_back([=] {
            std::mt19937 rng(i + port * 1000u);
            SleepMs(int(rng() % uint32_t(pauseMs)));
            while (!stop_ && Clock::now() < end_) {
                const auto next = Clock::now() + std::chrono::milliseconds(pauseMs);
                SOCKET s = RawConnect(port);
                if (s != INVALID_SOCKET && i < guessers && RawRead(s, kHello).size() == kHello) {
                    RawSend(s, FakeProof(rng));
                    if (IsWrong(RawRead(s, 6))) ++checked;
                } else {
                    SleepMs(100);
                }
                if (s != INVALID_SOCKET) {                   // reset it, or thousands linger and use up ports
                    const linger now{1, 0};
                    setsockopt(s, SOL_SOCKET, SO_LINGER, reinterpret_cast<const char*>(&now), sizeof now);
                    closesocket(s);
                }
                std::this_thread::sleep_until(next);
            }
        });
    }
    ~Flood() { Stop(); }
    void Stop() {
        stop_ = true;
        for (std::thread& t : threads_) t.join();
        threads_.clear();
    }
    std::atomic<int> checked{0};
private:
    const Clock::time_point end_ = Clock::now() + std::chrono::minutes(3);  // whatever happens
    std::atomic<bool> stop_{false};
    std::vector<std::thread> threads_;
};

// The limit holds, the host hears about it, nobody gets in, and the friend, who
// joined during the flood, is let in soon after it ends without doing anything.
static void TestFlood(uint32_t guessers, uint32_t silent, int pauseMs) {
    const uint16_t port = FreePort();
    auto host = Net(kCode), friendly = Net(kCode);
    host->Host(port);
    CHECK(host->Error().empty());
    const auto start = Clock::now();
    Flood flood(port, guessers, silent, pauseMs);
    CHECK(WaitFor(8000, [&] { return !host->Error().empty(); }));
    CHECK(host->Error().find("Wrong codes tried so far: 1") == 0);
    CHECK(host->State() == NetState::Listening);
    const auto t = Clock::now();
    friendly->Join("127.0.0.1", port);
    SleepMs(10000);
    const bool early = friendly->State() == NetState::Connected;
    if (!early) {
        CHECK(friendly->State() == NetState::Connecting && host->State() == NetState::Listening);
        CHECK(friendly->Error().find("Still trying") != std::string::npos);
    }
    const double seconds = MsSince(start) / 1000;
    const int checked = flood.checked;
    CHECK(checked >= 9 && checked <= 10 + int(seconds * 0.25) + 1);
    if (!early) flood.Stop();
    const auto ended = Clock::now();
    CHECK(Connected(*host, *friendly, 15000));
    CHECK(friendly->Error().empty() && host->Error().empty());
    std::printf("  %u guessers, %u silent: %d codes checked in %.1f s; friend joined %s (%.0f ms after trying, %.0f ms after the flood)\n",
                guessers, silent, checked, seconds, early ? "during the flood" : "after it", MsSince(t), early ? 0 : MsSince(ended));
}
static void TestGuessFlood() { TestFlood(16, 0, 200); }
static void TestHeavyFlood() { TestFlood(150, 50, 500); }         // more than the host keeps at once

// ---------------------------------------------------------------- on the open internet
// Whether the port is held by a host with a code. Asks from an address that no test counts.
static bool Answers(uint16_t port) {
    SOCKET s = RawConnect(port, 99);
    if (s == INVALID_SOCKET) return false;
    const bool heard = RawRead(s, kHello).size() == kHello;
    closesocket(s);
    return heard;
}
static std::unique_ptr<INet> Hosting(uint16_t port, double checksPerSecond = 0.25, int maxWrong = 200, uint32_t handshakeMs = 5000) {
    auto n = CreateInternetNetForTest(checksPerSecond, maxWrong, handshakeMs);
    CHECK(n->SetJoinCode(kCode) && n->Host(port) && WaitFor(5000, [&] { return Answers(port); }));
    return n;
}
static void Drop(SOCKET s) {                        // at once, or many would linger and use up ports
    const linger now{1, 0};
    setsockopt(s, SOL_SOCKET, SO_LINGER, reinterpret_cast<const char*>(&now), sizeof now);
    closesocket(s);
}
// One wrong code. False if the host did not even listen.
static bool Guess(uint16_t port, int from) {
    static std::mt19937 rng(11);
    SOCKET s = RawConnect(port, from);
    if (s == INVALID_SOCKET) return false;
    bool heard = RawRead(s, kHello).size() == kHello;
    if (heard) { RawSend(s, FakeProof(rng)); heard = IsWrong(RawRead(s, 6)); }
    Drop(s);
    return heard;
}
static bool Joins(INet& host, uint16_t port, int ms = 8000) {
    auto friendly = Net(kCode);
    friendly->Join("127.0.0.1", port);
    return Connected(host, *friendly, ms) && Talks(host, *friendly, 50);
}

static void TestNeedsCode() {
    const uint16_t port = FreePort();
    auto n = CreateInternetNetForTest(0.25, 200, 5000);
    CHECK(!n->Host(port) && n->State() == NetState::Failed && !Answers(port));
    CHECK(!n->SetJoinCode("K7PM") && !n->Host(port));
    auto open = CreateNet();                        // what the mod uses: for other PCs unless it is told otherwise
    CHECK(!open->Host(port) && open->State() == NetState::Failed && open->Error().find("needs a join code") != std::string::npos);
    open->SetLocalOnly(true); open->SetLocalOnly(false); CHECK(!open->Host(port) && !Answers(port));
    open->SetLocalOnly(true); CHECK(open->Host(port) && open->State() == NetState::Listening); open->Close();   // a tunnel on this PC
    CHECK(n->SetJoinCode(kCode) && n->Host(port) && WaitFor(5000, [&] { return Answers(port); }));
    CHECK(Joins(*n, port));
    n->Close();
    CHECK(!Answers(port) && n->Host(port) && WaitFor(6000, [&] { return Answers(port); }));  // the same port again
    CHECK(Joins(*n, port));
}

static void TestPortAlone() {                       // the port is ours alone, or we do not host
    uint16_t port;
    SOCKET other = RawListen(port);
    auto n = CreateInternetNetForTest(0.25, 200, 5000);
    CHECK(n->SetJoinCode(kCode) && n->Host(port));
    CHECK(WaitFor(8000, [&] { return n->State() == NetState::Failed; }));
    CHECK(n->Error().find("already in use") != std::string::npos);
    closesocket(other);
    const uint16_t mine = FreePort();
    auto host = Hosting(mine);
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);       // tries to share it
    BOOL on = TRUE;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&on), sizeof on);
    sockaddr_in a = Local(mine);
    CHECK(bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0);
    closesocket(s);
}

static void TestAtOnce() {
    const uint16_t port = FreePort();
    auto host = Hosting(port, 0.25, 200, 1500);
    std::vector<SOCKET> silent;
    int greeted = 0;
    const auto t = Clock::now();
    for (int i = 0; i < 20; ++i) silent.push_back(RawConnect(port, 2));
    for (SOCKET s : silent) greeted += RawRead(s, kHello).size() == kHello;
    CHECK(greeted == 4);
    CHECK(RawRead(silent[0], 1).empty() && MsSince(t) < 4000);  // and the silent ones are sent away
    for (SOCKET s : silent) closesocket(s);
    CHECK(Joins(*host, port));
}

static void TestWrongTries() {
    const uint16_t port = FreePort();
    auto host = Hosting(port, 1000);                // only the limit for one address
    int heard = 0;
    for (int i = 0; i < 12; ++i) heard += Guess(port, 2);
    CHECK(heard == 5);
    CHECK(Guess(port, 3));                          // others are not affected
    CHECK(host->State() == NetState::Listening && Joins(*host, port));
}

static void TestKnocks() {
    const uint16_t port = FreePort();
    auto host = Hosting(port);
    int greeted = 0;
    const auto t = Clock::now();
    for (int i = 0; i < 80; ++i) {
        SOCKET s = RawConnect(port, 2);
        greeted += RawRead(s, 1).size() == 1;
        Drop(s);
        SleepMs(2);
    }
    CHECK(greeted >= 20 && greeted <= 31 + int(MsSince(t) / 500));
    CHECK(Joins(*host, port));
}

static void TestTooMany() {
    const uint16_t port = FreePort();
    auto host = Hosting(port, 1000, 23);
    int heard = 0;
    for (int i = 0; host->State() == NetState::Listening && i < 60; ++i) heard += Guess(port, 2 + i / 5);
    CHECK(WaitFor(2000, [&] { return host->State() == NetState::Failed; }) && heard >= 22 && heard <= 23);
    CHECK(host->Error().find("Too many wrong codes") == 0);
    const auto closed = [&] {
        SOCKET s = RawConnect(port, 50);
        const bool gone = s == INVALID_SOCKET || RawRead(s, 1).empty();
        if (s != INVALID_SOCKET) closesocket(s);
        return gone;
    };
    CHECK(closed());
}

// Two strangers who fire away don't keep the friend out. At most 900 attempts in 25 seconds.
static void TestInternetFlood() {
    const uint16_t port = FreePort();
    auto host = Hosting(port);
    std::atomic<bool> stop{false};
    std::atomic<int> tried{0};
    const auto end = Clock::now() + std::chrono::seconds(25);
    std::vector<std::thread> threads;
    for (int k = 0; k < 3; ++k) threads.emplace_back([&, k] {
        std::mt19937 rng(static_cast<uint32_t>(k));
        for (int i = 0; i < 300 && !stop && Clock::now() < end; ++i) {
            SOCKET s = RawConnect(port, 2 + k % 2);
            if (s != INVALID_SOCKET) {
                if (RawRead(s, kHello).size() == kHello) { RawSend(s, FakeProof(rng)); RawRead(s, 6); }
                Drop(s);
            }
            ++tried;
            SleepMs(20);
        }
    });
    SleepMs(2000);
    const auto t = Clock::now();
    CHECK(Joins(*host, port, 15000));
    std::printf("  joined past %d attempts in %.0f ms\n", tried.load(), MsSince(t));
    stop = true;
    for (std::thread& th : threads) th.join();
}

static int Measure(int trials, int perMinute) {
    std::vector<double> times(size_t(trials), -1);
    std::vector<std::thread> threads;
    for (int i = 0; i < trials; ++i) threads.emplace_back([&, i] {
        const uint16_t port = FreePort();
        auto host = Net(kCode), friendly = Net(kCode);
        host->Host(port);
        const uint32_t guessers = uint32_t(std::max(1, perMinute / 12));    // each one every 5 s
        Flood flood(port, guessers, 0, int(guessers * 60000 / uint32_t(perMinute)));
        WaitFor(30000, [&] { return !host->Error().empty(); });
        SleepMs(15000);                                                     // no free checks are left
        const auto t = Clock::now();
        friendly->Join("127.0.0.1", port);
        if (Connected(*host, *friendly, 95000)) times[size_t(i)] = MsSince(t) / 1000;
    });
    for (std::thread& t : threads) t.join();
    std::sort(times.begin(), times.end());
    std::printf("%d guesses a minute, seconds until the friend was in (-1 = gave up):", perMinute);
    for (double t : times) std::printf(" %.1f", t);
    std::printf("\n");
    return 0;
}

static void TestQuickClose() {
    double worst = 0;
    for (int delay : {0, 5, 40, 150, 300}) {
        const uint16_t port = FreePort();
        auto host = Net(kCode), friendly = Net(kCode);
        host->Host(port);
        friendly->Join("127.0.0.1", port);
        SleepMs(delay);
        const auto t = Clock::now();
        friendly->Close();
        host->Close();
        worst = std::max(worst, MsSince(t));
        CHECK(host->State() == NetState::Idle && friendly->State() == NetState::Idle);
    }
    CHECK(worst < 100);
}

struct Test { const char* name; void (*run)(); };
static void Run(const Test& t) {
    const auto start = Clock::now();
    t.run();
    std::printf("%s: done (%.0f ms)\n", t.name, MsSince(start));
    std::fflush(stdout);
}

int main(int argc, char** argv) {
    WSADATA d;
    if (WSAStartup(MAKEWORD(2, 2), &d) != 0) return 2;
    if (argc == 4 && !std::strcmp(argv[1], "measure")) return Measure(std::max(1, std::atoi(argv[2])), std::max(1, std::atoi(argv[3])));
    const Test internet[] = {{"needs code", TestNeedsCode}, {"alone", TestPortAlone}, {"at once", TestAtOnce}, {"wrong tries", TestWrongTries},
                             {"knocks", TestKnocks}, {"too many", TestTooMany}, {"internet flood", TestInternetFlood}};
    if (argc == 2) {                                         // one of these by name, or all of them
        for (const Test& t : internet) if (!std::strcmp(argv[1], t.name) || !std::strcmp(argv[1], "internet")) Run(t);
        std::printf("%d checks, %d failed\n", g_checks.load(), g_failed.load());
        return g_failed ? 1 : 0;
    }
    // The floods mostly wait for the limit, so they run next to the others.
    std::thread guess([] { Run({"guess flood", TestGuessFlood}); }), heavy([] { Run({"heavy flood", TestHeavyFlood}); });
    for (const Test& t : {Test{"codes", TestCodes}, {"right code", TestRightCode}, {"wrong or missing code", TestMismatches},
                          {"fake hosts", TestFakeHosts}, {"tunnel and replay", TestTunnelAndReplay}, {"garbage", TestGarbage},
                          {"silent strangers", TestSilentStrangers}, {"quick close", TestQuickClose}})
        Run(t);
    for (const Test& t : internet) Run(t);
    guess.join();
    heavy.join();
    std::printf("%d checks, %d failed\n", g_checks.load(), g_failed.load());
    SleepMs(1200);                                           // let closed sessions finish
    WSACleanup();
    return g_failed ? 1 : 0;
}
