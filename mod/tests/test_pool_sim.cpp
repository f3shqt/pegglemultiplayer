// The simulation of 8-ball pool, on every tick of many shots with many tunings: nothing overlaps, leaves the table, gains speed or goes on for ever.
#include "pool_test.h"
#include <algorithm>

static double Energy(const State& s) {
    double e = 0; for (const Ball& b : s.b) if (b.in) e += double(b.v.x) * b.v.x + double(b.v.y) * b.v.y + .4 * (double(b.spin.x) * b.spin.x + double(b.spin.y) * b.spin.y);
    return e / 4294967296.;
}
static bool Good(const Sim& s) { for (int i = 0; i < kBalls; ++i) if (s.s.b[i].in && !s.Fits(i, {s.s.b[i].at.x, s.s.b[i].at.y})) return false; return true; }

static void TestTable() {
    // With the normal tuning it is the table that the prototype was proven with
    const Table t; CHECK(t.corner == kCorner && t.side == kSide && t.roll == kRoll && t.fastest == kMaxSpeed);
    CHECK(t.pocket[0].r == 19 * kOne && t.pocket[1].r == 15 * kOne && t.pocket[5].x == kW + 4 * kOne && t.pocket[4].y == kH + 8 * kOne);
    CHECK(t.jaw[0].x == kCorner && t.jaw[0].y == -kJaw && t.jaw[2].x == kW / 2 + kSide && t.jaw[7].y == kH + kJaw && t.jaw[11].x == kW + kJaw && t.jaw[11].y == kH - kCorner);
    // With any other a ball can fall into every pocket, and nowhere past one
    for (int p = 700; p <= 1400; p += 5) {
        Sim s; s.table = Table(1000, 1000, p); for (Ball& b : s.s.b) b.in = 0;
        for (i64 x = 0; x <= kW; x += kOne / 8) for (i64 y : {i64(0), kH}) CHECK(!s.Fits(1, {x, y}));
        for (i64 y = 0; y <= kH; y += kOne / 8) for (i64 x : {i64(0), kW}) CHECK(!s.Fits(1, {x, y}));
        for (int k = 0; k < 6; ++k) {
            s.s.b[1] = Ball(); s.s.b[1].at = {i32(kW / 2 + (k % 3 - 1) * kW / 8), i32(kH / 2)}; const Pocket& q = s.table.pocket[k];
            const double dx = double(q.x - s.s.b[1].at.x), dy = double(q.y - s.s.b[1].at.y), d = std::hypot(dx, dy);
            if (k % 3 != 1) { s.s.b[1].at = {i32(q.x - (k % 3 ? 100 : -100) * kOne), i32(q.y - (k > 2 ? 100 : -100) * kOne)}; s.s.b[1].v = {i32((k % 3 ? 3 : -3) * kOne), i32((k > 2 ? 3 : -3) * kOne)}; }
            else s.s.b[1].v = {i32(dx / d * 4 * 65536), i32(dy / d * 4 * 65536)};
            s.tick = 0; s.events.clear(); s.Run(); CHECK(!s.s.b[1].in && s.events.size() == 1);
        }
    }
}
static void TestShots() {
    Random r(21); Sim s; int longest = 0, potted = 0, waits = 0; double grow = 0; long ticks = 0;
    for (int k = 0; k < 2000; ++k) {
        int left = 0; for (int i = 1; i < kBalls; ++i) left += s.s.b[i].in;
        const bool rack = !k || left < 3;
        if (rack) { s.table = r.Below(3) ? Table(400 + i32(r.Below(3601)), 250 + i32(r.Below(1751)), 700 + i32(r.Below(701))) : Table(400, 2000, 700 + 700 * i32(r.Below(2))); s.s = Rack(k); }
        if (!s.s.b[0].in) { const Pt p = s.Nearest(0, {i64(r.Below(560)) * kOne, i64(r.Below(280)) * kOne}, 100); s.s.b[0] = Ball(); s.s.b[0].at = {i32(p.x), i32(p.y)}; }
        CHECK(Good(s)); const double a = r.In(-3.1416, 3.1416), v = double(s.table.fastest) * (rack ? 1 : r.In(0, 1));
        Shot q; q.v = rack ? Vec{i32(v), i32(r.Below(20001)) - 10000} : Vec{i32(std::cos(a) * v), i32(std::sin(a) * v)}; q.follow = rack ? 0 : int(r.Below(201)) - 100;
        s.Hit_(q); double e = Energy(s.s);
        while (!s.Still() && s.tick < kMaxTicks) { s.Tick(); const double n = Energy(s.s); grow = std::max(grow, n - e); e = n; CHECK(Good(s)); }
        CHECK(s.Still()); longest = std::max(longest, s.tick); ticks += s.tick; waits += s.waits; for (const Event& x : s.events) potted += x.kind == Hit::Pocket;
    }
    std::printf("2000 shots, %ld ticks, %d potted, the longest %.1f s, ticks cut short %d, speed gained %.9f\n", ticks, potted, longest / 100., waits, grow);
    CHECK(grow < 1e-6 && longest < kMaxTicks && waits == 0);
    for (uint32_t k = 0; k < 50000; ++k) { Sim n; n.s = Rack(k * 2654435761u); CHECK(Good(n)); }
}
static void TestStraight() {                                    // a slow ball too rolls straight
    Random r(4); double worst = 0;
    for (int k = 0; k < 20000; ++k) {
        Sim s; for (Ball& b : s.s.b) b.in = 0;
        s.s.b[0].in = 1; s.s.b[0].at = {i32(30 * kOne + r.Below(500 * 65536)), i32(30 * kOne + r.Below(220 * 65536))};
        const double a = r.In(-3.1416, 3.1416), v = r.In(.3, 8) * 65536; const Vec from = s.s.b[0].at;
        Shot q; q.v = {i32(std::lround(std::cos(a) * v)), i32(std::lround(std::sin(a) * v))}; s.Hit_(q); while (!s.Still() && s.events.empty()) s.Tick();
        const Vec to = s.events.empty() ? s.s.b[0].at : s.events[0].at; worst = std::max(worst, std::fabs((to.x - from.x) * std::sin(a) - (to.y - from.y) * std::cos(a)) / 65536);
    }
    std::printf("off the straight line by at most %.4f px\n", worst); CHECK(worst < .02);
}
static void TestEnd() {                                         // even on ice a shot ends
    Sim s; s.table.roll = 1; s.s = Rack(1); s.Hit_({{i32(kMaxSpeed), 3000}, 0}); s.Run(); std::printf("on ice: %.1f s\n", s.tick / 100.); CHECK(s.tick <= kMaxTicks);
    s.table = Table(400, 2000, 700); s.s = Rack(1); s.Hit_({{i32(2 * kMaxSpeed), 3000}, 100}); s.Run(); CHECK(s.Still() && s.tick < kMaxTicks);
}
int main() { TestTable(); TestStraight(); TestEnd(); TestShots(); return Done(); }
