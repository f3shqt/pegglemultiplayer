// The real game behind duel::IGame, and what it reports to duel_main.cpp.
#pragma once
#include "duel.h"

namespace pvp {
namespace duel {

// Called on the game's main thread, also from inside the game's own code. The glue only notes
// them down, and Match hears of them in the next onFrame, in the same order. They are about a
// board that Start opened, and nothing else. Every `turn` in them is up to Match.
struct GameEvents {
    // The board is still and the first player could shoot. Every time: twice for one Start
    // means that the player restarted it. Not ok: the level turned out to be
    // unusable. `why` is shown and logged, so no names in it.
    void (*loaded)(bool ok, const std::string& why) = nullptr;
    void (*note)(const std::string& what) = nullptr;    // only for the log: why something did not work
    void (*aimed)(float angle) = nullptr;       // the player moved the cannon and may shoot
    // The player's own shot, never one from Fire, with the board it starts from in `before`.
    void (*fired)(const Shot& s) = nullptr;
    void (*ticked)(uint32_t tick) = nullptr;    // how far the player's own shot has come: about 10
                                                // times a second, and before every input
    void (*input)(const Input& i) = nullptr;    // the player's own, never one from Play
    void (*settled)(const Result& r) = nullptr; // every shot, also one from Fire. Once each
    void (*aborted)() = nullptr;                // the player closed the board; not for our own Start or Leave
    void (*closing)() = nullptr;                // Peggle is about to end: the last chance to tidy up
    // Not an event but a question: which turn it is, View::turn. While the player may shoot this
    // is the number that Shot::turn will have on the other PC. The game seeds its random numbers
    // with it.
    uint32_t (*turn)() = nullptr;
};
void SetEvents(const GameEvents& ev);           // before CreateGame

// Call once, after game::Install. Null, with a reason and no hook left behind, if this copy of
// Peggle can't do it. The object must also be ready for:
// - Start and Leave come from onFrame only. Start returns false while Peggle is not ready (still
//   loading, a dialog that must be answered, no player name) and is then tried again. It may
//   replace a board that is still open.
// - Nothing is written to the player's profile from Start until that board is gone, whatever
//   happens in between. That includes a Leave that takes a while.
// - LockInput holds until the next call and only matters on a board that Start opened. A shot
//   from Fire goes through while it is locked.
// - DrawResult waits for game::FeverShowing. Like the protection of the profile it only works on a
//   board that game.cpp opened (StartDuel).
// - The board keeps running without focus, and a finished game stays on screen until Leave.
std::unique_ptr<IGame> CreateGame(std::string& error);

// A board that Start opened is still there, whoever closes it in the end.
bool DuelOnScreen();

// Peggle's own computer player finds a shot for whoever's turn it is, as in a Duel against the computer, and turns
// the cannon there. It takes about as long as there and shoots nothing. Only for the practice bot: between people
// nobody calls these. Difficulty as in Peggle: -1 easy, 0 normal, 1 hard, 10 master.
bool Think(int difficulty);                     // false: not now
enum class Thought { None, Busy, Done };        // None: nothing was asked, or the board has changed since
Thought Thinking(float& angle);                 // Done comes once, with the angle for Fire

} // namespace duel
} // namespace pvp
