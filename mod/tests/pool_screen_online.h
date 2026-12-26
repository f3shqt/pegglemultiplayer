// Part of test_pool_screen.cpp: a game with a player at another PC.
#pragma once
#include "../src/pool/pool_online.h"

static ps::Online Friends(int me) {
    ps::Online o; o.me = me; o.names[0] = "Alex"; o.names[1] = "Robin"; o.wins[0] = 2; o.wins[1] = 1;
    return o;
}
static Fake& OnlineScene(const ps::Online& o, int breaks = 0) {
    ps::Close(); ps::g_tuning = Tuning(); g_menu = g_mouseKnown = true;
    auto f = std::make_shared<Fake>(); f->Start(breaks); g_fake = f.get();
    ps::OpenOnline(f, 7, o);
    g_clock += 5; ps::Frame(); g_played.clear();
    return *g_fake;
}

static void Clear(Fake& f, int color) { for (int i = 1; i < pool::kBalls; ++i) if (pool::ColorOf(i) == color) f.v.balls[i].in = false; }

static void TestOnlinePictures() {
    ps::Online a = Friends(0), b = Friends(1);
    // Whose turn it is, on both sides
    a.mine = true; { Fake& f = OnlineScene(a); ps::g.banner.since = g_clock - 0.6; (void)f; Shot("o01_you_break"); CHECK(Shows("You break") && Shows("Alex") && Shows("Robin") && Shows("your turn") && Shows("Esc: leave") && !Shows("Player")); }
    { Fake& f = OnlineScene(b); ps::g.banner.since = g_clock - 0.6; (void)f; Shot("o02_they_break"); CHECK(Shows("Alex breaks") && Shows("Alex is aiming") && !Shows("your turn")); }
    { Fake& f = OnlineScene(b); Middle(f, 0, 0); Aim(f, 3); f.v.pulling = true; f.v.power = 0.7; Shot("o03_they_pull"); CHECK(Shows("Alex pulls back") && Shows("70%")); }
    { Fake& f = OnlineScene(b); Middle(f, 0, 0); f.v.phase = Phase::Placing; f.v.placeOk = true; Shot("o04_they_place"); CHECK(Shows("Alex places the cue ball")); }
    { ps::Online c = b; c.slow = true; Fake& f = OnlineScene(c); Middle(f, 0, 0); Aim(f, 3); Shot("o05_slow"); CHECK(Shows("Still waiting for Alex. Esc: leave")); }
    { ps::Online c = a; c.mine = false; c.waiting = true; Fake& f = OnlineScene(c); Middle(f, 0, 0); Aim(f, 3); Shot("o06_waiting"); CHECK(Shows("Waiting for Robin")); }
    // What happened
    { Fake& f = OnlineScene(b); Middle(f, 1, 0); f.v.phase = Phase::Placing; f.v.placeOk = true; ps::Online c = b; c.mine = true; ps::SetOnline(c);
      Tell(What::Foul, 3); Tell(What::TurnChanged, 1); ps::Frame(); g_clock += 0.4; Shot("o07_ball_in_hand"); CHECK(Shows("Your turn: ball in hand") && Shows("You place the cue ball")); }
    { Fake& f = OnlineScene(a); Middle(f, 1, 0); f.v.phase = Phase::Placing; f.v.placeOk = true; ps::Online c = a; c.mine = false; ps::SetOnline(c);
      Tell(What::Foul, 1); Tell(What::EightBack, 8); Tell(What::TurnChanged, 1); ps::Frame(); g_clock += 0.4; Shot("o08_foul"); CHECK(Shows("Robin: ball in hand") && Shows("Robin places the cue ball")); }
    for (int me = 0; me < 2; ++me) { Fake& f = OnlineScene(me ? b : a); Middle(f, 0, 0); Tell(What::ColorsChosen, 1); ps::Frame(); g_clock += 0.6; Shot("o09_colors" + std::to_string(me));
      CHECK(Shows(me ? "Alex has orange, you have blue" : "You have orange, Robin has blue")); }
    { Fake& f = OnlineScene(a); Middle(f, 0, 0); Aim(f, 3); ps::Online c = a; c.differences = 1; ps::SetOnline(c); Tell(What::Shot, 3, 0.5, {250, 370});     // the shot that brought it
      ps::Frame(); g_clock += 0.3; Shot("o10_different"); CHECK(Shows("The two tables were not the same")); ps::SetOnline(c); Pass(30); Paint(); CHECK(!Shows("The two tables were not the same")); }
    // The panel belongs to the host
    { Fake& f = OnlineScene(a); Middle(f, 0, 0); Aim(f, 3); Press('T'); Paint(); CHECK(Click(ps::RollMore)); Paint(); CHECK(f.t.rollPerMille == 1100 && Shows("110%")); Shot("o11_panel_host"); CHECK(ps::LastTuning() == f.t); }
    { ps::Online c = b; Fake& f = OnlineScene(c); Middle(f, 1, 0); Aim(f, 15); f.SetTuning({1300, 900, 1100}); Press('T'); Paint(); CHECK(Click(ps::RollMore) && f.t.rollPerMille == 1300); Shot("o12_panel_joiner");
      CHECK(Shows("Only Alex can change this") && Shows("Off") && Shows("130%") && ps::LastTuning() == Tuning()); }
    // Leaving
    { Fake& f = OnlineScene(a); Middle(f, 0, 0); Aim(f, 3); Press(VK_ESCAPE); Pass(0.1); Shot("o13_leave"); CHECK(Shows("Robin wins if you do")); Pass(1); Paint(); CHECK(ps::TakeWish() == ps::Wish::None); Click(ps::QuitBtn); Pass(0.2);
      CHECK(ps::TakeWish() == ps::Wish::Leave && ps::TakeWish() == ps::Wish::None && ps::IsOpen()); }
    // The end
    for (int me = 0; me < 2; ++me) for (int winner = 0; winner < 2; ++winner) {
        ps::Online c = me ? b : a; Fake& f = OnlineScene(c); Middle(f, winner, 0); f.v.phase = Phase::Over; f.v.game.over = true; f.v.game.winner = winner; f.v.balls[8].in = false; Clear(f, winner ? 2 : 1);
        Tell(What::GameOver, winner); ps::Frame(); Pass(1.2); CHECK(ps::g.front == ps::Front::Table);      // the match says when
        c.over = true; c.winner = winner; ++c.wins[winner]; c.mine = false; ps::SetOnline(c); ps::Frame(); CHECK(ps::g.front == ps::Front::Result); g_clock += 1;
        const std::string n = std::to_string(me) + std::to_string(winner); Shot("o14_result" + n); CHECK(Shows(me == winner ? "You win!" : winner ? "Robin wins!" : "Alex wins!") && Shows("Alex:  " + std::to_string(c.wins[0])) && Shows("Play again") && Shows("Change") == (me == 0));
        CHECK(Shows(me == winner ? "You potted the 8-ball." : winner ? "Robin potted the 8-ball." : "Alex potted the 8-ball."));
        Press(VK_ESCAPE); Pass(0.3); CHECK(ps::TakeWish() == ps::Wish::None);           // a friend may still want to go on
        if (!me) { Press(VK_TAB); CHECK(ps::g.focus == ps::ChangeBtn); Press(VK_RETURN); Pass(0.3); CHECK(ps::TakeWish() == ps::Wish::Change); Press(VK_LEFT); CHECK(ps::g.focus == ps::AgainBtn); }
        c.theyAgreed = true; ps::SetOnline(c); Shot("o15_they_agreed" + n); CHECK(Shows(me ? "Alex is ready" : "Robin is ready"));
        Press(VK_RETURN); Pass(0.3); CHECK(ps::TakeWish() == ps::Wish::Again); c.theyAgreed = false; c.iAgreed = true; ps::SetOnline(c); Shot("o16_i_agreed" + n); CHECK(Shows(me ? "Waiting for Alex" : "Waiting for Robin"));
        Press(VK_RETURN); Pass(0.3); CHECK(ps::TakeWish() == ps::Wish::None);
        c.iAgreed = false; c.ended = (me ? "Alex" : "Robin") + std::string(" left the game"); ps::SetOnline(c); Shot("o17_left_after" + n); CHECK(!Shows("Play again") && Shows("left the game"));
        Click(ps::LeaveBtn); Pass(0.2); CHECK(ps::TakeWish() == ps::Wish::Leave);
    }
    // Somebody leaves in the middle, also while the question is open
    for (int ask = 0; ask < 2; ++ask) { ps::Online c = b; Fake& f = OnlineScene(c); Middle(f, 0, 0); Aim(f, 3); if (ask) { Press(VK_ESCAPE); Pass(1); }
      c.over = true; c.winner = 1; c.ended = "Alex left the game"; ps::SetOnline(c); Pass(1.5); Shot("o18_left_in_game" + std::to_string(ask)); CHECK(Shows("You win!") && Shows("Alex left the game") && !Shows("Play again") && Shows("Games won")); }
    // The longest names in every text
    for (const char* name : {"WWWWWWWWWWWWWWWWWWWWWWWW", "Bartholomew the Third III"}) for (int me = 0; me < 2; ++me) {
        ps::Online c = Friends(me); c.names[0] = c.names[1] = name; Fake& f = OnlineScene(c); const std::string n = std::string(1, name[0]) + std::to_string(me); const bool real = std::exchange(g_real, false);      // names may be cut
        Middle(f, 1 - me, 0); Aim(f, 3); Shot("o19_long_aim" + n);
        f.v.phase = Phase::Placing; Tell(What::Foul, 1); Tell(What::EightBack, 8); Tell(What::TurnChanged, 1 - me); ps::Frame(); g_clock += 0.4; Shot("o20_long_foul" + n); CHECK(!real || Shows("places the cue ball"));      // with guessed letters it may be cut
        Tell(What::ColorsChosen, 1); ps::Frame(); g_clock += 0.4; Shot("o21_long_colors" + n); CHECK(Shows("ave blue") || Shows("has blue"));
        f.v.phase = Phase::Over; f.v.game.over = true; f.v.game.winner = 1 - me; f.v.balls[8].in = false; f.v.game.foul = Foul::CueBall; f.v.game.turn = me; c.over = true; c.winner = 1 - me; c.theyAgreed = true; ps::SetOnline(c); Pass(1.5); Shot("o22_long_result" + n);
        CHECK(Shows("wins!") && Shows("is ready. It starts when you are too.") && Shows(":  2") && Shows("with the 8-ball."));
        f.v.game.turn = 1 - me; f.v.game.foul = Foul::None; Paint(); CHECK(Shows(" potted the 8-ball."));
        g_real = real;
    }
    ps::Close();
}

// The clock: both see it, the host switches it, and it runs out for the one whose turn it is.
static void TestOnlineClock() {
    ps::Online a = Friends(0), b = Friends(1); a.clock = b.clock = true;
    { Fake& f = OnlineScene(a); Middle(f, 0, 0); Aim(f, 3); a.mine = true; ps::SetOnline(a); f.v.timeLeft = 18.4; Shot("o23_clock_mine"); CHECK(Shows("19") && !ps::g_shotClock);
      Press('T'); Paint(); CHECK(Shows("30 sec") && Click(ps::ClockBtn) && f.clock == 0 && !ps::g_shotClock); a.clock = false; ps::SetOnline(a); Paint(); CHECK(Shows("Off") && Click(ps::ClockBtn) && f.clock == pool::kShotSeconds); a.clock = true; }
    { Fake& f = OnlineScene(b); Middle(f, 0, 0); Aim(f, 3); f.v.timeLeft = 3.2; Shot("o24_clock_theirs"); CHECK(Shows("4"));
      Press('T'); Paint(); CHECK(Shows("30 sec") && Click(ps::ClockBtn) && f.clock == -1); }       // not the joiner's to change
    { Fake& f = OnlineScene(a); Middle(f, 1, 0); f.v.phase = Phase::Placing; f.v.placeOk = true; f.v.timeLeft = 30; ps::Online c = a; c.mine = false; ps::SetOnline(c);
      Tell(What::Foul, 6); Tell(What::TurnChanged, 1); ps::Frame(); CHECK(ps::g.timeUp == g_clock); g_clock += 0.4; Shot("o25_time_up"); CHECK(Shows("Foul: the time is up. Robin places the cue ball")); }
}

static void TestOnlineInput() {
    // The other one's pull is not ours: Esc asks, the mouse is not caught
    ps::Online b = Friends(1); { Fake& f = OnlineScene(b); Middle(f, 0, 0); f.v.pulling = true; f.v.power = .5; Paint(); Press(VK_ESCAPE); ps::Frame(); CHECK(ps::g.front == ps::Front::Ask && Shows("Alex pulls back")); }
    { Fake& f = OnlineScene(b); Middle(f, 0, 0); Paint(); Send(WM_LBUTTONDOWN, MK_LBUTTON, At(400, 300)); CHECK(!ps::g_capture); Send(WM_LBUTTONUP, 0, At(400, 300)); (void)f; }
    // While one of Peggle's own windows is open the game goes on, and it is there again afterwards
    { Fake& f = OnlineScene(b); Middle(f, 0, 0); f.v.phase = Phase::Rolling; g_menu = false; Tell(What::Potted, 3, .5, {680, 172}); Pass(0.5); CHECK(f.events.empty() && ps::g.tube.size() == 1 && ps::IsOpen()); g_menu = true; Pass(0.1); Paint(); CHECK(!g_calls.empty()); }
    // A new game replaces the one before, with the same mouse
    { OnlineScene(b); ps::g.x = 300; ps::g.y = 300; auto next = std::make_shared<Fake>(); ps::OpenOnline(next, 9, b); CHECK(ps::g.play == next && ps::g.x == 300 && ps::g.front == ps::Front::Table); g_fake = nullptr; }
    // Offline is as before
    ps::Close(); ps::SetOnline(b); CHECK(!ps::IsOpen() && !ps::g.online); Scene(); Paint(); CHECK(Shows("Player 1") && Shows("Esc: main menu"));
    ps::OpenOnline(nullptr, 1, b); CHECK(!ps::g.online);
}

// The real thing: my mouse on this screen, the other player on another PC.
static void TestOnlineGame() {
    auto a = std::make_shared<pool::Session>(1, 3, 0, 0, Tuning()); pool::Session b(1, 3, 1, 0, Tuning());
    ps::Close(); g_menu = true; ps::Online o = Friends(0);
    const auto frame = [&](int n) { for (int k = 0; k < n; ++k) {
        g_clock += 0.02; a->Update(20); b.Update(20); for (auto& m : a->TakeOutgoing()) b.Receive(m.data(), m.size()); for (auto& m : b.TakeOutgoing()) a->Receive(m.data(), m.size());
        o.mine = a->Mine(); o.waiting = a->Waiting(); if (ps::g.online) ps::SetOnline(o); ps::Frame(); } };
    ps::OpenOnline(a, 3, o); frame(10); Paint();
    const auto look = [&](double x, double y, unsigned w = 0) { Send(WM_MOUSEMOVE, w, At(x, y)); };
    CHECK(a->Now().phase == Phase::Placing); look(200, 312); Send(WM_LBUTTONDOWN, MK_LBUTTON, At(200, 312)); Send(WM_LBUTTONUP, 0, At(200, 312)); frame(5); CHECK(a->Now().phase == Phase::Aiming);
    look(100, 312); Send(WM_LBUTTONDOWN, MK_LBUTTON, At(100, 312)); CHECK(ps::g_capture); look(125, 312, MK_LBUTTON); Send(WM_LBUTTONUP, 0, At(125, 312)); CHECK(a->Now().phase == Phase::Rolling);      // away from the balls: a foul
    frame(400); CHECK(b.Mine() && !a->Mine() && b.Now().phase == Phase::Placing); b.MouseMove(420, 250); frame(10); Shot("o30_live_placing"); CHECK(Shows("Robin places the cue ball")); CheckBalls("o30_live_placing");
    b.MouseDown(420, 250); b.MouseUp(420, 250); b.MouseMove(560, 300); b.MouseDown(560, 300); b.MouseMove(480, 270); frame(10); Shot("o31_live_pull"); CHECK(Shows("Robin pulls back") && a->Now().power > .4); CheckBalls("o31_live_pull");
    b.MouseUp(480, 270); frame(15); Shot("o32_live_rolling"); CHECK(a->Now().phase == Phase::Rolling); CheckBalls("o32_live_rolling"); frame(900);
    CHECK(a->Now().phase != Phase::Rolling && a->Broken() == pool::Trouble::None && b.Broken() == pool::Trouble::None && !a->Differences());
    ps::Close();
}
// The original mouse path, including its conversion from three window sizes.
// Include both host and guest strokes, placements, ticks and resulting tables.
static void TestMouseBits() {
    uint64_t all = 14695981039346656037ull;
    const auto add = [&](uint64_t word) { all = (all ^ word) * 1099511628211ull; };
    for (int i = 0; i < 24; ++i) {
        ps::Close();
        const int me = i % 2;
        const uint32_t seed = 501 + i;
        auto play = std::make_shared<pool::Session>(1, seed, me, me, Tuning{});
        auto o = Friends(me);
        o.mine = play->Mine();
        ps::OpenOnline(play, seed, o);
        g_scale = i % 3 == 0 ? 1 : i % 3 == 1 ? 1.35 : 1.8;
        const auto cue = At(180 + i * 3, 293 + i * 5 % 41);
        const auto aim = At(480 + i, 298 + i * 7 % 29);
        const auto pull = At(480 + i - 30 - i * 5, 303 + i * 7 % 29);
        CHECK(Send(WM_LBUTTONDOWN, MK_LBUTTON, cue) && Send(WM_LBUTTONUP, 0, cue));
        CHECK(play->Now().phase == Phase::Aiming);
        CHECK(Send(WM_MOUSEMOVE, 0, aim) && Send(WM_LBUTTONDOWN, MK_LBUTTON, aim));
        CHECK(Send(WM_MOUSEMOVE, MK_LBUTTON, pull) && Send(WM_LBUTTONUP, 0, pull));
        const auto records = play->TakeRecords();
        CHECK(records.size() == 1 && play->Now().phase == Phase::Rolling);
        if (records.size() != 1) continue;
        const auto& r = records.front();
        add(r.stroke.place.x); add(r.stroke.place.y);
        add(r.stroke.v.x); add(r.stroke.v.y);
        add(r.ticks); add(pool::HashOf(r.before)); add(pool::HashOf(r.after));
    }
    g_scale = 1;
    ps::Close();
    printf("  24 ordinary mouse shots: %016llX\n", all);
    CHECK(all == 0x8494312DAF80F4ADull);     // measured before fine aiming
}

static void TestOnlineFineAim() {
    // Even a late repeat from the previous turn must leave the other player alone.
    ps::Online o = Friends(0); o.mine = true;
    Fake& f = OnlineScene(o);
    CHECK(Down(VK_RIGHT) && Wheel(60));
    const double angle = f.v.angle;
    o.mine = false; o.waiting = true; ps::SetOnline(o);
    Paint(); CHECK(!Shows("fine aim") && Wheel(120));
    f.v.game.turn = 1; o.waiting = false; ps::SetOnline(o);
    CHECK(Press(VK_LEFT) && Wheel(-240) && f.v.angle == angle);
    f.v.game.turn = 0; o.mine = true; ps::SetOnline(o);
    CHECK(Send(WM_KEYDOWN, VK_RIGHT, 0x40000001) && Up(VK_RIGHT) && Wheel(60) && f.v.angle == angle);

    for (int me : {0, 1}) {
        ps::Close();
        auto local = std::make_shared<pool::Session>(1, 7, me, me, Tuning{});
        pool::Session peer(1, 7, 1 - me, me, Tuning{});
        o = Friends(me); o.mine = local->Mine();
        ps::OpenOnline(local, 7, o);
        const auto exchange = [&] {
            local->Update(50);
            for (const auto& m : local->TakeOutgoing()) peer.Receive(m.data(), m.size());
            peer.Update(50);
            for (const auto& m : peer.TakeOutgoing()) local->Receive(m.data(), m.size());
        };
        exchange();
        const auto cue = At(220, 312), aim = At(460, 315), other = At(460, 314), pull = At(332, 311);
        CHECK(Send(WM_LBUTTONDOWN, MK_LBUTTON, cue) && Send(WM_LBUTTONUP, 0, cue));
        CHECK(Send(WM_MOUSEMOVE, 0, aim));
        const double coarse = local->Now().angle;
        CHECK(Press(VK_LEFT) && Wheel(240));
        const double fine = local->Now().angle;
        CHECK(std::abs(coarse - fine - 3 * ps::kPi / 1800.) < 1e-6);
        CHECK(Send(WM_MOUSEMOVE, 0, aim) && local->Now().angle == fine);
        CHECK(Send(WM_LBUTTONDOWN, MK_LBUTTON, aim) && local->Now().angle == fine);
        CHECK(Send(WM_LBUTTONUP, 0, aim) && local->Now().angle == fine); // no power
        CHECK(Send(WM_MOUSEMOVE, 0, other) && std::abs(local->Now().angle - std::atan2(2., 240.)) < 1e-6);
        CHECK(Send(WM_MOUSEMOVE, 0, aim) && local->Now().angle == coarse);
        CHECK(Press(VK_RIGHT) && Send(WM_LBUTTONDOWN, MK_LBUTTON, aim));
        CHECK(Send(WM_MOUSEMOVE, MK_LBUTTON, pull) && Press(VK_ESCAPE));
        CHECK(!local->Now().pulling && !ps::g_capture && Send(WM_LBUTTONUP, 0, pull));
        CHECK(local->TakeRecords().empty());
        CHECK(Send(WM_MOUSEMOVE, 0, aim) && Wheel(-3 * WHEEL_DELTA));
        const double strike = local->Now().angle;
        CHECK(std::abs(strike - coarse - 3 * ps::kPi / 1800.) < 1e-6);
        exchange();
        CHECK(std::abs(peer.Now().angle - strike) < 1e-6);
        peer.FineAim(90);
        CHECK(std::abs(peer.Now().angle - strike) < 1e-6);
        CHECK(Send(WM_LBUTTONDOWN, MK_LBUTTON, aim) && Send(WM_MOUSEMOVE, MK_LBUTTON, pull));
        CHECK(Press(VK_LEFT) && Wheel(120) && local->Now().pulling && local->Now().angle == strike);
        CHECK(Send(WM_LBUTTONUP, 0, pull));
        exchange();
        const auto here = local->TakeRecords(), there = peer.TakeRecords();
        CHECK(here.size() == 1 && there.size() == 1 && !peer.Differences() && !local->Differences());
        if (here.size() == 1 && there.size() == 1) {
            const auto v = here[0].stroke.v, w = there[0].stroke.v;
            CHECK(std::abs(std::atan2(double(v.y), double(v.x)) - strike) < 1e-5);
            CHECK(v.x == w.x && v.y == w.y && here[0].ticks == there[0].ticks);
            CHECK(pool::HashOf(here[0].after) == pool::HashOf(there[0].after));
        }
    }
    ps::Close();
}

static void TestOnline() { TestOnlinePictures(); TestOnlineClock(); TestOnlineInput(); TestOnlineGame(); TestMouseBits(); TestOnlineFineAim(); }
