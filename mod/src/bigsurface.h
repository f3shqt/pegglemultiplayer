// A larger drawing surface: the game draws its picture as large as it is shown.
//
// Peggle draws 800x600 and, in full screen, stretches the finished picture to the screen
// (1440x1080 on a 1920x1080 display). With this on, the 3D device is made on a surface of that
// size instead, and every corner point the game hands to the device is moved to its place on
// it. Layout, logic, mouse and the game's own 800x600 surface stay as they are: only the device
// and the last copy to the screen know about the larger surface.
//
// Alone it changes little, because the pictures are still the game's small ones, now enlarged
// one by one instead of all together. It is what larger pictures need to be seen.
//
// Only with 3D on, in full screen or without a border (borderless.h). In a window with a border, or
// if anything fails, the game draws as it always did. Off without a line in the settings, and then nothing is hooked.
#pragma once
#include <string>

namespace pvp {
namespace bigsurface {

struct Size {
    int w = 0, h = 0, side = 0;         // side: of w, left and right beside the game's picture (widescreen.h)
    bool classic = false;               // same width, different texture set on the display
    bool operator!=(const Size& s) const { return w != s.w || h != s.h || side != s.side || classic != s.classic; }
};
constexpr int kAsShown = -1;            // Size::w: as large as the picture is on the screen
constexpr int kLeastWidth = 800, kLeastHeight = 600, kMostWidth = 4096, kMostHeight = 4096;

// "" "0" "off": off ({0, 0}). "screen": as shown. "1440x1080": that size. False: none of these.
bool Parse(const std::string& text, Size& size);

// Call after game::Install, with a size that is not off. False: nothing was hooked.
// The display that exists already is made anew once, by the game itself, when it has loaded.
// `pictures`: a folder with larger pictures (bigpictures.h), it need not exist.
bool Install(Size wanted, const std::wstring& pictures, std::string& error);
// The hooks stay while the game still draws on a larger surface; it is asked to make its display
// anew first. True when nothing of this is left in the game's code.
bool Uninstall();

// The surface the finished picture is on: the larger one, or the game's own (display + 0x68).
void* DrawSurface(void* display);
// In a window the game shows its picture as large as it draws it, unless `of` knows better: true, and
// the size on the screen. See borderless.h.
void SetWindowPicture(bool (*of)(int& w, int& h));
// The larger pictures or the game's own, both on the larger surface. At once, see bigpictures.h.
void ShowLarger(bool larger);
// Lines for the log since the last call, each ending in '\n'. Empty: no news.
std::string News();
bool Active();                          // drawing on a larger surface right now
Size Now();                             // its size, {0, 0} if not active
// How many pixels it covers right now on each side of a picture of w x h in the middle of the screen.
int BesidePicture(int w, int h, int screen);

} // namespace bigsurface
} // namespace pvp
