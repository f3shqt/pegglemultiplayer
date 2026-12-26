// A simple computer player for 8-ball pool. It plays with the mouse, like a person. For the tests and the practice bot.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>
#include "pool_play.h"
namespace pool {
struct Random {                                                 // the same numbers with every compiler
    uint32_t r;
    explicit Random(uint32_t seed) : r(seed * 2654435761u + 7) {}
    uint32_t Below(uint32_t n) { r = r * 1664525u + 1013904223u; return uint32_t((uint64_t(r >> 8) * n) >> 24); }
    double In(double a, double b) { return a + (b - a) * Below(1 << 24) / double(1 << 24); }
};

// Looks for a ball that is easy to pot, without noticing what is in the way, and doesn't aim perfectly.
inline double Choose(const View& v, Random& r) {
    const Point c = v.balls[0].at; const int mine = v.game.color[v.game.turn]; double best = -9, angle = r.In(-3.14, 3.14); int own = 0;
    if (v.game.breaking) return r.In(-.02, .02) + std::atan2(312 - c.y, 540 - c.x);
    if (!r.Below(12)) return angle;                             // anywhere
    for (int i = 1; i < kBalls; ++i) own += v.balls[i].in && i != 8 && (!mine || ColorOf(i) == mine);
    for (int i = 1; i < kBalls; ++i) {
        if (!v.balls[i].in || (own ? i == 8 || (mine && ColorOf(i) != mine) : i != 8)) continue;
        const Point b = v.balls[i].at;
        for (int k = 0; k < 6; ++k) {
            const double px = kTableX + (k % 3) * 280 - b.x, py = kTableY + (k / 3) * 280 - b.y, l = std::hypot(px, py), gx = b.x - px / l * 18 - c.x, gy = b.y - py / l * 18 - c.y, d = std::hypot(gx, gy);
            const double value = (gx * px + gy * py) / (d * l) - l / 900 - d / 1200; if (value > best) { best = value; angle = std::atan2(gy, gx); }
        }
    }
    return angle + r.In(-.015, .015);
}

// Easy plays like Normal but aims badly. Hard sees what is in the way, tries its shots on a table of its own and takes
// the best one. It isn't perfect either: its hand shakes a little.
enum class Skill { Easy, Normal, Hard };

class Planner {
public:
    static constexpr double kShake = .006;
    struct Plan { double angle = 0, power = .5, sum = 0; int tries = 0; };

    // How good is the easiest shot from c, by eye? 1 is as easy as can be, below 0 there is none.
    static double Look(const State& s, const Game& g, Point c, std::vector<Plan>* plans = nullptr) {
        double best = -1;
        for (int i = 1; i < kBalls; ++i) {
            if (!s.b[i].in || !Wanted(s, g, i)) continue;
            const Point b = At(s, i);
            for (int k = 0; k < 6; ++k) {
                const bool middle = k % 3 == 1, low = k > 2;
                const Point hole = {(k % 3) * 280. + (middle ? 0 : k % 3 ? -6 : 6), low ? 280 + (middle ? 2. : -6.) : (middle ? -2. : 6.)};
                const double px = hole.x - b.x, py = hole.y - b.y, l = std::max(1., std::hypot(px, py));
                const Point ghost = {b.x - px / l * 18, b.y - py / l * 18};
                const double gx = ghost.x - c.x, gy = ghost.y - c.y, d = std::max(1., std::hypot(gx, gy)), cut = (gx * px + gy * py) / (d * l);
                if (cut < .2 || (middle && std::fabs(py) < .45 * l) || !Free(s, c, ghost, i) || !Free(s, b, hole, i)) continue;
                const double value = cut - l / 900 - d / 1200;
                best = std::max(best, value);
                if (!plans) continue;
                const double power = std::clamp(.22 + (d + l / cut) / 1500, .25, .8);
                plans->push_back({std::atan2(gy, gx), power, value});
                plans->push_back({std::atan2(gy, gx), std::min(.95, power * 1.5), value - .01});
            }
        }
        return best;
    }

    void Begin(const View& v, Random& r) {
        m_state = State(); m_game = v.game; m_tuning = v.tuning; m_plans.clear(); m_next = 0;
        for (int i = 0; i < kBalls; ++i) {
            m_state.b[i].in = v.balls[i].in;
            m_state.b[i].at = {i32(std::lround((v.balls[i].at.x - kTableX) * kOne)), i32(std::lround((v.balls[i].at.y - kTableY) * kOne))};
        }
        const Point c = At(m_state, 0);
        if (m_game.breaking) { m_plans.push_back({std::atan2(140 - c.y, 420 - c.x), 1}); m_next = kTries; return; }
        Look(m_state, m_game, c, &m_plans);
        std::sort(m_plans.begin(), m_plans.end(), [](const Plan& a, const Plan& b) { return a.sum > b.sum; });
        if (m_plans.size() > 10) m_plans.resize(10);
        if (m_plans.size() < 4) {                               // nothing easy: at least hit one of ours, perhaps by a cushion
            for (int i = 1; i < kBalls; ++i) if (m_state.b[i].in && Wanted(m_state, m_game, i) && Free(m_state, c, At(m_state, i), i))
                m_plans.push_back({std::atan2(At(m_state, i).y - c.y, At(m_state, i).x - c.x) + r.In(-.03, .03), r.In(.35, .7)});
            for (int i = 0; i < 12; ++i) m_plans.push_back({r.In(-3.14, 3.14), r.In(.4, .8)});
        }
        for (Plan& p : m_plans) p.sum = 0;
    }
    // Tries one shot. True as soon as all are done.
    bool Think() {
        if (m_next >= int(m_plans.size()) * kTries) return true;
        Plan& p = m_plans[size_t(m_next / kTries)];
        p.sum += Try(p.angle + (m_next % kTries - 1) * kShake * .7, p.power); ++p.tries;
        return ++m_next >= int(m_plans.size()) * kTries;
    }
    Plan Best(Random& r) const {
        Plan best = m_plans.front();
        for (const Plan& p : m_plans) if (p.sum > best.sum) best = p;
        best.angle += r.In(-kShake, kShake); best.power = std::clamp(best.power * r.In(.95, 1.05), .1, 1.);
        return best;
    }

private:
    static constexpr int kTries = 3;                            // of each shot: a little to the left, straight, and to the right
    State m_state; Game m_game; Tuning m_tuning; std::vector<Plan> m_plans; int m_next = 0;

    static Point At(const State& s, int i) { return {double(s.b[i].at.x) / kOne, double(s.b[i].at.y) / kOne}; }
    static bool Wanted(const State& s, const Game& g, int i) {
        const int mine = g.color[g.turn];
        const bool own = mine ? Left(s, mine) > 0 : Left(s, 1) + Left(s, 2) > 0;
        return own ? i != 8 && (!mine || ColorOf(i) == mine) : i == 8;
    }
    // Can a ball go from a to b? Not counting the cue ball and `but`.
    static bool Free(const State& s, Point a, Point b, int but) {
        const double dx = b.x - a.x, dy = b.y - a.y, l = std::max(1., std::hypot(dx, dy));
        for (int i = 1; i < kBalls; ++i) {
            if (i == but || !s.b[i].in) continue;
            const Point p = At(s, i); const double along = ((p.x - a.x) * dx + (p.y - a.y) * dy) / l, side = ((p.x - a.x) * dy - (p.y - a.y) * dx) / l;
            if (along > 0 && along < l + 9 && std::fabs(side) < 18) return false;
        }
        return true;
    }
    double Try(double angle, double power) const {              // the game's own table and rules
        Sim sim; sim.table = Table(m_tuning.rollPerMille, m_tuning.powerPerMille, m_tuning.pocketPerMille); sim.s = m_state;
        const double v = double(sim.table.fastest) * (.3 * power + .7 * power * power);
        sim.Hit_({{i32(std::lround(std::cos(angle) * v)), i32(std::lround(std::sin(angle) * v))}, 0}); sim.Run();
        Game g = m_game; Judge(g, m_state, sim);
        if (g.over) return g.winner == m_game.turn ? 100 : -100;
        if (g.foul != Foul::None) return -10;
        return g.turn == m_game.turn ? 10 + 3 * Look(sim.s, g, At(sim.s, 0)) : 0;
    }
};

// One whole turn, a step at a time: puts the cue ball down, turns the aim, pulls back and lets go.
class Player {
public:
    static constexpr int kSteps = 20;                           // to a shot, times `fine`
    explicit Player(uint32_t seed, int fine = 1, Skill skill = Skill::Normal) : m_random(seed), m_skill(skill), kAim(12 * fine), kPullBack(8 * fine) {}
    void Step(IPlay& p) {                                       // call it only when it is this player's turn
        const View& v = p.Now();
        if (v.phase == Phase::Placing) {
            const Point at = Place(v);
            p.MouseMove(at.x, at.y); if (p.Now().placeOk) { p.MouseDown(at.x, at.y); p.MouseUp(at.x, at.y); }
            m_step = 0; m_planning = false; return;
        }
        if (v.phase != Phase::Aiming) { m_step = 0; m_planning = false; return; }
        const Point c = v.balls[0].at;
        if (!m_step) {
            if (m_skill == Skill::Hard) {
                if (!m_planning) { m_planner.Begin(v, m_random); m_planning = true; }
                if (!m_planner.Think()) return;
                m_planning = false;
                const Planner::Plan plan = m_planner.Best(m_random); m_angle = plan.angle; m_power = plan.power;
            } else {
                m_angle = Choose(v, m_random); m_power = v.game.breaking ? 1 : m_random.In(.2, .8);
                if (m_skill == Skill::Easy && !v.game.breaking) m_angle += m_random.In(-.08, .08);
            }
            m_from = v.angle; m_turn = std::remainder(m_angle - m_from, 6.283185307179586);
        }
        ++m_step;
        if (m_step <= kAim) { const double a = m_from + m_turn * m_step / kAim; p.MouseMove(c.x + std::cos(a) * 200, c.y + std::sin(a) * 200); return; }
        const double x = c.x + std::cos(m_angle) * 200, y = c.y + std::sin(m_angle) * 200;
        const double part = std::min(1., double(m_step - kAim) / kPullBack) * m_power * 140, bx = x - std::cos(m_angle) * part, by = y - std::sin(m_angle) * part;
        if (m_step == kAim + 1) p.MouseDown(x, y);
        p.MouseMove(bx, by);
        if (m_step >= kAim + kPullBack) { p.MouseUp(bx, by); m_step = 0; }
    }
private:
    Point Place(const View& v) {
        const auto any = [&] { const double x = m_random.In(kTableX + 9, v.game.breaking ? kLineX : kTableX + 551), y = m_random.In(kTableY + 9, kTableY + 271); return Point{x, y}; };
        Point best = any();
        if (m_skill != Skill::Hard || v.game.breaking) return best;
        State s; for (int i = 1; i < kBalls; ++i) { s.b[i].in = v.balls[i].in; s.b[i].at = {i32((v.balls[i].at.x - kTableX) * kOne), i32((v.balls[i].at.y - kTableY) * kOne)}; }
        double most = -2;                                       // where the next shot is easiest
        for (int k = 0; k < 40; ++k) {
            const Point p = any(); bool free = true;
            for (int i = 1; i < kBalls; ++i) free = free && !(v.balls[i].in && std::hypot(v.balls[i].at.x - p.x, v.balls[i].at.y - p.y) < 20);
            if (const double value = free ? Planner::Look(s, v.game, {p.x - kTableX, p.y - kTableY}) : -2; value > most) { most = value; best = p; }
        }
        return best;
    }
    Random m_random; Skill m_skill; Planner m_planner; bool m_planning = false; int kAim, kPullBack, m_step = 0; double m_from = 0, m_angle = 0, m_turn = 0, m_power = 0;
};
} // namespace pool
