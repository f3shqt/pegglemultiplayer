// Peggle in a window as large as the screen, without a border: the picture as large as it fits in
// 4:3 and black beside it. Alt+Tab is quick then and nothing changes the display's mode.
//
// Full screen or window stays Peggle's own setting. This only takes over a window: it is moved, and
// the game is told where in it its picture is, in the two places it keeps for that. The game itself
// then enlarges the picture and finds the mouse in it. No routine of the game is hooked; when the
// game has made its window or its display anew, the next tick puts things right again.
//
// All of it runs on the game's own thread, between two ticks.
#pragma once
#include <string>

namespace pvp {
namespace borderless {

struct Box { int x = 0, y = 0, w = 0, h = 0; };
inline bool operator==(const Box& a, const Box& b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; }
Box Fit(int w, int h);                  // the largest 4:3 picture in the middle of it

bool Known(std::string& error);         // is this the Peggle we know? Nothing is done otherwise
void Want(bool on);                     // for whenever Peggle is in a window
void Tick();                            // each tick, also while it is not wanted
bool On();                              // the window is borderless now
bool Fullscreen();                      // Peggle's own full screen, now
bool OnlyFullscreen();                  // the screen is too small for a window
bool SetFullscreen(bool on);            // as the switch in Peggle's options does it. False: not now, nothing was tried
bool Picture(int& w, int& h);           // how large the picture is or is about to be; false: not borderless
// Tells how much of the black on each side of a picture of that size, on a screen that wide, is not to be painted.
void SetBeside(int (*beside)(int w, int h, int screen));
std::string Why();                      // it was refused here
std::string News();                     // lines for the log
void Leave();                           // back to the usual window at once

} // namespace borderless
} // namespace pvp
