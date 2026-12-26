// More pictures per second than the game's 100, without touching what the game calculates.
//
// The game moves everything 100 times a second and draws at most one picture for each of these
// ticks. Drawing more often would only show the same picture again. So this also draws balls,
// pegs, bricks, the bucket and the camera between the places of two ticks. It never writes to
// a game object: the shift is in the drawing target, for the length of one drawing call. The
// ticks, their order and the random numbers stay as they are.
//
// The pool table (SetTable) places its own balls: it only needs the pictures, and BetweenTicks.
//
// Everything that moves is shown about one tick (10 ms) late. The cannon and the aim line are
// drawn as before, so aiming does not lag. In full screen this works only while the game goes
// by the clock and not by the display, see Obstacle in smooth.cpp.
#pragma once
#include <string>

namespace pvp {
namespace smooth {

constexpr int kScreenRate = -1;                 // as many as the display shows; none more on one of 100 Hz or less
constexpr int kUncapped = -2, kMostPictures = 1000;     // as many as possible, but not more than this
constexpr int kOnlyTimer = -3;                  // the game's own pictures, with an exact pause between the ticks
constexpr int kOnlyMeasure = 100;               // the game's own pictures, but with the lines in the log
constexpr int kMinRate = 101, kMaxRate = 500;

// How a picture gets on the screen, in full screen only. In a window it is always the game's way.
enum { kShowGame,       // the game locks the picture, copies it to the back buffer and flips with the display
       kShowNoLock,     // without the lock; the flip still goes with the display, so no tearing
       kShowCopy,       // copied straight to the screen, as the game can do itself: no flip, may tear
       kShowAuto };     // kShowNoLock, and kShowCopy if that is still slow
// "" is kShowGame; "game", "nolock", "copy", "auto".
bool ParseShow(const std::string& text, int& way);

// "" and "0" are off, "screen" is kScreenRate, "max" kUncapped, "timer" kOnlyTimer. False: neither that nor a number in range.
bool ParseRate(const std::string& text, int& rate);

// Call after game::Install, with a rate that is not 0. False: the game stays as it was.
bool Install(int rate, int show, std::string& error);
void Uninstall();
// The display or its mode may have changed: its rate is read again. Without this only when Peggle's
// window changes, or is on another monitor.
void LookAgain();
// Only looks where Peggle is, for ScreenRate; Tick does it as well.
void Follow();
void Tick();                    // after each tick of the game, before it can draw
// Why there are no extra pictures now although something could move, or "" if there are.
const char* Problem();
// For the log: what happened since the last Report or Restart, in one line, and a second one if
// the option made no difference although things moved. "" if not installed.
std::string Report();
void Restart();
// The lock that this does in the game's place waits for the surface the picture was drawn on. That
// is the game's own (display + 0x68) unless someone else knows better, see bigsurface.h.
void SetDrawSurface(void* (*of)(void* display));
// Says whether the pool table is on the screen, which has no board. It is then drawn as often as a level.
void SetTable(bool (*showing)());
bool BetweenTicks();               // there are more pictures than ticks now, so what moves is best shown between two ticks
// How far from its place the picture that is being drawn shows this object of the board. False: right there.
bool ShiftOf(void* object, float& dx, float& dy);
bool TakeRefused();             // true once: the display refused `show` of Install, so it is the game's way again
int Rate();                     // the pictures per second that are aimed for, rounded; 0 = not installed
int ScreenRate();               // of the display that Peggle is on, rounded; 0 = not known yet

} // namespace smooth
} // namespace pvp
