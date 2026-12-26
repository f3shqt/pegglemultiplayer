// The game part of 8-ball pool, see pool_play.h. Two players share one mouse, or one of them plays from another PC.
// The mouse and the picture use doubles. What is played, a Shot, is made of whole numbers, and so is all that follows from it.
#include "pool_play.h"
#include <algorithm>
#include <cmath>
namespace pool {
namespace {
constexpr double kDead = 12;                // so close to the cue ball the mouse no longer turns the aim: a pixel would be 5 degrees or more
constexpr double kPull = 140;               // pixels to pull back for full power. This much room is left on every side of the table
constexpr double kWood = 34;                // around the playing area; a click out there still counts as one on the table
constexpr int kLeastPull = 50;              // thousandths; less cancels
constexpr double kTicks = 100;              // a second
constexpr int kMostTicks = 10;              // in one Advance
constexpr i64 kDir = 1 << 24;               // length of a direction
constexpr i64 kSpare = kOne / 4;            // room around a cue ball that is put down
constexpr size_t kMostHappened = 4096;      // if nobody takes them

double Out(i64 v) { return double(v) / double(kOne); }
Point Screen(i64 x, i64 y) { return {kTableX + Out(x), kTableY + Out(y)}; }
Point Screen(const Vec& v) { return Screen(v.x, v.y); }
i32 Within(i32 v, i32 lo, i32 hi) { return v < lo ? lo : v > hi ? hi : v; }
Tuning Limited(const Tuning& t) { return {Within(t.rollPerMille, 400, 4000), Within(t.powerPerMille, 250, 2000), Within(t.pocketPerMille, 700, 1400)}; }
Table TableOf(const Tuning& t) { return Table(t.rollPerMille, t.powerPerMille, t.pocketPerMille); }
bool Fair(const Vec& v, const Table& t) {   // a speed that the mouse can give, but for rounding
    const i64 x = v.x, y = v.y, most = t.fastest + 2, least = t.fastest / 100;
    if (x > most || x < -most || y > most || y < -most) return false;           // or the squares would not fit
    return Sq(x) + Sq(y) <= Sq(most) && Sq(x) + Sq(y) >= Sq(least);
}

class Play final : public ITable {
public:
    Play() { New(1, 0); }

    void New(uint32_t seed, int whoBreaks) override {
        m_tuning = m_next; m_sim = Sim(); m_sim.table = TableOf(m_tuning); m_sim.s = Rack(seed);        // clear of all pockets, however big
        m_view = View(); FillClock(); m_view.game.turn = whoBreaks == 1; m_view.turnNumber = 1; m_view.tuning = m_tuning;
        m_view.game.inHand = true; m_sim.s.b[0].in = 0;
        m_base = {m_sim.s, m_view.game}; m_basePockets = 0; m_placed = m_struck = m_instead = false;
        m_happened.clear(); m_ticks = 0; m_dir = {kDir, 0};
        for (double& r : m_rolled) r = 0;
        for (Point& h : m_heading) h = {1, 0};
        ShowTable(); StartPlacing();
    }

    void SetTuning(const Tuning& t) override {
        m_next = Limited(t);
        if (m_view.phase != Phase::Rolling) UseTuning();        // while balls roll it waits for the end of the shot
    }
    Tuning GetTuning() const override { return m_next; }

    void SetClock(double seconds, bool decides) override {
        const double s = seconds > 0 ? std::min(seconds, 3600.) : 0;        // also 0 for a NaN
        m_decides = decides; if (s != m_clock) { m_clock = s; FillClock(); }
    }
    void TimeUp() override {
        if (m_view.phase != Phase::Aiming && m_view.phase != Phase::Placing) return;
        const Point cue = m_view.balls[0].at;
        m_view.pulling = false; m_view.power = 0; m_pull = 0; m_view.aimHits = false; m_view.aimBall = -1; m_lineOld = false;
        m_before = m_base; m_sim.s = m_base.balls; TimeOut(m_base.game, m_sim); m_base.balls = m_sim.s;     // as if nothing had been done in this turn
        m_after = m_base; m_length = 0; m_placed = m_struck = false; Arrange(m_sim, m_tuning);
        const Game& g = m_view.game = m_base.game;
        FillClock(); ++m_view.turnNumber; ShowTable();
        Tell(What::Foul, int(g.foul), 0, cue); Tell(What::TurnChanged, g.turn, 0, cue);
        StartPlacing();
    }

    void MouseMove(double x, double y) override {
        if (!std::isfinite(x) || !std::isfinite(y)) return;
        const Point at = {std::clamp(x, -10000., 10000.), std::clamp(y, -10000., 10000.)};
        // MouseDown and MouseUp also come through here. Pressing at the
        // current point must keep the adjusted direction for the pull.
        if (!m_known || at.x != m_mouse.x || at.y != m_mouse.y) m_fine = 0;
        m_mouse = at; m_known = true;
        if (m_watch) return;
        if (m_view.phase == Phase::Placing) PlaceAtMouse();
        else if (m_view.phase == Phase::Aiming) { if (m_view.pulling) Pull(); else Aim(); }
    }
    void MouseDown(double x, double y) override {
        if (!std::isfinite(x) || !std::isfinite(y)) return;
        MouseMove(x, y);
        if (m_watch) return;
        if (m_view.phase == Phase::Placing) {
            if (!OnTable() || !m_view.placeOk) return;
            PutDown();
        } else if (m_view.phase == Phase::Aiming && !m_view.pulling) {
            m_view.pulling = true; m_down = m_mouse; m_pull = 0; m_view.power = 0; m_lineOld = true;
        }
    }
    void MouseUp(double x, double y) override {
        if (!std::isfinite(x) || !std::isfinite(y)) { CancelPull(); return; }
        MouseMove(x, y);
        if (m_watch || m_view.phase != Phase::Aiming || !m_view.pulling) return;
        if (m_pull < kLeastPull) { CancelPull(); return; }
        Shoot();
    }
    void CancelPull() override {
        if (m_watch || !m_view.pulling) return;
        m_view.pulling = false; m_view.power = 0; m_pull = 0; m_lineOld = true;
        if (m_view.phase == Phase::Aiming) Aim();
    }
    void FineAim(int steps) override {
        if (!steps || m_watch || m_view.phase != Phase::Aiming || m_view.pulling) return;
        // Always turn from the initial aim. Opposite steps recover its
        // exact integer direction, even under the game's reduced precision.
        if (!m_fine) { m_baseAngle = m_view.angle; m_baseDir = m_dir; }
        m_fine = (m_fine + steps % 3600) % 3600;
        if (!m_fine) {
            m_view.angle = m_baseAngle; m_dir = m_baseDir; m_lineOld = true;
            return;
        }
        const double angle = m_baseAngle + m_fine * (3.14159265358979323846 / 1800.);
        Turn(std::cos(angle), std::sin(angle));
    }

    void Advance(double seconds) override {
        if (!(seconds > 0)) return;                                         // also not for a NaN
        if (m_view.phase == Phase::Aiming || m_view.phase == Phase::Placing) { RunClock(std::min(seconds, kMostTicks / kTicks)); return; }
        if (m_view.phase != Phase::Rolling) return;
        m_ticks += std::min(seconds * kTicks, double(kMostTicks));
        if (m_ticks > kMostTicks) m_ticks = kMostTicks;
        while (m_ticks >= 1 && m_view.phase == Phase::Rolling) { m_ticks -= 1; Tick(); }
        if (m_view.phase == Phase::Rolling) ShowBetween(); else m_ticks = 0;
    }

    const View& Now() const override { if (m_lineOld) { m_lineOld = false; Line(); } return m_view; }
    std::vector<Happened> TakeHappened() override { std::vector<Happened> h; h.swap(m_happened); return h; }

    // ---- Another player at another PC
    void Watch(bool on) override {
        if (m_watch == on) return;
        CancelPull(); m_watch = on; m_fine = 0;
        m_view.pulling = false; m_view.power = 0; m_pull = 0; m_lineOld = true;
        if (on || !m_known) return;
        if (m_view.phase == Phase::Placing) PlaceAtMouse(); else if (m_view.phase == Phase::Aiming) Aim();
    }
    Pose Posing() const override {
        const bool placing = m_view.phase == Phase::Placing;
        return {placing, m_view.pulling, placing ? m_place : m_sim.s.b[0].at, i32(m_dir.x), i32(m_dir.y), m_pull};
    }
    void Show(const Pose& p) override {
        if (!m_watch || (m_view.phase != Phase::Placing && m_view.phase != Phase::Aiming)) return;
        if (m_base.game.inHand) {
            const Vec at = {Within(p.cue.x, i32(kR), i32(Farthest())), Within(p.cue.y, i32(kR), i32(kH - kR))};
            if (m_view.phase == Phase::Aiming && (p.placing || at.x != m_place.x || at.y != m_place.y)) TakeUp();
            if (m_view.phase == Phase::Placing) PlaceAt(at);
            if (p.placing || (m_view.phase == Phase::Placing && !m_view.placeOk)) return;
            if (m_view.phase == Phase::Placing) PutDown();
        }
        Turn(double(p.dx), double(p.dy));
        m_view.pulling = p.pulling; m_pull = p.pulling ? Within(p.pull, 0, 1000) : 0; m_view.power = m_pull / 1000.; m_lineOld = true;
    }
    bool TakeStroke(Stroke& s) override {
        if (!m_struck) return false;
        m_struck = false; s = m_stroke; return true;
    }
    bool Ready(const Stroke& s, Position& before) const override {
        if ((m_view.phase != Phase::Placing && m_view.phase != Phase::Aiming) || !InLimits(s.tuning) || s.placed != m_base.game.inHand) return false;
        Sim t; Arrange(t, s.tuning);
        if (!Fair(s.v, t.table) || (s.placed && (s.place.x > Farthest() || !t.Fits(0, {s.place.x, s.place.y}, kSpare)))) return false;
        if (s.placed) { t.s.b[0] = Ball(); t.s.b[0].at = s.place; }
        before = {t.s, m_base.game}; before.game.inHand = false; before.game.foul = Foul::None;
        return true;
    }
    bool Strike(const Stroke& s, const Position* instead) override {
        const double share = std::hypot(double(s.v.x), double(s.v.y)) / double(TableOf(Limited(s.tuning)).fastest);     // of the full speed: ShotOf the other way round
        return Hit(s, (std::sqrt(.09 + 2.8 * share) - .3) / 1.4, instead);
    }
    const Position& Before() const override { return m_before; }
    const Position& After() const override { return m_after; }
    int Ticks() const override { return m_length; }
    void EndWith(const Position& p) override { m_after = p; m_instead = true; }

private:
    Sim m_sim;                      // the table
    Position m_base;                // the table since the last shot, and the pockets it had (0: any). All else until the next one
    i32 m_basePockets = 0;          // is worked out from it, so that two PCs get the same table whatever happened in between
    bool m_placed = false;          // the cue ball was put down at m_place since then
    Position m_before, m_after;     // of the shot
    int m_length = 0;               // its ticks
    bool m_instead = false;         // m_after is not our own
    Stroke m_stroke; bool m_struck = false;     // by the mouse, not taken yet
    bool m_watch = false;
    Tuning m_tuning, m_next;
    mutable View m_view;            // Now() adds the aiming line when it is asked for
    mutable bool m_lineOld = false;
    mutable Sim m_look;             // for the aiming line and the picture between two ticks
    std::vector<Happened> m_happened;
    size_t m_told = 0;              // events of this shot that were passed on
    double m_clock = 0; bool m_decides = true;
    double m_ticks = 0;             // time that has not been played yet
    double m_rolled[kBalls] = {};
    Point m_heading[kBalls];
    Point m_mouse, m_down; bool m_known = false;
    Pt m_dir{kDir, 0};              // of the shot
    int m_fine = 0;                 // accumulated tenth-degree steps
    double m_baseAngle = 0;
    Pt m_baseDir{};
    int m_pull = 0;                 // thousandths
    Vec m_place;

    void Tell(What what, int ball, double force, Point at) {
        if (m_happened.size() >= kMostHappened) m_happened.erase(m_happened.begin(), m_happened.begin() + kMostHappened / 2);
        m_happened.push_back({what, ball, std::clamp(force, 0., 1.), at});
    }
    bool OnTable() const {
        const double x = m_mouse.x - kTableX, y = m_mouse.y - kTableY;
        return m_known && x >= -kWood && y >= -kWood && x <= Out(kW) + kWood && y <= Out(kH) + kWood;
    }

    void Arrange(Sim& t, const Tuning& tuning) const {          // the table since the last shot, with this tuning
        t.table = TableOf(tuning); t.s = m_base.balls;
        if (tuning.pocketPerMille == m_basePockets) return;
        for (int i = 0; i < kBalls; ++i) {                      // other pockets can be in the way of a ball that lies near one
            Ball& b = t.s.b[i]; const Pt at = {b.at.x, b.at.y};
            if (!b.in || t.Fits(i, at)) continue;
            const Pt to = t.Nearest(i, at, kSpare); b.at = {i32(to.x), i32(to.y)};
        }
    }
    void FillClock() { m_view.timeLeft = m_clock > 0 ? m_clock : -1; }
    void RunClock(double seconds) {
        if (m_clock <= 0) return;
        m_view.timeLeft -= seconds;
        if (m_view.timeLeft < 1e-6) { m_view.timeLeft = 0; if (m_decides) TimeUp(); }
    }

    void UseTuning() {
        if (m_tuning == m_next) return;
        m_tuning = m_view.tuning = m_next; Arrange(m_sim, m_tuning);
        if (m_placed) {
            const Pt to = m_sim.Nearest(0, {m_place.x, m_place.y}, kSpare); m_place = {i32(to.x), i32(to.y)};
            if (to.x > Farthest() || !m_sim.Fits(0, to, kSpare)) { TakeUp(); return; }
            m_sim.s.b[0] = Ball(); m_sim.s.b[0].at = m_place;
        }
        ShowTable();
        if (m_view.phase == Phase::Placing) PlaceAt(m_place);
        m_lineOld = m_view.phase == Phase::Aiming;
    }

    void ShowBall(const State& s, int i, double part) {
        const Ball& b = s.b[i]; BallView& v = m_view.balls[i];
        v.in = b.in != 0; if (b.in) v.at = Screen(b.at);
        v.rolled = m_rolled[i] + part; v.heading = m_heading[i];
    }
    void ShowTable() { for (int i = 0; i < kBalls; ++i) ShowBall(m_sim.s, i, 0); }
    // The next tick has a part of its time behind it. The same simulation plays that part, so what is
    // seen is what will be: no delay, and no ball drawn through another one.
    void ShowBetween() {
        m_look.table = m_sim.table; m_look.s = m_sim.s; m_look.events.clear();
        const i64 part = std::clamp(i64(m_ticks * double(kOne)), i64(0), kOne);
        if (part) m_look.Move(part);
        for (int i = 0; i < kBalls; ++i) ShowBall(m_look.s, i, Spin(m_sim.s.b[i]) * Out(part));
    }
    static double Spin(const Ball& b) { return b.in ? std::hypot(Out(b.spin.x), Out(b.spin.y)) : 0; }
    void Head() {
        for (int i = 0; i < kBalls; ++i) if (const double r = Spin(m_sim.s.b[i]); r > 0) m_heading[i] = {Out(m_sim.s.b[i].spin.x) / r, Out(m_sim.s.b[i].spin.y) / r};
    }

    // ---- Putting the cue ball down
    i64 Farthest() const { return m_view.game.breaking ? kW / 4 : kW - kR - kSpare; }       // for the break: behind the line
    void PlaceAt(Vec at) {
        m_place = at; m_view.placeOk = at.x <= Farthest() && m_sim.Fits(0, {at.x, at.y}, kSpare);
        m_view.balls[0].in = true; m_view.balls[0].at = Screen(at);
    }
    void PlaceAtMouse() {
        if (!OnTable()) return;                                 // it stays where it was
        const double edge = Out(kR + kSpare);
        const double x = std::clamp(m_mouse.x - kTableX, edge, Out(Farthest())), y = std::clamp(m_mouse.y - kTableY, edge, Out(kH) - edge);
        PlaceAt({i32(std::lround(x * double(kOne))), i32(std::lround(y * double(kOne)))});
    }
    void StartPlacing() {
        m_view.phase = Phase::Placing;
        const Pt at = m_sim.Nearest(0, {kW / 4, kH / 2}, kSpare);
        PlaceAt({i32(at.x), i32(at.y)}); if (!m_watch) PlaceAtMouse();
    }
    void PutDown() {
        m_placed = true; m_view.game.inHand = false; m_sim.s.b[0] = Ball(); m_sim.s.b[0].at = m_place;
        StartAiming(true);
    }
    void TakeUp() {                                             // again in the hand of the one who put it down
        m_placed = false; m_view.game.inHand = true; m_sim.s.b[0] = Ball(); m_sim.s.b[0].in = 0;
        m_view.pulling = false; m_view.power = 0; m_pull = 0; m_view.phase = Phase::Placing;
        ShowTable(); PlaceAt(m_place);
    }
    void Begin() {                                              // a turn, or the end
        const Game& g = m_view.game;
        if (g.over) { m_view.phase = Phase::Over; ShowTable(); }
        else if (g.inHand) { ShowTable(); StartPlacing(); }
        else StartAiming(false);
    }

    // ---- Aiming
    void StartAiming(bool placed) {
        m_fine = 0;
        m_view.phase = Phase::Aiming; m_view.pulling = false; m_view.power = 0; m_view.placeOk = false; m_pull = 0;
        if (placed) {                                           // the mouse is on the ball: begin toward the far half of the table
            const Vec at = m_sim.s.b[0].at; Turn(Out((at.x < kW / 2 ? kW * 3 / 4 : kW / 4) - at.x), Out(kH / 2 - at.y));
        }
        ShowTable(); Aim();
    }
    void Turn(double dx, double dy) {
        const double d = std::hypot(dx, dy); if (d < 1e-6) return;
        m_dir = {i64(std::llround(dx / d * double(kDir))), i64(std::llround(dy / d * double(kDir)))};
        m_view.angle = std::atan2(dy, dx); m_lineOld = true;
    }
    void Aim() {
        if (m_fine) return;
        const Point cue = Screen(m_sim.s.b[0].at); const double dx = m_mouse.x - cue.x, dy = m_mouse.y - cue.y;
        if (m_known && !m_watch && std::hypot(dx, dy) >= kDead) Turn(dx, dy);
        m_lineOld = true;
    }
    void Pull() {
        const double back = ((m_down.x - m_mouse.x) * double(m_dir.x) + (m_down.y - m_mouse.y) * double(m_dir.y)) / double(kDir);
        const int pull = int(std::lround(std::clamp(back / kPull, 0., 1.) * 1000));
        if (pull != m_pull) { m_pull = pull; m_view.power = pull / 1000.; m_lineOld = true; }
    }
    // Half the way back is a third of the speed, so that soft shots have most of the way to themselves.
    Shot ShotOf(int pull, i64 fastest) const {
        const i64 speed = fastest * (300 * 1000 * i64(pull) + 700 * i64(pull) * pull) / 1000000000;
        auto part = [&](i64 d) { const i64 v = d * speed; return i32((v + (v < 0 ? -kDir / 2 : kDir / 2)) / kDir); };
        return {{part(m_dir.x), part(m_dir.y)}, 0};
    }
    // Asks the simulation itself what the ball meets first.
    bool Look(const Shot& shot) const {
        m_look.s = m_sim.s; m_look.Hit_(shot);
        while (m_look.events.empty() && !m_look.Still() && m_look.tick < kMaxTicks) m_look.Tick();
        return !m_look.events.empty();
    }
    // m_look goes on after the first contact, until the cue ball has gone that far, meets something else or stops. It can
    // roll on, or leave in a bend: so the end of the line is a place where the ball will really be.
    Point CueAfter(Vec at, double len) const {
        size_t seen = 1;
        for (int n = 0; n < 400; ++n) {
            bool met = false; Vec to = m_look.s.b[0].at;
            for (; seen < m_look.events.size() && !met; ++seen) if (m_look.events[seen].a == 0) { met = true; to = m_look.events[seen].at; }
            const double dx = Out(i64(to.x) - at.x), dy = Out(i64(to.y) - at.y), d = std::hypot(dx, dy);
            if (d >= len) return {kTableX + Out(at.x) + dx / d * len, kTableY + Out(at.y) + dy / d * len};
            len -= d; at = to;
            if (met || !(m_look.s.b[0].v.x || m_look.s.b[0].v.y || m_look.s.b[0].spin.x || m_look.s.b[0].spin.y)) break;
            m_look.Tick();
        }
        return Screen(at);
    }
    void Line() const {
        View& v = m_view; v.aimHits = false; v.aimBall = -1;
        if (v.phase != Phase::Aiming) return;
        m_look.table = m_sim.table;
        if (m_pull < kLeastPull || !Look(ShotOf(m_pull, m_sim.table.fastest))) {     // no power yet, or too soft to get there: only the way
            m_look.table.fastest = kMaxSpeed; m_look.table.roll = 1;
            if (!Look(ShotOf(1000, kMaxSpeed))) { v.aimEnd = v.balls[0].at; return; }
        }
        const Event& e = m_look.events.front(); v.aimEnd = Screen(e.at);
        if (e.kind != Hit::Ball) return;
        v.aimHits = true; v.aimBall = e.b;
        // The other ball leaves along the line between the centers, slower the thinner the hit.
        const double dx = Out(i64(e.by.x) - e.at.x), dy = Out(i64(e.by.y) - e.at.y), d = std::hypot(dx, dy);
        const double full = std::clamp((dx * double(m_dir.x) + dy * double(m_dir.y)) / (d * double(kDir)), 0., 1.), len = 20 + 50 * full;
        const double x = Out(e.by.x), y = Out(e.by.y);
        double t = len;                                         // not beyond the cushions
        if (dx) t = std::min(t, ((dx > 0 ? Out(kW) : 0) - x) * d / dx);
        if (dy) t = std::min(t, ((dy > 0 ? Out(kH) : 0) - y) * d / dy);
        t = std::max(t, 0.); v.aimBallTo = {kTableX + x + dx / d * t, kTableY + y + dy / d * t};
        v.aimCueTo = CueAfter(e.at, 70 * std::sqrt(1 - full * full) + 10);
    }

    // ---- The shot
    void Shoot() {
        const Stroke s = {m_placed, m_place, ShotOf(m_pull, m_sim.table.fastest).v, m_tuning};
        if (!Hit(s, m_view.power)) { CancelPull(); return; }
        m_stroke = s; m_struck = true;
    }
    bool Hit(const Stroke& s, double force, const Position* instead = nullptr) {
        Position before;
        if (!Ready(s, before)) return false;
        if (instead) {
            if (!Legal(*instead, s.tuning) || instead->game.over || instead->game.inHand) return false;
            before = *instead;
        }
        m_before = before; m_tuning = m_view.tuning = s.tuning; m_sim.table = TableOf(m_tuning); m_sim.s = before.balls;
        m_view.game = before.game; m_view.pulling = false; m_view.power = 0; m_view.placeOk = false; m_pull = 0; m_lineOld = false;
        m_view.aimHits = false; m_view.aimBall = -1; Turn(double(s.v.x), double(s.v.y)); m_lineOld = false;
        ShowTable(); m_sim.Hit_({s.v, 0}); Head(); m_told = 0; m_ticks = 0; m_placed = m_instead = false;
        m_view.phase = Phase::Rolling;
        // The end of it, at once: a few milliseconds.
        m_look.table = m_sim.table; m_look.s = before.balls; m_look.Hit_({s.v, 0});
        do Step(m_look); while (!m_look.Still());
        m_after.game = before.game; m_length = m_look.tick; Judge(m_after.game, before.balls, m_look); m_after.balls = m_look.s;
        Tell(What::Shot, 0, force, m_view.balls[0].at);
        return true;
    }
    static void Step(Sim& t) {
        t.Tick();
        if (t.tick >= kMaxTicks) for (Ball& b : t.s.b) b.v = b.spin = b.rest = {};
    }
    void Tick() {
        for (int i = 0; i < kBalls; ++i) m_rolled[i] += Spin(m_sim.s.b[i]);
        Step(m_sim); Head();
        for (; m_told < m_sim.events.size(); ++m_told) TellEvent(m_sim.events[m_told]);
        if (m_sim.Still()) End();
    }
    void TellEvent(const Event& e) {
        const double force = double(e.force) / double(kMaxSpeed);
        switch (e.kind) {
        case Hit::Ball: Tell(What::BallHit, e.b, force, Screen((i64(e.at.x) + e.by.x) / 2, (i64(e.at.y) + e.by.y) / 2)); break;
        case Hit::Cushion: case Hit::Jaw: Tell(What::Cushion, e.a, force, Screen(e.by)); break;
        case Hit::Pocket:
            Tell(e.a ? What::Potted : What::CuePotted, e.a, force, Screen(e.by));
            if (e.a) m_view.potted.push_back(e.a);
        }
    }
    void Sort() {                                               // the potted balls, if the table has become another one
        std::vector<int>& p = m_view.potted; const State& t = m_sim.s;
        p.erase(std::remove_if(p.begin(), p.end(), [&](int i) { return t.b[i].in != 0; }), p.end());
        for (int i = 1; i < kBalls; ++i) if (!t.b[i].in && std::find(p.begin(), p.end(), i) == p.end()) p.push_back(i);
    }
    void End() {
        Game& g = m_view.game; const Game was = g;
        const Point cue = m_sim.s.b[0].in ? Screen(m_sim.s.b[0].at) : m_view.balls[0].at;
        const bool eightGone = !m_sim.s.b[8].in;
        Judge(g, m_before.balls, m_sim);
        if (m_instead) { g = m_after.game; m_sim.s = m_after.balls; m_instead = false; }
        m_base = {m_sim.s, g}; m_basePockets = m_tuning.pocketPerMille;
        Sort(); ShowTable();
        if (g.foul != Foul::None) Tell(What::Foul, int(g.foul), 0, cue);
        if (eightGone && m_sim.s.b[8].in) Tell(What::EightBack, 8, 0, Screen(m_sim.s.b[8].at));
        if (g.color[0] != was.color[0]) Tell(What::ColorsChosen, g.color[was.turn], 0, cue);
        if (!g.over && g.turn != was.turn) { ++m_view.turnNumber; Tell(What::TurnChanged, g.turn, 0, cue); }
        m_view.phase = g.over ? Phase::Over : Phase::Placing;       // so that a waiting tuning does not aim yet
        UseTuning(); FillClock();
        if (g.over) Tell(What::GameOver, g.winner, 0, cue);
        Begin();
    }
};
} // namespace

std::unique_ptr<IPlay> CreatePlay() { return std::make_unique<Play>(); }
std::unique_ptr<ITable> CreateTable() { return std::make_unique<Play>(); }

u64 HashOf(const Position& p) {
    u64 h = 1469598103934665603ull;
    const auto add = [&](u64 v, int bytes) { for (int k = 0; k < bytes; ++k) h = (h ^ (v >> (8 * k) & 255)) * 1099511628211ull; };
    for (const Ball& b : p.balls.b) { add(b.in, 1); if (b.in) { add(uint32_t(b.at.x), 4); add(uint32_t(b.at.y), 4); } }
    const Game& g = p.game;
    for (const int v : {g.turn, g.color[0], g.color[1], int(g.breaking), int(g.inHand), int(g.over), g.winner + 1, int(g.foul)}) add(u64(v), 1);
    return h;
}

bool InLimits(const Tuning& t) { return Limited(t) == t; }

bool Legal(const Position& p, const Tuning& t) {
    const Game& g = p.game; const int a = g.color[0], b = g.color[1];
    if (!InLimits(t) || g.turn < 0 || g.turn > 1 || int(g.foul) > kLastFoul || !((!a && !b) || (a >= 1 && a <= 2 && b == 3 - a))) return false;
    if (g.over ? g.inHand || (g.winner != 0 && g.winner != 1) || p.balls.b[8].in : g.winner != -1 || !p.balls.b[8].in || (p.balls.b[0].in != 0) == g.inHand) return false;
    if (g.breaking && (a || g.over || (p.balls.b[0].in && p.balls.b[0].at.x > kW / 4))) return false;
    Sim s; s.table = TableOf(t); s.s = p.balls;
    for (int i = 0; i < kBalls; ++i) if (s.s.b[i].in && !s.Fits(i, {s.s.b[i].at.x, s.s.b[i].at.y})) return false;
    return true;
}
} // namespace pool
