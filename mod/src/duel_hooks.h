// Between game.cpp and duel_game.cpp. An address can be hooked only once, so game.cpp keeps
// its hooks and passes on what happens on a board that it opened for duel_game.cpp.
#pragma once
#include "pvp.h"
#include <array>

namespace pvp {
namespace game {

struct DuelRules {
    std::array<int, 2> character{};
    std::array<std::string, 2> names;
    int first = 0;
    bool goAgain = false;               // a ball in the bucket: it comes back, and the same player goes again
    int balls = 6;                      // each player's
    int greens = 2;                     // green pegs in the whole game, one at a time
    bool missCosts = true;              // a quarter of the points for a shot without an orange peg
    int bucket = 0;                     // ticks for its way there and back; 0: up to the game
    std::array<int, 2> points{};        // at the start
    // All of these are set. They run inside the game's code, except `frame` and `closed`.
    void (*ready)() = nullptr;          // the first turn begins, also after a restart
    void (*turn)() = nullptr;           // any later turn begins
    void (*again)() = nullptr;          // the next turn is such a second go. `turn` follows
    void (*over)() = nullptr;           // the game has ended
    void (*firing)(void* logic) = nullptr;  // before the game looks at the aim and the click, every tick
    void (*shot)() = nullptr;           // just before the game sets a shot up
    uint32_t (*draw)(uint32_t what) = nullptr;  // a random number that is the same on both PCs
    void (*frame)() = nullptr;          // between two frames, before Events::onFrame
    void (*closed)() = nullptr;         // that board is gone
    // These three may be null.
    int (*oranges)() = nullptr;         // how many orange pegs a new board gets; 0: up to the game
    void (*ended)() = nullptr;          // the balls of a shot are gone, and the game is about to count it
    bool (*decided)() = nullptr;        // it has, and no second go follows. True: the game ends here, by points
};

// Opens the game's own Duel, for two people, with the same pegs on both PCs from the level's seed.
// Until that board is gone: no profile, high score or save writes, no undo or replay, no pause without
// focus, and the end of the level is held. Call from onFrame only. False: still what it was, or no board.
bool StartDuel(const LevelRef& level, const DuelRules& rules);
void* DuelBoard();                      // the Board, while it is the one on screen
bool DuelLoading();                     // its first turn has not begun
void RunFrame();                        // Events::onFrame, once more before the game closes

} // namespace game
} // namespace pvp
