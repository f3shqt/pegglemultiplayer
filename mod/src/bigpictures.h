// Larger pictures in place of the game's own, for the larger drawing surface (bigsurface.h).
//
// The game keeps its picture, its texture and all its numbers. Only when the stand-in for the
// device is told to draw with one of the game's textures, it takes ours instead: the same part of
// the same picture with more texels. The corner points and texture coordinates fit both.
//
// Where they come from: <folder>/<scale>x/<name>.png, for example sharp/2x/images/ip/shooter.png.
// <name> is what the game itself loaded the picture by, without an ending. Each is made on the
// player's own PC from the player's own game. A file is used only if its size is a whole multiple
// of the game's picture and if it shrinks back to nearly the same picture.
//
// Pictures without such a file get a copy of the game's texture whose transparent texels carry the
// color of their neighbours. The game leaves them black: that never showed while it drew texel for
// pixel, but smoothing would mix the black into every edge.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct IDirectDrawSurface7;
struct IDirectDraw7;

namespace pvp {
namespace bigpictures {

// A picture that we have made gray ourselves, see chaos/mystery_pegs.cpp: this and then the name of the game's own.
constexpr const char* kGray = "gray/";
constexpr uint32_t Gray(uint32_t texel) {       // alpha, red, green, blue. Lighter than the color was
    const uint32_t light = ((texel >> 16 & 255) * 54 + (texel >> 8 & 255) * 183 + (texel & 255) * 19) * 3 / 512;
    return (texel & 0xFF000000) | (light > 255 ? 255 : light) * 0x010101;
}

// Hooks the two places where the game fills and drops its textures. `folder` may be missing: then
// only the edges are taken care of. False: nothing was hooked.
bool Install(const std::wstring& folder, std::string& error);
void Uninstall();

// While this device draws. Textures that the game fills for another one are left alone. nullptr: for none.
void SetDevice(void* device);
// The texture to draw with instead, or nullptr: the game's own.
IDirectDrawSurface7* For(IDirectDrawSurface7* own);
// Before a picture: puts at most a few finished files on the graphics card. The files are read by
// another thread; until then the game's picture is shown.
void BeforePicture();

// Safe in the middle of a shot. Already loaded pictures switch at once. On first
// enabling, the other files are read in the background as on a fresh start.
void Show(bool larger);
bool HaveFiles(const std::wstring& folder);     // a folder for one of the scales is there

struct Gaps { int pictures = 0, pauses = 0; double sum = 0, most = 0; };    // in ms; pauses: over a second
struct Counts {                     // since the device was made; edges, larger and bytes: in use now
    int edges = 0, larger = 0, missing = 0, refused = 0, unreadable = 0, noRoom = 0, waiting = 0;
    unsigned bytes = 0;
    Gaps reading, usual;            // between two pictures of the game, while files were read and otherwise
};
Counts Now();
std::string News();                 // lines for the log, each ending in '\n'
void Wait();                        // for tests: until every file has been read and used

// Also for widescreen.cpp: a PNG as blue, green, red, alpha (for a thread that does nothing else), and a texture of such texels.
bool ReadPicture(const std::wstring& path, int& w, int& h, std::vector<uint32_t>& texels);
IDirectDrawSurface7* MakeTexture(IDirectDraw7* draw, int w, int h, const uint32_t* from, int stride);

} // namespace bigpictures
} // namespace pvp
