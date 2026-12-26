// The first live test, on one PC and without a connection: every shot is played twice from the
// same saved board, the second time exactly as the other PC would show it, and compared.
//
// On if there is a folder "solo" next to the mod. It opens a level by itself in the main menu.
#pragma once
#include "duel_game.h"

namespace pvp {
namespace duel {
namespace solo {

struct State {
    void (*log)(const std::string&) = nullptr;
    enum { Waiting, Loading, Mine, Again, Second, Ended } phase = Waiting;
    int frames = 0, shots = 0, different = 0;                   // shots: played twice
    Shot shot;
    Result first;
    IGame* game = nullptr;
};
inline State g;

inline std::string Describe(const Result& r) {
    char hash[12];
    static const char digit[] = "0123456789abcdef";
    for (int i = 0; i < 8; ++i) hash[i] = digit[r.after.hash >> (28 - 4 * i) & 15];
    hash[8] = 0;
    std::string s = "points " + std::to_string(r.score[0].points) + ":" + std::to_string(r.score[1].points) +
                    ", balls " + std::to_string(r.score[0].balls) + ":" + std::to_string(r.score[1].balls) +
                    (r.again ? ", goes again" : "");
    return s + (r.over ? ", game over" : ", board " + std::string(hash));
}

inline GameEvents Events(void (*log)(const std::string&)) {
    g = State();
    g.log = log;
    GameEvents ev;
    ev.loaded = [](bool ok, const std::string& why) {
        g.log(ok ? "solo: level ready, shoot" : "solo: " + why);
        g.phase = ok ? State::Mine : State::Ended;
        g.frames = 0;
    };
    ev.fired = [](const Shot& s) { g.shot = s; };
    ev.settled = [](const Result& r) {
        if (g.phase == State::Mine) {
            g.first = r;
            g.phase = State::Again;
            if (g.game) g.game->LockInput(true);                // no click before the second pass
        } else if (g.phase == State::Second) {
            const Result& a = g.first;
            bool same = a.after.hash == r.after.hash && a.next == r.next && a.over == r.over && a.again == r.again;
            for (int p = 0; p < kPlayers; ++p)
                same = same && a.score[p].points == r.score[p].points && a.score[p].balls == r.score[p].balls;
            ++g.shots;
            if (!same) ++g.different;
            g.log("solo: shot " + std::to_string(g.shots) + (same ? " SAME, " : " DIFFERENT, ") + Describe(a) +
                  (same ? "" : " / " + Describe(r)) + "; different so far: " + std::to_string(g.different));
            g.phase = r.over ? State::Ended : State::Mine;
            g.frames = 0;
        }
    };
    ev.aborted = [] { g.log("solo: the level was closed"); g.phase = State::Ended; };
    ev.note = [](const std::string& what) { g.log("solo: " + what); };
    ev.turn = [] { return static_cast<uint32_t>(g.shots + 1); };
    return ev;
}

// Once per frame, from onFrame, instead of everything that belongs to a match.
inline void Frame(IGame& game) {
    g.game = &game;
    ++g.frames;
    if (g.phase == State::Waiting && g.frames % 120 == 0) {     // false until the main menu is there
        Setup s;
        s.level.stage = 0;
        s.level.level = 0;
        s.level.seed = 20250101;
        s.character = {0, 3};                                   // Bjorn, Splork
        g.phase = State::Loading;
        if (!game.Start(s, {"Bjorn", "Splork"})) g.phase = State::Waiting;
    } else if (g.phase == State::Mine && game.CanShoot() && g.frames % 30 == 0) {
        game.LockInput(false);                                  // whoever's turn it is
    } else if (g.phase == State::Again && (game.CanShoot() || g.first.over)) {
        game.LockInput(true);
        g.phase = State::Second;
        game.RunTo(kNoLimit);
        if (game.Load(g.shot.before) && game.Fire(g.shot)) return;
        g.log("solo: the shot could not be played again");
        g.phase = State::Ended;
    }
}

} // namespace solo
} // namespace duel
} // namespace pvp
