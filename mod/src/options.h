// The mod's switches in Peggle's own Options window, in the main menu and in the pause menu: more
// rows of the game's own checkboxes, under its own. The game makes, draws, moves and clicks them;
// only their making, their place and what a click does come from here.
//
// The window is built to grow: it has a number for extra height, its checkboxes hang from the top
// and its buttons from the bottom. Every routine that is hooked belongs to this window alone. All
// of its code is compared before, byte for byte by a sum over each routine; if any of it is different, nothing is hooked and
// the mod's own menu shows the switches instead.
#pragma once
#include <array>
#include <string>

namespace pvp {
namespace options {

enum Which { Borderless, Sharper, Uncap, Signal, Widescreen, ClassicFrame, Count };
// With no input every switch must stay put, including future ones.
using Requests = std::array<int, Count>;
inline Requests Unchanged() { Requests r; r.fill(-1); return r; }

struct Switch {
    bool on = false;
    std::string why;            // it cannot be turned on now: a click does not tick it and this says why
    std::string note;           // one more short sentence for its line of help
};

bool Install(std::string& error);
void Uninstall();
bool Installed();
// Each tick; an open window follows. `full`: Peggle fills the screen, in either way. That is what its own switch
// Fullscreen shows. Borderless says which way.
void Set(const Switch (&now)[Count], bool full);
// 1 or 0: the player wants it on or off; -1: nothing new. Borderless and Fullscreen come when the window closes, right
// before Peggle changes between full screen and window.
int Take(Which which);
int TakeFullscreen();

// The words, also for the mod's own menu.
inline const char* Label(Which which) {
    static const char* const labels[Count] = {"Borderless", "Sharp Pictures", "Uncap Framerate", "Turn Signal", "Widescreen", "Classic Frame"};
    return labels[which];
}
inline std::string Help(Which which, const Switch& now) {
    static const char* const help[Count] = {"For Fullscreen: a window that fills the screen.", "Larger pictures. F9 also switches them.",
                                            "Matches your monitor's refresh rate.", "Flashes and chimes when it is your turn.",
                                            "A wider picture instead of black bars, up to 16:9.", "Widescreen, with stars around Peggle's normal picture."};
    if (!now.on && !now.why.empty()) return now.why;
    return now.note.empty() ? help[which] : help[which] + (" " + now.note);
}

} // namespace options
} // namespace pvp
