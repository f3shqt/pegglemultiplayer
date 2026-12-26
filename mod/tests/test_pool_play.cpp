// The game part of 8-ball pool (pool_play.cpp): input, time, smooth pictures and tuning.
#include "pool_test.h"
#include <algorithm>
#include <chrono>
#include <limits>

static u64 Mix(u64 h, const View& v) {                          // the table, bit for bit: doubles hold 1/65536 px exactly
    auto add = [&](i64 n) { h = (h ^ u64(n)) * 1099511628211ull; };
    for (const BallView& b : v.balls) { add(b.in); if (b.in) { add(std::llround((b.at.x - kTableX) * 65536)); add(std::llround((b.at.y - kTableY) * 65536)); } }
    add(v.game.turn); add(v.game.color[0]); add(int(v.game.foul)); add(v.game.winner); add(int(v.phase));
    return h;
}

// The same inputs with any frame rate end the same, and the picture moves smoothly.
static void TestTime() {
    const double steps[] = {.01, 1 / 60., 1 / 144., .001, .037, .1}; u64 want = 0;
    for (double step : steps) {
        auto p = Begun(); u64 h = 1; double jump = 0; int still = 0, frames = 0;
        for (int s = 0; s < 7; ++s) {
            Random r(s + 50); if (p->Now().phase == Phase::Over) Begin(*p, s, 0);
            if (p->Now().phase == Phase::Placing) Place(*p, r);
            Shoot(*p, s ? r.In(-3, 3) : 0, 1);
            View last = p->Now(); double rolled = 0;
            while (p->Now().phase == Phase::Rolling) {
                p->Advance(step); const View& v = p->Now(); if (v.phase != Phase::Rolling) break;
                ++frames; bool moved = false;
                for (int i = 0; i < kBalls; ++i) {
                    if (!v.balls[i].in || !last.balls[i].in) continue;
                    const double d = Far(v.balls[i].at, last.balls[i].at); jump = std::max(jump, d / step); moved = moved || d > 0; CHECK(v.balls[i].rolled >= last.balls[i].rolled);
                    rolled = std::max(rolled, v.balls[i].rolled); CHECK(std::fabs(std::hypot(v.balls[i].heading.x, v.balls[i].heading.y) - 1) < 1e-9);
                    for (int j = 0; j < i; ++j) if (v.balls[j].in) CHECK(Far(v.balls[i].at, v.balls[j].at) > 17.999);
                }
                still += !moved; last = v;
            }
            for (const BallView& b : p->Now().balls) rolled = std::max(rolled, b.rolled);
            CHECK(rolled > 10); CHECK(p->Now().phase == Phase::Placing || p->Now().balls[0].rolled > 0);
            for (int i = 0; i < kBalls; ++i) if (last.balls[i].in && p->Now().balls[i].in && i != 8 && (i || p->Now().phase != Phase::Placing)) CHECK(Far(last.balls[i].at, p->Now().balls[i].at) < 22 * 100 * step + .1);     // no jump at the end
            h = Mix(h, p->Now());
        }
        CHECK(jump < 2230); CHECK(still < frames / 50 + 3); if (!want) want = h; CHECK(h == want);
        std::printf("step %.4f s: %d frames, fastest %.0f px/s, frames without movement %d\n", step, frames, jump, still);
    }
    // A pause: at most ten ticks, and nothing is caught up later
    auto a = Begun(), b = Begun(); Shoot(*a, 0, 1); Shoot(*b, 0, 1);
    a->Advance(3600); for (int k = 0; k < 10; ++k) b->Advance(.01); CHECK(Mix(1, a->Now()) == Mix(1, b->Now()));
    a->Advance(.01); b->Advance(.01); CHECK(Mix(1, a->Now()) == Mix(1, b->Now()));
    const u64 h = Mix(1, a->Now());
    for (double odd : {0., -0., -1., -1e300, std::numeric_limits<double>::quiet_NaN(), -std::numeric_limits<double>::infinity()}) { a->Advance(odd); CHECK(Mix(1, a->Now()) == h); }
    a->Advance(std::numeric_limits<double>::infinity()); b->Advance(1e300); CHECK(Mix(1, a->Now()) == Mix(1, b->Now()) && Mix(1, a->Now()) != h);
    a->Advance(1e-300); Roll(*a); Roll(*b, .003); CHECK(Mix(1, a->Now()) == Mix(1, b->Now()));
    // Time that passes while aiming doesn't count for the shot
    Begin(*a, 1, 0); Begin(*b, 1, 0); a->Advance(5); Shoot(*a, 0, 1); Shoot(*b, 0, 1); a->Advance(.001); b->Advance(.001); CHECK(Mix(1, a->Now()) == Mix(1, b->Now()));
}

static bool Free(const View& v, Point at) { for (int i = 1; i < kBalls; ++i) if (v.balls[i].in && Far(v.balls[i].at, at) < 18.3) return false; return true; }
static void TestInput() {
    auto p = Begun(); const View& v = p->Now(); const Point c = v.balls[0].at;
    auto aiming = [&] { return p->Now().phase == Phase::Aiming && !p->Now().pulling && p->Now().power == 0; };
    CHECK(aiming() && c.x == 260 && c.y == 312 && v.aimHits && v.aimBall == 1 && !v.placeOk);
    p->MouseUp(300, 312); CHECK(aiming());                                                      // up without down
    p->MouseDown(400, 312); CHECK(p->Now().pulling); p->MouseUp(400, 312); CHECK(aiming());     // a click
    p->MouseDown(400, 312); p->MouseUp(394, 312); CHECK(aiming());                              // less than 5%
    p->MouseDown(400, 312); p->MouseMove(500, 312); CHECK(p->Now().power == 0); p->MouseUp(500, 312); CHECK(aiming());      // pushed forward
    p->MouseDown(400, 312); p->MouseMove(330, 312); CHECK(p->Now().power == .5); p->MouseMove(330, 400); CHECK(p->Now().power == .5);
    p->MouseMove(-9000, 312); CHECK(p->Now().power == 1);
    p->MouseDown(100, 100); CHECK(p->Now().power > 0); p->MouseMove(330, 312); CHECK(p->Now().power == .5);     // a second button changes nothing
    p->CancelPull(); CHECK(aiming()); p->MouseUp(330, 312); CHECK(aiming()); p->CancelPull(); CHECK(aiming());
    const double nan = std::numeric_limits<double>::quiet_NaN(), inf = std::numeric_limits<double>::infinity(), was = p->Now().angle;
    p->MouseMove(nan, 0); p->MouseMove(0, inf); p->MouseDown(nan, nan); CHECK(aiming() && p->Now().angle == was);
    p->MouseDown(400, 312); p->MouseMove(300, 312); p->MouseUp(nan, 3); CHECK(aiming());        // no shot from nonsense
    p->MouseMove(1e300, 1e300); p->MouseMove(-1e300, 312); CHECK(std::isfinite(p->Now().aimEnd.x) && std::isfinite(p->Now().angle));
    // During a shot
    p->MouseMove(400, 312); p->TakeHappened(); Shoot(*p, 0, 1); CHECK(p->Now().phase == Phase::Rolling && p->Now().power == 0 && !p->Now().pulling);
    p->Advance(.02); const u64 h = Mix(1, p->Now());
    p->MouseMove(300, 300); p->MouseDown(300, 300); p->MouseMove(100, 100); p->MouseUp(100, 100); p->CancelPull(); CHECK(Mix(1, p->Now()) == h && !p->Now().pulling);
    p->MouseDown(300, 300); Roll(*p); const Phase after = p->Now().phase; p->MouseMove(500, 200); CHECK(!p->Now().pulling); p->MouseUp(100, 100); CHECK(p->Now().phase == after);     // held since the shot
    CHECK(p->TakeHappened().size() > 5 && p->TakeHappened().empty());
    // New in the middle of everything
    Begin(*p, 4, 1); Shoot(*p, 0, 1); p->Advance(.3); Begin(*p, 4, 1); auto q = Begun(); Begin(*q, 4, 1); CHECK(Mix(1, p->Now()) == Mix(1, q->Now()) && p->TakeHappened().empty() && aiming());
    Pull(*p, 1, .7); Begin(*p, 4, 7); CHECK(aiming() && p->Now().game.turn == 0); p->MouseUp(1, 1); CHECK(aiming());

    // Putting the cue ball down: missing everything gives the other player the ball in hand
    Begin(*p, 9, 0); Shoot(*p, 3.14159265, .1); Roll(*p); CHECK(p->Now().phase == Phase::Placing && p->Now().game.foul == Foul::NothingHit && p->Now().game.turn == 1 && p->Now().game.breaking);
    CHECK(p->Now().balls[0].in);
    p->MouseMove(250, 300); CHECK(p->Now().placeOk && p->Now().balls[0].at.x == 250 && p->Now().balls[0].at.y == 300);
    p->MouseMove(700, 300); CHECK(p->Now().balls[0].at.x < 672);                                 // on the wood: the ball stays inside
    p->MouseMove(10, 10); const Point stays = p->Now().balls[0].at; p->MouseDown(10, 10); p->MouseUp(10, 10); CHECK(p->Now().phase == Phase::Placing && Far(stays, p->Now().balls[0].at) == 0);
    p->MouseMove(kTableX, kTableY); CHECK(!p->Now().placeOk); p->MouseDown(kTableX, kTableY); CHECK(p->Now().phase == Phase::Placing);      // in a pocket
    p->MouseDown(nan, 300); p->CancelPull(); CHECK(p->Now().phase == Phase::Placing);
    p->MouseDown(220, 250); CHECK(aiming() && p->Now().balls[0].at.x == 220 && !p->Now().game.inHand);
    p->MouseMove(100, 250); CHECK(!p->Now().pulling); p->MouseUp(100, 250); CHECK(aiming());        // the same press doesn't shoot
    // Full power is within the window wherever the ball lies, with the mouse as close to it as it can aim
    for (Point at : {Point{129.5, 312}, Point{670.5, 312}, Point{300, 181.5}, Point{300, 442.5}}) for (int d = 0; d < 360; d += 15) {
        Begin(*p, 9, 0); Shoot(*p, 0, 1); Roll(*p); for (int k = 0; k < 50 && (p->Now().phase != Phase::Placing || !Free(p->Now(), at)); ++k) { if (p->Now().phase != Phase::Aiming) Begin(*p, k, 0); Shoot(*p, k * .7, 1); Roll(*p); }
        p->MouseDown(at.x, at.y); p->MouseUp(at.x, at.y); CHECK(aiming() && Far(p->Now().balls[0].at, at) < 1e-9);
        const double dx = std::cos(d * .0174532925), dy = std::sin(d * .0174532925); p->MouseDown(at.x + dx * 13, at.y + dy * 13);
        CHECK(std::fabs(std::remainder(p->Now().angle - d * .0174532925, 6.283185307)) < 1e-6);
        p->MouseMove(std::clamp(at.x - dx * 400, 0., 800.), std::clamp(at.y - dy * 400, 0., 600.)); CHECK(p->Now().power == 1);
    }
    // Not on another ball
    Begin(*p, 9, 0); Shoot(*p, 0, 1); Roll(*p); for (int k = 0; k < 200 && (p->Now().phase != Phase::Placing || p->Now().game.breaking); ++k) { if (p->Now().phase == Phase::Over) Begin(*p, k, 0); Spot(*p); Shoot(*p, k * .7, 1); Roll(*p); }
    CHECK(p->Now().phase == Phase::Placing); for (const BallView& b : p->Now().balls) if (&b != p->Now().balls && b.in && b.at.x < 640) { const Point o = b.at; p->MouseMove(o.x + 10, o.y); CHECK(!p->Now().placeOk); p->MouseDown(o.x + 10, o.y); CHECK(p->Now().phase == Phase::Placing); }
    // The break begins with the cue ball in hand, behind the line
    p->MouseMove(0, 0); p->New(9, 1); CHECK(p->Now().phase == Phase::Placing && p->Now().game.inHand && p->Now().game.breaking && p->Now().game.turn == 1 && p->Now().balls[0].in && p->Now().placeOk && Far(p->Now().balls[0].at, c) == 0);
    p->MouseMove(200, 200); CHECK(p->Now().placeOk && p->Now().balls[0].at.x == 200 && p->Now().balls[0].at.y == 200);
    p->MouseMove(400, 250); CHECK(p->Now().placeOk && p->Now().balls[0].at.x == kLineX && p->Now().balls[0].at.y == 250);     // no farther than the line
    p->MouseDown(400, 250); p->MouseUp(400, 250); CHECK(aiming() && p->Now().balls[0].at.x == kLineX && p->Now().game.breaking && !p->Now().game.inHand);
    p->MouseMove(100, 250); Shoot(*p, 3.14159265, .1); Roll(*p); p->MouseMove(400, 250); CHECK(p->Now().phase == Phase::Placing && p->Now().game.turn == 0 && p->Now().balls[0].at.x == kLineX);    // missed: the other one breaks, from there too
    // Nobody listens: it doesn't grow for ever
    for (int k = 0; k < 300; ++k) Begin(*p, k, 0);
    Random r(1); auto s = Begun();
    for (int k = 0; k < 800; ++k) { if (s->Now().phase == Phase::Over) Begin(*s, k, 0); if (s->Now().phase == Phase::Placing) Place(*s, r); Shoot(*s, r.In(-3, 3), 1); Roll(*s); }
    CHECK(s->TakeHappened().size() <= 4096);
}

static void TestFineAim() {
    auto t = CreateTable();
    Begin(*t, 7, 0);
    t->MouseMove(439.25, 302.75);
    const auto base = t->Posing();
    const auto original = t->Now();
    const auto restored = [&] {
        const auto pose = t->Posing();
        CHECK(pose.dx == base.dx && pose.dy == base.dy && t->Now().angle == original.angle);
        CHECK(Mix(1, t->Now()) == Mix(1, original) && Far(t->Now().aimEnd, original.aimEnd) == 0);
    };
    // Reversing many small adjustments must not accumulate rounding errors.
    for (int i = 0; i < 3600; ++i) t->FineAim(1);
    restored();
    for (int i = 0; i < 173; ++i) t->FineAim(-1);
    t->FineAim(173); restored();
    t->FineAim(12);
    const auto offset = t->Now().angle;
    t->MouseMove(439.25, 302.75);
    CHECK(offset != original.angle && t->Now().angle == offset);
    t->Watch(true); t->FineAim(-20);
    CHECK(t->Now().angle == offset);
    t->Watch(false); restored();
    t->FineAim(5); t->TimeUp(); Spot(*t);
    CHECK(t->Now().phase == Phase::Aiming && t->Now().angle == 0);
    t->MouseMove(439.25, 302.75);
    CHECK(t->Now().angle == original.angle);
}

static void TestTuning() {
    auto p = Begun(); CHECK(p->GetTuning() == Tuning());
    p->SetTuning({-5, 0, 2000000000}); CHECK(p->GetTuning() == (Tuning{400, 250, 1400}));
    p->SetTuning({2000000000, 99999, -1}); CHECK(p->GetTuning() == (Tuning{4000, 2000, 700}));
    // It waits while balls roll
    auto a = Begun(), b = Begun(); Begin(*a, 3, 0); Begin(*b, 3, 0); Shoot(*a, 0, 1); Shoot(*b, 0, 1); a->Advance(.05); a->SetTuning({4000, 250, 1400}); b->Advance(.05);
    while (b->Now().phase == Phase::Rolling && a->Now().phase == Phase::Rolling) { CHECK(Mix(1, a->Now()) == Mix(1, b->Now())); a->Advance(.05); b->Advance(.05); }
    CHECK(b->Now().phase == a->Now().phase && a->GetTuning().pocketPerMille == 1400);
    // Each does what its name says: how far the cue ball rolls alone, how fast it starts
    auto length = [](Tuning t, double power) {
        auto q = Begun(); q->SetTuning(t); Begin(*q, 2, 0); Point last = q->Now().balls[0].at; double way = 0; Shoot(*q, 2.9, power);
        while (q->Now().phase == Phase::Rolling) { q->Advance(.01); if (q->Now().phase != Phase::Rolling) break; way += Far(last, q->Now().balls[0].at); last = q->Now().balls[0].at; }
        return way;
    };
    const double soft = length({}, .06); std::printf("the softest shot rolls %.0f px, 10%% %.0f px, 20%% %.0f px\n", soft, length({}, .1), length({}, .2));
    CHECK(soft > 2 && soft < 60); CHECK(length({2000, 1000, 1000}, .12) < length({}, .12) * .8); CHECK(length({500, 1000, 1000}, .12) > length({}, .12) * 1.2); CHECK(length({1000, 500, 1000}, .12) < length({}, .12) * .5);
    // Changing the pockets under a full table of resting balls: none ends up in a cushion, in a pocket or in another
    Random r(8); int moved = 0;
    for (int g = 0; g < 80; ++g) {
        p->SetTuning({}); Begin(*p, g, 0);
        for (int k = 0; k < 6 && p->Now().phase != Phase::Over; ++k) { if (p->Now().phase == Phase::Placing) Place(*p, r); Shoot(*p, k ? r.In(-3, 3) : 0, 1); Roll(*p); }
        if (p->Now().phase == Phase::Over) continue;
        const View was = p->Now(); const i32 size = 700 + i32(r.Below(701)); p->SetTuning({1000, 1000, size});
        Sim s; s.table = Table(1000, 1000, size); const View& v = p->Now();
        for (int i = 0; i < kBalls; ++i) { s.s.b[i].in = v.balls[i].in; s.s.b[i].at = {i32(std::lround((v.balls[i].at.x - kTableX) * 65536)), i32(std::lround((v.balls[i].at.y - kTableY) * 65536))}; if (!i && v.phase == Phase::Placing) s.s.b[0].in = 0; }
        for (int i = 0; i < kBalls; ++i) if (s.s.b[i].in) { CHECK(s.Fits(i, {s.s.b[i].at.x, s.s.b[i].at.y})); const double d = Far(was.balls[i].at, v.balls[i].at); moved += d > 0; CHECK(d < 45); }
    }
    CHECK(moved > 0); std::printf("%d balls moved for other pockets\n", moved);
}

static void TestClock() {
    auto p = CreatePlay(); auto wait = [](IPlay& q, double s) { for (int k = 0; k < int(s * 20 + .5); ++k) q.Advance(.05); };
    auto left = [&](double s) { return std::fabs(p->Now().timeLeft - s) < 1e-6; };
    CHECK(left(-1)); wait(*p, 100); CHECK(left(-1) && p->Now().phase == Phase::Placing && p->Now().game.turn == 0);         // off at first
    p->SetClock(kShotSeconds, true); CHECK(left(30)); p->TakeHappened();
    wait(*p, 20); CHECK(left(10)); Spot(*p); CHECK(p->Now().phase == Phase::Aiming && left(10));                           // placing and aiming together
    p->SetClock(kShotSeconds, true); CHECK(left(10));
    Pull(*p, 0, .8); wait(*p, 9.9); CHECK(p->Now().pulling && left(.1)); wait(*p, .1);                                     // over in the middle of a pull
    const View& v = p->Now(); CHECK(v.phase == Phase::Placing && !v.pulling && v.power == 0 && v.aimBall == -1 && v.game.foul == Foul::Time && v.game.turn == 1 && v.game.inHand && v.game.breaking && v.turnNumber == 2 && left(30) && v.balls[0].in);
    auto h = p->TakeHappened(); CHECK(h.size() == 2 && h[0].what == What::Foul && h[0].ball == 6 && h[1].what == What::TurnChanged && h[1].ball == 1);
    p->MouseUp(320, 312); CHECK(p->Now().phase == Phase::Placing);                                                         // letting go shoots nothing
    wait(*p, 30); CHECK(p->Now().game.turn == 0 && p->Now().phase == Phase::Placing);                                      // placing alone too
    Spot(*p); wait(*p, 5); p->CancelPull(); Pull(*p, 0, .8); p->CancelPull(); CHECK(left(25));
    Shoot(*p, 0, 1); CHECK(p->Now().phase == Phase::Rolling); const double was = p->Now().timeLeft; p->Advance(.1); p->Advance(.1); CHECK(p->Now().timeLeft == was);
    p->TimeUp(); CHECK(p->Now().phase == Phase::Rolling && p->Now().game.foul == Foul::None); Roll(*p); CHECK(left(30));  // full for the next shot
    p->Advance(3600); CHECK(left(29.9));                                                                                    // a pause doesn't cost the turn
    const double nan = std::numeric_limits<double>::quiet_NaN(); p->Advance(nan); p->Advance(-5); CHECK(left(29.9));
    p->SetClock(10, true); CHECK(left(10)); p->SetClock(0, true); CHECK(left(-1)); p->SetClock(nan, true); CHECK(left(-1)); p->SetClock(-3, true); CHECK(left(-1));
    p->SetClock(10, true); wait(*p, 3); p->New(1, 0); CHECK(left(10));
    // Online: one PC decides, the other one waits for the message. Both end up with the same table
    auto a = Begun(), b = Begun(); a->SetClock(30, true); b->SetClock(30, false); Shoot(*a, 0, 1); Shoot(*b, 0, 1); Roll(*a); Roll(*b); if (a->Now().phase == Phase::Placing) { a->MouseDown(200, 250); b->MouseDown(200, 250); }
    wait(*b, 40); CHECK(b->Now().timeLeft == 0 && b->Now().game.foul != Foul::Time); wait(*a, 30); CHECK(a->Now().game.foul == Foul::Time);
    b->TimeUp(); CHECK(Mix(1, a->Now()) == Mix(1, b->Now()) && a->Now().turnNumber == b->Now().turnNumber && b->Now().timeLeft == 30);
    // After the game nothing runs
    Random r(2); p->SetClock(30, true); for (int k = 0; k < 500 && p->Now().phase != Phase::Over; ++k) { if (p->Now().phase == Phase::Placing) Place(*p, r); Shoot(*p, r.In(-3, 3), 1); Roll(*p); }
    const u64 end = Mix(1, p->Now()); CHECK(p->Now().phase == Phase::Over); wait(*p, 60); p->TimeUp(); CHECK(Mix(1, p->Now()) == end && p->Now().phase == Phase::Over);
}

// Buttons pressed at random, by somebody who plays at the same time as he falls off his chair.
static void TestMess() {
    auto p = CreatePlay(); Random r(99); int over = 0; double x = 0, y = 0;
    for (int k = 0; k < 130000; ++k) {
        if (r.Below(3) == 0) { x = r.In(60, 740); y = r.In(120, 510); }
        switch (r.Below(12)) {
        case 0: case 1: p->MouseDown(x, y); break;
        case 2: case 3: p->MouseUp(x, y); break;
        case 4: if (!r.Below(5)) p->CancelPull(); break;
        case 5: if (!r.Below(50)) p->SetTuning({i32(r.Below(5000)), i32(r.Below(5000)), i32(r.Below(5000))}); break;
        case 6: if (!r.Below(5000)) p->New(k, r.Below(3)); break;
        case 9: if (!r.Below(300)) p->SetClock(r.In(-1, 4), r.Below(4) != 0); else if (!r.Below(300)) p->TimeUp(); break;
        case 7: p->MouseMove(r.In(-2000, 2000), r.In(-2000, 2000)); break;
        case 8: p->MouseMove(x, y); break;
        default: p->Advance(r.In(-.02, .2)); }
        const View& v = p->Now();
        CHECK(std::isfinite(v.aimEnd.x) && std::isfinite(v.aimEnd.y) && std::isfinite(v.angle) && v.power >= 0 && v.power <= 1 && v.aimBall < 16);
        CHECK(v.timeLeft == -1 || (v.timeLeft >= 0 && v.timeLeft <= 4));
        CHECK((v.phase == Phase::Over) == v.game.over && (!v.pulling || v.phase == Phase::Aiming) && (v.phase == Phase::Placing) == (v.game.inHand && v.phase != Phase::Rolling));
        if (v.balls[0].in) CHECK(v.balls[0].at.x > 100 && v.balls[0].at.x < 700 && v.balls[0].at.y > 150 && v.balls[0].at.y < 475);
        if (v.phase == Phase::Over) { ++over; p->New(k, 0); }
    }
    std::printf("random buttons: %d games got to an end\n", over); CHECK(over > 5);
}

int main() {
    const auto t0 = std::chrono::steady_clock::now();
    auto lap = [&](const char* what) { std::printf("  %s, %.1f s\n", what, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()); };
    TestInput(); TestFineAim(); lap("input"); TestTime(); lap("time"); TestTuning(); lap("tuning"); TestClock(); lap("clock"); TestMess(); lap("mess");
    return Done();
}
