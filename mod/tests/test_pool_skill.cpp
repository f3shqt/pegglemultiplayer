// The three strengths of the computer player for pool, against each other. An argument: how many games of each pair.
#include "pool_test.h"
#include <chrono>

static double g_worst = 0;                                      // ms for one step
static int g_potted[3] = {}, g_shots[3] = {}, g_fouls[3] = {};

// Returns how many games `a` won.
static int Match(Skill a, Skill b, int games) {
    int won = 0;
    for (int n = 0; n < games; ++n) {
        auto p = CreatePlay(); p->SetClock(kShotSeconds, true); p->New(uint32_t(n + 1), n & 1);
        Player players[2] = {Player(uint32_t(n * 2 + 1), 3, a), Player(uint32_t(n * 2 + 2), 3, b)};
        int shots = 0; double quiet = 0;
        while (p->Now().phase != Phase::Over && shots < 2000) {
            const int who = p->Now().game.turn; const Skill skill = who ? b : a;
            const auto begin = std::chrono::steady_clock::now();
            players[who].Step(*p);
            g_worst = std::max(g_worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count());
            p->Advance(.05); quiet += .05;                      // as fast as the bot in the mod
            if (p->Now().phase != Phase::Rolling) continue;
            CHECK(quiet < 12); quiet = 0; ++shots; ++g_shots[int(skill)];
            const bool breaking = p->Now().game.breaking; p->TakeHappened();
            Roll(*p);
            for (const Happened& h : p->TakeHappened()) if (!breaking) { if (h.what == What::Potted) ++g_potted[int(skill)]; if (h.what == What::Foul) ++g_fouls[int(skill)]; }
        }
        CHECK(p->Now().phase == Phase::Over);
        won += p->Now().game.winner == 0;
    }
    return won;
}

int main(int c, char** v) {
    const int games = c > 1 ? std::atoi(v[1]) : 60;
    const int normal = Match(Skill::Normal, Skill::Easy, games), hard = Match(Skill::Hard, Skill::Normal, games);
    std::printf("of %d games normal wins %d against easy, hard wins %d against normal\n", games, normal, hard);
    for (int i = 0; i < 3; ++i) std::printf("skill %d: %d shots, %.2f balls and %.2f fouls a shot\n", i, g_shots[i], double(g_potted[i]) / g_shots[i], double(g_fouls[i]) / g_shots[i]);
    std::printf("the longest step took %.1f ms\n", g_worst);
    CHECK(normal > games * 6 / 10 && hard > games * 7 / 10);
    return Done();
}
