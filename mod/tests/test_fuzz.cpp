// What a stranger can send: random bytes and slightly damaged real messages, at every decoder and at
// whole sessions in both roles. What is sent follows from a seed, so a failure can be run again.
// Parts 1 to 4 are the same every time. In parts 5 and 6 the connection has its own threads, so the
// same seed sends the same things, but not always at the same moment.
//
//   test_fuzz [seed] [part] [percent] [saved boards...]     part 0: all. percent: how much of each part, 100 is about a minute
//
// Parts: 1 frames (protocol.cpp), 2 Duel packets (duel_wire.cpp), 3 pool messages (pool_online.cpp),
// 4 saved boards (duel_board.h), 5 whole sessions over TCP, 6 the join code exchange. Part 7 is not in "all":
// it measures how long a friend with the code waits while strangers send made-up proofs, about two minutes a friend.
//
// In part 5 one side is the mod without Peggle and without a screen: the real connection, match and
// pool session, a simulated Duel, and the few lines of duel_main.cpp that join them, repeated here.
// The other side is a stranger on a plain socket. It runs the same mod, so that what it sends fits
// the moment, and damages some of it on the way out. Sockets are on 127.0.0.1 only.
//
// A failure is: a crash, a hang, an exception, a value outside its limits, a file name or log line
// with something of the stranger's in it, a broken promise to the game (duel_fake.h), a frame from
// the mod that its own decoder refuses, or a stranger who gets a seat without the code.
// Reading or writing outside a buffer shows only when this is built with /fsanitize=address (and /MD).
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <psapi.h>
#undef near
#undef far

#include "../src/duel_pool.h"
#include "../src/duel_board.h"
#include "../src/lobby.h"
#include "duel_fake.h"
#include "../src/pool/pool_player.h"

#include <atomic>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <fstream>
#include <limits>
#include <thread>

namespace pvp {
std::unique_ptr<INet> CreateNetForTest(uint32_t pingMs, uint32_t silenceMs, uint32_t handshakeMs);
}
using namespace pvp;
using duel::Packet;
using duel::Setup;
using duel::View;
namespace pl = pool;
using DPhase = duel::Phase;

// ---------------------------------------------------------------- where we are, for a failure
static uint32_t g_seed = 1;
static std::atomic<int> g_part{0}, g_case{0};
static std::atomic<uint32_t> g_beat{0};
static int g_checks = 0, g_failed = 0;

static void Here(int part, int c) { g_part = part; g_case = c; ++g_beat; }
static void Failed(int line, const char* what, const std::string& more = {}) {
    if (++g_failed > 30) return;
    std::printf("  FAILED line %d: %s %s (seed %u, part %d, case %d)\n", line, what, more.c_str(), g_seed, g_part.load(), g_case.load());
    std::fflush(stdout);
}
#define CHECK(c) do { ++g_checks; if (!(c)) Failed(__LINE__, #c); } while (0)
#define CHECK_SAY(c, text) do { ++g_checks; if (!(c)) Failed(__LINE__, #c, text); } while (0)

static double Ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

static LONG WINAPI Crashed(EXCEPTION_POINTERS* e) {
    std::printf("CRASH %08lX at %p (seed %u, part %d, case %d)\n", e->ExceptionRecord->ExceptionCode, e->ExceptionRecord->ExceptionAddress,
                g_seed, g_part.load(), g_case.load());
    std::fflush(stdout);
    _exit(4);
}
static void WatchForHangs() {
    std::thread([] {
        uint32_t last = g_beat;
        for (int quiet = 0;; ++quiet) {
            Sleep(1000);
            if (g_beat != last) { last = g_beat; quiet = 0; }
            if (quiet < 40) continue;
            std::printf("HANG (seed %u, part %d, case %d)\n", g_seed, g_part.load(), g_case.load());
            std::fflush(stdout);
            _exit(3);
        }
    }).detach();
}
static size_t MemoryInUse() {
    PROCESS_MEMORY_COUNTERS_EX m{};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof m);
    return m.PrivateUsage;
}

// ---------------------------------------------------------------- chance
struct Rng {                                // the same numbers with every compiler
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ull + 0x632BE59BD9B4E019ull) {}
    uint32_t operator()() {
        s += 0x9E3779B97F4A7C15ull;
        uint64_t z = s;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return uint32_t((z ^ (z >> 31)) >> 16);
    }
    uint32_t Below(uint32_t n) { return n ? (*this)() % n : 0; }
    bool One(uint32_t in) { return Below(in) == 0; }
};
static Rng Case(int part, int c) { return Rng((uint64_t(g_seed) << 32) ^ (uint64_t(part) << 26) ^ uint64_t(c)); }

using Bytes = std::vector<uint8_t>;

static uint32_t Odd32(Rng& r) {             // numbers at the edges of things
    static const uint32_t v[] = {0, 1, 2, 3, 9, 10, 11, 24, 25, 0x7F, 0x80, 0xFF, 0x100, 0x7FFF, 0x8000, 0xFFFF, 0x10000,
                                 0x3FFFF, 0x40000, 0x40400, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFE, 0xFFFFFFFF};
    return r.One(2) ? v[r.Below(sizeof v / sizeof *v)] : r.One(2) ? r.Below(64) : r();
}
static float OddFloat(Rng& r) {
    static const float v[] = {0.f, -0.f, 1.f, 4.712389f, 100.f, -100.f, 650.f, 1e5f, 1.0001e5f, 1e30f, -1e30f, 1e-40f,
                              std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(),
                              std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::max()};
    if (r.One(2)) return v[r.Below(sizeof v / sizeof *v)];
    if (r.One(2)) return float(int(r.Below(20000)) - 10000) / 16;
    const uint32_t bits = r();
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}
static Bytes Noise(Rng& r, size_t n) { Bytes b(n); for (uint8_t& x : b) x = uint8_t(r()); return b; }

// One small change, from `from` on.
static void Damage(Bytes& b, Rng& r, size_t from = 0) {
    if (b.size() <= from) { b.push_back(uint8_t(r())); return; }
    const size_t n = b.size() - from, at = from + r.Below(uint32_t(n));
    switch (r.Below(9)) {
    case 0: case 1: case 2: b[at] ^= uint8_t(1u << r.Below(8)); break;
    case 3: b[at] = uint8_t(Odd32(r)); break;
    case 4: { const uint32_t v = Odd32(r); for (size_t i = 0; i < 4 && at + i < b.size(); ++i) b[at + i] = uint8_t(v >> (8 * i)); break; }
    case 5: b.resize(at); break;
    case 6: { const Bytes more = Noise(r, 1 + r.Below(8)); b.insert(b.end(), more.begin(), more.end()); break; }
    case 7: b.erase(b.begin() + ptrdiff_t(at)); break;
    case 8: b.insert(b.begin() + ptrdiff_t(at), uint8_t(r())); break;
    }
}
static void FixLength(Bytes& frame) {       // so that damage reaches what is inside
    if (frame.size() < 5) return;
    const uint32_t len = uint32_t(frame.size() - 4);
    for (int i = 0; i < 4; ++i) frame[size_t(i)] = uint8_t(len >> (8 * i));
}

static bool Plain(const std::string& s, size_t most) {  // what the game's fonts can show, and nothing to format with
    if (s.size() > most) return false;
    for (char c : s) if (c < 32 || c > 126) return false;
    return true;
}
static uint32_t Word(const Bytes& b, size_t at) { return at + 4 <= b.size() ? uint32_t(b[at]) | uint32_t(b[at + 1]) << 8 | uint32_t(b[at + 2]) << 16 | uint32_t(b[at + 3]) << 24 : 0; }

// ---------------------------------------------------------------- 1: frames
static std::string OddName(Rng& r) {
    static const char* const v[] = {"", "Bob", "%s%s%s%n%x", "..\\..\\..\\x", "C:\\a|b", "^FF0000^red", "a/b:c*d?e\"f<g>h", "con", "nul.txt",
                                    "abcdefghijklmnopqrstuvwx", "abcdefghijklmnopqrstuvwxyz0123456789", "\xC3\xA9t\xC3\xA9", "tab\tname", "a\nb"};
    if (r.One(2)) return v[r.Below(sizeof v / sizeof *v)];
    std::string s;
    for (uint32_t n = r.Below(40); n; --n) s += char(r.One(4) ? r() : 32 + r.Below(95));
    return s;
}

static Message RandomMessage(Rng& r) {
    Message m;
    static constexpr MsgType kTypes[] = {MsgType::Hello, MsgType::Bye, MsgType::Ping, MsgType::Pong, MsgType::Duel, MsgType::Pool};
    m.type = r.One(8) ? MsgType(1 + r.Below(17)) : kTypes[r.Below(6)];
    m.version = r.One(3) ? kProtocolVersion : uint16_t(Odd32(r));
    m.name = OddName(r);
    const size_t big = m.type == MsgType::Duel ? duel::kMaxState + 1024 : 32 * 1024;
    m.data = Noise(r, r.One(30) ? big - 6 + r.Below(12) : r.Below(300));
    return m;
}

// What a lobby server says: its list, its frames; and the file that names the default server
static void FuzzLobbies(int cases) {
    long lists = 0, refused = 0, servers = 0;
    static const char kGood[] = "abcxyz0189 _.,!?'&+()-", kHost[] = "aZ09.-:# \r\n\t_/";
    for (int c = 0; c < cases; ++c) {
        Here(8, c);
        Rng r = Case(8, c);
        Bytes in;
        if (r.One(8)) in = Noise(r, r.Below(2000));
        else for (uint32_t n = r.Below(r.One(20) ? 70 : 5); n; --n) {
            const uint32_t size = 1 + r.Below(24);
            for (uint32_t b : {r.Below(2), r.Below(3), 1 + r.Below(2), size}) in.push_back(uint8_t(b));
            for (uint32_t i = 0; i < size; ++i) in.push_back(uint8_t(kGood[i && i + 1 < size ? r.Below(sizeof kGood - 1) : r.Below(10)]));
        }
        if (r.One(2) && !in.empty()) for (uint32_t k = 1 + r.Below(3); k; --k) Damage(in, r, r.One(6) ? 0 : 5);
        in.shrink_to_fit();
        std::vector<ListedLobby> l{{"what was there"}};
        if (lobby::ReadList(in, l)) {
            ++lists;
            size_t bytes = 0;
            CHECK(l.size() <= 64);
            for (const ListedLobby& x : l) {
                bytes += 4 + x.name.size();
                CHECK(!x.name.empty() && x.name.size() <= 24 && lobby::ListName(x.name) == x.name &&
                      x.name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789 _.,!?'&+()-") == std::string::npos);
            }
            CHECK(bytes == in.size());
        } else {
            ++refused;
            CHECK(l.size() == 1 && l[0].name == "what was there");     // nothing of it counts
        }

        std::string text;
        if (r.One(4)) { const Bytes b = Noise(r, r.Below(300)); text.assign(b.begin(), b.end()); }
        else for (uint32_t n = r.Below(40); n; --n) text += kHost[r.Below(r.One(3) ? sizeof kHost - 1 : 6)];
        const std::string server = lobby::FileServer(text);
        servers += !server.empty();
        CHECK(server.size() <= 70 && server.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:") == std::string::npos);
        CHECK(server.empty() || (lobby::FileServer(server) == server && text.find(server) != std::string::npos));
    }
    CHECK(lists > 0 && refused > 0 && servers > 0);
    std::printf("  lobbies: %d inputs, %ld lists taken, %ld refused, %ld server files taken\n", cases, lists, refused, servers);
}

static void FuzzFrames(int cases) {
    long ok = 0, more = 0, bad = 0;
    for (int c = 0; c < cases; ++c) {
        Here(1, c);
        Rng r = Case(1, c);
        Bytes in;
        const uint32_t how = r.Below(10);
        if (how == 0) {
            in = Noise(r, r.Below(64));
        } else if (how == 1) {              // a length and a type that could be, and then anything
            in = Noise(r, 5 + r.Below(200));
            const uint32_t len = r.One(4) ? Odd32(r) : uint32_t(in.size() - 4 + r.Below(3)) - 1;
            for (int i = 0; i < 4; ++i) in[size_t(i)] = uint8_t(len >> (8 * i));
            in[4] = uint8_t(r.One(8) ? r() : 1 + r.Below(17));
        } else {
            for (uint32_t n = 1 + r.Below(3); n; --n) {
                Bytes f = Encode(RandomMessage(r));
                if (how >= 5 || f.empty()) for (uint32_t k = 1 + r.Below(3); k; --k) { Damage(f, r, r.One(6) ? 0 : 5); if (r.Below(4)) FixLength(f); }
                in.insert(in.end(), f.begin(), f.end());
            }
        }
        Bytes buf(in);                      // of exactly this size, so that reading past it shows
        buf.shrink_to_fit();
        for (int guard = 0; guard < 16; ++guard) {
            const size_t before = buf.size();
            const Bytes was = buf;
            Message m;
            const DecodeResult d = Decode(buf, m);
            if (d != DecodeResult::Ok) { CHECK(buf == was); (d == DecodeResult::Bad ? bad : more)++; break; }
            ++ok;
            CHECK(buf.size() < before && before - buf.size() >= 5);
            CHECK(m.name.size() <= 24 && m.data.size() <= duel::kMaxState + 1024);
            // What was taken can be written again, and reads as the same.
            Bytes again = Encode(m);
            Message m2;
            CHECK(!again.empty() && Decode(again, m2) == DecodeResult::Ok && again.empty() && m2.type == m.type && m2.name == m.name && m2.data == m.data);
        }
    }
    CHECK(ok > 0 && more > 0 && bad > 0);
    std::printf("  frames: %d inputs, %ld messages taken, %ld inputs incomplete, %ld refused\n", cases, ok, more, bad);
}

// ---------------------------------------------------------------- 2: Duel packets
struct Seen { uint32_t id = 0, turn = 0, game = 0, shot = 0; };   // what a stranger knows of the match by now

static duel::State RandomState(Rng& r) {
    duel::State s;
    s.hash = Odd32(r);
    s.bytes = Noise(r, r.One(40) ? duel::kMaxState - 3 + r.Below(8) : r.One(6) ? 0 : r.Below(200));
    return s;
}
static Packet RandomPacket(Rng& r, const Seen& seen = {}) {
    const auto id = [&] { return r.One(3) ? Odd32(r) : seen.id + r.Below(3) - 1; };
    const auto turn = [&] { return r.One(3) ? Odd32(r) : seen.turn + r.Below(3) - 1; };
    Packet p;
    p.kind = duel::Kind(1 + r.Below(13));
    p.setup.id = id();
    p.setup.level = {int(r.One(4) ? Odd32(r) : r.Below(kStages)), int(r.One(4) ? Odd32(r) : r.Below(kStageLevels)), r()};
    p.setup.character = {uint8_t(r.One(4) ? r() : r.Below(10)), uint8_t(r.One(4) ? r() : r.Below(10))};
    p.setup.first = uint8_t(r.One(6) ? r() : r.Below(2));
    p.setup.inOrder = r.One(2);
    p.setup.pool = r.One(3);
    p.id = id();
    p.character = uint8_t(r.One(4) ? r() : r.Below(10));
    p.noBoard = r.One(4);
    p.state = RandomState(r);
    p.aim = {turn(), OddFloat(r)};
    p.shot.turn = turn();
    p.shot.angle = OddFloat(r);
    p.shot.before = RandomState(r);
    p.input = {turn(), Odd32(r), uint8_t(r.One(3) ? r() : 1 + r.Below(2)), int32_t(Odd32(r))};
    p.result.turn = turn();
    p.result.after = RandomState(r);
    for (duel::Score& s : p.result.score) s = {int32_t(r.One(3) ? Odd32(r) : r.Below(100000)), int32_t(r.One(3) ? Odd32(r) : r.Below(12))};
    p.result.next = uint8_t(r.One(6) ? r() : r.Below(2));
    p.result.over = r.One(3);
    p.result.winner = int8_t(r.One(6) ? r() : int(r.Below(3)) - 1);
    p.result.again = r.One(3);
    p.turn = turn();
    p.tick = Odd32(r);
    return p;
}
static void CheckPacket(const Packet& p) {
    using K = duel::Kind;
    bool ok = uint8_t(p.kind) >= 1 && uint8_t(p.kind) <= 13;
    const auto board = [](const duel::State& s) { return s.bytes.size() <= duel::kMaxState; };
    if (p.kind == K::Setup || p.kind == K::Start)
        ok = ok && p.setup.level.stage >= 0 && p.setup.level.stage < kStages && p.setup.level.level >= 0 && p.setup.level.level < kStageLevels &&
             p.setup.character[0] < duel::kCharacters && p.setup.character[1] < duel::kCharacters && p.setup.first < duel::kPlayers;
    if (p.kind == K::Character) ok = ok && p.character < duel::kCharacters;
    if (p.kind == K::Loaded) ok = ok && board(p.state);
    if (p.kind == K::Aim) ok = ok && std::isfinite(p.aim.angle);
    if (p.kind == K::Shot) ok = ok && std::isfinite(p.shot.angle) && board(p.shot.before);
    if (p.kind == K::Result) {
        ok = ok && board(p.result.after) && p.result.next < duel::kPlayers && p.result.winner >= -1 && p.result.winner < duel::kPlayers;
        for (const duel::Score& s : p.result.score) ok = ok && s.points >= 0 && s.balls >= 0 && s.balls <= 99;
    }
    CHECK(ok);
}

static void FuzzPackets(int cases) {
    long taken = 0;
    for (int c = 0; c < cases; ++c) {
        Here(2, c);
        Rng r = Case(2, c);
        Bytes in;
        if (r.One(8)) {
            in = Noise(r, r.Below(80));
            if (!in.empty() && r.Below(4)) in[0] = uint8_t(r.Below(15));
        } else {
            in = duel::Encode(RandomPacket(r));
            for (uint32_t k = r.Below(4); k; --k) Damage(in, r);
        }
        in.shrink_to_fit();
        Packet p;
        if (!duel::Decode(in, p)) continue;
        ++taken;
        CheckPacket(p);
        Packet again;                       // what was taken can be written again, and is taken again
        const Bytes out = duel::Encode(p);
        CHECK(duel::Decode(out, again) && again.kind == p.kind);
    }
    CHECK(taken > 0);
    std::printf("  Duel packets: %d inputs, %ld taken\n", cases, taken);
}

// ---------------------------------------------------------------- 3: pool messages
static bool SafeFile(const std::string& name) {     // a file name that is ours alone
    if (name.empty() || name.size() > 40) return false;
    for (char c : name) if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' || c == '.')) return false;
    return name.find("..") == std::string::npos;
}
static void CheckTable(const pl::View& v) {
    bool ok = uint8_t(v.phase) <= 3 && (v.game.turn == 0 || v.game.turn == 1) && v.potted.size() <= 15 && std::isfinite(v.angle) &&
              std::isfinite(v.timeLeft) && v.power >= 0 && v.power <= 1 && v.aimBall >= -1 && v.aimBall < pl::kBalls;
    for (int b : v.potted) ok = ok && b >= 0 && b < pl::kBalls;
    for (const pl::BallView& b : v.balls)
        ok = ok && (!b.in || (b.at.x >= pl::kTableX - 30 && b.at.x <= pl::kTableX + 590 && b.at.y >= pl::kTableY - 30 && b.at.y <= pl::kTableY + 310)) &&
             std::isfinite(b.rolled) && std::isfinite(b.heading.x) && std::isfinite(b.heading.y);
    if (v.phase == pl::Phase::Aiming) ok = ok && std::isfinite(v.aimEnd.x) && std::isfinite(v.aimEnd.y);
    CHECK(ok);
}
// A message of pool as a stranger would make it up.
static Bytes PoolNoise(Rng& r, uint32_t game, uint32_t number) {
    static const size_t sizes[] = {0, 24, 23, 100, 17, 17};
    const uint32_t kind = r.One(8) ? r.Below(256) : 1 + r.Below(5);
    Bytes b = Noise(r, 9 + (r.One(5) ? r.Below(420) : sizes[kind <= 5 ? kind : 0] + r.Below(3)));
    b[0] = uint8_t(kind);
    const uint32_t g = r.One(6) ? Odd32(r) : game, n = r.One(4) ? Odd32(r) : number + r.Below(3) - 1;
    for (int i = 0; i < 4; ++i) { b[size_t(1 + i)] = uint8_t(g >> (8 * i)); b[size_t(5 + i)] = uint8_t(n >> (8 * i)); }
    if (r.One(2)) for (size_t i = 9; i < b.size(); ++i) if (r.Below(3)) b[i] = uint8_t(r.One(3) ? 1 : 0);    // small numbers get further
    return b;
}

static void FuzzPool(int cases) {
    long hostile = 0, refused = 0, shots = 0;
    for (int c = 0; c < cases; ++c) {
        Here(3, c);
        Rng r = Case(3, c);
        const uint32_t game = r.One(4) ? Odd32(r) : 1 + r.Below(50), seed = r();
        const int breaker = int(r.Below(2)), victim = int(r.Below(2));
        const pl::Tuning tuning = r.One(2) ? pl::Tuning{2000, 1500, 1400} : pl::Tuning{pl::i32(400 + r.Below(3601)), pl::i32(250 + r.Below(1751)), pl::i32(700 + r.Below(701))};
        pl::Session side[2] = {{game, seed, 0, breaker, tuning}, {game, seed, 1, breaker, tuning}};
        pl::Player player[2] = {pl::Player(seed + 1), pl::Player(seed + 2)};
        std::deque<Bytes> way[2];           // to side i
        std::vector<Bytes> said;            // by the stranger's side, to say again
        const int harm = int(4 + r.Below(r.One(3) ? 3000 : 300));   // one message in so many
        const uint32_t dt = r.One(4) ? 10 + r.Below(990) : 10 + r.Below(40);
        int after = -1;                     // frames since the victim refused
        uint32_t number = 0;
        for (int frame = 0; frame < 4000 && after < 60; ++frame) {
            ++g_beat;
            for (int me = 0; me < 2; ++me) {
                pl::Session& s = side[me];
                for (int n = 0; n < 64 && !way[me].empty(); ++n) {
                    Bytes b = way[me].front();
                    way[me].pop_front();
                    if (me == victim) {
                        said.push_back(b);
                        number = Word(b, 5);
                        if (r.One(uint32_t(harm))) {
                            ++hostile;
                            switch (r.Below(6)) {
                            case 0: case 1: Damage(b, r, r.One(4) ? 0 : 9); break;
                            case 2: b = PoolNoise(r, game, number); break;
                            case 3: b = said[r.Below(uint32_t(said.size()))]; break;            // said before
                            case 4: s.Receive(b.data(), b.size()); break;                       // twice
                            case 5: { Bytes extra = PoolNoise(r, game, number); extra.shrink_to_fit(); s.Receive(extra.data(), extra.size()); break; }
                            }
                        }
                    }
                    b.shrink_to_fit();
                    s.Receive(b.data(), b.size());
                }
                if (me == victim && (after >= 0 || r.One(uint32_t(harm) * 4))) {                // out of nowhere
                    ++hostile;
                    Bytes b = r.One(4) ? Noise(r, r.Below(40)) : PoolNoise(r, game, number);
                    b.shrink_to_fit();
                    s.Receive(b.data(), b.size());
                }
                const double began = Ms();
                s.Update(dt);
                if (s.Mine() && r.Below(3)) player[me].Step(s);
                CheckTable(s.Now());
                CHECK(Ms() - began < 3000);
                const std::vector<pl::Bytes> out = s.TakeOutgoing();
                CHECK(out.size() <= 8);
                for (const pl::Bytes& b : out) { CHECK(!b.empty() && b.size() <= pl::kMaxMessage); way[1 - me].push_back(b); }
                for (const pl::Record& x : s.TakeRecords()) {
                    CHECK(SafeFile(pl::trace::FileName(x)) && pl::trace::Text(x).size() < 4000);
                    shots += me == victim;
                }
                CHECK(s.TakeHappened().size() <= 4096);
            }
            if (side[victim].Broken() != pl::Trouble::None || after >= 0) ++after;
            if (side[0].Over() && side[1].Over()) break;
        }
        refused += side[victim].Broken() == pl::Trouble::Refused;
    }
    CHECK(hostile > 0 && refused > 0 && shots > 0);
    std::printf("  pool: %d games, %ld shots, %ld hostile messages, %ld games refused\n", cases, shots, hostile, refused);
}

// ---------------------------------------------------------------- 4: saved boards
// A board comes from the other side as bytes, and duel_board.h decides whether Peggle gets to load them. Without
// the game there is no real board here, so the test takes saved ones as files, if it is given any; they are the
// game's and not part of this project. Without them only noise is tried, which the check refuses early. What Peggle
// itself does with a board that was let through is for test_duel_game.cpp.
static std::vector<std::string> g_boards;

static Bytes FromFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    Bytes b(duel::kMaxState + 1);
    f.read(reinterpret_cast<char*>(b.data()), std::streamsize(b.size()));
    b.resize(size_t(f.gcount()));
    return b;
}
// What duel_game.cpp does with the places that the check reports, on our own copy.
static void UsePieces(const Bytes& bytes, const duel::board::Info& info) {
    const duel::board::Piece &portrait = info.portrait, &panel = info.panel, &holder = info.holder;
    const bool ok = portrait.begin <= portrait.end && portrait.end <= panel.begin && panel.begin <= holder.begin &&
                    holder.begin <= holder.end && holder.end <= panel.end && panel.end <= bytes.size();
    CHECK(ok);
    if (!ok) return;
    Bytes all;                              // WithOwnLooks
    all.insert(all.end(), bytes.begin(), bytes.begin() + ptrdiff_t(portrait.begin));
    all.insert(all.end(), bytes.begin() + ptrdiff_t(portrait.end), bytes.begin() + ptrdiff_t(panel.begin));
    all.insert(all.end(), bytes.begin() + ptrdiff_t(panel.end), bytes.end());
    CHECK(Plain(info.level, 200) && Plain(info.names[0], 200) && Plain(info.names[1], 200));
    for (const std::string& w : info.words) CHECK(Plain(w, 300));
    CHECK(info.player == 0 || info.player == 1);
}
static double TryBoard(Bytes& b, const duel::board::Info* own, long& accepted, long& fits) {
    b.shrink_to_fit();                      // of exactly this size, so that reading past it shows
    duel::board::Info info;
    std::string why;
    const double began = Ms();
    const bool ok = duel::board::Reader(b.data(), b.size()).Read(info, why);
    { duel::board::Info objects; std::string no; duel::board::Reader(b.data(), b.size()).ReadObjects(objects, no); }
    const double took = Ms() - began;
    if (!ok) { CHECK(!why.empty() && Plain(why, 200)); return took; }
    ++accepted;
    UsePieces(b, info);
    if (own) fits += duel::board::Fits(*own, info, why);
    return took;
}

static void FuzzBoards(int cases) {
    long accepted = 0, fits = 0, real = 0, tried = 0;
    double slowest = 0;
    for (int c = 0; c < cases; ++c) {
        Here(4, c);
        Rng r = Case(4, c);
        Bytes b = Noise(r, r.One(20) ? r.Below(20000) : r.Below(400));
        if (r.Below(4)) for (size_t i = 0; i < b.size(); ++i) if (r.Below(4)) b[i] = uint8_t(r.Below(4));      // small numbers get further
        if (b.size() >= 4 && r.Below(8)) { b[0] = 0x42; b[1] = b[2] = b[3] = 0; }
        for (int k = 0; k < 4; ++k, ++tried) {
            Bytes hurt = b;
            if (k) Damage(hurt, r);
            slowest = std::max(slowest, TryBoard(hurt, nullptr, accepted, fits));
        }
    }
    {                                       // as large as a board can be, and made to take long
        Here(4, cases);
        Rng r = Case(4, cases);
        for (int k = 0; k < 6; ++k, ++tried) {
            Bytes big(duel::kMaxState);
            for (size_t i = 0; i < big.size(); ++i) big[i] = uint8_t(k == 0 ? 0 : k == 1 ? 1 : k == 2 ? (i % 4 == 0) : k == 3 ? (i % 8 == 0) : r.Below(3));
            big[0] = 0x42; big[1] = big[2] = big[3] = 0;
            slowest = std::max(slowest, TryBoard(big, nullptr, accepted, fits));
            for (size_t i = 0; i < 4; ++i) big[i] = uint8_t(i == 0 ? 0x80 : i == 1 ? 0x3E : 0);      // 16000 objects, if they were there
            slowest = std::max(slowest, TryBoard(big, nullptr, accepted, fits));
        }
    }
    const long noise = accepted;
    for (size_t f = 0; f < g_boards.size(); ++f) {      // real boards, each damaged in many ways
        Here(4, 1000000 + int(f));
        Rng r = Case(4, 1000000 + int(f));
        const Bytes good = FromFile(g_boards[f]);
        duel::board::Info own;
        std::string why;
        const bool ok = !good.empty() && duel::board::Reader(good.data(), good.size()).Read(own, why);
        CHECK_SAY(ok, "board file " + std::to_string(f) + " is not a board: " + why);
        if (!ok) continue;
        ++real;
        UsePieces(good, own);
        static const int32_t odd[] = {0, 1, 2, 3, 4, 50, -1, 100000, INT_MAX, INT_MIN, 0x7F800000, 0x7FC00000, 0x10000, 20000, 19999};
        for (int k = 0, n = std::max(50, cases / 4); k < n; ++k, ++tried) {
            ++g_beat;
            Bytes hurt = good;
            for (uint32_t times = r.One(4) ? 2 + r.Below(3) : 1; times; --times) {
                const size_t at = r.Below(uint32_t(hurt.size() > 4 ? hurt.size() - 4 : 1));
                switch (r.Below(6)) {
                case 0: if (at < hurt.size()) hurt[at] ^= uint8_t(1u << r.Below(8)); break;
                case 1: if (at + 4 <= hurt.size()) std::memcpy(&hurt[at], &odd[r.Below(sizeof odd / sizeof *odd)], 4); break;
                case 2: if (at + 2 <= hurt.size()) { const uint16_t v = uint16_t(Odd32(r)); std::memcpy(&hurt[at], &v, 2); } break;
                case 3: hurt.resize(at); break;
                case 4: hurt.insert(hurt.begin() + ptrdiff_t(std::min(at, hurt.size())), 1 + r.Below(5), uint8_t(r.Below(3))); break;
                case 5: Damage(hurt, r); break;
                }
            }
            slowest = std::max(slowest, TryBoard(hurt, &own, accepted, fits));
        }
    }
    CHECK(slowest < 2000 && (g_boards.empty() || (real > 0 && accepted > noise)));
    std::printf("  boards: %ld inputs, slowest check %.1f ms; noise accepted %ld times; %ld real boards, damaged ones accepted %ld times (%ld of them the same game)\n",
                tried, slowest, noise, real, accepted - noise, fits);
    if (g_boards.empty()) std::printf("  boards: no saved board was given, so only the first steps of the check were tried\n");
}

// ---------------------------------------------------------------- 5: whole sessions
// The pool screen and the menu, as far as duel_pool.h calls them. One mod has its turn at a time.
struct Screen { std::shared_ptr<pl::IPlay> play; pl::screen::Online seen; };
static Screen* g_screen = nullptr;
namespace pool {
namespace screen {
void Close() { if (g_screen) g_screen->play.reset(); }
void OpenOnline(std::shared_ptr<IPlay> play, uint32_t, const Online& now) { g_screen->play = std::move(play); g_screen->seen = now; }
void SetOnline(const Online& now) { g_screen->seen = now; }
Tuning LastTuning() { return {2000, 1500, 1400}; }      // short games
} // namespace screen
} // namespace pool
namespace pvp { namespace duel { namespace ui { void Open(bool) {} } } }

static bool NonBlocking(SOCKET s) { u_long on = 1; return ioctlsocket(s, FIONBIO, &on) == 0; }
static sockaddr_in Loopback(uint16_t port) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons(port);
    return a;
}
static SOCKET Listen(uint16_t& port) {      // on a free port of this PC only
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a = Loopback(0);
    int n = sizeof a;
    if (bind(s, reinterpret_cast<sockaddr*>(&a), n) || getsockname(s, reinterpret_cast<sockaddr*>(&a), &n) || listen(s, 16)) { closesocket(s); return INVALID_SOCKET; }
    port = ntohs(a.sin_port);
    NonBlocking(s);
    return s;
}
static uint16_t FreePort() { uint16_t p = 0; closesocket(Listen(p)); return p; }
static SOCKET Connect(uint16_t port, int tries = 400) {
    for (int i = 0; i < tries; ++i) {
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        const sockaddr_in a = Loopback(port);
        if (connect(s, reinterpret_cast<const sockaddr*>(&a), sizeof a) == 0) {
            const int on = 1;
            setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof on);
            NonBlocking(s);
            return s;
        }
        closesocket(s);
        Sleep(5);
        ++g_beat;
    }
    return INVALID_SOCKET;
}

// A stranger's end of a connection: plain bytes.
struct Wire {
    SOCKET s = INVALID_SOCKET;
    Bytes rx, tx;
    bool open = false, was = false;
    void Use(SOCKET socket) { s = socket; open = was = true; }
    void Shut() { if (s != INVALID_SOCKET) closesocket(s); s = INVALID_SOCKET; open = false; }
    void Add(const Bytes& b) { if (open && tx.size() < (8u << 20)) tx.insert(tx.end(), b.begin(), b.end()); }
    void Pump() {
        while (open && !tx.empty()) {
            const int n = send(s, reinterpret_cast<const char*>(tx.data()), int(std::min<size_t>(tx.size(), 65536)), 0);
            if (n <= 0) { if (WSAGetLastError() != WSAEWOULDBLOCK) Shut(); break; }
            tx.erase(tx.begin(), tx.begin() + n);
        }
        char part[16384];
        for (int i = 0; i < 64 && open; ++i) {
            const int n = recv(s, part, sizeof part, 0);
            if (n > 0) { rx.insert(rx.end(), part, part + n); continue; }
            if (n == 0 || WSAGetLastError() != WSAEWOULDBLOCK) Shut();
            break;
        }
    }
};

struct Link {                               // what a mod has of its connection
    virtual ~Link() = default;
    virtual bool Poll(Message& m) = 0;
    virtual void Send(const Message& m) = 0;
    virtual NetState State() = 0;
    virtual void Close() = 0;
};
struct NetLink final : Link {               // the real one
    std::unique_ptr<INet> net;
    bool Poll(Message& m) override { return net && net->Poll(m); }
    void Send(const Message& m) override { if (net) net->Send(m); }
    NetState State() override { return net ? net->State() : NetState::Idle; }
    void Close() override { if (net) net->Close(); }
};

struct Totals { long sessions = 0, frames = 0, said = 0, harmed = 0, made = 0, turns = 0, tables = 0, finished = 0, refused = 0, invalid = 0, apart = 0, lost = 0, other = 0; };
static Totals g_tally;

// The stranger's: says what its mod says, and damages some of it.
struct StrangerLink final : Link {
    Wire wire;
    Rng r{1};
    int harmIn = 0, makeIn = 0;             // one message in so many is damaged; after one in so many comes one made up
    bool invalid = false;                   // the mod sent something that its own decoder refuses
    std::deque<Bytes> said;
    Bytes held;
    Seen seen;
    int quiet = 0;

    void Plain(MsgType t) { Message m; m.type = t; wire.Add(Encode(m)); }
    void Note(const Message& m) {           // what the stranger learns from what its own mod says
        if (m.type == MsgType::Pool && m.data.size() >= 9) { seen.game = Word(m.data, 1); seen.shot = Word(m.data, 5); }
        Packet p;
        if (m.type != MsgType::Duel || !duel::Decode(m.data, p)) return;
        using K = duel::Kind;
        if (p.kind == K::Setup || p.kind == K::Start) seen.id = p.setup.id;
        else if (p.kind == K::Agree || p.kind == K::Loaded) seen.id = p.id;
        else if (p.kind == K::Shot) seen.turn = p.shot.turn;
        else if (p.kind == K::Result) seen.turn = p.result.turn;
        else if (p.kind == K::Done || p.kind == K::Tick) seen.turn = p.turn;
        else if (p.kind == K::Aim) seen.turn = p.aim.turn;
    }
    Bytes Made() {
        Message m;
        const uint32_t what = r.Below(10);
        if (what < 5) { m.type = MsgType::Duel; m.data = duel::Encode(RandomPacket(r, seen)); }
        else if (what < 8) { m.type = MsgType::Pool; m.data = PoolNoise(r, seen.game, seen.shot); }
        else m = RandomMessage(r);
        return Encode(m);
    }
    // One of the mod's own Duel packets with one thing in it changed.
    bool Twist(Bytes& frame, const Message& m) {
        Packet p;
        if (m.type != MsgType::Duel || !duel::Decode(m.data, p)) return false;
        const Packet other = RandomPacket(r, seen);
        using K = duel::Kind;
        switch (p.kind) {
        case K::Setup: case K::Start:
            switch (r.Below(5)) {
            case 0: p.setup.id = other.setup.id; break;
            case 1: p.setup.level = other.setup.level; break;
            case 2: p.setup.character = other.setup.character; break;
            case 3: p.setup.pool = !p.setup.pool; break;
            case 4: p.setup.first = uint8_t(1 - p.setup.first); break;
            }
            break;
        case K::Character: p.character = other.character; p.noBoard = r.One(2); break;
        case K::Loaded: if (r.One(2)) p.id = other.id; else if (r.One(2)) p.state.hash ^= 1u << r.Below(32); else Damage(p.state.bytes, r); break;
        case K::Aim: if (r.One(2)) p.aim.turn = other.aim.turn; else p.aim.angle = other.aim.angle; break;
        case K::Shot:
            switch (r.Below(4)) {
            case 0: p.shot.turn = other.shot.turn; break;
            case 1: p.shot.angle = other.shot.angle; break;
            case 2: Damage(p.shot.before.bytes, r); break;
            case 3: p.shot.before.hash ^= 1u << r.Below(32); break;
            }
            break;
        case K::Input: p.input = other.input; break;
        case K::Result:
            switch (r.Below(7)) {
            case 0: p.result.turn = other.result.turn; break;
            case 1: p.result.score = other.result.score; break;
            case 2: p.result.next = uint8_t(1 - p.result.next); break;
            case 3: p.result.over = !p.result.over; break;
            case 4: p.result.winner = other.result.winner; break;
            case 5: p.result.again = !p.result.again; break;
            case 6: if (r.One(2)) Damage(p.result.after.bytes, r); else p.result.after.hash ^= 1u << r.Below(32); break;
            }
            break;
        case K::Done: case K::Tick: if (r.One(2)) p.turn = other.turn; else p.tick = other.tick; break;
        default: p.id = other.id; break;
        }
        Message out;
        out.type = MsgType::Duel;
        out.data = duel::Encode(p);
        const Bytes f = Encode(out);
        if (f.empty()) return false;
        frame = f;
        return true;
    }

    void Send(const Message& m) override {
        Bytes f = Encode(m);
        if (f.empty()) return;
        ++g_tally.said;
        Note(m);
        said.push_back(f);
        if (said.size() > 32) said.pop_front();
        bool keep = false;
        if (harmIn && r.One(uint32_t(harmIn))) {
            ++g_tally.harmed;
            switch (r.Below(12)) {
            case 0: case 1: case 2: Damage(f, r, 5); if (r.Below(8)) FixLength(f); break;
            case 3: case 4: case 5: if (!Twist(f, m)) { Damage(f, r, 5); FixLength(f); } break;
            case 6: wire.Add(f); break;                             // twice
            case 7: f.clear(); break;                               // lost
            case 8: keep = true; break;                             // after the next one
            case 9: wire.Add(said[r.Below(uint32_t(said.size()))]); break;     // something said before, first
            case 10: Damage(f, r, 0); break;                        // the length or the type too
            case 11: f = said[r.Below(uint32_t(said.size()))]; break;
            }
        }
        if (keep) { held.insert(held.end(), f.begin(), f.end()); return; }
        wire.Add(f);
        wire.Add(held);
        held.clear();
        if (makeIn && r.One(uint32_t(makeIn))) { ++g_tally.made; wire.Add(Made()); }
    }
    bool Poll(Message& m) override {
        for (;;) {
            Message got;
            const DecodeResult d = Decode(wire.rx, got);
            if (d == DecodeResult::NeedMore) return false;
            if (d == DecodeResult::Bad) { invalid = true; wire.Shut(); return false; }
            if (got.type == MsgType::Ping) { Plain(MsgType::Pong); continue; }
            if (got.type == MsgType::Pong) continue;
            m = std::move(got);
            return true;
        }
    }
    NetState State() override { return wire.open ? NetState::Connected : wire.was ? NetState::Closed : NetState::Connecting; }
    void Close() override { wire.Pump(); wire.Shut(); }
    void Frame() {
        if (wire.open && ++quiet % 50 == 0) Plain(MsgType::Ping);
        if (wire.open && makeIn && r.One(uint32_t(makeIn) * 8)) { ++g_tally.made; wire.Add(Made()); }    // also when its mod says nothing
        wire.Pump();
    }
};

struct Game final : duel::FakeGame {        // as in duel_side.cpp: one player's input is on, not everyone's
    int allowed = -1;
    bool Start(const Setup& s, const std::array<std::string, duel::kPlayers>& n) override { me = match->Get().me; return FakeGame::Start(s, n); }
    void LockInput(bool on) override { FakeGame::LockInput(on); allowed = on ? -1 : Shooter(); }
};

// One whole mod without Peggle and without a screen. The order of a frame, and the lines between the
// connection, the match and the pool table, are those of duel_main.cpp.
struct Mod {
    Link* link = nullptr;
    bool host = false, connected = false, hung = false, toldChoice = false;
    NetState netState = NetState::Idle;
    Game game;
    std::unique_ptr<duel::IMatch> match;
    std::unique_ptr<duel::poolgame::Host> pool;
    Screen screen;
    pl::Player cue{1};
    Rng luck{1};
    Setup choice;
    uint32_t now = 5000;
    int think = -1, turns = 0, tables = 0;
    uint32_t lastTurn = 0;
    float angle = duel::kDown;
    bool hadTable = false;
    std::string theirName, trouble;         // the first thing that went wrong here

    void Trouble(const std::string& what) { if (trouble.empty()) trouble = what; }
    void Text(const std::string& s, size_t most) { if (!Plain(s, most)) Trouble("a text the game can't show, or too long: " + s.substr(0, 60)); }

    void Open(Link& l, bool asHost, const std::string& name, uint32_t seed, uint32_t board) {
        link = &l;
        host = asHost;
        luck = Rng(seed);
        cue = pl::Player(seed);
        game.rules.level = board;
        game.rng.seed(seed);
        match = duel::CreateMatch(game);
        game.match = match.get();
        pool = std::make_unique<duel::poolgame::Host>(*match, duel::poolgame::Hooks{
            [this](const Message& m) { SendMatch(); if (connected) link->Send(m); },
            [this](const std::string& file, const std::string& text) { if (!SafeFile(file) || text.size() > 4000) Trouble("a recording with a strange name: " + file); },
            [this](const std::string& line) {       // numbers only, never a name
                if (!Plain(line, 300) || (theirName.size() >= 3 && line.find(theirName) != std::string::npos)) Trouble("a log line with a name in it: " + line);
            },
            [] {}});
        choice.level.stage = int(luck.Below(kStages));
        choice.level.level = int(luck.Below(kStageLevels));
        choice.character = {duel::kPlayable[luck.Below(7)], duel::kPlayable[luck.Below(7)]};
        choice.first = uint8_t(luck.Below(2));
        choice.inOrder = luck.One(2);
        choice.pool = luck.One(3);
        match->Begin(host, name);
    }

    bool SendMatch() {
        bool bye = false;
        for (const Message& m : match->TakeMessages()) {
            if (!connected) continue;
            link->Send(m);
            bye |= m.type == MsgType::Bye;
        }
        return bye;
    }
    bool Flush() {
        const bool bye = SendMatch();
        for (const std::string& n : match->TakeNotices()) Text(n, 200);
        return bye;
    }
    void HangUp() { link->Close(); connected = false; hung = true; }
    void Leave() {
        g_screen = &screen;
        if (hung) return;
        pool->Send();
        if (match->Get().phase != DPhase::Offline) match->Leave();
        if (!Flush() && connected) { Message bye; bye.type = MsgType::Bye; link->Send(bye); }
        HangUp();
    }

    void Network() {
        if (hung) return;
        const NetState state = link->State();
        if (state == NetState::Connected && !connected) { connected = true; match->Connected(); }
        const bool early = !connected && state != NetState::Closed && state != NetState::Failed;
        Message m;
        for (int i = 0; !early && match->Get().phase != DPhase::Ended && link->Poll(m); m = Message()) {
            if (m.type == MsgType::Hello) theirName = m.name;
            if (m.type == MsgType::Pool) pool->Receive(m);
            else match->Receive(m);
            pool->Follow(now);
            if (++i == 64) return;
        }
        if (state == netState) return;
        netState = state;
        if (state != NetState::Failed && state != NetState::Closed) return;
        if (std::exchange(connected, false)) match->Disconnected();
        else hung = true;
    }
    void Player() {                         // the person at this PC
        const View& v = match->Get();
        const bool menu = v.phase == DPhase::Lobby || v.phase == DPhase::Over;
        if (connected && menu && !toldChoice) {
            toldChoice = true;
            if (host) { Setup s = choice; s.level.seed = luck(); match->Choose(s); }
            else match->ChooseCharacter(choice.character[1]);
        }
        if (connected && menu && !match->Get().iAgreed && luck.One(15)) match->Agree();
        if (menu && luck.One(400)) {
            if (luck.One(2)) choice.pool = !choice.pool; else choice.level.level = int(luck.Below(kStageLevels));
            choice.character = {duel::kPlayable[luck.Below(7)], duel::kPlayable[luck.Below(7)]};
            toldChoice = false;
        }
    }
    void Shoot() {
        if (game.Flying()) { if (luck.One(60)) game.Press(int32_t(luck.Below(801)) - 400); return; }
        if (game.locked || game.Shooter() != game.allowed || !game.CanShoot()) { think = -1; return; }
        if (think < 0) { think = int(1 + luck.Below(40)); angle = duel::kDown + float(int(luck.Below(2601)) - 1300) / 1000.0f; }
        if (think-- > 0) { if (think % 3 == 0) match->Aimed(angle + float(think) / 100); return; }
        game.Click(angle);
    }
    void Round() {
        const View& v = match->Get();
        if (connected && (v.phase == DPhase::Ended || v.end != duel::End::None)) { Flush(); HangUp(); }
    }
    void Frame(uint32_t ms) {
        g_screen = &screen;
        now += ms;
        game.Tick();
        Shoot();
        if (screen.play && screen.seen.mine && !screen.seen.over) cue.Step(*screen.play);
        if (screen.play) { screen.play->TakeHappened(); CheckTable(screen.play->Now()); }
        Network();
        pool->Step(now);
        Player();
        match->Update(now);
        Round();
        Flush();
        Look();
    }
    void Look() {                           // what the menu and the game get to see
        const View& v = match->Get();
        bool ok = int(v.phase) >= 0 && int(v.phase) <= int(DPhase::Pool) && v.me == (host ? 0 : 1) && (v.shooter == 0 || v.shooter == 1) &&
                  v.winner >= -1 && v.winner <= 1 && v.setup.level.stage >= 0 && v.setup.level.stage < kStages && v.setup.level.level >= 0 &&
                  v.setup.level.level < kStageLevels && v.setup.first < duel::kPlayers;
        for (int p = 0; p < 2; ++p)
            ok = ok && v.score[size_t(p)].points >= 0 && v.score[size_t(p)].balls >= 0 &&
                 v.score[size_t(p)].balls <= 99 && v.setup.character[size_t(p)] < duel::kCharacters;
        if (!ok) Trouble("a value outside its limits in what the menu shows");
        Text(v.names[0], 24);
        Text(v.names[1], 24);
        Text(v.endText, 200);
        for (const std::string& n : screen.seen.names) Text(n, 24);
        if (!game.misuse.empty()) Trouble("the game was used wrongly: " + game.misuse);
        if (v.turn != lastTurn) { lastTurn = v.turn; ++turns; }
        if (screen.play && !std::exchange(hadTable, true)) ++tables;
        if (!screen.play) hadTable = false;
    }
};

struct Session {
    int number = 0;
    bool modHosts = false;
    NetLink net;
    StrangerLink stranger;
    Mod mod, shadow;                        // the one that is tested, and the stranger's own
    SOCKET door = INVALID_SOCKET;           // the stranger's, when it hosts
    int frame = 0, most = 0, after = 0;
    uint32_t ms = 10;
    bool leaves = false, done = false;
    double slowest = 0;

    ~Session() {
        g_screen = nullptr;
        net.Close();
        stranger.wire.Shut();
        if (door != INVALID_SOCKET) closesocket(door);
    }
    void Fail(const std::string& what) { ++g_checks; Failed(__LINE__, "session", what + " (session " + std::to_string(number) + (modHosts ? ", the mod hosts)" : ", the mod joins)")); }

    void Begin(int n) {
        number = n;
        Rng r = Case(5, n);
        modHosts = n % 2 == 0;
        const uint32_t harm = r.Below(8);
        // The first two only show that the test itself can play; then from a little damage to a lot.
        stranger.harmIn = n < 2 ? 0 : harm == 0 ? 0 : harm < 4 ? int(40 + r.Below(400)) : harm < 7 ? int(6 + r.Below(30)) : int(1 + r.Below(4));
        stranger.makeIn = n < 2 ? 0 : r.One(3) ? 0 : int(2 + r.Below(r.One(2) ? 20 : 300));
        stranger.r = Rng(r());
        most = n < 2 ? 30000 : int(1500 + r.Below(7000));
        ms = r.One(5) ? 10 + r.Below(90) : 10;
        leaves = r.One(6);
        const uint32_t board = 1 + r.Below(1000);
        net.net = CreateNetForTest(500, 6000, 3000);
        mod.Open(net, modHosts, "Annabel", r(), board);
        shadow.Open(stranger, !modHosts, OddName(r), r(), board);
        if (n < 2) mod.choice.pool = shadow.choice.pool = n == 1;
        if (modHosts) {
            const uint16_t port = FreePort();
            if (!net.net->Host(port)) { Fail("could not host"); done = true; return; }
            const SOCKET s = Connect(port);
            if (s == INVALID_SOCKET) { Fail("the mod does not listen"); done = true; return; }
            stranger.wire.Use(s);
            stranger.Plain(MsgType::Ping);
        } else {
            uint16_t port = 0;
            door = Listen(port);
            if (door == INVALID_SOCKET || !net.net->Join("127.0.0.1", port)) { Fail("could not join"); done = true; return; }
        }
    }

    void Step() {
        if (done) return;
        ++g_beat;
        ++frame;
        ++g_tally.frames;
        if (door != INVALID_SOCKET && !stranger.wire.was) {
            const SOCKET s = accept(door, nullptr, nullptr);
            if (s != INVALID_SOCKET) {
                const int on = 1;
                setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof on);
                NonBlocking(s);
                stranger.wire.Use(s);
                stranger.Plain(MsgType::Ping);
            }
        }
        try {
            stranger.Frame();
            shadow.Frame(ms);
            stranger.wire.Pump();
        } catch (const std::exception& e) { Fail(std::string("the stranger's own mod threw: ") + e.what()); done = true; return; }
        const double began = Ms();
        try {
            if (leaves && frame == most / 2) mod.Leave();
            mod.Frame(ms);
        } catch (const std::exception& e) { Fail(std::string("exception: ") + e.what()); done = true; return; }
        catch (...) { Fail("exception"); done = true; return; }
        slowest = std::max(slowest, Ms() - began);
        if (!mod.trouble.empty()) { Fail(mod.trouble); done = true; return; }
        if (stranger.invalid) { Fail("the mod sent a frame that its own decoder refuses"); done = true; return; }
        if (slowest > 3000) { Fail("one frame took " + std::to_string(int(slowest)) + " ms"); done = true; return; }
        // On for a while after the line is gone: nothing may come up late.
        const bool gone = mod.hung || (!mod.connected && (mod.netState == NetState::Closed || mod.netState == NetState::Failed));
        if (gone || (stranger.wire.was && !stranger.wire.open)) ++after;
        if (after > 300 || frame >= most) End();
    }
    void End() {
        done = true;
        const View& v = mod.match->Get();
        ++g_tally.sessions;
        g_tally.turns += mod.turns;
        g_tally.tables += mod.tables;
        if (number < 2 && (number == 0 ? mod.turns < 2 : mod.tables < 1))      // nothing was damaged here: they must have played
            Fail("the two did not play without any damage: phase " + std::to_string(int(v.phase)) + ", end " + std::to_string(int(v.end)) + ", '" + v.endText + "'");
        if (v.end == duel::End::Refused) ++g_tally.refused;
        else if (v.end == duel::End::OutOfStep) ++g_tally.apart;
        else if (net.net->Error().find("nvalid") != std::string::npos) ++g_tally.invalid;
        else if (v.end == duel::End::Dropped || v.end == duel::End::Left) ++g_tally.lost;
        else if (v.phase == DPhase::Over) ++g_tally.finished;
        else ++g_tally.other;
        try { mod.Leave(); for (int i = 0; i < 20; ++i) mod.Frame(ms); } catch (...) { Fail("exception when leaving"); }
        if (!mod.trouble.empty()) Fail(mod.trouble);
    }
};

static void FuzzSessions(int cases) {
    Here(5, 0);
    const size_t before = MemoryInUse();
    std::deque<std::unique_ptr<Session>> running;
    int next = 0;
    while (next < cases || !running.empty()) {
        while (running.size() < (next < 2 ? 1u : 8u) && next < cases) {
            g_case = next;
            running.push_back(std::make_unique<Session>());
            running.back()->Begin(next++);
        }
        for (auto& s : running) { g_case = s->number; s->Step(); }
        for (size_t i = 0; i < running.size();) if (running[i]->done) running.erase(running.begin() + ptrdiff_t(i)); else ++i;
        SwitchToThread();                   // the connections have threads of their own
    }
    const Totals& t = g_tally;
    const size_t grown = MemoryInUse() > before ? MemoryInUse() - before : 0;
#ifndef __SANITIZE_ADDRESS__                // which keeps what was freed for a while
    CHECK(grown < (200u << 20));
#endif
    CHECK(t.sessions > 0 && t.turns > 0 && t.tables > 0);
    std::printf("  sessions: %ld, %ld frames, %ld messages from the stranger, %ld damaged, %ld made up; the mod saw %ld turns of Duel and %ld pool tables\n",
                t.sessions, t.frames, t.said, t.harmed, t.made, t.turns, t.tables);
    std::printf("  they ended: %ld refused by the match, %ld invalid data, %ld out of step, %ld left or lost, %ld played to the end, %ld still on; memory +%u KB\n",
                t.refused, t.invalid, t.apart, t.lost, t.finished, t.other, unsigned(grown >> 10));
}

// ---------------------------------------------------------------- 6: the join code
constexpr uint8_t kMagic[4] = {'P', 'G', 'J', 'C'};
static Bytes CodeHeader(int kind, int version = 2) { Bytes b(kMagic, kMagic + 4); b.push_back(uint8_t(version)); b.push_back(uint8_t(kind)); return b; }
static void Append(Bytes& to, const Bytes& more) { to.insert(to.end(), more.begin(), more.end()); }
static bool HasAccept(const Bytes& rx) {    // the host's yes, anywhere in what it sent
    for (size_t i = 0; i + 6 <= rx.size(); ++i) if (!std::memcmp(rx.data() + i, kMagic, 4) && rx[i + 5] == 3) return true;
    return false;
}
template <class F> static bool WaitFor(double ms, F done) {
    for (const double end = Ms() + ms; Ms() < end; Sleep(2)) { ++g_beat; if (done()) return true; }
    return done();
}

// Strangers at a host with a code. None of them gets in, and the friend still does.
static void FuzzDoor(int strangers) {
    Here(6, 0);
    Rng r = Case(6, 0);
    const uint16_t port = FreePort();
    auto host = CreateNetForTest(500, 6000, 1500);
    CHECK(host->SetJoinCode("K7PM4") && host->Host(port));
    std::vector<Wire> wires;
    wires.resize(size_t(strangers));
    int proofs = 0;
    for (int i = 0; i < strangers; ++i) {
        g_case = i;
        Wire& w = wires[size_t(i)];
        const SOCKET s = Connect(port);
        CHECK(s != INVALID_SOCKET);
        if (s == INVALID_SOCKET) return;
        w.Use(s);
        Bytes say;
        uint32_t how = r.Below(10);
        if (how == 4 && ++proofs > 6) how = 3;                      // few enough that the friend need not wait
        switch (how) {
        case 0: break;                                              // says nothing
        case 1: say = Noise(r, 1 + r.Below(300)); break;
        case 2: say.assign(kMagic, kMagic + 4); break;
        case 3: say = CodeHeader(int(r.Below(7)), int(r.Below(2)) * 3); Append(say, Noise(r, 48)); break;
        case 4: say = CodeHeader(2); Append(say, Noise(r, 48)); break;                  // a proof for a code it does not have
        case 5: say = CodeHeader(1); Append(say, Noise(r, 48 + 1 + r.Below(200))); break;
        case 6: say = CodeHeader(2); Append(say, Noise(r, r.Below(40))); break;        // and never the rest
        case 7: { Message m; m.type = MsgType::Ping; say = Encode(m); m.type = MsgType::Hello; m.name = "Stranger"; Append(say, Encode(m)); break; }
        case 8: say = Noise(r, 100000); break;
        case 9: say = CodeHeader(3); Append(say, Noise(r, 32)); break;
        }
        w.Add(say);
        w.Pump();
        if (i % 16 == 15) for (Wire& x : wires) x.Pump();
        CHECK(host->State() == NetState::Listening);
    }
    WaitFor(600, [&] { for (Wire& w : wires) w.Pump(); return false; });
    for (const Wire& w : wires) CHECK(!HasAccept(w.rx));
    CHECK(host->State() == NetState::Listening);
    Message none;
    CHECK(!host->Poll(none));
    // The friend, while the strangers are still there.
    auto join = CreateNetForTest(500, 6000, 3000);
    CHECK(join->SetJoinCode("k7pm4") && join->Join("127.0.0.1", port));
    const bool in = WaitFor(40000, [&] { for (Wire& w : wires) w.Pump(); return host->State() == NetState::Connected && join->State() == NetState::Connected; });
    CHECK_SAY(in, "the friend could not join: " + join->Error());
    for (Wire& w : wires) { w.Pump(); CHECK(!HasAccept(w.rx)); w.Shut(); }
    std::printf("  join code, hosting: %d strangers, %d of them with a made-up proof, none got in; the friend %s\n", strangers, std::min(proofs, 6), in ? "did" : "did NOT");
}

// A stranger's address, for a player who joins with a code: whatever it answers, it is never taken for the host.
static void FuzzKnock(int cases) {
    int failed = 0, tried = 0, proofs = 0;
    for (int c = 0; c < cases; ++c) {
        Here(6, 1000 + c);
        Rng r = Case(6, 1000 + c);
        uint16_t port = 0;
        const SOCKET door = Listen(port);
        CHECK(door != INVALID_SOCKET);
        auto join = CreateNetForTest(500, 6000, 1200);
        CHECK(join->SetJoinCode("K7PM4") && join->Join("127.0.0.1", port));
        const uint32_t hello = r.Below(8), answer = r.Below(8);
        Wire w;
        bool answered = false;
        int connections = 0;
        const double end = Ms() + 5000;
        while (Ms() < end && join->State() == NetState::Connecting && connections < 3) {
            ++g_beat;
            const SOCKET s = accept(door, nullptr, nullptr);
            if (s != INVALID_SOCKET) {
                ++connections;
                w.Shut();
                w = Wire();
                NonBlocking(s);
                w.Use(s);
                answered = false;
                Bytes say;
                switch (hello) {
                case 0: case 1: case 2: say = CodeHeader(1); Append(say, Noise(r, 32)); break;           // as a host would
                case 3: say = CodeHeader(1); Append(say, Noise(r, r.One(2) ? r.Below(32) : 33 + r.Below(100))); break;
                case 4: say = CodeHeader(int(r.Below(7)), int(r.One(2) ? 2 : r.Below(5))); Append(say, Noise(r, 32)); break;
                case 5: say = Noise(r, 1 + r.Below(100)); break;
                case 6: { Message m; m.type = MsgType::Ping; say = Encode(m); break; }                  // a host without a code
                case 7: break;
                }
                w.Add(say);
            }
            w.Pump();
            if (w.open && !answered && w.rx.size() >= 54) {         // its proof has come
                answered = true;
                ++proofs;
                Bytes say;
                switch (answer) {
                case 0: say = CodeHeader(3); Append(say, Noise(r, 32)); break;
                case 1: say = CodeHeader(3); Append(say, Bytes(32, 0)); break;
                case 2: say = CodeHeader(3); say.insert(say.end(), w.rx.begin() + 22, w.rx.begin() + 54); break;      // its own proof back
                case 3: say = CodeHeader(4); break;
                case 4: say = CodeHeader(5); break;
                case 5: say = Noise(r, 1 + r.Below(100)); break;
                case 6: say = CodeHeader(3); Append(say, Noise(r, 32)); { Message m; m.type = MsgType::Ping; Append(say, Encode(m)); m.type = MsgType::Hello; m.name = "Host"; Append(say, Encode(m)); } break;
                case 7: w.Shut(); break;
                }
                w.Add(say);
                w.Pump();
            }
            Sleep(1);
        }
        ++tried;
        CHECK(join->State() != NetState::Connected);
        Message none;
        CHECK(!join->Poll(none));
        if (join->State() == NetState::Failed) { ++failed; CHECK(!join->Error().empty() && Plain(join->Error(), 200)); }
        join->Close();
        w.Shut();
        closesocket(door);
    }
    CHECK(proofs > 0);
    std::printf("  join code, joining: %d strangers' addresses, %d got the player's proof, none was taken for the host (%d refused at once)\n", tried, proofs, failed);
}

// Not a check but a measurement, and only when asked for (part 7): many strangers who keep sending made-up proofs,
// and a friend with the right code. The host checks one proof in four seconds, whoever sends it, because the code is
// short; so the friend waits among the strangers. Prints how long the friend took, or that the friend gave up.
static void MeasureFlood(int strangers, int friends) {
    Here(7, 0);
    Rng r = Case(7, 0);
    const uint16_t port = FreePort();
    auto host = CreateNetForTest(500, 6000, 1500);
    CHECK(host->SetJoinCode("K7PM4") && host->Host(port));
    std::vector<Wire> wires;
    wires.resize(size_t(strangers));
    std::vector<double> since(size_t(strangers), 0);
    long sent = 0;
    const auto flood = [&] {
        for (size_t i = 0; i < wires.size(); ++i) {
            Wire& w = wires[i];
            w.Pump();
            if (w.open && Ms() - since[i] < 2500) continue;
            w.Shut();
            const SOCKET s = Connect(port, 1);
            if (s == INVALID_SOCKET) continue;
            w = Wire();
            w.Use(s);
            Bytes say = CodeHeader(2);
            Append(say, Noise(r, 48));
            w.Add(say);
            w.Pump();
            since[i] = Ms();
            ++sent;
        }
        return false;
    };
    WaitFor(3000, flood);
    int in = 0;
    for (int f = 0; f < friends; ++f) {
        g_case = f;
        auto join = CreateNetForTest(500, 6000, 3000);
        CHECK(join->SetJoinCode("K7PM4") && join->Join("127.0.0.1", port));
        const double began = Ms();
        WaitFor(100000, [&] { flood(); return join->State() != NetState::Connecting; });
        const bool ok = join->State() == NetState::Connected;
        in += ok;
        std::printf("  flood: friend %d %s after %.0f s (%ld made-up proofs so far)%s%s\n", f + 1, ok ? "got in" : "gave up", (Ms() - began) / 1000, sent,
                    ok ? "" : ": ", ok ? "" : join->Error().c_str());
        std::fflush(stdout);
        for (const Wire& w : wires) CHECK(!HasAccept(w.rx));
        if (!ok) continue;
        join->Close();                      // the host listens again only when hosted anew
        host->Close();
        host = CreateNetForTest(500, 6000, 1500);
        CHECK(host->SetJoinCode("K7PM4") && host->Host(port));
        WaitFor(3000, flood);
    }
    std::printf("  flood: %d strangers' connections at a time, %d of %d friends got in\n", strangers, in, friends);
    for (Wire& w : wires) w.Shut();
}

int main(int argc, char** argv) {
    g_seed = argc > 1 ? uint32_t(std::strtoul(argv[1], nullptr, 10)) : 1;
    const int part = argc > 2 ? std::atoi(argv[2]) : 0, percent = argc > 3 ? std::max(1, std::atoi(argv[3])) : 100;
    for (int i = 4; i < argc; ++i) g_boards.push_back(argv[i]);
    const auto n = [&](int count) { return std::max(2, count * percent / 100); };
    SetUnhandledExceptionFilter(Crashed);
    WatchForHangs();
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) { std::printf("no network\n"); return 2; }
    std::printf("fuzz, seed %u\n", g_seed);
    const double began = Ms();
    const auto run = [&](int p, const std::function<void()>& f) {
        if (part != 0 && part != p) return;
        const double from = Ms();
        f();
        std::printf("  part %d: %.0f s\n", p, (Ms() - from) / 1000);
        std::fflush(stdout);
    };
    run(1, [&] { FuzzFrames(n(150000)); });
    run(2, [&] { FuzzPackets(n(80000)); });
    run(3, [&] { FuzzPool(n(200)); });
    run(4, [&] { FuzzBoards(n(20000)); });
    run(5, [&] { FuzzSessions(n(150)); });
    run(6, [&] { FuzzDoor(n(120)); FuzzKnock(n(12)); });
    run(8, [&] { FuzzLobbies(n(300000)); });
    if (part == 7) MeasureFlood(100, std::max(1, percent / 25));
    std::printf("%s: %d checks, %d failed, %.0f s\n", g_failed ? "FAILED" : "PASSED", g_checks, g_failed, (Ms() - began) / 1000);
    std::fflush(stdout);
    _exit(g_failed ? 1 : 0);                // the connections' threads end by themselves
}
