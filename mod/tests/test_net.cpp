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
    if (a.rules.mode != b.rules.mode || a.rules.attacks != b.rules.attacks || a.rules.bestOf != b.rules.bestOf ||
        a.rules.balls != b.rules.balls || a.rules.inOrder != b.rules.inOrder || a.deal != b.deal || a.fresh != b.fresh) return false;
    if (a.tally.shots != b.tally.shots || a.tally.done != b.tally.done || a.tally.free != b.tally.free ||
        a.tally.seen != b.tally.seen) return false;
    if (a.flight.hits != b.flight.hits) return false;
    if (a.flight.shot != b.flight.shot || a.flight.steps.size() != b.flight.steps.size()) return false;
    for (size_t i = 0; i < a.flight.steps.size(); ++i) {
        const FlightStep &s = a.flight.steps[i], &t = b.flight.steps[i];
        if (s.ms != t.ms || s.balls.size() != t.balls.size()) return false;
        for (size_t k = 0; k < s.balls.size(); ++k)
            if (s.balls[k].id != t.balls[k].id || s.balls[k].x != t.balls[k].x || s.balls[k].y != t.balls[k].y) return false;
    }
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
    m.rules.mode = Mode::Coop; m.rules.attacks = false; m.rules.balls = kCoopBalls; v.push_back(m);
    m.rules.inOrder = true; m.deal = 0xFFFFFFFE; m.fresh = false; m.level = {10, 4, 1}; v.push_back(m);
    m.type = MsgType::Next; v.push_back(m); m.type = MsgType::Rematch; v.push_back(m);
    m = Make(MsgType::Tally); m.tally = {70000, 69999, 300, 5}; v.push_back(m);
    m = Make(MsgType::Flight); m.flight = {3, {{1000, {{7, 325.5f, 20.25f}}}, {1020, {{7, -12, 559}, {65535, 660, -8.0625f}}}, {1040, {}}}, {0, 95, 2047}};
    v.push_back(m);
    m.flight.steps.clear(); v.push_back(m);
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
    CHECK(Dec({1, 0, 0, 0, 16}) == DecodeResult::Bad);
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

    // Start, Next and Rematch: stage at 5, level at 9, seed, then the rules at 17: mode, attacks,
    // best of, balls, in order; the deal's number at 22 and whether it is a new run at 26.
    MsgType kind = MsgType::Start;
    const auto start = [&](size_t at, uint8_t value) {
        std::vector<uint8_t> c = Encode(Make(kind));
        c.at(at) = value;
        return Dec(c);
    };
    for (MsgType t : {MsgType::Next, MsgType::Rematch, MsgType::Start}) {
        kind = t;
        CHECK(start(5, 10) == DecodeResult::Ok && start(5, 11) == DecodeResult::Bad && start(8, 0x80) == DecodeResult::Bad);
        CHECK(start(9, 4) == DecodeResult::Ok && start(9, 5) == DecodeResult::Bad && start(12, 0xFF) == DecodeResult::Bad);
        CHECK(start(21, 1) == DecodeResult::Ok && start(21, 2) == DecodeResult::Bad);
        CHECK(start(26, 0) == DecodeResult::Ok && start(26, 2) == DecodeResult::Bad && start(22, 255) == DecodeResult::Ok);
    }
    CHECK(start(17, 1) == DecodeResult::Ok && start(17, 2) == DecodeResult::Bad);
    CHECK(start(18, 0) == DecodeResult::Ok && start(18, 2) == DecodeResult::Bad);
    CHECK(start(19, 0) == DecodeResult::Bad && start(19, 3) == DecodeResult::Bad);  // no longer matches yet
    CHECK(start(20, 1) == DecodeResult::Ok && start(20, 0) == DecodeResult::Bad);
    CHECK(start(20, kMaxBalls) == DecodeResult::Ok && start(20, kMaxBalls + 1) == DecodeResult::Bad);

    // Totals: shots started, shots finished, free balls, partner's shots seen.
    const auto tally = [](size_t at, std::vector<uint8_t> with) {
        Message m = Make(MsgType::Tally);
        m.tally = {5, 4, 1, 3};
        std::vector<uint8_t> c = Encode(m);
        std::copy(with.begin(), with.end(), c.begin() + at);
        return Dec(c);
    };
    CHECK(tally(9, {5}) == DecodeResult::Ok && tally(9, {6}) == DecodeResult::Bad); // more finished than started
    for (size_t at : {5, 13, 17}) CHECK(tally(at, {0xFF, 0xFF, 0xFF, 0xFF}) == DecodeResult::Bad);

    // Whatever Encode is given, Decode must accept the result.
    Message odd = Make(MsgType::Start);
    odd.rules.mode = Mode(9); odd.rules.bestOf = 0; odd.rules.balls = 255;
    CHECK(Dec(Encode(odd)) == DecodeResult::Ok);
    odd.rules.balls = 0;
    CHECK(Dec(Encode(odd)) == DecodeResult::Ok);
    odd = Make(MsgType::Tally);
    odd.tally = {0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF};
    CHECK(Dec(Encode(odd)) == DecodeResult::Ok);
    odd.tally = {1, 2, 0, 0};
    CHECK(Dec(Encode(odd)) == DecodeResult::Ok);

    // Moving balls: shot at 5, steps at 9, then per step ms at 10, balls at 14, id 15, x 17, y 19.
    const auto flight = [](size_t at, std::vector<uint8_t> with) {
        Message m = Make(MsgType::Flight);
        m.flight = {5, {{100, {{1, 10, 20}}}, {120, {{1, 11, 22}}}}, {7, 8}};
        std::vector<uint8_t> c = Encode(m);
        std::copy(with.begin(), with.end(), c.begin() + at);
        return Dec(c);
    };
    CHECK(flight(5, {6}) == DecodeResult::Ok && flight(5, {0, 0, 0, 0x80}) == DecodeResult::Bad);
    for (int n : {0, 1, 3, 4, 5, 255}) CHECK(flight(9, {uint8_t(n)}) != DecodeResult::Ok);       // step count lies
    for (int n : {0, 2, 13, 255}) CHECK(flight(14, {uint8_t(n)}) != DecodeResult::Ok);           // ball count lies
    CHECK(flight(10, {119}) == DecodeResult::Ok && flight(10, {120}) == DecodeResult::Bad); // time must go forward
    CHECK(flight(21, {0xFF, 0xFF, 0xFF, 0xFF}) == DecodeResult::Bad);                       // hours into the shot
    const auto units = [](int v) { return std::vector<uint8_t>{uint8_t(v & 0xFF), uint8_t((v >> 8) & 0xFF)}; };
    CHECK(flight(17, units(700 * 16)) == DecodeResult::Ok && flight(17, units(700 * 16 + 1)) == DecodeResult::Bad);
    CHECK(flight(17, units(-50 * 16)) == DecodeResult::Ok && flight(17, units(-50 * 16 - 1)) == DecodeResult::Bad);
    CHECK(flight(19, units(610 * 16)) == DecodeResult::Ok && flight(19, units(610 * 16 + 1)) == DecodeResult::Bad);
    CHECK(flight(19, units(-50 * 16)) == DecodeResult::Ok && flight(19, units(-32768)) == DecodeResult::Bad);

    // Pegs hit: count at 32, ids at 33 and 35.
    CHECK(flight(33, {0xFF, 7}) == DecodeResult::Ok && flight(35, {0, 8}) == DecodeResult::Bad);   // no level has 2048
    for (int n : {0, 1, 3, 33, 255}) CHECK(flight(32, {uint8_t(n)}) != DecodeResult::Ok);          // count lies

    // What the game could give us in the worst case is left out, not sent.
    Message wild = Make(MsgType::Flight);
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
    wild.flight.shot = 0xFFFFFFFF;
    wild.flight.steps = {{10, {}}, {20, {{1, nan, 5}, {2, 5, inf}, {3, 1e30f, 5}, {4, 5, -51}, {5, 6, 7}}}, {20, {}}, {0xFFFFFFFF, {}}};
    std::vector<uint8_t> wildFrame = Encode(wild);
    Message tame;
    CHECK(Decode(wildFrame, tame) == DecodeResult::Ok && tame.flight.steps.size() == 2);
    CHECK(tame.flight.steps[1].balls.size() == 1 && tame.flight.steps[1].balls[0].id == 5);
    wild.flight.steps.clear();
    for (uint32_t i = 0; i < 50; ++i) wild.flight.steps.push_back({i, std::vector<BallAt>(40, BallAt{1, 5, 5})});
    wildFrame = Encode(wild);
    CHECK(wildFrame.size() <= 11 + kMaxFlightSteps * (5 + kMaxFlying * 6));
    wild.flight.hits.assign(100, 5000);
    CHECK(Dec(Encode(wild)) == DecodeResult::Ok);
    wild.flight.hits.assign(100, 5);
    Message many; std::vector<uint8_t> manyFrame = Encode(wild);
    CHECK(Decode(manyFrame, many) == DecodeResult::Ok && many.flight.hits.size() == kMaxFlightHits);
    CHECK(Decode(wildFrame, tame) == DecodeResult::Ok && tame.flight.steps.size() == kMaxFlightSteps &&
          tame.flight.steps.back().ms == 49 && tame.flight.steps[0].balls.size() == kMaxFlying);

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
            if (f.size() >= 5 && i % 4 == 1) { f[0] = uint8_t(f.size() - 4); f[1] = f[2] = f[3] = 0; f[4] = uint8_t(rng() % 17); }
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
static SOCKET RawConnect(uint16_t port, int receiveBuffer = 0) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (receiveBuffer) setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&receiveBuffer), sizeof receiveBuffer);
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

static void TestSentAtOnceAfterBlock() {
    // The other side stops reading until our send buffer is full, then reads it all. What was
    // queued meanwhile must follow at once, not when the network thread next wakes up.
    int late = 0;
    for (int round = 0; round < 6; ++round) {
        const uint16_t port = FreePort();
        auto host = CreateNetForTest(60000, 60000, 5000);
        host->Host(port);
        SOCKET s = RawConnect(port, 8192);
        RawSend(s, Encode(Make(MsgType::Ping)));
        CHECK(WaitFor(2000, [&] { return host->State() == NetState::Connected; }));
        const Message big = BoardMsg(1500);
        for (int i = 0; i < 12; ++i) {      // one at a time: all but the first are stuck, one of them already taken
            host->Send(big);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        host->Send(Make(MsgType::Finished));
        std::vector<uint8_t> got, part(1 << 20);
        double last = 0; bool found = false;
        auto t = Clock::now();
        DWORD wait = 3000; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&wait), sizeof wait);
        while (!found) {
            const int n = recv(s, reinterpret_cast<char*>(part.data()), int(part.size()), 0);
            if (n <= 0) break;
            last = std::max(last, MsSince(t)); t = Clock::now();
            got.insert(got.end(), part.begin(), part.begin() + n);
            Message m;
            while (Decode(got, m) == DecodeResult::Ok) found |= m.type == MsgType::Finished;
        }
        CHECK(found);
        late += last > 120;
        closesocket(s);
    }
    std::printf("  waits after a full buffer: %d of 6\n", late);
    CHECK(late <= 1);           // a busy PC may be slow once
}

static void TestSlowLink() {
    // The other side takes nothing for a while. Ball positions are dropped instead of
    // waiting in line, and every game message still arrives, in order.
    const uint16_t port = FreePort();
    auto host = CreateNetForTest(200, 20000, 5000);
    host->Host(port);
    SOCKET s = RawConnect(port);
    CHECK(s != INVALID_SOCKET);
    RawSend(s, Encode(Make(MsgType::Ping)));
    CHECK(Reaches(*host, NetState::Connected, 3000));
    Message fly = Make(MsgType::Flight);
    fly.flight.steps = {{1, {{1, 5, 5}}}, {2, {{1, 5, 5}}}, {3, {{1, 5, 5}}}};
    fly.flight.shot = 1;
    host->Send(fly);                                // a free link: sent
    const Message board = BoardMsg(2000);           // fill what Windows itself holds back
    int boards = 0;
    for (; boards < 200 && boards * Encode(board).size() < 900 * 1024; ++boards) {
        host->Send(board);
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));   // our Pings stay unanswered
    fly.flight.shot = 2;
    for (int i = 0; i < 50000; ++i) host->Send(fly);    // 2 MB: more than the limit, if they were kept
    Message hit = fly;                              // but a hit is never dropped
    hit.flight.shot = 3; hit.flight.steps.clear(); hit.flight.hits = {4};
    host->Send(hit);
    Message last = Make(MsgType::Attack);
    last.seq = 77;
    host->Send(last);
    CHECK(host->State() == NetState::Connected);
    std::vector<uint8_t> in;
    int gotBoards = 0, early = 0, late = 0, hits = 0;
    bool gotLast = false, clean = true;
    CHECK(WaitFor(10000, [&] {
        char tmp[65536];
        const int n = recv(s, tmp, sizeof tmp, 0);
        if (n > 0) in.insert(in.end(), tmp, tmp + n);
        Message m;
        DecodeResult r;
        while ((r = Decode(in, m)) == DecodeResult::Ok) {
            if (m.type == MsgType::Board) ++gotBoards;
            if (m.type == MsgType::Flight) ++(m.flight.shot == 1 ? early : m.flight.shot == 3 ? hits : late);
            if (m.type == MsgType::Attack) gotLast = m.seq == 77 && gotBoards == boards;
        }
        clean &= r != DecodeResult::Bad;
        return gotLast || n <= 0;
    }));
    CHECK(gotLast && clean && gotBoards == boards && early == 1);
    std::printf("  behind by %d boards: %d of 50000 position messages were queued\n", boards, late);
    CHECK(late == 0 && hits == 1);
    RawSend(s, Encode(Make(MsgType::Pong)));        // it keeps up again
    CHECK(WaitFor(3000, [&] {
        host->Send(fly);
        char tmp[4096];
        const int n = recv(s, tmp, sizeof tmp, 0);
        if (n > 0) in.insert(in.end(), tmp, tmp + n);
        Message m;
        bool found = false;
        while (Decode(in, m) == DecodeResult::Ok) found |= m.type == MsgType::Flight;
        return found || n <= 0;
    }));
    closesocket(s);
    host->Close();
}

static void TestSteadyFlight() {
    // On a good connection the positions get through, also around our own Pings.
    const uint16_t port = FreePort();
    auto host = CreateNetForTest(50, 2000, 2000), client = CreateNetForTest(50, 2000, 2000);
    host->Host(port);
    client->Join("127.0.0.1", port);
    CHECK(Connected(*host, *client));
    int got = 0;
    Message m, fly = Make(MsgType::Flight);
    for (int i = 0; i < 100; ++i) {
        fly.flight.shot = uint32_t(i);
        host->Send(fly);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        while (client->Poll(m)) got += m.type == MsgType::Flight;
    }
    WaitFor(500, [&] { while (client->Poll(m)) ++got; return got == 100; });
    std::printf("  %d of 100 position messages arrived\n", got);
    CHECK(got == 100);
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
        {"localhost exchange", TestExchange}, {"backpressure", TestBackpressure}, {"sent at once after a block", TestSentAtOnceAfterBlock},
        {"slow link", TestSlowLink}, {"steady positions", TestSteadyFlight},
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
