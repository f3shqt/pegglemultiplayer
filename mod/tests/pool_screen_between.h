// Part of test_pool_screen.cpp: more pictures than ticks. They must not change the game, and show an even movement.
#pragma once
#include <random>

static uint64_t Bits(const View& v) {
    uint64_t h = 1469598103934665603u;
    const auto add = [&](const auto& x) { for (const unsigned char* p = reinterpret_cast<const unsigned char*>(&x), *e = p + sizeof x; p != e; ++p) h = (h ^ *p) * 1099511628211u; };
    for (const pool::BallView& b : v.balls) { add(b.at.x); add(b.at.y); add(b.in); add(b.rolled); add(b.heading.x); add(b.heading.y); }
    add(v.phase); add(v.angle); add(v.power); add(v.pulling); add(v.aimEnd.x); add(v.aimEnd.y); add(v.turnNumber); add(v.timeLeft); add(v.placeOk);
    add(v.game.turn); add(v.game.color[0]); add(v.game.color[1]); add(v.game.over); add(v.game.winner); add(v.game.foul);
    for (int b : v.potted) add(b);
    return h;
}

// A player who does the same at the same tick, whatever has been drawn.
static void PlayTick(int i, std::mt19937& r) {
    const View& v = ps::g.play->Now();
    const auto at = [&](double lo, double hi) { return lo + (hi - lo) * (r() % 1000) / 1000.0; };
    if (i % 7 || !ps::Mine()) return;
    if (v.phase == Phase::Placing) {
        const double x = v.game.breaking ? at(140, 250) : at(140, 660), y = at(190, 430);
        Send(WM_MOUSEMOVE, 0, At(x, y)); Send(WM_LBUTTONDOWN, MK_LBUTTON, At(x, y)); Send(WM_LBUTTONUP, 0, At(x, y));
    } else if (v.phase == Phase::Aiming) {
        const Point c = v.balls[0].at, to = v.balls[v.game.breaking ? 1 : 1 + r() % 15].at;
        const double a = std::atan2(to.y - c.y, to.x - c.x), pull = at(60, 150);
        Send(WM_MOUSEMOVE, 0, At(c.x + std::cos(a) * 80, c.y + std::sin(a) * 80));
        Send(WM_LBUTTONDOWN, MK_LBUTTON, At(c.x + std::cos(a) * 80, c.y + std::sin(a) * 80));
        Send(WM_MOUSEMOVE, MK_LBUTTON, At(c.x + std::cos(a) * (80 - pull), c.y + std::sin(a) * (80 - pull)));
        Send(WM_LBUTTONUP, 0, At(c.x + std::cos(a) * (80 - pull), c.y + std::sin(a) * (80 - pull)));
    }
}

// One table with `extra` pictures after each tick, at most. Online it is a session, whose friend never answers: so only its break.
static std::vector<uint64_t> PlayBetween(uint32_t seed, int extra, bool online, int ticks) {
    ps::Close(); ps::g_tuning = Tuning(); ps::g_shotClock = !online; g_menu = g_mouseKnown = true; g_haveArt = true; g_scale = 1;
    g_clock = 5000.0004;
    std::shared_ptr<pool::Session> s;
    ps::Online o = Friends(0);
    uint32_t last = static_cast<uint32_t>(g_clock * 1000);
    if (online) { s = std::make_shared<pool::Session>(1, seed, 0, 0, Tuning()); o.mine = true; o.time = last; ps::OpenOnline(s, seed, o); }
    else ps::Open(seed);
    std::mt19937 player(seed), late(seed + 1), pictures(seed + 2);
    std::vector<uint64_t> all;
    g_played.clear();
    const double from = g_clock;
    for (int i = 1; i <= ticks; ++i) {
        const double tick = from + i * 0.01 + late() % 1000 * 1e-6;       // up to 1 ms late
        const int n = extra ? static_cast<int>(pictures() % (extra + 1)) : 0;
        const double before = g_clock;
        for (int k = 0; k < n; ++k) { g_clock = before + (tick - before) * (k + 0.5) / n; const uint64_t was = Bits(ps::g.play->Now()); Paint2(); CHECK(Bits(ps::g.play->Now()) == was); }
        g_clock = tick;
        if (online) { const uint32_t now = static_cast<uint32_t>(static_cast<uint64_t>(std::floor(g_clock * 1000))); s->Update(now - last); last = now; o.time = now; o.mine = s->Mine(); ps::SetOnline(o); s->TakeOutgoing(); }
        ps::Frame();
        PlayTick(i, player);
        all.push_back(Bits(ps::g.play->Now()) * 31 + g_played.size() * 7 + static_cast<int>(ps::g.front));
        if (ps::g.front == ps::Front::Result) break;
    }
    return all;
}

static void TestBetween() {
    printf("more pictures than ticks\n");
    g_mute = true;
    int games = 0; size_t ticks = 0;
    for (uint32_t seed = 11; seed < 15; ++seed) for (const bool online : {false, true}) {
        const int n = online ? 1000 : 5000;
        const std::vector<uint64_t> none = PlayBetween(seed, 0, online, n), some = PlayBetween(seed, 3, online, n), many = PlayBetween(seed, 9, online, n);
        CHECK(none == some && none == many);
        ++games; ticks += none.size();
    }
    printf("  %d games, %zu ticks: the same to the bit without extra pictures, with up to 3 and up to 9 after each tick\n", games, ticks);

    // Where a ball is drawn: where it was 12 ms ago, as a table says that is only played for that. The session has whole milliseconds.
    for (const bool online : {false, true}) for (const double hz : {144.0, 240.0, 360.0}) {
        ps::Close(); ps::g_tuning = Tuning(); ps::g_shotClock = false; g_haveArt = true; g_clock = 7000.00037;
        std::shared_ptr<pool::Session> s;
        ps::Online o = Friends(0);
        uint32_t last = static_cast<uint32_t>(static_cast<uint64_t>(g_clock * 1000));
        if (online) { s = std::make_shared<pool::Session>(1, 5, 0, 0, Tuning()); o.mine = true; o.time = last; ps::OpenOnline(s, 5, o); }
        else ps::Open(5 | 0);
        auto exact = pool::CreatePlay(); exact->New(5, 0);
        const auto shoot = [](pool::IPlay& p) { p.MouseMove(200, 300); p.MouseDown(200, 300); p.MouseUp(200, 300); p.MouseMove(300, 303); p.MouseDown(300, 303); p.MouseMove(150, 298.5); p.MouseUp(150, 298.5); };
        shoot(*ps::g.play); shoot(*exact);
        CHECK(ps::g.play->Now().phase == Phase::Rolling && exact->Now().phase == Phase::Rolling);
        const double from = online ? std::floor(g_clock * 1000) / 1000 : g_clock;
        double done = 0, next = g_clock + 0.05, most = 0, old = 0; int pictures = 0, hits = 0;
        std::mt19937 late(3);
        for (int i = 1; i < 140; ++i) {
            const double tick = 7000.00037 + i * 0.01 + late() % 1000 * 1e-6;
            for (; next < tick; next += 1 / hz) {
                g_clock = next; Paint2();
                const double to = next - ps::kBehind - from;
                exact->Advance(to - done); done = to;
                for (int b = 0; b < pool::kBalls; ++b) {
                    const pool::BallView &e = exact->Now().balls[b], &now = ps::g.play->Now().balls[b];
                    if (!e.in || !now.in) continue;
                    const double off = std::hypot(ps::g.shown[b].x - e.at.x, ps::g.shown[b].y - e.at.y);
                    if (off > 0.5) ++hits;          // the corner of its way where it hits something is cut off
                    else most = std::max(most, off);
                    old = std::max(old, std::hypot(now.at.x - e.at.x, now.at.y - e.at.y));
                }
                ++pictures;
            }
            g_clock = tick;
            if (online) { const uint32_t now = static_cast<uint32_t>(static_cast<uint64_t>(std::floor(tick * 1000))); s->Update(now - last); last = now; o.time = now; ps::SetOnline(o); s->TakeOutgoing(); }
            ps::Frame();
        }
        printf("  %s, %.0f a second: %d pictures, at most %.3f pixels beside the true way, more in %d of %d places (a hit in that tick); the last tick's place is up to %.1f away\n",
               online ? "online" : "one PC", hz, pictures, most, hits, pictures * pool::kBalls, old);
        CHECK(pictures > 130 * hz / 100 && hits < pictures * pool::kBalls / 25 && old > 5);
    }

    g_mute = false;

    // A ball that is put somewhere does not slide there, one that has fallen is gone, and the cue ball stays at the mouse.
    Fake& f = Scene(); Middle(f, 0, 0); f.v.phase = Phase::Rolling; f.v.balls[3].at = {300, 300};
    const auto tick = [&] { g_clock += 0.01; ps::Frame(); };
    tick(); tick(); tick();
    f.v.balls[3].at = {310, 300}; tick(); g_clock += 0.007; Paint2(); CHECK(std::fabs(ps::g.shown[3].x - 305) < 0.01);
    CHECK(f.advanced > 0); const double was = f.advanced; g_clock += 0.001; Paint2(); CHECK(f.advanced == was && std::fabs(ps::g.shown[3].x - 306) < 0.01);
    g_clock += 0.05; Paint2(); CHECK(ps::g.shown[3].x == 310);      // a late tick: it stops where it was last
    tick(); tick(); f.v.balls[3].at = {500, 300}; tick(); Paint2(); CHECK(ps::g.shown[3].x == 310 || ps::g.shown[3].x == 500);
    g_clock += 0.005; Paint2(); CHECK(ps::g.shown[3].x == 500);
    f.v.balls[3].in = false; tick(); ps::g.shown[3] = {1, 1}; Paint2(); CHECK(ps::g.shown[3].x == 1);
    f.v.balls[3] = {{200, 250}, true, 0, {1, 0}}; tick(); Paint2(); CHECK(ps::g.shown[3].x == 200);
    f.v.phase = Phase::Placing; f.v.placeOk = true; f.v.balls[0].at = {200, 300}; tick(); f.v.balls[0].at = {220, 300}; Paint2(); CHECK(ps::g.shown[0].x == 220);
    // Its key goes through to where the switches are. F8 alone still asks.
    static bool s_ctrl; s_ctrl = true; ps::g_ctrl = [] { return s_ctrl; };
    CHECK(!Down(VK_F8) && ps::g.front == ps::Front::Table);
    s_ctrl = false;
    CHECK(Press(VK_F8) && ps::g.front == ps::Front::Ask);
}
