// Pool between two PCs (pool_online.cpp): two sides, a bad connection between them, and somebody who means harm.
// Usage: test_pool_online [games] [first seed]
#include "pool_test.h"
#include "../src/pool/pool_online.h"
#include <deque>
#include <limits>

static bool Same(const Position& a, const Position& b) { return HashOf(a) == HashOf(b); }

struct Line {                                                   // one direction; keeps the order, as TCP does
    std::deque<std::pair<uint32_t, Bytes>> way; uint32_t last = 0;
    void Send(const Bytes& b, uint32_t now, uint32_t delay) { last = std::max(last, now + delay); way.push_back({last, b}); }
};
// Changes a shot on its way: a ball of the table before or after it lies one pixel further, as if the two PCs calculated differently.
static bool Bend(Bytes& b, bool after, Random& r) {
    if (b.size() < 9 || b[0] != 3) return false;
    size_t at = 9 + 1 + 8 + 8 + 12 + 4;
    const auto balls = [&](size_t p) { int n = 0; for (int i = 0; i < 16; ++i) n += (b[p + i / 8] >> (i % 8)) & 1; return n; };
    if (after) at += 2 + balls(at) * 8 + 8;
    const int n = balls(at); if (n < 3) return false;
    const size_t x = at + 2 + (1 + r.Below(n - 1)) * 8; b[x + 1] ^= 1;         // 256/65536 of a pixel
    return true;
}

struct Totals { long games = 0, shots = 0, late = 0, bent = 0, differences = 0, slow = 0; uint32_t longestQuiet = 0; };

// One whole game. Everything about it follows from the seed.
static void WholeGame(uint32_t seed, bool bend, Totals& t) {
    Random r(seed); const int breaker = r.Below(2); Tuning start; if (r.Below(2)) start = {i32(400 + r.Below(3600)), i32(250 + r.Below(1750)), i32(700 + r.Below(701))};
    Session side[2] = {{seed, seed * 77, 0, breaker, start}, {seed, seed * 77, 1, breaker, {1, 1, 1}}};
    Player player[2] = {Player(seed + 1), Player(seed + 2)}; Line line[2]; std::vector<Record> records[2];
    uint32_t frozen[2] = {}; const uint32_t frame[2] = {10 + r.Below(150), 10 + r.Below(150)}, delay = r.Below(400), jitter = 1 + r.Below(r.Below(4) ? 200 : 4000); uint32_t due[2] = {}, was[2] = {};
    uint32_t now = 0; bool bent = false; const bool clock = r.Below(2) != 0;
    for (; now < 40000000 && !(side[0].Over() && side[1].Over() && line[0].way.empty() && line[1].way.empty()); now += 10) for (int me = 0; me < 2; ++me) {
        if (now < due[me] || now < frozen[me]) continue;
        due[me] = now + frame[me];
        if (!r.Below(2000)) { frozen[me] = now + r.Below(60000); ++t.slow; }        // minimized, or the window is being dragged
        Session& s = side[me]; auto& in = line[1 - me].way;
        for (int n = 0; n < 64 && !in.empty() && in.front().first <= now; ++n) { s.Receive(in.front().second.data(), in.front().second.size()); in.pop_front(); }
        s.Update(now - was[me]); was[me] = now;
        if (s.Mine() && r.Below(3)) player[me].Step(s);
        if (me == 0 && !r.Below(300)) s.SetTuning({i32(300 + r.Below(4000)), i32(200 + r.Below(2000)), i32(600 + r.Below(1000))});
        if (me == 1 && !r.Below(300)) { s.SetTuning({1000, 1000, 700}); s.SetClock(1, true); }      // does nothing
        if (me == 0 && clock && !r.Below(200)) s.SetClock(r.Below(3) ? 1 + r.Below(12) : 0, r.Below(2) != 0);
        for (Bytes& b : s.TakeOutgoing()) { CHECK(b.size() <= kMaxMessage); if (bend && !r.Below(4) && Bend(b, r.Below(2) != 0, r)) { bent = true; ++t.bent; } line[me].Send(b, now, delay + r.Below(jitter)); }
        for (const Record& x : s.TakeRecords()) records[me].push_back(x);
        t.longestQuiet = std::max(t.longestQuiet, s.Quiet()); s.TakeHappened();
        if (s.Broken() != Trouble::None) { CHECK(!"broken"); std::printf("  seed %u side %d: %d\n", seed, me, int(s.Broken())); return; }
    }
    for (int k = 0; k < 6; ++k) for (int me = 0; me < 2; ++me) { side[me].Update(100); for (Bytes& b : side[me].TakeOutgoing()) side[1 - me].Receive(b.data(), b.size()); }     // the last move of a slider may still wait
    CHECK(side[0].Over() && side[1].Over()); CHECK(side[0].Winner() == side[1].Winner() && side[0].Winner() >= 0 && side[0].Winner() == side[0].Now().game.winner && side[1].Winner() == side[1].Now().game.winner);
    CHECK(records[0].size() == records[1].size() && !records[0].empty()); CHECK(side[0].GetTuning() == side[1].GetTuning());
    ++t.games; t.shots += long(records[0].size()); for (const Record& x : records[0]) t.late += x.timeUp; t.differences += side[0].Differences() + side[1].Differences();
    if (bent) return;
    CHECK(side[0].Differences() == 0 && side[1].Differences() == 0);
    for (size_t k = 0; k < std::min(records[0].size(), records[1].size()); ++k) {
        const Record &a = records[0][k], &b = records[1][k];
        CHECK(a.number == k + 1 && b.number == k + 1 && a.shooter == b.shooter && a.timeUp == b.timeUp && a.ticks == b.ticks && a.stroke.tuning == b.stroke.tuning && Same(a.before, b.before) && Same(a.after, b.after) && !a.otherAfter && !b.otherAfter && !a.otherBefore && !b.otherBefore);
        CHECK(a.shooter == a.before.game.turn && (!k ? a.shooter == breaker : a.shooter == records[0][k - 1].after.game.turn)); CHECK(a.timeUp || (Legal(a.before, a.stroke.tuning) && Legal(a.after, a.stroke.tuning)));
        CHECK(!a.timeUp || (clock && a.after.game.foul == Foul::Time && a.after.game.turn != a.shooter && a.after.game.breaking == a.before.game.breaking && !a.ticks));
        CHECK(a.before.game.color[0] == (k ? records[0][k - 1].after.game.color[0] : 0));
    }
    for (int i = 0; i < kBalls; ++i) { const BallView &a = side[0].Now().balls[i], &b = side[1].Now().balls[i]; CHECK(a.in == b.in && (!a.in || (a.at.x == b.at.x && a.at.y == b.at.y))); }
}

struct Pair {                                                   // two sides with a perfect connection
    Session a, b; std::vector<Bytes> sent[2];
    explicit Pair(uint32_t seed, int breaker = 0, bool spot = true) : a(7, seed, 0, breaker, {}), b(7, seed, 1, breaker, {}) { if (spot) Spot(Of(breaker)); }
    Session& Of(int i) { return i ? b : a; }
    void Step(uint32_t ms) {
        for (int i = 0; i < 2; ++i) { Of(i).Update(ms); for (Bytes& m : Of(i).TakeOutgoing()) { Of(1 - i).Receive(m.data(), m.size()); sent[i].push_back(m); } }
    }
    void Settle() { for (int k = 0; k < 2000 && (k < 3 || a.Now().phase == Phase::Rolling || b.Now().phase == Phase::Rolling || a.Waiting() || b.Waiting()); ++k) Step(100); }
    bool Good() const { return a.Broken() == Trouble::None && b.Broken() == Trouble::None; }
};

// What the other player sees while somebody aims, pulls and puts the cue ball down.
static void TestWatching() {
    Pair p(3); p.Step(50); CHECK(p.a.Mine() && !p.b.Mine() && !p.a.Waiting());
    Pull(p.a, .4, .6); p.Step(50); p.Step(50); const View &x = p.a.Now(), &y = p.b.Now();
    CHECK(y.pulling && std::fabs(y.power - x.power) < 1e-9 && std::fabs(y.angle - x.angle) < 1e-6 && y.power > .5 && std::fabs(x.aimEnd.x - y.aimEnd.x) < .01);
    p.b.MouseMove(500, 400); p.b.MouseDown(500, 400); p.b.MouseMove(300, 400); p.b.MouseUp(300, 400); p.b.CancelPull(); CHECK(p.b.Now().pulling && p.b.Now().phase == Phase::Aiming && p.b.TakeOutgoing().empty());
    p.a.CancelPull(); p.Step(50); p.Step(50); CHECK(!p.b.Now().pulling && p.b.Now().power == 0);
    const size_t quiet = p.sent[0].size(); for (int k = 0; k < 50; ++k) p.Step(50); CHECK(p.sent[0].size() == quiet);      // nothing moves: nothing is sent
    CHECK(p.b.Quiet() > 2000 && p.a.Quiet() == 0);
    Shoot(p.a, 0, .35); CHECK(p.a.Now().phase == Phase::Rolling && !p.a.Mine()); p.Settle(); CHECK(p.b.Mine() && !p.a.Mine() && p.b.Now().phase == Phase::Placing && p.b.Now().game.foul == Foul::Break);     // too soft a break: ball in hand
    p.b.MouseMove(300, 260); p.Step(50); p.Step(50); CHECK(p.a.Now().phase == Phase::Placing && p.a.Now().placeOk && p.a.Now().balls[0].at.x == 300 && p.a.Now().balls[0].at.y == 260);
    const Point one = p.b.Now().balls[1].at; p.b.MouseMove(one.x, one.y); p.Step(50); p.Step(50); CHECK(!p.a.Now().placeOk);
    p.b.MouseDown(320, 250); p.b.MouseUp(320, 250); p.b.MouseMove(500, 250); p.Step(50); p.Step(50); CHECK(p.a.Now().phase == Phase::Aiming && p.a.Now().balls[0].at.x == 320 && std::fabs(p.a.Now().angle) < 1e-6);
    // Other pockets and forces while somebody else aims
    p.a.SetTuning({500, 1500, 1400}); p.b.SetTuning({4000, 4000, 700}); p.Step(200); p.Step(200); CHECK(p.b.GetTuning() == (Tuning{500, 1500, 1400}) && p.b.Now().tuning == p.a.Now().tuning);
    p.a.SetTuning({600, 1500, 700}); Shoot(p.b, 0, 1); CHECK(p.b.TakeRecords().back().stroke.tuning.pocketPerMille == 1400); p.Settle(); CHECK(p.Good() && p.a.Now().tuning == p.b.Now().tuning && p.b.Now().tuning.pocketPerMille == 700);
    CHECK(p.a.TakeRecords().back().stroke.tuning.pocketPerMille == 1400 && !p.a.Differences() && !p.b.Differences());
    // An answer that never comes
    Pair q(4); q.Step(50); Shoot(q.a, 0, .5); for (int k = 0; k < 300; ++k) q.a.Update(100); CHECK(q.a.Waiting() && q.a.Broken() == Trouble::None);
    for (int k = 0; k < 2000; ++k) q.a.Update(100); CHECK(q.a.Broken() == Trouble::Stuck && !q.a.Mine());
    // A shot waits until the last one has ended here
    Pair w(3); w.Step(50); w.a.TakeOutgoing(); Shoot(w.a, 0, .35); auto m = w.a.TakeOutgoing(); CHECK(m.size() == 1); w.b.Receive(m[0].data(), m[0].size());
    while (w.b.Now().phase == Phase::Rolling) w.b.Update(1000);
    w.b.Update(1); w.b.MouseDown(320, 250); w.b.MouseUp(320, 250); Shoot(w.b, 0, 1); for (Bytes& x1 : w.b.TakeOutgoing()) w.a.Receive(x1.data(), x1.size());
    CHECK(w.a.Now().phase == Phase::Rolling && w.a.TakeRecords().size() == 1); w.Settle(); CHECK(w.Good() && w.a.TakeRecords().size() == 1 && !w.a.Differences() && !w.b.Differences());
}

// Everything a changed mod could send, at every moment of a game.
static void TestHostile(int rounds) {
    long refused = 0, ignored = 0, taken = 0, late = 0;
    for (int k = 0; k < rounds; ++k) {
        Random r(k * 31 + 5); const uint32_t seed = k % 97; Pair p(seed, k & 1, false); if (r.Below(2)) p.a.SetClock(1 + r.Below(4), true); Player player[2] = {Player(k), Player(k + 1)};
        const int shots = r.Below(6), bad = r.Below(2), good = 1 - bad;
        const int steps = shots * 90 + r.Below(90); Bytes fresh; const bool wait = r.Below(3) != 0;      // for a shot that has not arrived yet
        for (int n = 0; (n < steps || (wait && fresh.empty() && n < 2000)) && !p.a.Over(); ++n) {
            for (int i = 0; i < 2; ++i) if (p.Of(i).Mine()) player[i].Step(p.Of(i));
            if (n >= steps && p.Of(bad).Now().phase == Phase::Rolling && p.Of(bad).Now().game.turn == bad && !p.Of(good).Mine() && p.Of(good).Now().phase != Phase::Rolling) { fresh = p.Of(bad).TakeOutgoing().back(); break; }
            p.Step(100);
        }
        CHECK(p.Good()); if (p.sent[bad].empty()) continue;
        Session& s = p.Of(good); s.TakeOutgoing(); s.TakeRecords(); const View before = s.Now();
        Bytes m = p.sent[bad][r.Below(uint32_t(p.sent[bad].size()))];
        for (const Bytes& x : p.sent[bad]) if (x[0] == 3 && r.Below(2)) m = x;       // shots above all
        if (!fresh.empty()) { CHECK(fresh[0] == 3); m = fresh; }
        const int how = r.Below(7);                             // 6: nothing wrong with it
        if (how == 0) { m.resize(r.Below(kMaxMessage + 50)); for (uint8_t& c : m) c = uint8_t(r.Below(256)); }                  // noise
        if (how == 1 || how == 2) for (uint32_t c = 1 + r.Below(4); c; --c) m[r.Below(uint32_t(m.size()))] = uint8_t(r.Below(256));       // almost right
        if (how == 3) m.resize(r.Below(uint32_t(m.size())));
        if (how == 4) m.push_back(0);
        if (r.Below(3) && m.size() > 9 && how && fresh.empty()) { const uint32_t number = 1 + r.Below(8); m[5] = uint8_t(number); m[1] = 7; m[2] = m[3] = m[4] = 0; }        // the right game, perhaps the right turn
        if (how == 5 && m[0] == 3 && m.size() > 60) for (int c = 0; c < 4; ++c) m[10 + r.Below(16)] = r.Below(2) ? 0x7F : 0x80;       // far too fast, far outside
        const bool his = !s.Mine() && before.phase != Phase::Rolling;
        s.Receive(m.data(), m.size()); s.Update(0);
        if (how == 6 && !fresh.empty()) CHECK(s.Broken() == Trouble::None && s.Now().phase == Phase::Rolling);
        const auto made = s.TakeRecords(); CHECK(made.size() <= 1);
        if (!made.empty()) {                                    // it was taken: then it must have been a proper shot
            ++taken; const Record& x = made[0]; CHECK(his || before.phase == Phase::Rolling); CHECK(x.shooter == bad && InLimits(x.stroke.tuning));
            if (x.timeUp) ++late; else {
            Sim t; t.table = Table(x.stroke.tuning.rollPerMille, x.stroke.tuning.powerPerMille, x.stroke.tuning.pocketPerMille); t.s = x.before.balls;
            CHECK(std::hypot(double(x.stroke.v.x), double(x.stroke.v.y)) <= double(t.table.fastest) + 3); CHECK(t.s.b[0].in && t.Fits(0, {t.s.b[0].at.x, t.s.b[0].at.y}));
            CHECK(!x.before.game.breaking || t.s.b[0].at.x <= kW / 4); }
        }
        if (s.Broken() == Trouble::Refused) ++refused; else ++ignored;
        CHECK(!s.Mine() || s.Broken() == Trouble::None);
        for (int n = 0; n < 60 && s.Now().phase == Phase::Rolling; ++n) s.Update(1000);
        const View& v = s.Now(); for (int i = 0; i < kBalls; ++i) if (v.balls[i].in) CHECK(v.balls[i].at.x > kTableX - 30 && v.balls[i].at.x < kTableX + 590 && v.balls[i].at.y > kTableY - 30 && v.balls[i].at.y < kTableY + 310);
        for (int i = 0; i < kBalls; ++i) for (int j = 0; j < i; ++j) if (v.phase != Phase::Placing && v.balls[i].in && v.balls[j].in) CHECK(Far(v.balls[i].at, v.balls[j].at) > 17.99);
    }
    std::printf("hostile: %ld refused, %ld ignored or harmless, %ld taken as a proper shot or the end of the time (%ld)\n", refused, ignored, taken, late); CHECK(refused > rounds / 4 && taken > 0);
}

static void TestClock() {
    Pair p(3); p.b.SetClock(3, true); p.Step(200); p.Step(200); CHECK(p.a.Now().timeLeft < 0 && p.b.Now().timeLeft < 0);        // only the host has a say
    p.a.SetClock(5, true); p.Step(200); p.Step(200); CHECK(p.a.Now().timeLeft < 5 && p.a.Now().timeLeft > 4 && std::fabs(p.a.Now().timeLeft - p.b.Now().timeLeft) < .41);
    Pull(p.a, 0, .5); for (int k = 0; k < 24; ++k) p.Step(200);
    CHECK(p.Good() && p.b.Mine() && !p.a.Mine() && !p.a.Waiting() && p.b.Now().phase == Phase::Placing && p.a.Now().game.foul == Foul::Time && p.b.Now().game.foul == Foul::Time && p.b.Now().game.breaking && !p.a.Now().pulling);
    CHECK(p.a.TakeRecords().size() == 1 && p.b.TakeRecords().size() == 1 && !p.a.Differences() && !p.b.Differences());
    p.b.MouseMove(300, 260); CHECK(p.b.Now().balls[0].at.x <= kLineX);
    // The one who watches waits at 0 for the other one's word
    for (int k = 0; k < 200; ++k) p.a.Update(200);
    CHECK(p.a.Now().timeLeft == 0 && !p.a.Mine() && p.Good() && p.a.TakeRecords().empty());
    p.a.TimeUp(); CHECK(p.a.TakeOutgoing().empty() && !p.a.Mine());                     // not mine to end
    // It stands still while balls roll and until my shot has been seen, and is full again afterwards
    Spot(p.b); Shoot(p.b, 0, 1); p.Settle(); CHECK(p.Good()); for (Session* s : {&p.a, &p.b}) CHECK(s->Now().timeLeft > 4);
    { Pair q(4); q.a.SetClock(2, true); q.Step(200); Shoot(q.a, 0, 1); for (int k = 0; k < 400; ++k) q.a.Update(100); CHECK(q.a.Waiting() && q.a.Now().timeLeft == 2 && q.a.TakeRecords().size() == 1); }
    // It comes while the shot before still rolls here
    { Pair q(3); q.Step(50); Shoot(q.a, 0, .35); auto m = q.a.TakeOutgoing(); for (Bytes& x : m) q.b.Receive(x.data(), x.size());
      while (q.b.Now().phase == Phase::Rolling) q.b.Update(1000);
      q.b.Update(1); CHECK(q.b.Mine()); q.b.TimeUp(); CHECK(!q.b.Mine()); for (Bytes& x : q.b.TakeOutgoing()) q.a.Receive(x.data(), x.size());
      CHECK(q.a.Now().phase == Phase::Rolling && q.Good() && q.a.TakeRecords().size() == 1); q.Settle(); CHECK(q.Good() && q.a.Mine() && q.a.Now().game.foul == Foul::Time && q.a.TakeRecords().size() == 1 && !q.a.Differences() && !q.b.Differences()); }
}

// Single rules, one message each. What is tried here must be refused, and only because of the one thing that is wrong.
static void TestRefused() {
    struct Offset { enum { Number = 5, Placed = 9, Place = 10, Speed = 18, Roll = 26, Power = 30, Pockets = 34, TuningNumber = 38, Before = 42 }; };
    const auto set = [](Bytes& b, size_t at, i32 v) { for (int k = 0; k < 4; ++k) b[at + k] = uint8_t(uint32_t(v) >> (8 * k)); };
    const auto get = [](const Bytes& b, size_t at) { uint32_t v = 0; for (int k = 0; k < 4; ++k) v |= uint32_t(b[at + k]) << (8 * k); return i32(v); };
    const auto shot = [](Pair& p) { Shoot(p.a, 0, .35); p.Settle(); CHECK(p.b.Now().game.foul == Foul::Break); p.b.MouseDown(320, 250); p.b.MouseUp(320, 250); Shoot(p.b, 0, 1); auto o = p.b.TakeOutgoing(); CHECK(o.size() == 1); return o[0]; };       // the joiner's, with the ball put down
    const auto answer = [](Session& s, const Bytes& b) { s.Receive(b.data(), b.size()); return s.Broken() == Trouble::Refused; };
    { Pair p(3); p.Step(50); const Bytes b = shot(p); CHECK(!answer(p.a, b) && p.a.Now().phase == Phase::Rolling && !p.a.Differences()); CHECK(answer(p.a, b)); }       // the same one twice
    { Pair p(3); p.Step(50); const Bytes b = shot(p); CHECK(answer(p.b, b)); }                                                      // my own, back to me
    int n = 0;
    const auto bad = [&](size_t at, i32 v) { Pair p(3); p.Step(50); Bytes b = shot(p); if (at == Offset::Placed) b[at] = uint8_t(v); else set(b, at, v); CHECK(answer(p.a, b)); CHECK(p.a.TakeRecords().size() == 1); ++n; };
    bad(Offset::Number, 1); bad(Offset::Number, 3); bad(Offset::Placed, 0); bad(Offset::Placed, 2);
    bad(Offset::Place, 0); bad(Offset::Place, -5000000); bad(Offset::Place, 0x7FFFFFFF); bad(Offset::Place, i32(0x80000000)); bad(Offset::Place, i32(kW)); bad(Offset::Place + 4, i32(kH - kR + 65536)); bad(Offset::Place + 4, i32(0x80000000));
    bad(Offset::Speed, i32(kMaxSpeed + 9000)); bad(Offset::Speed, 0x7FFFFFFF); bad(Offset::Speed, i32(0x80000000)); bad(Offset::Speed, 0); bad(Offset::Speed + 4, i32(kMaxSpeed));
    for (size_t at : {Offset::Roll, Offset::Power, Offset::Pockets}) for (i32 v : {0, -1, 100000, 1001, 999}) bad(at, v);        // out of range, or not what the host has set
    bad(Offset::TuningNumber, 1); bad(Offset::TuningNumber, -1);
    { Pair p(3); p.Step(50); Bytes b = shot(p); const Point one = p.a.Now().balls[1].at; set(b, Offset::Place, i32((one.x - kTableX + 12) * 65536)); set(b, Offset::Place + 4, i32((one.y - kTableY) * 65536)); CHECK(answer(p.a, b)); }     // on another ball
    // The tables themselves: a ball that lies in another one, and one that comes back from a pocket
    for (int which = 0; which < 2; ++which) { Pair p(3); p.Step(50); Bytes b = shot(p); size_t at = Offset::Before; if (which) at += 2 + 16 * 8 + 8;
        const size_t two = at + 2 + 2 * 8, three = at + 2 + 3 * 8; set(b, two, get(b, three) + 65536); set(b, two + 4, get(b, three + 4)); CHECK(answer(p.a, b)); }
    // Out of turn: the joiner plays before the host has
    { Pair p(3), q(3, 1); p.Step(50); q.Step(50); Shoot(q.b, 0, 1); auto o = q.b.TakeOutgoing(); CHECK(answer(p.a, o.back())); }
    { Pair p(3); p.Step(50); Bytes b = {2, 7, 0, 0, 0, 1, 0, 0, 0, 0xE8, 3, 0, 0, 0xE8, 3, 0, 0, 0xE8, 3, 0, 0, 30, 0}; CHECK(answer(p.a, b)); }     // the joiner sets the tuning
    { Pair p(3); p.a.SetClock(30, true); p.Step(200); Bytes b = p.sent[0].front(); for (const Bytes& x : p.sent[0]) if (x[0] == 2) b = x; CHECK(b[0] == 2 && b.size() == 23 && b[21] == 30); b[5] = 2; b[21] = 0x11; b[22] = 0x0E; CHECK(answer(p.b, b)); }      // 3601 seconds
    // The break must be played from behind the line
    { Pair p(3); p.Step(50); Shoot(p.a, 3.14159265, .1); p.Settle(); CHECK(p.b.Now().game.breaking); p.b.MouseDown(240, 250); p.b.MouseUp(240, 250); Shoot(p.b, 0, 1); Bytes b = p.b.TakeOutgoing().back(); set(b, Offset::Place, i32(kW / 4 + 1)); CHECK(answer(p.a, b)); }
    // The end of the time: out of turn, for another turn, twice, cut off
    const auto late = [](int number) { Bytes b = {5, 7, 0, 0, 0, uint8_t(number), 0, 0, 0}; b.resize(17); return b; };
    { Pair p(3); p.Step(50); CHECK(answer(p.a, late(1))); } { Pair p(3); p.Step(50); CHECK(answer(p.b, late(2))); }
    { Pair p(3); p.Step(50); CHECK(!answer(p.b, late(1)) && p.b.Mine() && p.b.Now().game.foul == Foul::Time && p.b.Differences() == 1); CHECK(answer(p.b, late(1))); }       // the wrong fingerprint is only noted
    { Pair p(3); p.Step(50); Bytes b = late(1); b.pop_back(); CHECK(answer(p.b, b)); } { Pair p(3); p.Step(50); Bytes b = late(1); b.push_back(0); CHECK(answer(p.b, b)); }
    { Pair p(3); p.Step(50); Shoot(p.a, 0, .35); CHECK(answer(p.a, late(2))); }         // before he can have seen my shot
    { Pair p(3); p.Step(50); Bytes b = {4, 7, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8}; CHECK(answer(p.b, b)); }        // seen, without a shot
    { Pair p(3); p.Step(50); Bytes b = shot(p); b[1] = 8; CHECK(!answer(p.a, b) && p.a.Now().phase == Phase::Placing); }     // of another game: nothing happens
    { Pair p(3); CHECK(answer(p.a, {})); } { Pair p(3); p.a.Receive(nullptr, 20); CHECK(p.a.Broken() == Trouble::Refused); }
    std::printf("%d shots with one thing wrong\n", n);
}

int main(int c, char** v) {
    const int games = c > 1 ? std::atoi(v[1]) : 40, first = c > 2 ? std::atoi(v[2]) : 0;
    TestWatching(); TestClock(); TestRefused(); TestHostile(c > 1 ? games * 5 : 300);
    Totals plain, bent;
    for (int k = 0; k < games; ++k) WholeGame(first + k, k % 6 == 5, k % 6 == 5 ? bent : plain);
    std::printf("%ld games, %ld shots, %ld turns ended by the clock, no difference; the picture stood still %ld times\n", plain.games, plain.shots, plain.late, plain.slow);
    std::printf("%ld games with %ld changed tables, %ld differences seen; the longest wait %.0f s\n", bent.games, bent.bent, bent.differences, std::max(plain.longestQuiet, bent.longestQuiet) / 1000.);
    CHECK(games < 12 || bent.differences >= bent.bent);
    return Done();
}
