// What the pool table takes from the running game: more of Peggle's pictures, placed between
// pixels, turned and scaled, and sounds with their own loudness. Everything is checked before
// each use. If something is missing the caller draws something plain, or it stays quiet.
#pragma once
#include <cstdint>
#include <string>

namespace pool {
namespace art {

// In rows or columns of equal cells where the game has several in one picture.
enum class Pic : uint8_t {
    // White discs of these diameters, for any tint. BALLSHADOW has soft edges, CIRCLE hard ones. The game's two larger
    // shadows look white in its files but are loaded black (alphacolor="0" in resources.xml), so no tint colors them.
    Disc12, Disc101,
    Peg,                                                // 0 blue, 1 orange, 2 purple, 3 green; + 4 lit
    FrameTopLeft, FrameTop1, FrameTop2, FrameTop3, FrameTop4, FrameTopRight,    // a cell per character
    FrameLeft1, FrameLeft2, FrameRight1, FrameRight2, FrameBottomLeft, FrameBottom, FrameBottomRight,
    Tube, Meter, NameLeft, NameRight, Orb, OrbBack,
    TubeBack, TubeGlass, MeterPart, MeterTop, MeterBottom, NameLit,
    Faces, Sky, Hill, Glow, Sparkle, MenuButton, StarRed, StarBlue,
    Brick, GameBall, BigBall, GuidePoint, PegShadow, BigShadow, Sun, SunRays, BackShadow,
    // The Lucky Spin wheel with its arrow pointing up, the lit slice for its bottom, a lit bulb, a flash and a beam of light.
    // The beam is black around its light, so it can only be added.
    Wheel, WheelArrow, WheelLit, WheelBulb, Burst, Beam, Count };

// Compares the game's code with version 1.01. Until it has succeeded nothing below does anything.
bool Install(std::string& error);
void Uninstall();
// `larger` says whether the game draws on a surface of more than 800x600 right now. Without it: never.
void SetLarger(bool (*larger)());

// For finding a crash: `tell` hears of each kind of game call right before it is used for the first time.
enum class Kind : uint8_t { Picture, Turned, Sound, Font, Width, Box, Click, Tilt, Count };
void SetStep(void (*tell)(const char* step));
void Step(Kind kind, int number, uint32_t address = 0);

bool Has(Pic p);
// Whole pixels, not scaled; (x, y) is the top left corner. `rows` > 0: only that many from the top.
bool Draw(void* g, Pic p, int cell, int x, int y, uint32_t tint = 0xFFFFFFFF, bool add = false, int rows = 0);
struct Place {
    double x = 0, y = 0;                                // the middle, to a fraction of a pixel
    double sx = 1, sy = 1, angle = 0;                   // clockwise on the screen; sx < 0: mirrored
    uint32_t tint = 0xFFFFFFFF;
    bool add = false;                                   // adds light instead of covering
};
struct Part { int x = 0, y = 0, w = 0, h = 0; };        // of a cell; w = 0: all of it
bool DrawAt(void* g, Pic p, int cell, const Place& at, const Part& part = Part());

// Everything that is drawn while one of these lives, text too, is turned and scaled around a point of the screen. This is
// how the game itself zooms in on the last peg. False: it can't, and everything stays where it is.
class Tilt {
public:
    Tilt(double x, double y, double angle, double scale);
    ~Tilt();
    Tilt(const Tilt&) = delete;
    Tilt& operator=(const Tilt&) = delete;
    explicit operator bool() const { return stack_ != nullptr; }
private:
    void* stack_ = nullptr;
};

enum class Sound : uint8_t { Hit, Cushion, Pocket, Shot, Foul, Colors, Win, Applause, LuckySpin, Flip, Gong, Bell, Count };
// volume 0..1; pan -1..1; pitch in half tones. False: nothing was played.
bool Play(Sound s, double volume, double pan = 0, double pitch = 0);

} // namespace art
} // namespace pool
