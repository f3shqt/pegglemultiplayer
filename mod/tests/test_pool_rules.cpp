// The rules of 8-ball pool (pool_rules.h): each case is a table, what happened in the shot, and the verdict.
#include "pool_test.h"
#include <initializer_list>

constexpr int kO = 1, kB = 2;                                   // orange 1-7, blue 9-15
struct Case {
    Game g; Sim sim; State before;
    // left: the balls on the table. color: of player 0, who shoots.
    Case(std::initializer_list<int> left, int color, bool breaking = false) {
        sim.s = Rack(5); for (int i = 1; i < kBalls; ++i) sim.s.b[i].in = 0;
        for (int i : left) sim.s.b[i].in = 1;
        g.breaking = breaking; g.color[0] = color; g.color[1] = color ? 3 - color : 0; before = sim.s;
    }
    Case& Hits(int b) { sim.events.push_back({0, Hit::Ball, 0, uint8_t(b), 0, before.b[0].at, before.b[b].at}); return *this; }
    Case& Kisses(int a, int b) { sim.events.push_back({0, Hit::Ball, uint8_t(a), uint8_t(b), 0, before.b[a].at, before.b[b].at}); return *this; }
    Case& Cushion(int a, int side = 0, Vec at = {}) { sim.events.push_back({0, Hit::Cushion, uint8_t(a), uint8_t(side), 0, at, {}}); return *this; }
    Case& Jaw(int a, int jaw, Vec at) { sim.events.push_back({0, Hit::Jaw, uint8_t(a), uint8_t(jaw), 0, at, {}}); return *this; }
    Case& Meets(int a, int b, Vec at, Vec by) { sim.events.push_back({0, Hit::Ball, uint8_t(a), uint8_t(b), 0, at, by}); return *this; }
    Case& Lies(int b, Vec at) { sim.s.b[b].at = before.b[b].at = at; return *this; }
    Case& Pots(int a) { sim.events.push_back({0, Hit::Pocket, uint8_t(a), 0, 0, {}, {}}); sim.s.b[a] = Ball(); sim.s.b[a].in = 0; return *this; }
    // turn: who shoots next
    bool Next(Foul f, int turn) { Judge(g, before, sim); return !g.over && g.winner == -1 && g.foul == f && g.turn == turn && g.inHand == (f != Foul::None) && bool(sim.s.b[0].in) == (f == Foul::None); }
    bool Won(int who, Foul f = Foul::None) { Judge(g, before, sim); return g.over && g.winner == who && g.foul == f && !g.inHand; }
    bool Colors(int zero) { return g.color[0] == zero && g.color[1] == (zero ? 3 - zero : 0); }
};
#define ALL 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15

static void TestBreak() {
    { Case c({ALL}, 0, true); CHECK(c.Hits(1).Cushion(1).Cushion(2).Cushion(3).Cushion(4).Next(Foul::None, 1)); CHECK(!c.g.breaking && c.Colors(0)); }
    { Case c({ALL}, 0, true); CHECK(c.Hits(1).Pots(3).Next(Foul::None, 0)); CHECK(c.Colors(0)); }           // goes on, still open
    { Case c({ALL}, 0, true); CHECK(c.Hits(1).Pots(3).Pots(12).Next(Foul::None, 0)); CHECK(c.Colors(0)); }
    { Case c({ALL}, 0, true); CHECK(c.Hits(1).Pots(3).Pots(0).Next(Foul::CueBall, 1)); CHECK(c.Colors(0) && !c.g.breaking && !c.sim.s.b[3].in); }
    { Case c({ALL}, 0, true); CHECK(c.Hits(8).Cushion(1).Cushion(2).Cushion(3).Cushion(4).Next(Foul::None, 1)); }                                       // any ball first is fine
    { Case c({ALL}, 0, true); CHECK(c.Hits(1).Pots(8).Next(Foul::None, 0)); CHECK(c.sim.s.b[8].in && c.Colors(0)); }
    { Case c({ALL}, 0, true); CHECK(c.Hits(1).Pots(8).Pots(0).Next(Foul::CueBall, 1)); CHECK(c.sim.s.b[8].in); }
    { Case c({ALL}, 0, true); CHECK(c.Cushion(0).Next(Foul::NothingHit, 1)); CHECK(c.g.breaking); }         // the other one breaks
    { Case c({ALL}, 0, true); CHECK(c.Pots(0).Next(Foul::CueBall, 1)); CHECK(c.g.breaking); }
    { Case c({ALL}, 0, true); c.g.turn = 1; CHECK(c.Hits(1).Cushion(1).Cushion(2).Cushion(3).Cushion(4).Next(Foul::None, 0)); }
}
static void TestOpen() {
    { Case c({ALL}, 0); CHECK(c.Hits(1).Cushion(0).Next(Foul::None, 1)); CHECK(c.Colors(0)); }
    { Case c({ALL}, 0); CHECK(c.Hits(1).Pots(2).Next(Foul::None, 0)); CHECK(c.Colors(kO)); }
    { Case c({ALL}, 0); CHECK(c.Hits(1).Pots(9).Next(Foul::None, 0)); CHECK(c.Colors(kB)); }                 // what falls decides, not what is hit
    { Case c({ALL}, 0); CHECK(c.Hits(1).Pots(9).Pots(2).Next(Foul::None, 0)); CHECK(c.Colors(kB)); }        // both: the first one
    { Case c({ALL}, 0); CHECK(c.Hits(1).Pots(2).Pots(9).Next(Foul::None, 0)); CHECK(c.Colors(kO)); }
    { Case c({ALL}, 0); CHECK(c.Hits(1).Pots(2).Pots(0).Next(Foul::CueBall, 1)); CHECK(c.Colors(0)); }      // a foul decides nothing
    { Case c({ALL}, 0); CHECK(c.Hits(8).Next(Foul::WrongBall, 1)); }
    { Case c({ALL}, 0); CHECK(c.Hits(8).Pots(2).Next(Foul::WrongBall, 1)); CHECK(c.Colors(0)); }
    { Case c({ALL}, 0); CHECK(c.Next(Foul::NothingHit, 1)); }
    { Case c({ALL}, 0); CHECK(c.Hits(1).Pots(8).Won(1)); }
    { Case c({ALL}, 0); c.g.turn = 1; CHECK(c.Hits(1).Pots(2).Next(Foul::None, 1)); CHECK(c.Colors(kB)); }
    { Case c({8}, 0); CHECK(c.Hits(8).Cushion(0).Next(Foul::None, 1)); }                                               // all gone by fouls: the eight is for both
    { Case c({8}, 0); CHECK(c.Hits(8).Pots(8).Won(0)); }
    { Case c({8, 9}, 0); CHECK(c.Hits(9).Pots(9).Next(Foul::None, 0)); CHECK(c.Colors(kB)); }               // only one color left
}
static void TestColors() {
    { Case c({ALL}, kO); CHECK(c.Hits(1).Cushion(0).Next(Foul::None, 1)); }
    { Case c({ALL}, kO); CHECK(c.Hits(1).Pots(4).Next(Foul::None, 0)); }
    { Case c({ALL}, kO); CHECK(c.Hits(1).Kisses(1, 9).Pots(9).Next(Foul::None, 1)); }                       // only the other's
    { Case c({ALL}, kO); CHECK(c.Hits(1).Pots(9).Pots(4).Next(Foul::None, 0)); CHECK(c.Colors(kO)); }
    { Case c({ALL}, kO); CHECK(c.Hits(9).Next(Foul::WrongBall, 1)); }
    { Case c({ALL}, kO); CHECK(c.Hits(9).Pots(4).Next(Foul::WrongBall, 1)); CHECK(!c.sim.s.b[4].in); }      // stays potted, turn over
    { Case c({ALL}, kO); CHECK(c.Hits(9).Hits(1).Next(Foul::WrongBall, 1)); }                               // the first one counts
    { Case c({ALL}, kO); CHECK(c.Hits(1).Hits(9).Cushion(0).Next(Foul::None, 1)); }
    { Case c({ALL}, kO); CHECK(c.Hits(8).Next(Foul::WrongBall, 1)); }
    { Case c({ALL}, kO); CHECK(c.Hits(1).Pots(4).Pots(0).Next(Foul::CueBall, 1)); }
    { Case c({ALL}, kO); CHECK(c.Hits(9).Pots(0).Next(Foul::CueBall, 1)); }                                 // two fouls at once
    { Case c({ALL}, kO); CHECK(c.Cushion(0).Next(Foul::NothingHit, 1)); }
    { Case c({ALL}, kO); CHECK(c.Hits(1).Pots(8).Won(1)); }
    { Case c({ALL}, kO); c.g.turn = 1; CHECK(c.Hits(9).Pots(9).Next(Foul::None, 1)); }
    { Case c({ALL}, kO); c.g.turn = 1; CHECK(c.Hits(1).Next(Foul::WrongBall, 0)); }
}
static void TestEight() {
    { Case c({8, 9, 10}, kO); CHECK(c.Hits(8).Pots(8).Won(0)); }
    { Case c({8, 9, 10}, kO); CHECK(c.Hits(8).Cushion(0).Next(Foul::None, 1)); }
    { Case c({8, 9, 10}, kO); CHECK(c.Hits(8).Pots(8).Pots(0).Won(1, Foul::CueBall)); }
    { Case c({8, 9, 10}, kO); CHECK(c.Hits(8).Pots(0).Pots(8).Won(1, Foul::CueBall)); }
    { Case c({8, 9, 10}, kO); CHECK(c.Hits(8).Pots(0).Next(Foul::CueBall, 1)); }
    { Case c({8, 9, 10}, kO); CHECK(c.Hits(9).Next(Foul::WrongBall, 1)); }
    { Case c({8, 9, 10}, kO); CHECK(c.Hits(9).Pots(8).Won(1, Foul::WrongBall)); }
    { Case c({8, 9, 10}, kO); CHECK(c.Hits(8).Pots(9).Next(Foul::None, 1)); }
    { Case c({8, 9, 10}, kO); CHECK(c.Hits(8).Pots(9).Pots(8).Won(0)); }
    { Case c({7, 8, 9}, kO); CHECK(c.Hits(7).Pots(7).Next(Foul::None, 0)); }                                // now the eight is next
    { Case c({7, 8, 9}, kO); CHECK(c.Hits(7).Pots(7).Pots(8).Won(1)); }                                     // last one and the eight together
    { Case c({7, 8, 9}, kO); CHECK(c.Hits(7).Pots(8).Pots(7).Won(1)); }
    { Case c({7, 8}, kO); c.g.turn = 1; CHECK(c.Hits(8).Pots(8).Won(1)); }                                  // player 1 has none left
    { Case c({7, 8}, kO); c.g.turn = 1; CHECK(c.Hits(7).Next(Foul::WrongBall, 0)); }
}
static void TestLegalBreak() {
    { Case c({ALL}, 0, true); CHECK(c.Hits(1).Cushion(1).Cushion(5).Cushion(9).Cushion(8).Next(Foul::None, 1)); CHECK(!c.g.breaking); }              // four: the eight counts
    { Case c({ALL}, 0, true); CHECK(c.Hits(1).Cushion(1).Cushion(5).Cushion(9).Next(Foul::Break, 1)); CHECK(!c.g.breaking && c.Colors(0)); }         // three. The other one plays on, he doesn't break
    { Case c({ALL}, 0, true); CHECK(c.Hits(1).Cushion(1).Cushion(5).Cushion(9).Cushion(0).Next(Foul::Break, 1)); }                                    // the cue ball doesn't count
    { Case c({ALL}, 0, true); CHECK(c.Hits(1).Cushion(1).Cushion(1, 2).Cushion(1, 1).Cushion(5).Cushion(9).Next(Foul::Break, 1)); }                   // one ball at three cushions is one ball
    { Case c({ALL}, 0, true); CHECK(c.Hits(1).Pots(3).Next(Foul::None, 0)); }                                                                        // a pot is enough
    { Case c({ALL}, 0, true); CHECK(c.Hits(1).Pots(8).Next(Foul::None, 0)); }
    { Case c({ALL}, 0, true); CHECK(c.Hits(1).Cushion(1).Pots(0).Next(Foul::CueBall, 1)); CHECK(!c.g.breaking); }
    { Case c({ALL}, 0, true); CHECK(c.Cushion(0).Next(Foul::NothingHit, 1)); CHECK(c.g.breaking); }
    { Case c({ALL}, 0); CHECK(c.Hits(1).Cushion(1).Next(Foul::None, 1)); }                                                                            // only in the break
    // A full break is nearly always enough, a soft one never
    int good = 0, soft = 0;
    for (int k = 0; k < 400; ++k) for (int half = 0; half < 2; ++half) {
        Sim s; s.s = Rack(k); const State before = s.s; Game g; s.Hit_({{i32(half ? kMaxSpeed / 6 : kMaxSpeed), 0}, 0}); s.Run(); Judge(g, before, s);
        (half ? soft : good) += g.foul == Foul::None; if (half) CHECK(g.foul == Foul::Break || g.foul == Foul::None);
    }
    std::printf("legal breaks out of 400: %d with full power, %d very soft\n", good, soft); CHECK(good > 360 && soft < 40);
}
static Vec Px(double x, double y) { return {i32(x * 65536), i32(y * 65536)}; }
static void TestCushion() {
    { Case c({ALL}, kO); CHECK(c.Hits(1).Next(Foul::NoCushion, 1)); }                                       // rolls up to a ball and stops
    { Case c({ALL}, kO); CHECK(c.Hits(1).Kisses(1, 9).Hits(9).Next(Foul::NoCushion, 1)); }
    { Case c({ALL}, kO); CHECK(c.Cushion(0).Hits(1).Next(Foul::NoCushion, 1)); }                            // a cushion before the ball isn't enough
    { Case c({ALL}, kO); CHECK(c.Cushion(0).Hits(1).Cushion(0).Next(Foul::None, 1)); }
    for (int b : {0, 1, 9, 8}) { Case c({ALL}, kO); CHECK(c.Hits(1).Cushion(b).Next(Foul::None, 1)); }      // any ball does
    { Case c({ALL}, kO); CHECK(c.Hits(1).Jaw(1, 3, Px(530, 9)).Next(Foul::None, 1)); }                      // so does the rounded end
    { Case c({ALL}, kO); CHECK(c.Hits(1).Pots(4).Next(Foul::None, 0)); }                                    // or a pot
    { Case c({ALL}, kO); CHECK(c.Hits(1).Pots(9).Next(Foul::None, 1)); }
    { Case c({ALL}, kO); CHECK(c.Hits(9).Next(Foul::WrongBall, 1)); }                                       // the older fouls are told first
    { Case c({ALL}, 0); CHECK(c.Hits(1).Next(Foul::NoCushion, 1)); CHECK(c.Colors(0)); }
    { Case c({ALL}, 0, true); CHECK(c.Hits(1).Next(kBreakBalls ? Foul::Break : Foul::NoCushion, 1)); CHECK(!c.g.breaking); }
    { Case c({ALL}, 0, true); CHECK(c.Hits(1).Pots(8).Next(Foul::None, 0)); }
    { Case c({8, 9, 10}, kO); CHECK(c.Hits(8).Next(Foul::NoCushion, 1)); }
    { Case c({8, 9, 10}, kO); CHECK(c.Hits(8).Pots(8).Won(0)); }
    // Ball 1 lies at the upper left cushion, or 0.4 px from it
    for (double y : {9., 9.4}) {
        const Vec at = Px(150, y);
        { Case c({ALL}, kO); CHECK(c.Lies(1, at).Hits(1).Cushion(1, 0, at).Next(Foul::NoCushion, 1)); }                                     // only pressed against it
        { Case c({ALL}, kO); CHECK(c.Lies(1, at).Hits(1).Cushion(1, 0, at).Hits(1).Cushion(1, 0, at).Next(Foul::NoCushion, 1)); }
        { Case c({ALL}, kO); CHECK(c.Lies(1, at).Hits(1).Cushion(1, 0, Px(200, 9)).Next(Foul::NoCushion, 1)); }                             // along it
        { Case c({ALL}, kO); CHECK(c.Lies(1, at).Hits(1).Jaw(1, 0, Px(24, 8.6)).Next(Foul::NoCushion, 1)); }                                // to its end
        { Case c({ALL}, kO); CHECK(c.Lies(1, at).Hits(1).Cushion(1, 0, Px(400, 9)).Next(Foul::None, 1)); }                                  // another one: beyond the middle pocket
        { Case c({ALL}, kO); CHECK(c.Lies(1, at).Hits(1).Cushion(1, 2, Px(9, 100)).Next(Foul::None, 1)); }
        { Case c({ALL}, kO); CHECK(c.Lies(1, at).Hits(1).Cushion(1, 1, Px(150, 271)).Next(Foul::None, 1)); }
        { Case c({ALL}, kO); CHECK(c.Lies(1, at).Hits(1).Meets(1, 9, Px(150, 60), Px(150, 78)).Cushion(1, 0, at).Next(Foul::None, 1)); }    // away and back
        { Case c({ALL}, kO); CHECK(c.Lies(1, at).Hits(1).Cushion(0, 0, at).Next(Foul::None, 1)); }                                          // another ball
    }
    { Case c({ALL}, kO); CHECK(c.Lies(1, Px(150, 10)).Hits(1).Cushion(1, 0, Px(150, 9)).Next(Foul::None, 1)); }                             // a pixel away is not at it
    { Case c({ALL}, kO); CHECK(c.Lies(0, Px(150, 9)).Meets(0, 1, Px(200, 50), Px(200, 68)).Cushion(0, 0, Px(150, 9)).Next(Foul::None, 1)); }   // the cue ball left its cushion
}
// Real shots at balls that lie at a cushion, against a witness who watches the distances tick by tick.
static void TestCushionReal() {
    Random r(31); int counts[2] = {}, unclear = 0;
    for (int k = 0; k < 6000; ++k) {
        Sim s; for (Ball& b : s.s.b) b.in = 0;
        s.table = Table(1000, 1000, 700 + i32(r.Below(701)));
        for (int i = 0; i < 5; ++i) {                                                                       // most at a cushion
            Pt p{i64(r.Below(560 * 65536)), i64(r.Below(280 * 65536))}; const i64 in = kR + r.Below(3) * 16;
            switch (r.Below(6)) { case 0: case 1: p.y = in; break; case 2: p.y = kH - in; break; case 3: p.x = in; break; case 4: p.x = kW - in; break; default:; }
            if (s.Fits(i, p)) { s.s.b[i] = Ball(); s.s.b[i].at = {i32(p.x), i32(p.y)}; }
        }
        const int aim = 1 + int(r.Below(4)); if (!s.s.b[0].in || !s.s.b[aim].in) continue;
        const double dx = s.s.b[aim].at.x - s.s.b[0].at.x, dy = s.s.b[aim].at.y - s.s.b[0].at.y, d = std::hypot(dx, dy), v = r.In(.3, r.Below(2) ? 3 : 12) * 65536, off = r.In(-.02, .02);
        const State before = s.s; s.Hit_({{i32((dx / d - dy / d * off) * v), i32((dy / d + dx / d * off) * v)}, 0});
        double far[kBalls][6] = {}; bool home[kBalls][6] = {}; bool contact = false, pot = false, yes = false, maybe = false; size_t seen = 0;
        for (int i = 0; i < 5; ++i) for (int c = 0; c < 6; ++c) home[i][c] = before.b[i].in && Gap(s.table, c, before.b[i].at) <= kOne / 2;
        while (!s.Still() && s.tick < kMaxTicks) {
            s.Tick();
            for (; seen < s.events.size(); ++seen) {
                const Event& e = s.events[seen]; if (e.kind == Hit::Ball && e.a == 0) contact = true;
                if (e.kind == Hit::Pocket) pot = true;
                if (!contact || (e.kind != Hit::Cushion && e.kind != Hit::Jaw)) continue;
                int c = -1; for (int q = 0; q < 6; ++q) if (std::abs(double(Gap(s.table, q, e.at))) < 64) c = q;
                CHECK(c >= 0 && c == CushionOf(e)); if (c < 0) continue;
                if (!home[e.a][c] || far[e.a][c] > 3) yes = true; else if (far[e.a][c] > .2) maybe = true;     // it left in the middle of a tick, or barely
            }
            for (int i = 0; i < 5; ++i) if (s.s.b[i].in) for (int c = 0; c < 6; ++c) far[i][c] = std::fmax(far[i][c], double(Gap(s.table, c, s.s.b[i].at)) / 65536);
        }
        if (!contact || pot) continue;
        if (!yes && maybe) { ++unclear; continue; }
        CHECK((Reached(before, s) != 0) == yes); ++counts[yes];
    }
    std::printf("real shots: %d reached a cushion, %d did not, %d too close to call\n", counts[1], counts[0], unclear); CHECK(counts[0] > 100 && counts[1] > 500 && unclear < 200);
}

static void TestTimeOut() {
    { Case c({ALL}, kO); TimeOut(c.g, c.sim); CHECK(c.g.foul == Foul::Time && c.g.inHand && c.g.turn == 1 && !c.g.over && !c.sim.s.b[0].in && c.Colors(kO) && !c.g.breaking); }
    { Case c({ALL}, 0, true); c.g.turn = 1; TimeOut(c.g, c.sim); CHECK(c.g.turn == 0 && c.g.breaking); }
}
static void TestEightBack() {                                   // finds room, whatever lies in its row
    { Case c({1, 8}, 0, true); c.sim.s.b[1].at = {i32(400 * kOne), i32(50 * kOne)}; c.Hits(1).Pots(8).Next(Foul::None, 0); CHECK(c.sim.s.b[8].at.x == kW * 3 / 4 && c.sim.s.b[8].at.y == kH / 2); }
    { Case c({1, 8}, 0, true); c.sim.s.b[1].at = {i32(kW * 3 / 4), i32(kH / 2)}; c.Hits(1).Pots(8).Next(Foul::None, 0); CHECK(c.sim.s.b[8].at.x < kW * 3 / 4 - 18 * kOne && c.sim.s.b[8].at.x > kW * 3 / 4 - 21 * kOne && c.sim.s.b[8].at.y == kH / 2); }
    Random r(3);
    for (int k = 0; k < 20000; ++k) {
        Sim s; s.table = Table(1000, 1000, 700 + r.Below(701)); s.s = Rack(k); s.s.b[8].in = 0;
        for (int i = 0; i < kBalls; ++i) if (i != 8 && r.Below(3)) {                                        // most of them in the way
            s.s.b[i].in = 0; const Pt p = {i64(r.Below(560)) * kOne, (r.Below(2) ? 140 : i64(r.Below(280))) * kOne};
            if (s.Fits(i, p)) { s.s.b[i] = Ball(); s.s.b[i].at = {i32(p.x), i32(p.y)}; }
        }
        EightBack(s); CHECK(s.s.b[8].in && s.Fits(8, {s.s.b[8].at.x, s.s.b[8].at.y}));
    }
}
int main() { TestBreak(); TestOpen(); TestColors(); TestEight(); TestTimeOut(); if constexpr (kBreakBalls == 4) TestLegalBreak();
    if (kNeedCushion) { TestCushion(); TestCushionReal(); } TestEightBack(); return Done(); }
