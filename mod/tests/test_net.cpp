// Console test for protocol.cpp and net.cpp. Exit code 0 means all passed.
// Listeners bind to 127.0.0.1 through the CreateNetForTest hook in net.cpp.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>

#include "../src/pvp.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <random>
#include <thread>

namespace pvp {
std::unique_ptr<INet> CreateNetForTest(uint32_t pingMs, uint32_t silenceMs, uint32_t handshakeMs);
}
using namespace pvp;
using Clock = std::chrono::steady_clock;

static int g_checks = 0, g_failed = 0;
#define CHECK(x) do { ++g_checks; if (!(x)) { ++g_failed; std::printf("  FAILED line %d: %s\n", __LINE__, #x); } } while (0)

static double MsSince(Clock::time_point t) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
}
static bool WaitFor(int ms, const std::function<bool()>& f) {
    const auto t = Clock::now();
    while (!f()) {
        if (MsSince(t) > ms) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return true;
}
static std::unique_ptr<INet> Net() { return CreateNetForTest(2000, 10000, 5000); }

static Message Make(MsgType t) { Message m; m.type = t; return m; }

static Message BoardMsg(size_t pegs) {
    Message m = Make(MsgType::Board);
    m.board.orangeLeft = 25; m.board.ballsLeft = 10; m.board.score = 1234567;
    for (size_t i = 0; i < pegs; ++i) {
        Peg p;
        p.id = uint16_t(i); p.type = PegType(i % 4); p.cleared = i % 3 == 0;
        p.x = float(i) * 1.5f; p.y = -float(i) * 0.25f;
        m.board.pegs.push_back(p);
    }
    return m;
}

static bool Same(const Message& a, const Message& b) {
    if (a.type != b.type || a.version != b.version || a.name != b.name || a.count != b.count || a.seq != b.seq) return false;
    if (a.level.stage != b.level.stage || a.level.level != b.level.level || a.level.seed != b.level.seed) return false;
    const BoardState &x = a.board, &y = b.board;
    if (x.orangeLeft != y.orangeLeft || x.ballsLeft != y.ballsLeft || x.score != y.score || x.pegs.size() != y.pegs.size()) return false;
    for (size_t i = 0; i < x.pegs.size(); ++i) {
        const Peg &p = x.pegs[i], &q = y.pegs[i];
        if (p.id != q.id || p.type != q.type || p.cleared != q.cleared || p.x != q.x || p.y != q.y) return false;
    }
    return true;
}

static std::vector<Message> Samples() {
    std::vector<Message> v;
    Message m = Make(MsgType::Hello); m.version = 7; m.name = "Player One"; v.push_back(m);
    m = Make(MsgType::Start); m.level = {4, 2, 0xDEADBEEF}; v.push_back(m);
    v.push_back(Make(MsgType::Ready));
    v.push_back(BoardMsg(120));
    m = Make(MsgType::Attack); m.count = 9; m.seq = 0x80000001; v.push_back(m);
    for (MsgType t : {MsgType::Finished, MsgType::OutOfBalls, MsgType::Rematch, MsgType::Bye, MsgType::Ping, MsgType::Pong,
                      MsgType::Forfeit})
        v.push_back(Make(t));
    return v;
}

static DecodeResult Dec(std::vector<uint8_t> b) { Message m; return Decode(b, m); }

static void TestRoundTrip() {
    std::vector<uint8_t> stream;
    for (const Message& m : Samples()) {
        std::vector<uint8_t> f = Encode(m);
        stream.insert(stream.end(), f.begin(), f.end());
        Message got;
        CHECK(Decode(f, got) == DecodeResult::Ok);
        CHECK(f.empty());
        CHECK(Same(m, got));
    }
    for (const Message& m : Samples()) {            // several frames in one buffer
        Message got;
        CHECK(Decode(stream, got) == DecodeResult::Ok && Same(m, got));
    }
    CHECK(stream.empty());

    // Whatever Encode is given, Decode must accept the result.
    Message odd = BoardMsg(5000);
    odd.board.orangeLeft = -5; odd.board.score = -1;
    odd.board.pegs[0].x = std::numeric_limits<float>::quiet_NaN();
    odd.board.pegs[1].y = std::numeric_limits<float>::infinity();
    odd.board.pegs[2].type = PegType(99);
    std::vector<uint8_t> f = Encode(odd);
    Message got;
    CHECK(Decode(f, got) == DecodeResult::Ok);
    CHECK(got.board.pegs.size() == 2048 && got.board.orangeLeft == 0 && got.board.pegs[0].x == 0);
    Message name = Make(MsgType::Hello);
    name.name = std::string(23, 'a') + "\xC3\xA9" + "tail\n";   // 2-byte character across the limit
    f = Encode(name);
    CHECK(Decode(f, got) == DecodeResult::Ok && got.name == std::string(23, 'a'));
    name.name = "a\nb";
    f = Encode(name);
    CHECK(Decode(f, got) == DecodeResult::Ok && got.name == "a b");
}

static void TestBadFrames() {
    for (const Message& m : Samples()) {
        const std::vector<uint8_t> f = Encode(m);
        bool allNeedMore = true;
        for (size_t n = 0; n < f.size(); ++n)
            allNeedMore &= Dec({f.begin(), f.begin() + n}) == DecodeResult::NeedMore;
        CHECK(allNeedMore);
        std::vector<uint8_t> extra = f;             // body longer than the type allows
        extra.push_back(0);
        const uint32_t len = uint32_t(extra.size() - 4);
        std::memcpy(extra.data(), &len, 4);
        CHECK(Dec(extra) == DecodeResult::Bad);
    }
    CHECK(Dec({0, 0, 0, 0}) == DecodeResult::Bad);                      // empty frame
    CHECK(Dec({0xFF, 0xFF, 0xFF, 0xFF}) == DecodeResult::Bad);          // huge frame
    CHECK(Dec({1, 0, 0, 0, 0}) == DecodeResult::Bad);                   // unknown types
    CHECK(Dec({1, 0, 0, 0, 13}) == DecodeResult::Bad);
    CHECK(Dec({'G', 'E', 'T', ' '}) == DecodeResult::Bad);

    // Board layout: 4 length, 1 type, 12 ints, 2 count, then 12 bytes per peg.
    const std::vector<uint8_t> b = Encode(BoardMsg(3));
    auto patched = [&](size_t at, std::vector<uint8_t> with) {
        std::vector<uint8_t> c = b;
        std::copy(with.begin(), with.end(), c.begin() + at);
        return Dec(c);
    };
    CHECK(patched(5, {0xFF, 0xFF, 0xFF, 0xFF}) == DecodeResult::Bad);   // negative orange count
    CHECK(patched(17, {0xFF, 0xFF}) == DecodeResult::Bad);              // peg count lies
    CHECK(patched(17, {2, 0}) == DecodeResult::Bad);
    CHECK(patched(21, {4}) == DecodeResult::Bad);                       // peg type
    CHECK(patched(22, {2}) == DecodeResult::Bad);                       // cleared flag
    CHECK(patched(23, {0, 0, 0xC0, 0x7F}) == DecodeResult::Bad);        // NaN
    CHECK(patched(27, {0, 0, 0x80, 0x7F}) == DecodeResult::Bad);        // infinity
    CHECK(patched(23, {0xFF, 0xFF, 0x7F, 0x7F}) == DecodeResult::Bad);  // absurdly far away
    std::vector<uint8_t> h = Encode(Samples()[0]);
    h[7] = 200;                                                         // name length lies
    CHECK(Dec(h) == DecodeResult::Bad);
}

static void TestFuzz() {
    std::mt19937 rng(12345);
    const std::vector<Message> samples = Samples();
    int ok = 0, more = 0, bad = 0;
    bool consistent = true;
    for (int i = 0; i < 300000; ++i) {
        std::vector<uint8_t> f;
        if (i % 2) {
            f.resize(rng() % 64);
            for (uint8_t& c : f) c = uint8_t(rng());
            if (f.size() >= 5 && i % 4 == 1) { f[0] = uint8_t(f.size() - 4); f[1] = f[2] = f[3] = 0; f[4] = uint8_t(rng() % 13); }
        } else {
            f = Encode(samples[rng() % samples.size()]);
            for (int k = int(rng() % 4); k >= 0; --k) f[rng() % f.size()] = uint8_t(rng());
            if (rng() % 4 == 0) f.resize(rng() % (f.size() + 1));
        }
        const size_t before = f.size();
        Message m;
        const DecodeResult r = Decode(f, m);
        if (r == DecodeResult::Ok) {
            ++ok;
            std::vector<uint8_t> again = Encode(m);
            Message m2;
            consistent &= f.size() < before && Decode(again, m2) == DecodeResult::Ok && Same(m, m2);
        } else {
            (r == DecodeResult::Bad ? bad : more)++;
            consistent &= f.size() == before;
        }
    }
    CHECK(consistent);
    CHECK(ok > 0 && more > 0 && bad > 0);
    std::printf("  300000 inputs: %d ok, %d incomplete, %d rejected\n", ok, more, bad);
}

// ---------------------------------------------------------------- sockets
static uint16_t FreePort() {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int n = sizeof a;
    bind(s, reinterpret_cast<sockaddr*>(&a), n);
    getsockname(s, reinterpret_cast<sockaddr*>(&a), &n);
    closesocket(s);
    return ntohs(a.sin_port);
}
static SOCKET RawConnect(uint16_t port) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    for (int i = 0; i < 5; ++i)
        if (connect(s, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0) return s;
    closesocket(s);
    return INVALID_SOCKET;
}
static void RawSend(SOCKET s, const std::vector<uint8_t>& b) {
    send(s, reinterpret_cast<const char*>(b.data()), int(b.size()), 0);
}
static bool Connected(INet& a, INet& b) {
    return WaitFor(5000, [&] { return a.State() == NetState::Connected && b.State() == NetState::Connected; });
}
static bool Reaches(INet& n, NetState s, int ms) { return WaitFor(ms, [&] { return n.State() == s; }); }

static void TestExchange() {
    const uint16_t port = FreePort();
    auto host = Net(), client = Net();
    CHECK(host->State() == NetState::Idle);
    CHECK(host->Host(port));
    CHECK(client->Join(" 127.0.0.1 ", port));
    CHECK(Connected(*host, *client));

    const int kCount = 1000;
    double worst = 0;
    for (int i = 0; i < kCount; ++i) {
        Message a = Make(MsgType::Attack);
        a.count = uint16_t(i); a.seq = uint32_t(i);
        Message b = i % 10 == 0 ? BoardMsg(150) : a;
        b.board.score = b.type == MsgType::Board ? i : 0;
        const auto t = Clock::now();
        host->Send(a);
        client->Send(b);
        worst = std::max(worst, MsSince(t));
    }
    int gotClient = 0, gotHost = 0;
    bool ordered = true;
    CHECK(WaitFor(10000, [&] {
        Message m;
        while (client->Poll(m)) ordered &= m.type == MsgType::Attack && m.seq == uint32_t(gotClient++);
        while (host->Poll(m)) {
            ordered &= gotHost % 10 == 0 ? (m.type == MsgType::Board && m.board.score == gotHost && m.board.pegs.size() == 150)
                                         : (m.type == MsgType::Attack && m.seq == uint32_t(gotHost));
            ++gotHost;
        }
        return gotClient == kCount && gotHost == kCount;
    }));
    CHECK(ordered);
    CHECK(worst < 100);
    std::printf("  %d + %d messages in order, slowest pair of Send calls %.2f ms\n", gotClient, gotHost, worst);

    auto third = Net();                             // the seat is taken
    third->Join("127.0.0.1", port);
    CHECK(Reaches(*third, NetState::Failed, 8000));
    CHECK(host->State() == NetState::Connected);

    client->Send(Make(MsgType::Bye));               // Bye must arrive despite the immediate Close
    client->Close();
    CHECK(client->State() == NetState::Idle);
    CHECK(Reaches(*host, NetState::Closed, 3000));
    Message m;
    CHECK(host->Poll(m) && m.type == MsgType::Bye);
    CHECK(host->Error() == "The other player disconnected.");
}

static void TestBackpressure() {
    // The receiver does not poll for a while (paused game): nothing is lost and
    // the link stays up, even past the silence limit.
    const uint16_t port = FreePort();
    auto host = CreateNetForTest(50, 400, 2000), client = CreateNetForTest(50, 400, 2000);
    host->Host(port);
    client->Join("127.0.0.1", port);
    CHECK(Connected(*host, *client));
    const int kCount = 5000;
    for (int i = 0; i < kCount; ++i) {
        Message a = Make(MsgType::Attack);
        a.seq = uint32_t(i);
        client->Send(a);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));
    CHECK(host->State() == NetState::Connected && client->State() == NetState::Connected);
    int got = 0;
    bool ordered = true;
    CHECK(WaitFor(5000, [&] {
        Message m;
        while (host->Poll(m)) ordered &= m.seq == uint32_t(got++);
        return got == kCount;
    }));
    CHECK(ordered);
}

static void TestHostileAndSilentPeers() {
    const uint16_t port = FreePort();
    auto host = CreateNetForTest(50, 400, 300);
    host->Host(port);
    SOCKET junk = RawConnect(port);                 // a browser poking the port
    CHECK(junk != INVALID_SOCKET);
    RawSend(junk, {'G', 'E', 'T', ' ', '/'});
    SOCKET mute = RawConnect(port);                 // connects and says nothing
    CHECK(mute != INVALID_SOCKET);
    std::this_thread::sleep_for(std::chrono::milliseconds(600));
    CHECK(host->State() == NetState::Listening);    // neither one took the seat

    SOCKET quiet = RawConnect(port);                // speaks once, then goes silent
    RawSend(quiet, Encode(Make(MsgType::Ping)));
    CHECK(Reaches(*host, NetState::Connected, 2000));
    CHECK(Reaches(*host, NetState::Closed, 2000));
    CHECK(host->Error() == "Lost connection to the other player.");

    host->Host(port);                               // same object, same port
    SOCKET liar = RawConnect(port);
    RawSend(liar, Encode(Make(MsgType::Ping)));
    CHECK(Reaches(*host, NetState::Connected, 2000));
    RawSend(liar, {0xFF, 0xFF, 0xFF, 0x7F});
    CHECK(Reaches(*host, NetState::Closed, 2000));
    CHECK(host->Error() == "Received invalid data from the other player.");
    for (SOCKET s : {junk, mute, quiet, liar}) closesocket(s);
}

static void TestFailures() {
    auto n = Net();
    CHECK(!n->Join("   ", 1234) && n->State() == NetState::Failed && !n->Error().empty());
    CHECK(!n->Join("127.0.0.1", 0));
    CHECK(!n->Host(0));

    CHECK(n->Join("127.0.0.1", FreePort()));
    CHECK(Reaches(*n, NetState::Failed, 8000));
    CHECK(n->Error() == "No match is being hosted at that address.");

    CHECK(n->Join("no-such-host.invalid", 1234));
    CHECK(Reaches(*n, NetState::Failed, 12000));
    CHECK(n->Error() == "Couldn't find that address. Check the spelling.");

    const uint16_t port = FreePort();
    auto a = Net(), b = Net();
    a->Host(port);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    b->Host(port);
    CHECK(Reaches(*b, NetState::Failed, 6000));
    CHECK(b->Error() == "Port " + std::to_string(port) + " is already in use on this PC.");
    CHECK(a->State() == NetState::Listening);
}

static void TestCloseAndReopen() {
    double worst = 0;
    auto timed = [&](const std::function<void()>& f) {
        const auto t = Clock::now();
        f();
        worst = std::max(worst, MsSince(t));
    };
    // 192.0.2.1 is reserved for documentation and never answers.
    for (const char* target : {"192.0.2.1", "no-such-host.invalid"}) {
        for (int delay : {0, 30}) {
            auto n = Net();
            timed([&] { n->Join(target, 1234); });
            std::this_thread::sleep_for(std::chrono::milliseconds(delay));
            timed([&] { n->Close(); });
            CHECK(n->State() == NetState::Idle);
            timed([&] { n.reset(); });
        }
    }
    const uint16_t port = FreePort();
    auto host = Net();
    for (int i = 0; i < 5; ++i) {                   // rehost at once, with a live peer
        auto client = Net();
        timed([&] { host->Host(port); });
        client->Join("127.0.0.1", port);
        CHECK(Connected(*host, *client));
        timed([&] { host->Close(); });
        CHECK(Reaches(*client, NetState::Closed, 3000));
    }
    CHECK(worst < 100);
    std::printf("  slowest Host/Join/Close call %.2f ms\n", worst);
}

int main() {
    WSADATA d;
    if (WSAStartup(MAKEWORD(2, 2), &d) != 0) return 2;
    const struct { const char* name; void (*run)(); } tests[] = {
        {"round trip", TestRoundTrip}, {"bad frames", TestBadFrames}, {"fuzz", TestFuzz},
        {"localhost exchange", TestExchange}, {"backpressure", TestBackpressure},
        {"hostile and silent peers", TestHostileAndSilentPeers}, {"failures", TestFailures},
        {"close and reopen", TestCloseAndReopen},
    };
    for (const auto& t : tests) {
        const int before = g_failed;
        const auto start = Clock::now();
        std::printf("%s\n", t.name);
        t.run();
        std::printf("  %s (%.0f ms)\n", g_failed == before ? "ok" : "FAILED", MsSince(start));
        std::fflush(stdout);
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    std::this_thread::sleep_for(std::chrono::milliseconds(1200)); // let closed sessions finish
    WSACleanup();
    return g_failed ? 1 : 0;
}
