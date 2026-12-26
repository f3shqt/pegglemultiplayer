// Simple 8-ball on top of pool_sim.h. Whole numbers and no hidden state, so both PCs reach the same verdict.
#pragma once
#include "pool_sim.h"
namespace pool {
// After the first contact something must fall or some ball must reach a cushion. false: no such rule. It is part of the
// verdict, so it may only change together with the version of the mod, which both PCs compare.
constexpr bool kNeedCushion = true;
// In the break something must fall or so many colored balls (or the eight) must reach a cushion. 0: no such rule.
constexpr int kBreakBalls = 4;
enum class Foul : uint8_t { None, CueBall, NothingHit, WrongBall, NoCushion, Break, Time };
struct Game {
    int turn = 0;                   // whose shot, 0 or 1
    int color[2] = {0, 0};          // 0 not decided, 1 orange, 2 blue
    bool breaking = true, inHand = false, over = false;
    int winner = -1;
    Foul foul = Foul::None;
};
inline int ColorOf(int ball) { return ball == 0 || ball == 8 ? 0 : ball < 8 ? 1 : 2; }
inline int Left(const State& s, int color) { int n = 0; for (int i = 1; i < kBalls; ++i) n += s.b[i].in && ColorOf(i) == color; return n; }

// The eight goes back to the first free place in its row, from where it began toward the breaking end.
inline void EightBack(Sim& sim) {
    Pt at = {kW * 3 / 4, kH / 2};
    while (at.x > kW / 4 && !sim.Fits(8, at, kOne)) at.x -= kOne;
    if (!sim.Fits(8, at, kOne)) at = sim.Nearest(8, at, kSkin);
    sim.s.b[8] = Ball(); sim.s.b[8].at = {i32(at.x), i32(at.y)};
}

// How far a ball is from one of the six cushions, with its rounded ends: 0, 1 above, 2, 3 below, 4 left, 5 right.
inline i64 Gap(const Table& t, int cushion, const Vec& p) {
    const bool flat = cushion < 4, second = cushion % 2 != 0;
    const i64 lo = flat && second ? kW / 2 + t.side : t.corner, hi = !flat ? kH - t.corner : second ? kW - t.corner : kW / 2 - t.side;
    const i64 along = flat ? p.x : p.y, off = flat ? (cushion < 2 ? p.y : kH - p.y) : second ? kW - p.x : p.x;
    if (along >= lo && along <= hi) return off - kR;
    return Root(Sq(along - (along < lo ? lo : hi)) + Sq(off + kJaw)) - kJaw - kR;
}
inline int CushionOf(const Event& e) { return e.kind == Hit::Jaw ? e.b / 2 : e.b < 2 ? e.b * 2 + (e.at.x > kW / 2) : e.b + 2; }

// Which balls reached a cushion after the cue ball hit one: bit 0 is the cue ball. A ball that lay at a cushion must have left it before that one counts.
// Balls change direction only in events, so their places there show whether it was away.
inline int Reached(const State& before, const Sim& sim) {
    constexpr i64 kTouching = kOne / 2;
    uint8_t home[kBalls] = {}; bool contact = false; int reached = 0;
    auto away = [&](int ball, const Vec& at) { for (int c = 0; c < 6; ++c) if (home[ball] >> c & 1 && Gap(sim.table, c, at) > kTouching) home[ball] = uint8_t(home[ball] & ~(1 << c)); };
    for (int i = 0; i < kBalls; ++i) for (int c = 0; c < 6; ++c) if (before.b[i].in && Gap(sim.table, c, before.b[i].at) <= kTouching) home[i] = uint8_t(home[i] | 1 << c);
    for (const Event& e : sim.events) {
        away(e.a, e.at); if (e.kind == Hit::Ball) away(e.b, e.by);
        if (e.kind == Hit::Ball && e.a == 0) contact = true;
        if (contact && (e.kind == Hit::Cushion || e.kind == Hit::Jaw) && !(home[e.a] >> CushionOf(e) & 1)) reached |= 1 << e.a;
    }
    return reached;
}

// The time for a shot is over. A break that was not played is played by the other one.
inline void TimeOut(Game& g, Sim& sim) { g.foul = Foul::Time; g.inHand = true; sim.s.b[0].in = 0; g.turn = 1 - g.turn; }

// before: the table when the shot was played. sim: the table now, with the events of the shot.
inline void Judge(Game& g, const State& before, Sim& sim) {
    const int me = g.turn, mine = g.color[me];
    // Fouls can clear the table before there are colors. Then only the eight is left, and it is for both.
    const bool onEight = mine ? Left(before, mine) == 0 : Left(before, 1) + Left(before, 2) == 0;
    int first = 0, firstPot = 0; bool cue = false, eight = false, own = false;
    for (const Event& e : sim.events) {
        if (e.kind == Hit::Ball && !first && e.a == 0) first = e.b;
        if (e.kind != Hit::Pocket) continue;
        if (e.a == 0) cue = true; else if (e.a == 8) eight = true;
        else { if (!firstPot) firstPot = e.a; if (ColorOf(e.a) == mine) own = true; }
    }
    g.foul = cue ? Foul::CueBall : !first ? Foul::NothingHit : Foul::None;
    if (g.foul == Foul::None && !g.breaking && (onEight ? first != 8 : mine ? ColorOf(first) != mine : first == 8)) g.foul = Foul::WrongBall;
    if (g.foul == Foul::None && !firstPot && !eight) {
        const int reached = Reached(before, sim); int balls = 0;
        for (int i = 1; i < kBalls; ++i) balls += reached >> i & 1;
        if (g.breaking && balls < kBreakBalls) g.foul = Foul::Break;
        else if (kNeedCushion && !reached) g.foul = Foul::NoCushion;
    }
    const bool good = g.foul == Foul::None;
    if (eight && !g.breaking) { g.over = true; g.inHand = false; g.winner = onEight && good ? me : 1 - me; return; }
    if (eight) EightBack(sim);
    if (good && !g.breaking && !mine && firstPot) { g.color[me] = ColorOf(firstPot); g.color[1 - me] = 3 - g.color[me]; own = true; }
    const bool again = good && (own || (g.breaking && (firstPot || eight)));
    if (first) g.breaking = false;                              // a break that reaches no ball: the other player breaks
    g.inHand = !good;
    if (g.inHand) sim.s.b[0].in = 0;                            // the other player puts it back
    if (!again) g.turn = 1 - me;
}
} // namespace pool
