// The screen of 8-ball pool: drawn over Peggle's main menu, with no level open. Two players
// share one mouse. The game itself is behind pool_play.h. Everything here runs on the game's
// main thread; no exception leaves these functions.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include "pool_play.h"

namespace pool {
namespace screen {

void Open(uint32_t seed);           // a new game; who breaks is drawn from the seed
void Close();                       // back to the main menu. Forgets the game, keeps the tuning
bool IsOpen();

// A game with somebody at another PC. The caller has the game and lets its time pass; the screen only shows it and
// plays with the mouse. It counts no wins and starts no new game: that is up to the match.
struct Online {
    int me = 0;                     // 0 host, 1 joiner, also as players of the game
    std::string names[2];
    int wins[2] = {0, 0};
    bool mine = false;              // I may play now
    bool waiting = false;           // for the other PC to finish showing my shot
    bool slow = false;              // nothing has come from the other one for a long time
    bool over = false;              // also when somebody left in the middle
    int winner = -1;
    bool iAgreed = false, theyAgreed = false;   // to play again
    std::string ended;              // why it can't go on, such as "Bob left the game". Empty: still connected
    int differences = 0;            // pool::Session::Differences
    bool clock = false;             // the shot clock is on
    uint32_t time = 0;              // ms of a steady clock, up to which the game has been played
};
enum class Wish : uint8_t { None, Again, Change, Leave };       // Change: back to the lobby, only for the host
void OpenOnline(std::shared_ptr<IPlay> play, uint32_t seed, const Online& now);     // each game anew
void SetOnline(const Online& now);  // once a frame, before Frame
Wish TakeWish();
Tuning LastTuning();                // what was set here last, for the next game
bool Showing();                     // open, and nothing of the game lies on the main menu

// Every message of the game's window, also while closed: a key or button that was pressed in
// here is released in here too. True: Peggle must not see it.
bool OnInput(void* hwnd, unsigned msg, uintptr_t w, intptr_t l);
void Frame();                       // once per tick of the game, outside drawing: time and sounds
// between: there are more pictures than ticks. Then drawing lets no time pass, so the game goes on as without them,
// and the balls are shown where they were a little more than a tick ago, between two places that Frame has seen.
void Draw(void* graphics, bool between = false);

struct Report {                     // for the log
    Tuning tuning;
    bool clock = false;
    int games = 0;                  // finished since Open
    bool failed = false;            // closed because of an error
};
bool TakeReport(Report& out);       // true once after each change of the tuning or clock, end of a game, or error

} // namespace screen
} // namespace pool
