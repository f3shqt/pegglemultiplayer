// The same shots, tunings and verdicts give the same bits, whatever the compiler and its settings. The project builds
// this several times, see CMakeLists.txt. kWant changes only together with the simulation or the rules, and then on purpose.
#include "pool_test.h"
#include "../src/pool/pool_rules.h"
#include <cfloat>

constexpr u64 kWant = 0x36C3214EC1DA85A5ull;

static u64 Games(int shots) {
    u64 all = 1469598103934665603ull; auto add = [&](i64 n) { all = (all ^ u64(n)) * 1099511628211ull; };
    Random r(5); Sim sim; Game g; g.over = true; int games = 0;
    for (int k = 0; k < shots; ++k) {
        if (g.over) {
            ++games; g = Game(); sim.s = Rack(k);
            sim.table = games % 3 ? Table(400 + i32(r.Below(3601)), 250 + i32(r.Below(1751)), 700 + i32(r.Below(701))) : Table();
        }
        if (g.inHand) { const Pt p = sim.Nearest(0, {i64(r.Below(560)) * kOne, i64(r.Below(280)) * kOne}, kOne / 4); sim.s.b[0] = Ball(); sim.s.b[0].at = {i32(p.x), i32(p.y)}; g.inHand = false; }
        const i32 a = i32(r.Below(131073)) - 65536, b = i32(r.Below(131073)) - 65536; const i64 d = Root(Sq(a) + Sq(b)) + 1, v = g.breaking ? sim.table.fastest : i64(r.Below(uint32_t(sim.table.fastest)));
        Shot q; q.v = g.breaking ? Vec{i32(v), a / 8} : Vec{i32(a * v / d), i32(b * v / d)}; q.follow = int(r.Below(201)) - 100;
        const State before = sim.s; sim.Hit_(q);
        while (!sim.Still() && sim.tick < kMaxTicks) { sim.Tick(); add(i64(sim.Hash())); }
        for (Ball& x : sim.s.b) x.v = x.spin = x.rest = {};
        for (const Event& e : sim.events) for (i64 n : {i64(e.tick), i64(e.kind), i64(e.a), i64(e.b), i64(e.force), i64(e.at.x), i64(e.at.y), i64(e.by.x), i64(e.by.y)}) add(n);
        Judge(g, before, sim); for (i64 n : {i64(g.turn), i64(g.color[0]), i64(g.foul), i64(g.winner), i64(g.inHand), i64(sim.Hash())}) add(n);
    }
    std::printf("%d shots, %d games: %08X%08X\n", shots, games, unsigned(all >> 32), unsigned(all)); return all;
}
int main() {
    CHECK(Games(1000) == kWant);
#if defined(_M_IX86) && !defined(__clang__)
    unsigned was; _controlfp_s(&was, _PC_24, _MCW_PC); CHECK(Games(1000) == kWant);     // as Peggle sets the processor
#endif
    return Done();
}
