// See pool_art.h. Addresses are those of Peggle Deluxe 1.01, which always loads at 0x400000.
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include "pool_art.h"

namespace pool {
namespace art {
namespace {

template <class T> T& At(void* p, size_t offset) { return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + offset); }
template <class R = void, class... A> R Call(uint32_t fn, void* self, A... a) {
    return reinterpret_cast<R(__thiscall*)(void*, A...)>(fn)(self, a...);
}
template <class R = void, class... A> R CallVirtual(void* self, size_t slot, A... a) {
    return reinterpret_cast<R(__thiscall*)(void*, A...)>((*static_cast<void***>(self))[slot / 4])(self, a...);
}

constexpr uint32_t kAppPtr = 0x687394;
constexpr uint32_t kColorBlind = 0x650A55, kColorBlindPegs = 0x650564, kColorBlindBricks = 0x6501A8;
constexpr uint32_t kSetColor = 0x4CC9E0, kSetDrawMode = 0x4CCA20, kSetColorize = 0x4CCA40, kSetSmooth = 0x4CCA70;
constexpr uint32_t kDrawImagePart = 0x4D7810;
constexpr uint32_t kDrawImageMatrix = 0x4CD060;     // (Image*, const float[9], const Rect* source, float x, float y): the middle goes to x, y
constexpr uint32_t kPushMatrix = 0x4E7BF0, kPopMatrix = 0x4DD150;      // of the 3D part: (const float[9], bool onTopOfTheOthers), ()
constexpr uint32_t kGetSoundInstance = 0x54C6C0, kAdjustPitch = 0x54A940, kSetVolume = 0x54A830, kSetPan = 0x54A850, kPlay = 0x54A8B0;
// The two classes of a loaded picture. One that was deleted has the vtable of its base class, 60DE14, until its memory is used again.
constexpr uint32_t kDDImageVtable = 0x60E6F4, kMemoryImageVtable = 0x60E21C;
constexpr uint32_t kSoundManagerVtable = 0x6152DC, kSoundVtable = 0x61475C;

struct Signature { uint32_t address; const char* bytes; };
constexpr size_t kSignatureSize = 16;
const Signature kSignatures[] = {
    {kSetColor, "\x55\x8B\xEC\x8B\x45\x08\x8B\x10\x89\x51\x30\x8B\x50\x04\x89\x51"},
    {kSetDrawMode, "\x55\x8B\xEC\x8B\x45\x08\x89\x41\x44\x5D\xC2\x04\x00\xCC\xCC\xCC"},
    {kSetColorize, "\x55\x8B\xEC\x8A\x45\x08\x88\x41\x48\x5D\xC2\x04\x00\xCC\xCC\xCC"},
    {kSetSmooth, "\x55\x8B\xEC\x8A\x45\x08\x88\x41\x4B\x5D\xC2\x04\x00\xCC\xCC\xCC"},
    {kDrawImagePart, "\x55\x8B\xEC\x83\xEC\x28\x53\x56\x57\x8B\x7D\x14\x8B\x57\x08\x8B"},
    {kDrawImageMatrix, "\x55\x8B\xEC\x53\x8B\xC1\x80\x78\x48\x00\x56\x57\x8D\x70\x30\x75"},
    {kPushMatrix, "\x55\x8B\xEC\x83\xEC\x24\x83\x79\x54\x00\x53\x56\x57\x74\x34\x80"},
    {kPopMatrix, "\x55\x8B\xEC\x83\xEC\x08\x83\x79\x54\x00\x74\x23\x8B\x41\x50\x56"},
    {kGetSoundInstance, "\x55\x8B\xEC\x6A\xFF\x68\xD6\xE9\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kAdjustPitch, "\x55\x8B\xEC\x83\xEC\x08\x56\x8B\xF1\x83\x7E\x0C\x00\x74\x6D\xDD"},
    {kSetVolume, "\x55\x8B\xEC\xDD\x45\x08\xDD\x59\x28\xE8\x82\xFF\xFF\xFF\x5D\xC2"},
    {kSetPan, "\x55\x8B\xEC\x8B\x45\x08\x89\x41\x20\xE8\xA2\xFF\xFF\xFF\x5D\xC2"},
    {kPlay, "\x55\x8B\xEC\x56\x8B\xF1\x8B\x06\x8B\x50\x20\xFF\xD2\x8A\x45\x0C"},
};
struct Slot { uint32_t vtable, offset, function; };
const Slot kSlots[] = {
    {kSoundManagerVtable, 0x20, kGetSoundInstance}, {kSoundVtable, 0x10, kAdjustPitch}, {kSoundVtable, 0x14, kSetVolume},
    {kSoundVtable, 0x18, kSetPan}, {kSoundVtable, 0x1C, kPlay},
};

// In the order of Pic. w x h is the whole picture.
// Never one of the loading screen's (group "Load" in resources.xml): its destructor (4A6E90) deletes them, and the
// globals keep pointing there. The game deletes no other group. tests/test_pool_art.cpp checks this list.
struct Info { uint32_t global; int w, h, columns, rows; };
const Info kInfo[] = {
    {0x65036C, 14, 14, 1, 1}, {0x650474, 101, 101, 1, 1},                               // BALLSHADOW, CIRCLE
    {0x650550, 22, 176, 1, 8},                                                          // BALLPEG: 20x160 in the file; 41C610 puts a border of a pixel around each peg
    {0x650198, 130, 780, 1, 10}, {0x64FF24, 162, 160, 1, 10}, {0x6504F8, 32, 590, 1, 10},   // IP_TLC, TL1, TL2
    {0x6502C8, 34, 590, 1, 10}, {0x650408, 162, 160, 1, 10}, {0x650130, 127, 780, 1, 10},   // IP_TR2, TR1, TRC
    {0x650488, 80, 352, 10, 1}, {0x64FF3C, 120, 352, 10, 1}, {0x650388, 50, 352, 10, 1}, {0x6501C8, 50, 352, 10, 1}, // IP_L1, L2, R1, R2
    {0x6500D0, 990, 101, 10, 1}, {0x6503F8, 608, 90, 1, 10}, {0x65047C, 930, 101, 10, 1},   // IP_BLC, B, BRC
    {0x65027C, 86, 538, 1, 1}, {0x650064, 86, 538, 1, 1}, {0x650120, 204, 46, 1, 1}, {0x6500AC, 204, 45, 1, 1}, // IP_BALLOTRON, FEVERMETER, LWINDOW, RWINDOW
    {0x65033C, 176, 121, 1, 1}, {0x6504E4, 134, 1110, 1, 10},                           // IP_SHOOTERORB, SHOOTERBACK
    {0x650138, 28, 330, 1, 1}, {0x65016C, 70, 415, 1, 1},                               // INT_BALLBACK, BALLGLASS
    {0x64FF1C, 47, 18, 1, 1}, {0x650368, 47, 18, 1, 1}, {0x650448, 46, 11, 1, 1}, {0x650554, 198, 41, 1, 1}, // INT_FEVERMETER, TOP, BOTTOM, SCOREHILIGHT
    {0x64FF64, 610, 61, 10, 1}, {0x6504B8, 560, 428, 1, 1}, {0x65003C, 560, 253, 1, 1}, // CHR_CHARACTERS, MM_BACKGROUND, MM_FOREGROUND
    {0x650370, 48, 48, 1, 1}, {0x6500F0, 280, 20, 14, 1}, {0x6501EC, 51, 102, 1, 2},    // PEGGLOW, SPARKLE, DLG_MENU
    {0x650418, 120, 120, 1, 1}, {0x6503C0, 120, 120, 1, 1},                             // FEVERSTAR_RED, FEVERSTAR_BLUE
    {0x6504EC, 32, 160, 1, 8}, {0x65023C, 14, 14, 1, 1}, {0x650088, 100, 100, 1, 1},     // BRICK, BALL, BIGBALL
    {0x6504C0, 4, 4, 1, 1}, {0x65026C, 22, 22, 1, 1}, {0x65043C, 100, 100, 1, 1},         // GUIDEPOINT, PEGSHADOW, BIGBALLSHADOW
    {0x650000, 149, 149, 1, 1}, {0x650024, 800, 800, 1, 1},                                // MM_BLANKSUN, SUNGLOW
    {0x650058, 646, 543, 1, 1},                                                             // INT_BACKSHADOW
    {0x64FFE4, 350, 350, 1, 1}, {0x650380, 89, 109, 1, 1}, {0x6502CC, 198, 120, 1, 1}, {0x64FFF4, 25, 25, 1, 1}, // SPIN_SPINNER, ARROW, RANDOMON, RIMLIGHT
    {0x650354, 128, 128, 1, 1}, {0x6501E0, 100, 500, 1, 1},                                 // SPACEBURST, PYRAMIDRAY
};
static_assert(sizeof kInfo / sizeof kInfo[0] == static_cast<size_t>(Pic::Count), "one entry per picture");
// In the order of Sound: PEGHIT, PEGHIT_LOW, BUCKETHIT, CANNONSHOT, SIGH, POWERUP, FEVERHIT, APPLAUSE, POWERUP_LUCKYSPIN,
// FLIP, GONG, DING.
const uint32_t kSounds[] = {0x6503CC, 0x6504A0, 0x6504A4, 0x6503E0, 0x65029C, 0x6502C0, 0x650338, 0x65015C,
                            0x650530, 0x650224, 0x6502E0, 0x650004};
static_assert(sizeof kSounds / sizeof kSounds[0] == static_cast<size_t>(Sound::Count), "one entry per sound");
constexpr int kMostSounds = 256;                    // what the game's sound manager has room for

bool g_ok = false;
bool (*g_larger)() = nullptr;
void (*g_tell)(const char*) = nullptr;
bool g_told[static_cast<size_t>(Kind::Count)][64] = {}, g_refused[64] = {};

static_assert(static_cast<size_t>(Pic::Count) <= sizeof g_refused, "room for each picture");

struct GRect { int x, y, w, h; };
struct GColor { int r, g, b, a; };

// To the log, once for each picture: without it something plain is drawn, and nobody can see why.
void* Refuse(Pic p, uint32_t global, const void* image) {
    bool& told = g_refused[static_cast<size_t>(p)];
    if (told || !g_tell) return nullptr;
    told = true;
    char text[120], why[60];
    const auto* f = static_cast<const uint32_t*>(image);
    if (!image) lstrcpyA(why, "not loaded");
    else if (f[0] != kDDImageVtable && f[0] != kMemoryImageVtable) wsprintfA(why, "of class %X", f[0]);
    else wsprintfA(why, "%dx%d instead of %dx%d", f[0x24 / 4], f[0x28 / 4], kInfo[static_cast<size_t>(p)].w, kInfo[static_cast<size_t>(p)].h);
    wsprintfA(text, "pool: picture %d (%X) refused: %s", static_cast<int>(p), global, why);
    g_tell(text);
    return nullptr;
}

// Read again every time: the game may reload its pictures.
void* Image(Pic p) {
    if (!g_ok || p >= Pic::Count) return nullptr;
    const Info& i = kInfo[static_cast<size_t>(p)];
    uint32_t global = i.global;
    if ((p == Pic::Peg || p == Pic::Brick) && *reinterpret_cast<uint8_t*>(kColorBlind))
        global = p == Pic::Peg ? kColorBlindPegs : kColorBlindBricks;
    void* image = *reinterpret_cast<void**>(global);
    if (!image || (At<uint32_t>(image, 0) != kDDImageVtable && At<uint32_t>(image, 0) != kMemoryImageVtable)) return Refuse(p, global, image);
    return At<int>(image, 0x24) == i.w && At<int>(image, 0x28) == i.h ? image : Refuse(p, global, image);
}

void SetLook(void* g, uint32_t tint, bool add) {
    const GColor c = {static_cast<int>(tint >> 16 & 255), static_cast<int>(tint >> 8 & 255), static_cast<int>(tint & 255), static_cast<int>(tint >> 24)};
    Call(kSetColorize, g, static_cast<int>(tint != 0xFFFFFFFF));
    Call(kSetColor, g, &c);
    Call(kSetDrawMode, g, static_cast<int>(add));
}
void ResetLook(void* g) {
    Call(kSetColorize, g, 0);
    Call(kSetDrawMode, g, 0);
}

bool CellAt(Pic p, int cell, GRect& from) {
    const Info& i = kInfo[static_cast<size_t>(p)];
    if (cell < 0 || cell >= i.columns * i.rows) return false;
    from.w = i.w / i.columns;
    from.h = i.h / i.rows;
    from.x = cell % i.columns * from.w;
    from.y = cell / i.columns * from.h;
    return true;
}

} // namespace

// Exposed for tests/test_pool_art.cpp. Another mod's jump at the start of a function is fine.
bool CheckCode(std::string& error) {
    char text[80];
    for (const Signature& s : kSignatures) {
        const uint8_t* code = reinterpret_cast<const uint8_t*>(s.address);
        const size_t skip = code[0] == 0xE9 ? 5 : 0;
        if (memcmp(code + skip, s.bytes + skip, kSignatureSize - skip) == 0) continue;
        wsprintfA(text, "Peggle's code is different from version 1.01 (at %X).", s.address);
        error = text;
        return false;
    }
    for (const Slot& s : kSlots) {
        if (*reinterpret_cast<const uint32_t*>(s.vtable + s.offset) == s.function) continue;
        wsprintfA(text, "Peggle's sounds are different from version 1.01 (at %X).", s.vtable + s.offset);
        error = text;
        return false;
    }
    return true;
}

bool Install(std::string& error) { return g_ok = CheckCode(error); }
void Uninstall() { g_ok = false; }
void SetLarger(bool (*larger)()) { g_larger = larger; }

void SetStep(void (*tell)(const char*)) { g_tell = tell; }
void Step(Kind kind, int number, uint32_t address) {
    if (!g_tell || kind >= Kind::Count || number < 0 || number >= 64) return;
    bool& told = g_told[static_cast<size_t>(kind)][number];
    if (told) return;
    told = true;
    static const char* const names[] = {"picture", "picture, turned or scaled,", "sound", "font", "width of font", "box", "click", "tilt"};
    char text[80];
    wsprintfA(text, address ? "pool: first %s %d (%X)" : "pool: first %s %d", names[static_cast<size_t>(kind)], number, address);
    g_tell(text);
}

bool Has(Pic p) { return Image(p) != nullptr; }

bool Draw(void* g, Pic p, int cell, int x, int y, uint32_t tint, bool add, int rows) {
    void* image = Image(p);
    GRect from;
    if (!g || !image || !CellAt(p, cell, from)) return false;
    if (rows > 0) from.h = std::min(from.h, rows);
    Step(Kind::Picture, static_cast<int>(p), kInfo[static_cast<size_t>(p)].global);
    SetLook(g, tint, add);
    Call(kDrawImagePart, g, image, x, y, &from);
    ResetLook(g);
    return true;
}

bool DrawAt(void* g, Pic p, int cell, const Place& at, const Part& part) {
    void* image = Image(p);
    GRect from;
    if (!g || !image || !CellAt(p, cell, from)) return false;
    if (part.w > 0) {
        if (part.x < 0 || part.y < 0 || part.h <= 0 || part.x + part.w > from.w || part.y + part.h > from.h) return false;
        from = {from.x + part.x, from.y + part.y, part.w, part.h};
    }
    if (!std::isfinite(at.x + at.y + at.sx + at.sy + at.angle) || std::fabs(at.x) > 4000 || std::fabs(at.y) > 4000 ||
        at.sx == 0 || at.sy <= 0 || std::fabs(at.sx) > 1000 || at.sy > 1000) return false;
    const double c = std::cos(at.angle), s = std::sin(at.angle);
    // The game's matrix: x' = m0 x + m1 y + m2, y' = m3 x + m4 y + m5, from the middle of the source.
    const float m[9] = {static_cast<float>(c * at.sx), static_cast<float>(-s * at.sy), 0,
                        static_cast<float>(s * at.sx), static_cast<float>(c * at.sy), 0, 0, 0, 1};
    Step(Kind::Turned, static_cast<int>(p), kInfo[static_cast<size_t>(p)].global);
    SetLook(g, at.tint, at.add);
    const uint8_t smooth = At<uint8_t>(g, 0x4B);
    // The game draws a turned picture half a pixel further right and down than its rectangles (4DFF80: only
    // these leave out the half pixel). In 800x600 that is rounded away; enlarged it is a gap beside them.
    const double half = g_larger && g_larger() ? 0.5 : 0;
    Call(kSetSmooth, g, 1);
    Call(kDrawImageMatrix, g, image, static_cast<const float*>(m), static_cast<const GRect*>(&from),
         static_cast<float>(at.x - half), static_cast<float>(at.y - half));
    Call(kSetSmooth, g, static_cast<int>(smooth));
    ResetLook(g);
    return true;
}

Tilt::Tilt(double x, double y, double angle, double scale) {
    void* app = g_ok ? *reinterpret_cast<void**>(kAppPtr) : nullptr;
    void* display = app ? At<void*>(app, 0x36C) : nullptr;
    void* d3d = display && At<uint8_t>(display, 0x38) ? At<void*>(display, 0x30) : nullptr;     // 38: drawing in 3D
    if (!d3d || !std::isfinite(x + y + angle + scale) || !(scale > 0) || scale > 100) return;
    const double c = std::cos(angle) * scale, s = std::sin(angle) * scale;
    const float m[9] = {static_cast<float>(c), static_cast<float>(-s), static_cast<float>(x - c * x + s * y),
                        static_cast<float>(s), static_cast<float>(c), static_cast<float>(y - s * x - c * y), 0, 0, 1};
    Step(Kind::Tilt, 0, kPushMatrix);
    Call(kPushMatrix, d3d, static_cast<const float*>(m), 1);
    stack_ = d3d;
}
Tilt::~Tilt() { if (stack_) Call(kPopMatrix, stack_); }

// As the game's own PlaySample (52AA10) and PlaySample with a pan (52AA50), with a volume and pitch.
bool Play(Sound s, double volume, double pan, double pitch) {
    if (!g_ok || s >= Sound::Count || !(volume > 0) || !std::isfinite(pan + pitch)) return false;
    void* app = *reinterpret_cast<void**>(kAppPtr);
    void* manager = app ? At<void*>(app, 0x4B4) : nullptr;
    const int id = *reinterpret_cast<int*>(kSounds[static_cast<size_t>(s)]);
    if (!manager || At<uint32_t>(manager, 0) != kSoundManagerVtable || id <= 0 || id >= kMostSounds) return false;
    Step(Kind::Sound, static_cast<int>(s), kSounds[static_cast<size_t>(s)]);
    void* sound = CallVirtual<void*>(manager, 0x20, id);
    if (!sound || At<uint32_t>(sound, 0) != kSoundVtable) return false;
    CallVirtual(sound, 0x14, std::min(volume, 1.0));
    CallVirtual(sound, 0x18, static_cast<int>(std::clamp(pan, -1.0, 1.0) * 1000));  // hundredths of a decibel
    if (pitch != 0) CallVirtual(sound, 0x10, std::clamp(pitch, -24.0, 24.0));
    CallVirtual<bool>(sound, 0x1C, 0, 1);           // once; the game takes it back when it has ended
    return true;
}

} // namespace art
} // namespace pool
