// A 16:9 picture: the game's 800x600 in the middle as always, and more to the left and right of it.
//
// The larger drawing surface (bigsurface.h) gets a margin on both sides. The game knows nothing
// of it: board, balls, times and numbers stay as they are, and so do all the places it draws at.
// Classic Frame keeps the whole 4:3 screen and adds a frame outside it. With the original wide
// paintings instead, some things move on their way to the graphics card:
// - The panels of a level (ball-o-tron, fevermeter, the corners, the bars with the scores) go to
//   the edges of the screen. The bars get longer where they are plain.
// - The frames of the main menu, the loading screen and the help get wider the same way.
// - Level select, trophies and the adventure map keep every control in place.
//   The original Classic Frame artwork fills only the space beside their backgrounds.
// - Whatever covers all of the game's picture (a dimmed screen, a color) covers the margins too.
// - Beside the board lies the rest of a wide picture of the same level, <folder>/01-1_level1.png:
//   the game's picture at twice its size, exactly in the middle, with more on both sides.
//   Without such a file the game's own picture is there, blurred and darker.
// The mouse is where the player sees it: over a panel that moved the game gets the old place.
//
// No file here can stop the game: one that is missing, damaged or shows something else is left out.
#pragma once
#include <cstdint>
#include <string>

struct IDirect3DDevice7;
struct IDirectDraw7;
struct IDirectDrawSurface7;

namespace pvp {
namespace widescreen {

constexpr float kMostMargin = 400.0f / 3;       // 16:9: 1066.67 of the game's pixels instead of 800
constexpr float kLeastMargin = 24;              // less is not worth moving anything

// Call after the larger surface is installed. False: nothing was hooked. `folder` may be missing.
// For what the mod draws itself: how much more there is on each side now, in the game's pixels, and what of
// it goes along. All of it is drawn in the middle unless one of these lives around it. In this header, so
// that its users need nothing else.
inline float g_beside = 0;
// Pool paints an opaque background over the main menu.
// While covered the wide sky, hill and replacement button label can be omitted.
inline bool (*g_menuCovered)() = nullptr;
enum Place { Middle, WithLeft, WithRight, Frame };     // with the panel at the left or right edge; or a whole frame of a level
inline Place g_place = Middle;
struct Along {
    const Place was;
    explicit Along(Place p) : was(g_place) { g_place = p; }
    ~Along() { g_place = was; }
};

bool Install(const std::wstring& folder, std::string& error);
void Uninstall();                               // after the last picture with a margin
void Want(bool on, bool classic = false);
bool Classic();                               // desired style for the next display
bool Wanted();
std::string News();                             // lines for the log, each ending in '\n'

// How many pixels of the screen to add on each side of a picture of 4:3. 0: none.
int Beside(int shownWidth, int shownHeight, int screenWidth);
// On the drawing thread, while the game's original display is still in use.
// This only queues reads. A new display can wait for the game to finish loading.
void PrepareLoading();

// ---- for the larger surface
// The device that draws, a pixel of the game on it, and the margin in pixels of the game. nullptr: gone.
void SetDevice(IDirect3DDevice7* real, float scaleX, float scaleY, float margin, IDirectDraw7* draw = nullptr);
void Finish(IDirect3DDevice7* real);           // last in a scene, outside the original 4:3 picture

struct Knot { float x, to; };                   // between two of them a picture is stretched, outside it is only moved
struct Band { float bottom; int knots; Knot knot[4]; };     // for what is above `bottom`
struct Way {
    float move = 0;                             // bands == 0: everything by this much
    int bands = 0;
    Band band[3] = {};
};
struct Corner { float x, y, z, rhw; uint32_t color, specular; float u, v; };
// Before a drawing call with corners at the game's places: where it goes. nullptr: where it is.
// `texture` is the game's own. This is also where the wide pictures are drawn, before the call.
const Way* Look(const Corner* corners, unsigned count, bool strip, IDirectDrawSurface7* texture);
float Moved(float x, const Band& band);

// ---- for the larger pictures: the game has filled or dropped the textures of a picture
struct Piece { IDirectDrawSurface7* own; int x, y; };
void Filled(void* data, const void* image, const std::string& name, int w, int h, const uint32_t* texels, const Piece* pieces, int count, IDirectDraw7* draw);
void Dropped(void* data);

// ---- for tests
void Wait();                                    // until every file has been read
struct Counts { int read = 0, missing = 0, refused = 0, wide = 0, blurred = 0; };
Counts Now();

} // namespace widescreen
} // namespace pvp
