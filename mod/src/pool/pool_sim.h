// 8-ball pool seen from above. Whole numbers only: no float, no clock, no random
// source, no addresses. The same start and the same shot therefore give the same bits everywhere.
//
// Units: 1 pixel = 65536. Speeds are per tick; there are 100 ticks a second, as in Peggle.
// Origin: the corner of the playing area, where the noses of two cushions would meet.
#pragma once
#include <cstdint>
#include <vector>
namespace pool {
using i32 = int32_t; using i64 = int64_t; using u64 = uint64_t;
constexpr i64 kOne = 65536;
constexpr i64 Px(i64 thousandths) { return thousandths * kOne / 1000; }

constexpr int kBalls = 16;                      // 0 cue, 1-7 orange, 8 the eight, 9-15 blue
constexpr i64 kW = 560 * kOne, kH = 280 * kOne; // playing area, nose to nose
constexpr i64 kR = 9 * kOne;                    // ball radius
constexpr i64 kJaw = 5 * kOne;                  // rounding of the cushion ends
constexpr i64 kCorner = Px(27500), kSide = 25 * kOne;       // where a cushion ends, from the corner / the middle
constexpr i64 kMaxSpeed = 22 * kOne;            // the hardest hit, per tick
constexpr i64 kRoll = Px(6), kSlide = Px(56);   // speed lost per tick while rolling / sliding
constexpr i64 kSkin = 16;                       // balls touch this much (1/4096 px) before they would overlap
constexpr int kMaxEvents = 600;                 // contacts in one tick; after that the balls wait for the next one
constexpr int kBrake = 2000, kMaxTicks = 3000;   // from the first on the cloth grips more and more; at the second a shot is over

struct Vec { i32 x = 0, y = 0; };
struct Ball {
    Vec at, v, spin;                            // spin: the speed at which it would roll without sliding
    Vec rest;                                   // what rounding left of v, in 1/65536 of its unit. Without it a slow ball rolls in a slight bend
    uint8_t in = 1;
};
struct State { Ball b[kBalls]; };
struct Shot { Vec v; int follow = 0; };                     // follow: -100 back spin .. 100 top spin

enum class Hit : uint8_t { Ball, Cushion, Jaw, Pocket };
struct Event { int tick; Hit kind; uint8_t a, b; i32 force; Vec at, by; };     // for the rules and the sounds
// at: center of ball a at that moment. by: center of ball b, or of the pocket, or the place touched on the cushion

// A ball falls when its center comes this close. The circles cover the whole opening between the jaws,
// so no center can pass the line of the cushions without falling.
struct Pocket { i64 x, y, r; };
inline i64 Root(i64 n) {                                    // largest r with r * r <= n
    u64 v = u64(n), r = 0, bit = u64(1) << 62;
    while (bit > v) bit >>= 2;
    for (; bit; bit >>= 2) { if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; } else r >>= 1; }
    return i64(r);
}
inline i64 RootUp(i64 n) { const i64 r = Root(n); return r * r < n ? r + 1 : r; }
inline i64 Sq(i64 a) { return a * a; }
struct Pt { i64 x, y; };

// The table with its tuning, in thousandths of the values above. All whole numbers, so part of what must be equal on two PCs.
struct Table {
    i64 corner, side, roll, fastest;
    Pocket pocket[6];
    Pt jaw[12];                                             // centers of the rounded cushion ends
    explicit Table(i32 rolling = 1000, i32 power = 1000, i32 pockets = 1000)
        : corner(kCorner * pockets / 1000), side(kSide * pockets / 1000), roll(kRoll * rolling / 1000), fastest(kMaxSpeed * power / 1000) {
        // The circle must reach as far along the line of the cushions as the opening grew or shrank.
        const i64 c = 4 * kOne, m = 8 * kOne;
        const i64 rc = RootUp(c * c + Sq(Root(Sq(19 * kOne) - c * c) + corner - kCorner));
        const i64 rm = RootUp(m * m + Sq(Root(Sq(15 * kOne) - m * m) + side - kSide));
        for (int k = 0; k < 6; ++k) {
            const bool middle = k % 3 == 1, low = k > 2; const i64 out = middle ? m : c;
            pocket[k] = {middle ? kW / 2 : k % 3 ? kW + c : -c, low ? kH + out : -out, middle ? rm : rc};
        }
        const i64 along[4] = {corner, kW / 2 - side, kW / 2 + side, kW - corner};
        for (int k = 0; k < 8; ++k) jaw[k] = {along[k % 4], k < 4 ? -kJaw : kH + kJaw};
        for (int k = 0; k < 4; ++k) jaw[8 + k] = {k < 2 ? -kJaw : kW + kJaw, k % 2 ? kH - corner : corner};
    }
};
inline i64 Part(i64 v, i64 t) { return v * t / kOne; }      // division, not a shift: the same rounding everywhere
// To the nearest
inline i64 Near(i64 a, i64 b) { return (a < 0 ? a - b / 2 : a + b / 2) / b; }

class Sim {
public:
    State s;
    Table table;
    std::vector<Event> events;
    int tick = 0, waits = 0;                                // waits: ticks cut short by kMaxEvents

    void Hit_(const Shot& shot) {
        Ball& c = s.b[0]; c.v = shot.v; tick = 0; waits = 0; events.clear();
        const i64 sp = Root(Sq(c.v.x) + Sq(c.v.y));
        if (sp > table.fastest) c.v = {i32(c.v.x * table.fastest / sp), i32(c.v.y * table.fastest / sp)};
        c.spin = {i32(i64(c.v.x) * shot.follow / 100), i32(i64(c.v.y) * shot.follow / 100)};
    }
    bool Still() const { for (const Ball& b : s.b) if (b.in && (b.v.x || b.v.y || b.spin.x || b.spin.y)) return false; return true; }

    // May this ball lie there? With `spare` more room than it needs.
    bool Fits(int ball, Pt p, i64 spare = 0) const {
        const i64 x = p.x, y = p.y, in = kR + spare;
        if (x < 0 || y < 0 || x > kW || y > kH) return false;
        auto near = [&](i64 px, i64 py, i64 r) { return Sq(x - px) + Sq(y - py) < Sq(r); };
        for (int i = 0; i < kBalls; ++i) if (i != ball && s.b[i].in && near(s.b[i].at.x, s.b[i].at.y, kR + in)) return false;
        for (const Pt& j : table.jaw) if (near(j.x, j.y, kJaw + in)) return false;
        for (const Pocket& k : table.pocket) if (near(k.x, k.y, k.r + spare)) return false;
        const bool middle = x > kW / 2 - table.side && x < kW / 2 + table.side;
        if (x >= table.corner && x <= kW - table.corner && !middle && (y < in || y > kH - in)) return false;
        return y < table.corner || y > kH - table.corner || (x >= in && x <= kW - in);
    }
    // The place nearest to p where it fits, looking pixel by pixel.
    Pt Nearest(int ball, Pt p, i64 spare) const {
        if (Fits(ball, p, spare)) return p;
        Pt best = p; i64 far = -1;
        for (i64 r = 1; r <= 560 && (far < 0 || Sq(r * kOne) < far); ++r) for (i64 i = -r; i <= r; ++i) {
            const Pt ring[4] = {{p.x + i * kOne, p.y - r * kOne}, {p.x + i * kOne, p.y + r * kOne}, {p.x - r * kOne, p.y + i * kOne}, {p.x + r * kOne, p.y + i * kOne}};
            for (const Pt& q : ring) if (const i64 d = Sq(q.x - p.x) + Sq(q.y - p.y); (far < 0 || d < far) && Fits(ball, q, spare)) { far = d; best = q; }
        }
        return best;
    }

    // Moves the balls for part of a tick (kOne: a whole one), without friction. Also used to draw between two ticks.
    void Move(i64 left) {
        int n = 0;
        while (left > 0) {
            Next e; e.t = left;
            Find(e);
            Advance(e.t); left -= e.t;
            if (e.kind < 0) break;
            Resolve(e);
            if (++n >= kMaxEvents) { ++waits; break; }
        }
    }
    void Tick() {
        Move(kOne);
        for (Ball& b : s.b) if (b.in) Slow(b);
        ++tick;
    }
    int Run() { while (!Still() && tick < kMaxTicks) Tick(); return tick; }

    u64 Hash() const {
        u64 h = 1469598103934665603ull;
        for (const Ball& b : s.b) for (i32 v : {b.at.x, b.at.y, b.v.x, b.v.y, b.spin.x, b.spin.y, b.rest.x, b.rest.y, i32(b.in)})
            for (int k = 0; k < 4; ++k) h = (h ^ ((uint32_t(v) >> (8 * k)) & 255)) * 1099511628211ull;
        return h;
    }

private:
    struct Next { i64 t = 0; int kind = -1, a = 0, b = 0; };

    // First moment (0 .. most) at which p, moving by v per tick, is closer than `near` to the origin.
    // Returns the last moment at which it is not, or -1.
    static i64 Touch(i64 px, i64 py, i64 vx, i64 vy, i64 near, i64 most) {
        const i64 toward = -(px * vx + py * vy);
        if (toward <= 0) return -1;                         // moving apart, or not at all
        const i64 vv = vx * vx + vy * vy, nn = near * near;
        i64 hi = toward >= vv ? kOne : toward * 1024 / (vv / 64 + 1);     // closest approach
        if (hi > most) hi = most;
        auto apart = [&](i64 t) { return Sq(px + Part(vx, t)) + Sq(py + Part(vy, t)) >= nn; };
        if (!apart(0)) return 0;
        if (apart(hi)) return -1;
        i64 lo = 0;
        while (hi - lo > 1) { const i64 m = (lo + hi) / 2; (apart(m) ? lo : hi) = m; }
        return lo;
    }
    static void Better(Next& e, i64 t, int kind, int a, int b) { if (t >= 0 && (t < e.t || e.kind < 0)) e = {t, kind, a, b}; }

    void Find(Next& e) const {
        for (int i = 0; i < kBalls; ++i) {
            const Ball& a = s.b[i]; if (!a.in) continue;
            for (int j = i + 1; j < kBalls; ++j) {
                const Ball& b = s.b[j]; if (!b.in) continue;
                const i64 vx = i64(b.v.x) - a.v.x, vy = i64(b.v.y) - a.v.y;
                if (!vx && !vy) continue;
                const i64 dx = i64(b.at.x) - a.at.x, dy = i64(b.at.y) - a.at.y, reach = 2 * kR + 2 * table.fastest + kOne;
                if (dx > reach || dx < -reach || dy > reach || dy < -reach) continue;
                Better(e, Touch(dx, dy, vx, vy, 2 * kR + kSkin, e.t), int(Hit::Ball), i, j);
            }
            if (!a.v.x && !a.v.y) continue;
            const i64 x = a.at.x, y = a.at.y, vx = a.v.x, vy = a.v.y, in = kR + kSkin;
            Wall(e, i, y - in, vy, x, vx, true, 0);
            Wall(e, i, kH - in - y, -vy, x, vx, true, 1);
            Wall(e, i, x - in, vx, y, vy, false, 2);
            Wall(e, i, kW - in - x, -vx, y, vy, false, 3);
            for (int k = 0; k < 12; ++k) Better(e, Touch(x - table.jaw[k].x, y - table.jaw[k].y, vx, vy, kR + kJaw + kSkin, e.t), int(Hit::Jaw), i, k);
            for (int k = 0; k < 6; ++k) Better(e, Touch(x - table.pocket[k].x, y - table.pocket[k].y, vx, vy, table.pocket[k].r, e.t), int(Hit::Pocket), i, k);
        }
    }
    // gap: distance to the cushion, shrinking by -v per tick. along: position on it.
    void Wall(Next& e, int ball, i64 gap, i64 v, i64 along, i64 va, bool lengthwise, int side) const {
        if (v >= 0) return;
        i64 t = 0;
        if (gap > 0) { if (gap + Part(v, e.t) >= 0) return; t = gap * kOne / -v; if (t > e.t) return; }
        const i64 at = along + Part(va, t), end = lengthwise ? kW : kH;
        if (at < table.corner || at > end - table.corner) return;                     // a pocket: the jaws decide
        if (lengthwise && at > kW / 2 - table.side && at < kW / 2 + table.side) return;
        Better(e, t, int(Hit::Cushion), ball, side);
    }

    void Advance(i64 t) { for (Ball& b : s.b) if (b.in) { b.at.x += i32(Part(b.v.x, t)); b.at.y += i32(Part(b.v.y, t)); } }

    void Resolve(const Next& e) {
        Ball& a = s.b[e.a]; i64 force = 0; const Vec at = a.at; Vec by = at;
        if (e.kind == int(Hit::Ball)) {
            Ball& b = s.b[e.b]; by = b.at;
            const i64 dx = i64(b.at.x) - a.at.x, dy = i64(b.at.y) - a.at.y, d = Root(dx * dx + dy * dy);
            auto rel = [&] { return dx * (i64(b.v.x) - a.v.x) + dy * (i64(b.v.y) - a.v.y); };
            force = -rel() / d;                                             // closing speed
            const i64 push = force * 975 / 1000 + 1;                        // equal balls, 95% bounce
            const i64 jx = push * dx / d, jy = push * dy / d;
            a.v.x -= i32(jx); a.v.y -= i32(jy); b.v.x += i32(jx); b.v.y += i32(jy);
            const i32 ux = dx > 0 ? 1 : dx < 0 ? -1 : 0, uy = dy > 0 ? 1 : dy < 0 ? -1 : 0;
            while (rel() < 0) { b.v.x += ux; b.v.y += uy; }                 // rounding must not leave them closing in
        } else if (e.kind == int(Hit::Cushion)) {
            i32& in = e.b < 2 ? a.v.y : a.v.x; i32& along = e.b < 2 ? a.v.x : a.v.y;
            force = in < 0 ? -i64(in) : in; (e.b < 2 ? by.y : by.x) = i32(e.b == 1 ? kH : e.b == 3 ? kW : 0);
            i32& sin = e.b < 2 ? a.spin.y : a.spin.x; i32& salong = e.b < 2 ? a.spin.x : a.spin.y;
            in = i32(-i64(in) * 78 / 100); along = i32(i64(along) * 93 / 100);
            sin = i32(-i64(sin) * 78 / 100); salong = i32(i64(salong) * 93 / 100);      // so a rolling ball keeps rolling
        } else if (e.kind == int(Hit::Jaw)) {
            const i64 dx = a.at.x - table.jaw[e.b].x, dy = a.at.y - table.jaw[e.b].y, d = Root(dx * dx + dy * dy);
            force = -(dx * a.v.x + dy * a.v.y) / d; by = {i32(table.jaw[e.b].x + dx * kJaw / d), i32(table.jaw[e.b].y + dy * kJaw / d)};
            const i64 push = force * 170 / 100 + 1;
            a.v.x += i32(push * dx / d); a.v.y += i32(push * dy / d);
            const i32 ux = dx > 0 ? 1 : dx < 0 ? -1 : 0, uy = dy > 0 ? 1 : dy < 0 ? -1 : 0;
            while (dx * a.v.x + dy * a.v.y < 0) { a.v.x += ux; a.v.y += uy; }
            const i64 sp = Root(Sq(a.spin.x) + Sq(a.spin.y)), vv = Root(Sq(a.v.x) + Sq(a.v.y));
            a.spin = vv > sp && vv ? Vec{i32(a.v.x * sp / vv), i32(a.v.y * sp / vv)} : a.v;       // never more spin than before
        } else { force = Root(Sq(a.v.x) + Sq(a.v.y)); by = {i32(table.pocket[e.b].x), i32(table.pocket[e.b].y)}; a = Ball(); a.in = 0; }
        events.push_back({tick, Hit(e.kind), uint8_t(e.a), uint8_t(e.b), i32(force), at, by});
    }

    static i64 Fine(i32 v, i32 rest) { return i64(v) * kOne + rest; }
    static void Set(i32& v, i32& rest, i64 fine) { v = i32(fine / kOne); rest = i32(fine % kOne); }
    void Slow(Ball& b) const {
        const i64 sx = i64(b.v.x) - b.spin.x, sy = i64(b.v.y) - b.spin.y, slip = Root(sx * sx + sy * sy);
        if (slip * 2 > kSlide * 7) {                                        // sliding: grips the cloth bit by bit
            Set(b.v.x, b.rest.x, Fine(b.v.x, b.rest.x) - kSlide * kOne * sx / slip); Set(b.v.y, b.rest.y, Fine(b.v.y, b.rest.y) - kSlide * kOne * sy / slip);
            b.spin.x += i32(Near(kSlide * 5 * sx, slip * 2)); b.spin.y += i32(Near(kSlide * 5 * sy, slip * 2));
            return;
        }
        b.v.x -= i32(sx * 2 / 7); b.v.y -= i32(sy * 2 / 7);
        const i64 v = Root(Sq(b.v.x) + Sq(b.v.y));
        const i64 roll = tick < kBrake ? table.roll : table.roll * (20 + tick - kBrake) / 20;
        if (v <= roll) b.v = b.rest = {}; else { Set(b.v.x, b.rest.x, Fine(b.v.x, b.rest.x) * (v - roll) / v); Set(b.v.y, b.rest.y, Fine(b.v.y, b.rest.y) * (v - roll) / v); }
        b.spin = b.v;
    }
};

// A full rack. The seed (from the match, the same on both PCs) moves each ball by up to 0.15 pixels
// each way, as hands do, so that two breaks never run the same way.
inline State Rack(uint32_t seed) {
    State s;
    s.b[0].at = {i32(kW / 4), i32(kH / 2)};
    static const uint8_t order[15] = {1, 9, 2, 10, 8, 3, 11, 4, 12, 5, 6, 13, 7, 14, 15};     // the eight in the middle, one of each in the corners
    const i64 gap = 2 * kR + Px(450); int k = 0;
    for (int r = 0; r < 5; ++r) for (int i = 0; i <= r; ++i, ++k) {
        auto jitter = [&] { seed = seed * 1664525u + 1013904223u; return i64(seed >> 16) * Px(150) / 32768 - Px(150); };
        const i64 jx = jitter(), jy = jitter();
        s.b[order[k]].at = {i32(kW * 3 / 4 + r * gap * 8660254 / 10000000 + jx), i32(kH / 2 + (2 * i - r) * gap / 2 + jy)};
    }
    return s;
}
} // namespace pool
