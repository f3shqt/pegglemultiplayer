// Two PCs whose processors are set differently play pool against each other: another x87 precision (Direct3D switches a
// game to 24 bits on some PCs), other rounding, denormals as zero, and the C library's maths with and without SSE2.
// Whatever the shooter's PC makes of the mouse, it sends whole numbers, and from those both must get the same table.
// Usage: test_pool_twopcs [rounds]   one round: every setting against every other, 49 games
#include "pool_test.h"
#include "../src/pool/pool_online.h"
#include <xmmintrin.h>

#if defined(_M_IX86) && !defined(__clang__)
struct Pc { uint16_t x87; uint32_t sse; int sse2; const char* name; };
static const Pc kPcs[] = {
    {0x27F, 0x1F80, 1, "as Windows starts a program"},
    {0x07F, 0x1F80, 1, "24 bits, as Direct3D may leave it"},
    {0x37F, 0x1F80, 1, "64 bits"},
    {0x67F, 0x3F80, 1, "rounds down"},
    {0xA7F, 0x5F80, 0, "rounds up, maths without SSE2"},
    {0xE7F, 0x7F80, 1, "cuts off"},
    {0x07F, 0x9FC0, 0, "24 bits, denormals are zero, maths without SSE2"},
};
constexpr int kCount = int(sizeof kPcs / sizeof kPcs[0]);
static void Be(const Pc& p) { uint16_t w = p.x87; __asm { fldcw w } _mm_setcsr(p.sse); _set_SSE2_enable(p.sse2); }
static bool Is(const Pc& p) { uint16_t w; __asm { fnstcw w } return w == p.x87 && (_mm_getcsr() & 0xFFC0) == p.sse; }

struct Outcome { std::vector<Record> rec[2]; int winner[2] = {-1, -1}, differences = 0; bool over = false, good = false, kept = true; };

static Outcome Play(uint32_t seed, const Pc& a, const Pc& b, bool clock) {
    const Pc* pc[2] = {&a, &b}; Outcome o; const int breaker = int(seed % 2);
    std::unique_ptr<Session> side[2]; Player player[2] = {Player(seed + 1), Player(seed + 2)}; std::vector<Bytes> way[2];
    for (int me = 0; me < 2; ++me) { Be(*pc[me]); side[me] = std::make_unique<Session>(seed, seed * 77, me, breaker, Tuning()); }
    Be(a); if (clock) side[0]->SetClock(3, true);     // a turn takes the players 2 seconds, or more when they dawdle
    Random dawdle(seed);
    const auto done = [&] { return side[0]->Over() && side[1]->Over() && way[0].empty() && way[1].empty(); };
    for (int n = 0; n < 200000 && !done(); ++n) for (int me = 0; me < 2; ++me) {
        Be(*pc[me]); Session& s = *side[me];
        for (const Bytes& m : way[me]) s.Receive(m.data(), m.size());
        way[me].clear();
        s.Update(100);
        if (s.Mine() && (!clock || dawdle.Below(4))) player[me].Step(s);
        for (Bytes& m : s.TakeOutgoing()) way[1 - me].push_back(m);
        for (const Record& x : s.TakeRecords()) o.rec[me].push_back(x);
        s.TakeHappened();
        o.kept = o.kept && Is(*pc[me]);                         // nothing in the game sets the processor back
    }
    Be(kPcs[0]);
    o.over = done(); o.good = side[0]->Broken() == Trouble::None && side[1]->Broken() == Trouble::None;
    for (int me = 0; me < 2; ++me) { o.winner[me] = side[me]->Winner(); o.differences += side[me]->Differences(); }
    return o;
}
static bool Same(const Record& a, const Record& b) {
    return a.number == b.number && a.shooter == b.shooter && a.timeUp == b.timeUp && a.ticks == b.ticks && a.stroke.placed == b.stroke.placed &&
           a.stroke.v.x == b.stroke.v.x && a.stroke.v.y == b.stroke.v.y && HashOf(a.before) == HashOf(b.before) && HashOf(a.after) == HashOf(b.after);
}

int main(int c, char** v) {
    const int rounds = c > 1 ? std::atoi(v[1]) : 1; long games = 0, shots = 0, late = 0;
    u64 all = 1469598103934665603ull;       // of every table: to compare two builds of this test, such as Debug and Release
    for (int k = 0; k < rounds * kCount * kCount; ++k) {
        const Pc &a = kPcs[k % kCount], &b = kPcs[k / kCount % kCount]; const uint32_t seed = 1000 + uint32_t(k);
        const Outcome o = Play(seed, a, b, k % 3 == 0);
        CHECK(o.over && o.good && o.kept); CHECK(o.differences == 0); CHECK(o.winner[0] >= 0 && o.winner[0] == o.winner[1]);
        CHECK(o.rec[0].size() == o.rec[1].size() && !o.rec[0].empty());
        bool same = o.rec[0].size() == o.rec[1].size();
        for (size_t i = 0; same && i < o.rec[0].size(); ++i) {
            const Record &x = o.rec[0][i], &y = o.rec[1][i];
            same = Same(x, y) && !x.otherBefore && !x.otherAfter && !y.otherBefore && !y.otherAfter; late += x.timeUp;
        }
        CHECK(same);
        if (!same || o.differences || !o.good) std::printf("  game %d: host \"%s\", joiner \"%s\"\n", k, a.name, b.name);
        for (const Record& x : o.rec[0]) all = (all ^ HashOf(x.after)) * 1099511628211ull;
        ++games; shots += long(o.rec[0].size());
    }
    // How much such a setting changes what the mouse plays, when both PCs have it: that is one PC's own business.
    int changed = 0;
    for (int e = 1; e < kCount; ++e) for (uint32_t seed = 1; seed <= 3; ++seed) {
        const Outcome usual = Play(seed, kPcs[0], kPcs[0], false), other = Play(seed, kPcs[e], kPcs[e], false);
        CHECK(other.differences == 0 && other.good && other.over);
        bool same = usual.rec[0].size() == other.rec[0].size();
        for (size_t i = 0; same && i < usual.rec[0].size(); ++i) same = Same(usual.rec[0][i], other.rec[0][i]);
        changed += !same;
    }
    std::printf("%ld games, %ld shots, %ld times the clock ran out; %d of %d games went another way with both PCs set differently\nall tables: %08X%08X\n", games, shots, late, changed, 3 * (kCount - 1), unsigned(all >> 32), unsigned(all));
    return Done();
}
#else
int main() { std::printf("only for 32-bit x86, as Peggle is\n"); return 0; }
#endif
