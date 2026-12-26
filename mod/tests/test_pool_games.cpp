// Whole games of 8-ball pool to the end, with a second referee who knows only what the screen hears.
#include "pool_test.h"
#include <algorithm>

// The rules once more, told only from what a screen gets to hear.
struct Referee {
    Game was; int left[3] = {0, 7, 7}, backs = 0; std::vector<int> potted; bool close[kBalls] = {}; int soft = 0, badBreaks = 0;
    void Start(const View& v) {
        was = v.game;
        for (int i = 0; i < kBalls; ++i) { const double x = v.balls[i].at.x - kTableX, y = v.balls[i].at.y - kTableY; close[i] = std::min({x, y, 560 - x, 280 - y}) < 9.6; }
    }
    void Check(const std::vector<Happened>& h, const View& v) {
        int first = 0, firstPot = 0, i = 0; bool cue = false, eight = false, own = false, cushion = false, sure = false; int balls = 0, railed = 0;
        const int me = was.turn, mine = was.color[me]; const bool last = mine ? !left[mine] : !left[1] && !left[2];
        CHECK(!h.empty() && h[0].what == What::Shot && h[0].force > 0);
        size_t k = 1;
        for (; k < h.size() && h[k].what <= What::CuePotted; ++k) {
            const Happened& e = h[k]; CHECK(e.force >= 0 && e.force <= 1 && e.at.x > 60 && e.at.x < 740 && e.at.y > 110 && e.at.y < 520);
            if (e.what == What::BallHit && !first) first = e.ball;
            if (e.what == What::Cushion && first) { cushion = true; sure = sure || !close[e.ball]; if (e.ball && !(railed >> e.ball & 1)) { railed |= 1 << e.ball; ++balls; } }     // one that lay close to a cushion may not count
            if (e.what == What::CuePotted) { CHECK(!cue); cue = true; }
            if (e.what == What::Potted) {
                CHECK(std::find(potted.begin(), potted.end(), e.ball) == potted.end()); potted.push_back(e.ball);
                if (e.ball == 8) eight = true; else { if (!firstPot) firstPot = e.ball; --left[ColorOf(e.ball)]; own = own || ColorOf(e.ball) == mine; }
            }
        }
        const bool wrong = !was.breaking && (last ? first != 8 : mine ? ColorOf(first) != mine : first == 8);
        Foul foul = cue ? Foul::CueBall : !first ? Foul::NothingHit : wrong ? Foul::WrongBall : Foul::None;
        if (was.breaking && kBreakBalls && foul == Foul::None && !firstPot && !eight) { if (balls < kBreakBalls) { foul = Foul::Break; ++badBreaks; } }      // nothing lies at a cushion yet
        else if (kNeedCushion && foul == Foul::None && !firstPot && !eight && !sure && (!cushion || v.game.foul == Foul::NoCushion)) { foul = Foul::NoCushion; ++soft; }
        CHECK(v.game.foul == foul);
        auto next = [&](What w, int ball) { CHECK(k < h.size() && h[k].what == w && h[k].ball == ball); ++k; };
        if (foul != Foul::None) next(What::Foul, int(foul));
        if (eight && !was.breaking) {
            const int winner = last && foul == Foul::None ? me : 1 - me;
            CHECK(v.phase == Phase::Over && v.game.over && v.game.winner == winner); next(What::GameOver, winner); CHECK(k == h.size()); return;
        }
        if (eight) { ++backs; next(What::EightBack, 8); potted.erase(std::find(potted.begin(), potted.end(), 8)); CHECK(v.balls[8].in); }
        bool again = own || (was.breaking && (firstPot || eight));
        if (!mine && !was.breaking && firstPot && foul == Foul::None) { again = true; next(What::ColorsChosen, ColorOf(firstPot)); CHECK(v.game.color[me] == ColorOf(firstPot) && v.game.color[1 - me] == 3 - ColorOf(firstPot)); }
        else CHECK(v.game.color[0] == was.color[0] && v.game.color[1] == was.color[1]);
        if (foul != Foul::None) again = false;
        CHECK(v.game.turn == (again ? me : 1 - me)); if (!again) next(What::TurnChanged, 1 - me);
        CHECK(k == h.size() && v.phase == (foul == Foul::None ? Phase::Aiming : Phase::Placing) && !v.game.over);
        CHECK(v.potted == potted); i = 0; for (const BallView& b : v.balls) i += b.in; CHECK(i == 16 - int(potted.size()));
    }
};

static void TestGames(int games) {
    auto p = CreatePlay(); Random r(77); long shots = 0; int longest = 0, plain = 0, backs = 0, soft = 0, wins[2] = {}; long turns = 0;
    for (int g = 0; g < games; ++g) {
        Tuning t; if (g % 4 == 3) t = {i32(400 + r.Below(3600)), i32(250 + r.Below(1750)), i32(700 + r.Below(701))};
        p->SetTuning(t); p->New(g, g & 1); CHECK(p->Now().phase == Phase::Placing && p->TakeHappened().empty()); if (g % 2) Spot(*p); else Place(*p, r); CHECK(p->Now().balls[0].at.x <= kLineX); Referee ref; int n = 0;
        CHECK(p->Now().phase == Phase::Aiming && p->Now().game.turn == (g & 1) && p->Now().game.breaking && p->Now().turnNumber == 1 && p->Now().potted.empty());
        while (p->Now().phase != Phase::Over && n < 3000) {
            if (p->Now().phase == Phase::Placing) { Place(*p, r); CHECK(p->Now().phase == Phase::Aiming); p->TakeHappened(); }
            const View& v = p->Now(); const double angle = Choose(v, r);
            ref.Start(v); Shoot(*p, angle, v.game.breaking ? 1 : r.In(.2, .8)); ++n;
            const int calls = Roll(*p); CHECK(calls <= kMaxTicks / 10 + 1);
            ref.Check(p->TakeHappened(), p->Now());
        }
        CHECK(p->Now().phase == Phase::Over); if (p->Now().game.winner >= 0) ++wins[p->Now().game.winner];
        shots += n; backs += ref.backs; soft += ref.soft; turns += p->Now().turnNumber; longest = std::max(longest, n); if (g % 4 != 3) plain = std::max(plain, n);
    }
    std::printf("%d games, %ld shots, %ld turns, the longest game %d shots (%d with the normal table), wins %d : %d, the eight fell in %d breaks, no cushion in %d shots\n", games, shots, turns, longest, plain, wins[0], wins[1], backs, soft);
}

// Rare in the games above, so here only breaks, with big pockets, until the eight fell a few times.
static void TestEightInBreak() {
    auto p = CreatePlay(); Random r(6); int breaks = 0, backs = 0; p->SetTuning({1000, 1500, 1400});
    while (backs < 3 && breaks < 3000) {
        Begin(*p, ++breaks, 0); p->TakeHappened(); Referee ref; ref.Start(p->Now()); Shoot(*p, r.In(-.05, .05), 1); Roll(*p); ref.Check(p->TakeHappened(), p->Now()); backs += ref.backs;
    }
    std::printf("the eight fell %d times in %d breaks\n", backs, breaks); CHECK(backs == 3);
}

int main(int c, char** v) { TestEightInBreak(); TestGames(c > 1 ? std::atoi(v[1]) : 150); return Done(); }
