// See smooth.h.
#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>
#include <xmmintrin.h>

#include <MinHook.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <utility>
#include <vector>

#include "meter.h"
#include "smooth.h"

namespace pvp {
namespace smooth {
namespace {

template <class T> T& At(void* p, size_t offset) {
    return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + offset);
}

constexpr uint32_t kAppPtr = 0x687394;
constexpr uint32_t kProcess = 0x52D210;         // app: bool (bool maySleep). One tick, picture or pause
constexpr uint32_t kZoom = 0x4029C0;            // Board: bool (Graphics*). Sets up the camera
// Physics objects: void (Graphics*)
constexpr uint32_t kBallGlow = 0x4838F0, kPolyGlow = 0x47A160, kBrickGlow = 0x483B30;
constexpr uint32_t kBallDraw = 0x47B0C0, kPolyDraw = 0x47E7E0, kBrickDraw = 0x483D70, kHoleDraw = 0x47CE60;
constexpr uint32_t kTextDraw = 0x479B70;        // the last layer, of all of them
constexpr uint32_t kMarkDirty = 0x53E2F0;       // Board: void (). It wants to be drawn
// Only timed.
constexpr uint32_t kShow = 0x53B700;            // app: void (Rect*). Shows the finished picture
constexpr uint32_t kBeforeFlip = 0x4DDA40;      // display: void (surface, bool). In full screen the last step before the flip
// How it is shown. In full screen: end the 3D scene, lock and unlock the drawing surface without
// reading it, copy it to the back buffer, flip. On a 240 Hz display that copy took 5 of 8 ms, most
// likely until the flip before was done. Copied straight to the screen there is nothing to wait for.
constexpr uint32_t kEndScene = 0x4DCAD0;        // 3D: void ()
constexpr uint32_t kLock = 0x4DEE70, kLockCall = 0x4DEE94, kAfterLock = 0x4DEEA5;
constexpr uint32_t kFullScreen = 0x4DF26E, kStraightCopy = 0x4DF37B;    // the ways to go on after it
constexpr uint32_t k3DError = 0x64A58C, kNoPictures = 0x6873C0, kShowFailed = 0x6873C1;
// Not called: these show that the fields below mean what they should.
constexpr uint32_t kTimeSum = 0x52A570;         // app: adds the time since 470 to 468
constexpr uint32_t kDrawDirty = 0x530C70;       // app: draws a picture if something changed
constexpr uint32_t kDeleteLater = 0x52D100;     // app: deletes the windows that are done. After each step
constexpr uint32_t kTranslate = 0x4CD190;       // Graphics: adds to 8 and C

struct Signature { uint32_t address; const char* bytes; };
constexpr size_t kSignatureSize = 16;
const Signature kSignatures[] = {
    {kProcess, "\x55\x8B\xEC\x83\xEC\x1C\x53\x56\x8B\xF1\x80\xBE\xFD\x04\x00\x00"},
    {kZoom, "\x55\x8B\xEC\xD9\xEE\x83\xEC\x24\x56\x8B\xF1\xD8\x9E\xF8\x00\x00"},
    {kBallGlow, "\x55\x8B\xEC\x83\xEC\x28\x56\x8B\xF1\x83\x7E\x10\x03\x0F\x85\xE2"},
    {kPolyGlow, "\x55\x8B\xEC\x83\xEC\x10\x56\x8B\xF1\x83\xBE\xD0\x00\x00\x00\x00"},
    {kBrickGlow, "\x55\x8B\xEC\x6A\xFF\x68\x76\x3E\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kBallDraw, "\x55\x8B\xEC\x83\xEC\x1C\x56\x8B\xF1\x83\x7E\x10\x03\x57\x0F\x85"},
    {kPolyDraw, "\x55\x8B\xEC\x83\xEC\x30\x53\x57\x8B\xF9\x33\xDB\x39\x9F\xB4\x00"},
    {kBrickDraw, "\x55\x8B\xEC\x8B\x81\xD0\x00\x00\x00\x85\xC0\x74\x10\x8B\x55\x08"},
    {kHoleDraw, "\x55\x8B\xEC\x83\xEC\x20\x53\x56\x8B\xF1\x33\xDB\x39\x9E\xB4\x00"},
    {kTextDraw, "\x55\x8B\xEC\x8B\xC1\x8B\x88\xD0\x00\x00\x00\x85\xC9\x74\x0A\x8B"},
    {kMarkDirty, "\x8B\x41\x14\x85\xC0\x74\x0B\x8B\x10\x51\x8B\xC8\x8B\x42\x40\xFF"},
    {kShow, "\x55\x8B\xEC\x83\xEC\x2C\x53\x56\x8B\xF1\x33\xDB\x38\x9E\x58\x04"},
    {kBeforeFlip, "\x55\x8B\xEC\x6A\xFF\x68\x06\x71\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kDeleteLater, "\x55\x8B\xEC\x6A\xFF\x68\xE8\xC1\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kEndScene, "\x56\x8B\xF1\x80\x7E\x3C\x00\x74\x1D\x8B\x46\x20\x8B\x08\x8B\x51"},
    {kLock, "\x8B\x46\x68\x53\x6A\x11\x8D\x8D\xA4\xFE\xFF\xFF\x89\x9D\xA4\xFE"},
    {kLockCall, "\xFF\xD2\x8B\x46\x68\x8B\x08\x8B\x91\x80\x00\x00\x00\x53\x50\xFF"},
    {kFullScreen, "\x8B\x46\x2C\x80\xB8\x68\x03\x00\x00\x00\x0F\x85\xFD\x00\x00\x00"},
    {kStraightCopy, "\x8B\x46\x60\x8B\x08\x8D\x95\x10\xFF\xFF\xFF\x52\x68\x00\x00\x00"},
    {kTimeSum, "\x55\x8B\xEC\x51\x56\x8B\xF1\xFF\x15\xE8\x23\x5D\x00\x8B\xD0\x8B"},
    {kDrawDirty, "\x55\x8B\xEC\x6A\xFF\x68\x00\xC8\x5C\x00\x64\xA1\x00\x00\x00\x00"},
};

constexpr uint32_t kBoardVt = 0x5D76F4;
constexpr uint32_t kBallVt = 0x5F19B4, kHoleVt = 0x5F1EBC, kPolyVt = 0x5F1F4C, kBrickVt = 0x5F1FDC;

constexpr double kTickUs = 10000;
constexpr double kMarginUs = 1500;      // ticks come up to 1 ms late: the game's clock has whole ms
constexpr float kFarPixels = 50;        // in one tick: that is a new place, not a movement
constexpr float kFarZoom = 0.2f;
constexpr int kFlipsFirst = 3;
constexpr int kProven = 10;             // good pictures after which a way of showing them counts as working
constexpr int kKeep = 3;                // ticks to look back

struct Track {
    void* object;
    size_t field;                       // where the place that is drawn is; another one is a new start
    int known;                          // ticks
    float x[kKeep], y[kKeep];           // [0] is the newest
};

int g_wanted = 0, g_rate = 0;
int g_show = kShowGame, g_way = kShowGame;      // the setting, and what is used now
int g_goodShows = 0, g_badShows = 0, g_slowReports = 0;
bool g_refused = false;
int g_flips = 0;                        // so many pictures the game's way first. Only that fills the bars beside the picture
void* g_screen = nullptr;               // the display's surface at the last picture, only compared
bool g_lockIsOurs = false;              // the game's own lock is jumped over
bool (*g_table)() = nullptr;            // is the pool table on the screen?
void* (*g_drawSurface)(void*) = nullptr; // where the finished picture is, if not on the game's own surface
double g_display = 0;                   // Hz, such as 59.94 or 143.98
double g_period = 0;                    // between two pictures, in microseconds
int g_window = -1;                      // read in a window (1) or in full screen (0); -1: read it again
HMONITOR g_monitor = nullptr;           // from this one
unsigned g_tickCount = 0;
bool g_installed = false;
DWORD g_thread = 0;

void* g_board = nullptr;                // of the tracks; never followed, only compared
std::vector<Track> g_tracks, g_last;    // in the order of the game's list, which is also how it draws
size_t g_cursor = 0;
struct Camera { int known; float v[kKeep][3]; } g_camera;   // zoom, middle x and y
bool g_moving = false;

double g_tickTime = 0;                  // of the last tick, without the jitter
double g_next = 0;                      // when the next picture is due
double g_back = 0;                      // how many ticks before the last one the picture shows
bool g_drawing = false;                 // inside a picture that we timed
bool g_shifted = false;                 // inside a drawing call that is shifted already
HANDLE g_timer = nullptr;

// ------------------------------------------------------------- what the log says about it
struct Reason { const char* text; int ticks; };
struct Stats {                          // since the last line in the log
    double since = 0;
    int ticks = 0, tried = 0, drawn = 0, shown = 0;     // the last three: extra pictures only
    Reason reasons[8] = {};             // why there was none, counted once per tick
    int shows = 0;
    struct Time {
        double sum = 0, most = 0;
        void Add(double t) { sum += t; most = std::max(most, t); }
    } show, scene, lock, copy, flip;
    ULONGLONG processor = 0;            // used by Peggle until then, in 100 ns
    double late = 0, sleep = 0;         // the longest: a tick behind its time, one sleep of the game's own
} g_stats;
double g_flipFrom = 0;                  // when the last step before the flip was done
bool g_showing = false;

ULONGLONG ProcessorTime() {
    FILETIME made, ended, kernel, user;
    if (!GetProcessTimes(GetCurrentProcess(), &made, &ended, &kernel, &user)) return 0;
    const auto time = [](const FILETIME& t) { return static_cast<ULONGLONG>(t.dwHighDateTime) << 32 | t.dwLowDateTime; };
    return time(kernel) + time(user);
}

void Count(const char* reason) {
    for (Reason& r : g_stats.reasons) {
        if (r.text && r.text != reason) continue;
        r.text = reason;
        ++r.ticks;
        return;
    }
}

void* App() { return *reinterpret_cast<void**>(kAppPtr); }
void* Board(void* app) { return At<void*>(app, 0x7B8); }

// ------------------------------------------------------------- where things were
// Where the object keeps the place it is drawn at, or 0 if it is not one that we move.
size_t PlaceOf(void* o) {
    switch (At<uint32_t>(o, 0)) {
    case kBallVt:
        if (At<int>(o, 0x10) == 3) return 0xEC;                 // a round peg
        return At<uint8_t>(o, 0x140) ? 0 : 0x134;               // not while it is in the cannon
    case kHoleVt: return 0xF4;
    case kPolyVt: case kBrickVt: return 0x114;
    }
    return 0;
}

Track* Find(std::vector<Track>& all, size_t& from, void* object) {
    for (size_t i = 0, n = all.size(), k = from < n ? from : 0; i < n; ++i, k = k + 1 < n ? k + 1 : 0)
        if (all[k].object == object) { from = k; return &all[k]; }
    return nullptr;
}

bool Far(float a, float b, float most) { return !(std::fabs(a - b) <= most); }     // also if not a number

template <class F> void Each(void* list, F f) {                 // the game's std::list
    void** head = At<void**>(list, 4);
    if (!head) return;
    size_t most = 10000;
    for (void** n = static_cast<void**>(head[0]); n != head && most--; n = static_cast<void**>(n[0])) if (n[2]) f(n[2]);
}

void Forget() {
    g_board = nullptr;
    g_tracks.clear();
    g_camera.known = 0;
    g_moving = false;
}

void Look(void* board) {
    g_board = board;
    g_moving = false;
    g_last.swap(g_tracks);
    g_tracks.clear();
    size_t from = 0;
    Each(&At<uint8_t>(board, 0x190), [&](void* o) {
        const size_t field = PlaceOf(o);
        if (!field) return;
        Track t = {o, field, 0, {}, {}};
        const float x = At<float>(o, field), y = At<float>(o, field + 4);
        if (const Track* was = Find(g_last, from, o)) {
            if (was->field == field && !Far(x, was->x[0], kFarPixels) && !Far(y, was->y[0], kFarPixels)) {
                t.known = std::min(was->known, kKeep - 1);
                for (int i = 1; i < kKeep; ++i) { t.x[i] = was->x[i - 1]; t.y[i] = was->y[i - 1]; }
            }
            ++from;
        }
        t.x[0] = x;
        t.y[0] = y;
        ++t.known;
        for (int i = 1; i < t.known; ++i) g_moving = g_moving || t.x[i] != x || t.y[i] != y;
        g_tracks.push_back(t);
    });
    Camera& c = g_camera;
    const float now[3] = {At<float>(board, 0xF8), At<float>(board, 0xFC), At<float>(board, 0x100)};
    if (c.known && (Far(now[0], c.v[0][0], kFarZoom) || Far(now[1], c.v[0][1], kFarPixels) ||
                    Far(now[2], c.v[0][2], kFarPixels))) c.known = 0;
    memmove(c.v[1], c.v[0], sizeof c.v[0] * (kKeep - 1));
    memcpy(c.v[0], now, sizeof now);
    c.known = std::min(c.known + 1, kKeep);
    for (int i = 1; i < c.known; ++i) g_moving = g_moving || memcmp(c.v[i], now, sizeof now) != 0;
}

// The value `back` ticks before the newest one, from `known` values that are `step` floats apart.
float Between(const float* newest, int step, int known, double back) {
    const double at = std::min(std::max(back, 0.0), known - 1.0);
    const int i = std::min(static_cast<int>(at), known - 1), older = std::min(i + 1, known - 1);
    const double a = newest[i * step], b = newest[older * step];
    return static_cast<float>(a + (b - a) * (at - i));
}

// ------------------------------------------------------------- drawing
bool OnScreen(void* graphics) { return At<uint8_t>(graphics, 0x4C) != 0; }  // not into a picture kept for later

using DrawFn = void(__fastcall*)(void*, void*, void*);
template <uint32_t Address> struct Shift {
    static inline DrawFn original = nullptr;
    static void __fastcall Draw(void* object, void*, void* graphics) {
        const Track* t = nullptr;
        if (g_drawing && !g_shifted && graphics && OnScreen(graphics)) t = Find(g_tracks, g_cursor, object);
        if (!t || t->known < 2) { original(object, nullptr, graphics); return; }
        const float dx = Between(t->x, 1, t->known, g_back) - t->x[0], dy = Between(t->y, 1, t->known, g_back) - t->y[0];
        if (dx == 0 && dy == 0) { original(object, nullptr, graphics); return; }
        uint32_t was[2];                                    // exactly these bits again afterwards
        memcpy(was, &At<uint32_t>(graphics, 8), sizeof was);
        At<float>(graphics, 8) += dx;
        At<float>(graphics, 0xC) += dy;
        g_shifted = true;
        original(object, nullptr, graphics);
        g_shifted = false;
        memcpy(&At<uint32_t>(graphics, 8), was, sizeof was);
    }
};

// For what others draw on top of an object. The same as above.
bool ShiftNow(void* object, float& dx, float& dy) {
    const Track* t = g_drawing ? Find(g_tracks, g_cursor, object) : nullptr;
    if (!t || t->known < 2) return false;
    dx = Between(t->x, 1, t->known, g_back) - t->x[0];
    dy = Between(t->y, 1, t->known, g_back) - t->y[0];
    return true;
}

bool(__fastcall* oZoom)(void*, void*, void*) = nullptr;
bool __fastcall hZoom(void* board, void*, void* graphics) {
    if (!g_drawing || board != g_board || g_camera.known < 2) return oZoom(board, nullptr, graphics);
    uint32_t was[3];
    memcpy(was, &At<uint32_t>(board, 0xF8), sizeof was);
    for (int i = 0; i < 3; ++i) At<float>(board, 0xF8 + 4 * i) = Between(&g_camera.v[0][i], 3, g_camera.known, g_back);
    const bool zoomed = oZoom(board, nullptr, graphics);
    memcpy(&At<uint32_t>(board, 0xF8), was, sizeof was);
    return zoomed;
}

// ------------------------------------------------------------- when to draw
double Now() { return static_cast<double>(meter::g_clock()); }

void ReallyWait(double time) {
    for (int i = 0; i < 40; ++i) {
        const double left = time - Now();
        if (left <= 0) return;
        if (left < 150) { YieldProcessor(); --i; continue; }
        LARGE_INTEGER in;
        in.QuadPart = -static_cast<LONGLONG>((left - 100) * 10);
        if (g_timer && SetWaitableTimer(g_timer, &in, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(g_timer, 20);
        else Sleep(1);
    }
}

DWORD(WINAPI* g_gameClock)() = timeGetTime;      // these two are replaced by the test
void (*WaitUntil)(double time) = ReallyWait;

// EnumDisplaySettings only knows whole numbers: 59 for 59.94 Hz. The driver's own numbers are exact.
double ExactRate(const wchar_t* device, double whole) {
    UINT32 paths = 0, modes = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &paths, &modes) != ERROR_SUCCESS) return whole;
    std::vector<DISPLAYCONFIG_PATH_INFO> path(paths);
    std::vector<DISPLAYCONFIG_MODE_INFO> mode(modes);
    if (!paths || !modes || QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &paths, path.data(), &modes, mode.data(), nullptr) != ERROR_SUCCESS) return whole;
    double best = whole, off = 1.5;                 // further away it is another display that shows the same, or the like
    for (UINT32 i = 0; i < paths; ++i) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME name = {};
        name.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof name, path[i].sourceInfo.adapterId, path[i].sourceInfo.id};
        const DISPLAYCONFIG_RATIONAL& r = path[i].targetInfo.refreshRate;
        if (!r.Denominator || DisplayConfigGetDeviceInfo(&name.header) != ERROR_SUCCESS || wcscmp(name.viewGdiDeviceName, device) != 0) continue;
        const double rate = static_cast<double>(r.Numerator) / r.Denominator;
        if (std::fabs(rate - whole) < off) { best = rate; off = std::fabs(rate - whole); }
    }
    return best;
}
double RateOf(HMONITOR monitor) {
    MONITORINFOEXW info;
    info.cbSize = sizeof info;
    DEVMODEW mode = {};
    mode.dmSize = sizeof mode;
    if (!GetMonitorInfoW(monitor, &info) || !EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode)) return 0;
    if (mode.dmDisplayFrequency < 2) return 0;      // 0 and 1: "the usual one", whatever that is
    return ExactRate(info.szDevice, mode.dmDisplayFrequency);
}
double (*ReadRate)(HMONITOR) = RateOf;              // replaced by the test

void SetRate(double hz) {
    g_rate = static_cast<int>(std::lround(hz));
    g_period = hz > 0 ? 1e6 / hz : 1e6;
}
// Nothing to gain on this display: then everything stays the game's, also the way to the screen.
bool SlowScreen() { return g_wanted == kScreenRate && g_window >= 0 && g_rate < kMinRate; }

// These say nothing about whether the option works.
const char *const kMinimized = "minimized", *const kPaused = "paused", *const kLoading = "loading",
           *const kNoBoard = "no board", *const kNothingMoves = "nothing moves", *const kShakes = "the board shakes",
           *const kMeasured = "only measured", *const kTimer = "only the timer",
           *const kNoGain = "the display shows no more pictures than the game draws";
bool Harmless(const char* reason) {
    for (const char* r : {kMinimized, kPaused, kLoading, kNoBoard, kNothingMoves, kShakes, kMeasured, kTimer, kNoGain}) if (reason == r) return true;
    return false;
}

const char* Pace(void* app) {
    // In full screen the game first lets the display set the pace. Once that has given it 100
    // ticks in less than 0.8 seconds three times, as on a fast display, it goes by the clock,
    // just as in a window. Both must hold: at another rate its ticks have another length.
    if (At<uint8_t>(app, 0x5B8) && (!At<uint8_t>(app, 0x5B9) || At<int>(app, 0x5B4) != 100))
        return "the display sets the pace of the game";
    if (At<uint8_t>(app, 0x344) && At<uint8_t>(app, 0x5C8)) return "the game waits for the display";
    if (At<int>(app, 0x454) != 10 || At<double>(app, 0x490) != 1.0) return "the game does not run at its usual speed";
    return "";
}
const char* Obstacle(void* app) {
    if (const char* reason = Pace(app); *reason) return reason;
    if (g_wanted == kOnlyMeasure) return kMeasured;
    if (g_wanted == kOnlyTimer) return kTimer;
    if (g_rate < kMinRate) return kNoGain;
    return "";
}

// Why the game is not simply waiting for its next tick, or "" if it is.
const char* NotByClock(void* app) {
    if (const char* reason = Pace(app); *reason) return reason;
    if (At<uint8_t>(app, 0x4CF)) return kMinimized;
    if (At<uint8_t>(app, 0x511) || At<uint8_t>(app, 0x498) || At<int>(app, 0x4AC)) return kPaused;     // or step by step
    if (At<uint8_t>(app, 0x4F9) && !At<uint8_t>(app, 0x4FA)) return kLoading;
    if (At<uint8_t>(app, 0x4FC)) return "the game gives time away";     // it sleeps after each step
    if (!At<DWORD>(app, 0x470)) return "no time yet";
    return "";
}

const char* NoExtra(void* app) {
    if (const char* reason = Obstacle(app); *reason) return reason;
    if (const char* reason = NotByClock(app); *reason) return reason;
    if (g_table && g_table()) return "";                                // drawn anew each time, whatever moves
    if (!g_board || Board(app) != g_board || At<uint32_t>(g_board, 0) != kBoardVt) return kNoBoard;
    if (At<int>(g_board, 0x10C)) return kShakes;                      // drawing takes random numbers then
    if (!g_moving) return kNothingMoves;
    return "";
}

uint16_t ControlX87() {
    uint16_t w;
    __asm fnstcw w
    return w;
}
void SetControlX87(uint16_t w) {
    __asm fldcw w
}

// How long until the game's own clock allows the next tick, in microseconds; below 0 it is late.
double ToTick(void* app) {
    return (10 - At<double>(app, 0x468) - static_cast<int>(g_gameClock() - At<DWORD>(app, 0x470))) * 1000;
}
double UntilTick(void* app) { return std::max(0.0, ToTick(app)); }

void Wait(double time) {
    meter::Time waiting(meter::Wait);
    WaitUntil(time);
}
// Ends the step like the game's own pause. The next one handles mouse and keys, then ticks.
bool Waited(void* app) {
    At<int>(app, 0x488) = 3;
    At<int>(app, 0x450) = 0;                    // ticks in a row without a pause
    reinterpret_cast<void(__thiscall*)(void*)>(kDeleteLater)(app);
    return true;
}
bool WaitForTick(void* app, double time) {
    Wait(time);
    for (int i = 0; i < 20 && UntilTick(app) > 0; ++i) Wait(Now() + 200);
    return Waited(app);
}

void(__fastcall* oBeforeFlip)(void*, void*, void*, int) = nullptr;
void __fastcall hBeforeFlip(void* display, void*, void* surface, int flag) {
    oBeforeFlip(display, nullptr, surface, flag);
    g_flipFrom = Now();
}

// The jump over the game's lock, which hShow does itself so that it can be timed or left out.
bool OwnLock(bool on) {
    if (g_lockIsOurs == on) return true;
    static const uint8_t jump[2] = {0xEB, kAfterLock - kLock - 2}, game[2] = {0x8B, 0x46};
    void* code = reinterpret_cast<void*>(kLock);
    if (memcmp(code, on ? game : jump, 2) != 0) return false;
    DWORD old;
    if (!VirtualProtect(code, 2, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy(code, on ? jump : game, 2);
    VirtualProtect(code, 2, old, &old);
    FlushInstructionCache(GetCurrentProcess(), code, 2);
    g_lockIsOurs = on;
    return true;
}

// As the game does it: read only, wait, and the result does not matter.
void LockAndUnlock(void* surface) {
    void** table = At<void**>(surface, 0);
    uint32_t description[0x6C / 4] = {0x6C};
    reinterpret_cast<long(__stdcall*)(void*, void*, void*, uint32_t, void*)>(table[0x64 / 4])(surface, nullptr, description, 0x11, nullptr);
    reinterpret_cast<long(__stdcall*)(void*, void*)>(table[0x80 / 4])(surface, nullptr);
}

void(__fastcall* oShow)(void*, void*, void*) = nullptr;
void __fastcall hShow(void* app, void*, void* rect) {
    if (g_showing || GetCurrentThreadId() != g_thread) { oShow(app, nullptr, rect); return; }
    const double from = Now();
    g_flipFrom = 0;
    g_showing = true;
    meter::g_meter.Begin(meter::Swap);
    void* display = At<void*>(app, 0x36C);
    const bool full = display && !At<uint8_t>(display, 0xCE4) && At<uint8_t>(app, 0x4FB) && !At<uint8_t>(app, 0x4CF);     // loaded, not minimized
    // A new display or one that comes back has lost the bars. A straight copy would leave there what is there.
    if (!full || std::exchange(g_screen, At<void*>(display, 0x60)) != At<void*>(display, 0x60)) g_flips = kFlipsFirst;
    const int wanted = SlowScreen() ? kShowGame : g_way;
    const int way = full && !(wanted == kShowCopy && g_flips > 0) ? wanted : kShowGame;
    // In a window the game copies straight to the screen by itself, and waits there for nothing either.
    const bool window = display && At<uint8_t>(display, 0xCE4) && wanted != kShowGame;
    double scene = from, lock = from;
    // Only where the game would come to its lock as well.
    if (g_lockIsOurs && display && !At<uint8_t>(app, 0x458) && !At<uint8_t>(app, 0x341) && !*reinterpret_cast<uint8_t*>(kNoPictures) &&
        At<uint8_t>(display, 0xCDC) && At<void*>(display, 0x68)) {
        const bool scene3d = At<uint8_t>(display, 0x38) != 0;
        if (!scene3d || !*reinterpret_cast<uint32_t*>(k3DError)) {
            if (scene3d) reinterpret_cast<void(__thiscall*)(void*)>(kEndScene)(At<void*>(display, 0x30));  // does nothing the second time
            scene = lock = Now();
            if (way == kShowGame && !window) { LockAndUnlock(g_drawSurface ? g_drawSurface(display) : At<void*>(display, 0x68)); lock = Now(); }
        }
    }
    uint8_t& straight = At<uint8_t>(app, 0x368);            // the game's own switch: copy to the screen, no flip
    const uint8_t was = straight;
    const uint8_t failed = *reinterpret_cast<uint8_t*>(kShowFailed);
    if (way == kShowCopy) straight = 1;
    oShow(app, nullptr, rect);
    if (way == kShowCopy) straight = was;
    meter::g_meter.End(meter::Swap);
    g_showing = false;
    const double now = Now(), flip = g_flipFrom ? g_flipFrom : now;
    ++g_stats.shows;
    g_stats.show.Add(now - from);
    g_stats.scene.Add(scene - from);
    g_stats.lock.Add(lock - scene);
    g_stats.copy.Add(flip - lock);
    g_stats.flip.Add(now - flip);
    if (failed || *reinterpret_cast<uint8_t*>(kShowFailed)) g_flips = kFlipsFirst;     // also if the game has just made it anew
    else if (full && g_flips > 0) --g_flips;
    if (way == kShowGame) return;
    // A failure after good pictures is Alt+Tab and the like: the game makes its display anew. But if
    // the first ones fail, or three displays in a row, then this way does not work here.
    if (failed || !*reinterpret_cast<uint8_t*>(kShowFailed)) {
        if (!failed && ++g_goodShows >= kProven) g_badShows = 0;
        return;
    }
    if (++g_badShows >= 3 || (g_badShows == 1 && g_goodShows < kProven)) {
        g_show = g_way = kShowGame;
        g_refused = true;
    }
    g_goodShows = 0;
}

bool(__fastcall* oProcess)(void*, void*, int) = nullptr;
// The game's own step. If it neither ticked nor drew, it slept.
bool Original(void* app, int maySleep) {
    const int ticks = At<int>(app, 0x484), pictures = At<int>(app, 0x480), sleeps = At<int>(app, 0x47C);
    const double from = Now();
    const bool more = oProcess(app, nullptr, maySleep);
    if (At<int>(app, 0x484) == ticks && At<int>(app, 0x480) == pictures && At<int>(app, 0x47C) != sleeps) {
        const double took = Now() - from;
        meter::g_meter.Add(meter::Wait, static_cast<int64_t>(took));
        g_stats.sleep = std::max(g_stats.sleep, took);
    }
    return more;
}

bool __fastcall hProcess(void* app, void*, int maySleep) {
    if (app != App() || g_drawing || GetCurrentThreadId() != g_thread) return oProcess(app, nullptr, maySleep);
    if (!(maySleep & 0xFF) || At<int>(app, 0x488) != 1 || g_wanted == kOnlyMeasure || SlowScreen() || *NotByClock(app)) return Original(app, maySleep);
    double left = UntilTick(app);
    if (left <= 0) return Original(app, maySleep);              // a tick: always first
    uint8_t& pending = At<uint8_t>(app, 0x45A);                 // the last tick has not been drawn
    if (*NoExtra(app)) {
        // The game would sleep for whole milliseconds, and often one too many.
        return pending ? Original(app, maySleep) : WaitForTick(app, Now() + left);
    }
    const double period = g_period;
    double now = Now();
    if (g_next < now - period || g_next > now + 2 * period) {
        // Behind, or after a pause: on with the same beat.
        const double missed = std::floor((now - g_next) / period);
        g_next = std::fabs(now - g_next) < 1e6 ? g_next + missed * period : now;
    }
    const double tick = now + left;
    // A picture that is begun before the tick may make it a few ms late, when showing it takes
    // long. The game catches up by itself, as after each of its own pictures, and the places are
    // worked out from when the tick was due. So a late tick can not be seen.
    if (g_next >= tick) return WaitForTick(app, tick);
    Wait(g_next);
    if (UntilTick(app) <= 0) return Waited(app);
    const bool extra = !pending;
    if (extra) {
        if (g_board) reinterpret_cast<void(__thiscall*)(void*)>(kMarkDirty)(g_board);  // over the menu game.cpp does it
        pending = 1;
    }
    const int ticks = At<int>(app, 0x484), pictures = At<int>(app, 0x480), shows = g_stats.shows;
    const uint16_t x87 = ControlX87();
    const unsigned sse = _mm_getcsr();
    g_back = (g_tickTime + kTickUs + kMarginUs - g_next) / kTickUs;
    g_cursor = 0;
    g_drawing = true;
    const bool more = Original(app, maySleep);
    g_drawing = g_shifted = false;
    if (At<int>(app, 0x484) == ticks) {
        // Drawing may leave other rules for rounding behind. What the game's own picture of a
        // tick leaves stays, as without this mod. An extra one leaves nothing.
        if (extra) { SetControlX87(x87); _mm_setcsr(sse); }
        g_next += period;                       // also if there was nothing to draw: do not ask again at once
    }
    if (extra) {
        ++g_stats.tried;
        g_stats.drawn += At<int>(app, 0x480) != pictures;
        g_stats.shown += g_stats.shows != shows;
    }
    return more;
}

struct Hook { uint32_t target; void* detour; void** original; };
template <uint32_t A> Hook ShiftHook() {
    return {A, reinterpret_cast<void*>(&Shift<A>::Draw), reinterpret_cast<void**>(&Shift<A>::original)};
}
const Hook kHooks[] = {
    {kProcess, reinterpret_cast<void*>(&hProcess), reinterpret_cast<void**>(&oProcess)},
    {kShow, reinterpret_cast<void*>(&hShow), reinterpret_cast<void**>(&oShow)},
    {kBeforeFlip, reinterpret_cast<void*>(&hBeforeFlip), reinterpret_cast<void**>(&oBeforeFlip)},
    {kZoom, reinterpret_cast<void*>(&hZoom), reinterpret_cast<void**>(&oZoom)},
    ShiftHook<kBallGlow>(), ShiftHook<kPolyGlow>(), ShiftHook<kBrickGlow>(), ShiftHook<kBallDraw>(),
    ShiftHook<kPolyDraw>(), ShiftHook<kBrickDraw>(), ShiftHook<kHoleDraw>(), ShiftHook<kTextDraw>(),
};

} // namespace

bool ParseRate(const std::string& text, int& rate) {
    rate = 0;
    if (text.empty() || text == "0") return true;
    if (_stricmp(text.c_str(), "screen") == 0) { rate = kScreenRate; return true; }
    if (_stricmp(text.c_str(), "max") == 0) { rate = kUncapped; return true; }
    if (_stricmp(text.c_str(), "timer") == 0) { rate = kOnlyTimer; return true; }
    char* end = nullptr;
    const long n = std::strtol(text.c_str(), &end, 10);
    if (*end || n < kOnlyMeasure || n > kMaxRate) return false;
    rate = static_cast<int>(n);
    return true;
}

bool ParseShow(const std::string& text, int& way) {
    static const char* const names[] = {"game", "nolock", "copy", "auto"};
    way = kShowGame;
    if (text.empty()) return true;
    for (int i = 0; i < 4; ++i) if (_stricmp(text.c_str(), names[i]) == 0) { way = i; return true; }
    return false;
}

bool Install(int rate, int show, std::string& error) {
    if (g_installed || !rate) return true;
    for (const Signature& s : kSignatures) {
        if (memcmp(reinterpret_cast<const void*>(s.address), s.bytes, kSignatureSize) == 0) continue;
        char text[80];
        wsprintfA(text, "Peggle's code is different from version 1.01 (at %X).", s.address);
        error = text;
        return false;
    }
    if (!g_timer) g_timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    Forget();
    g_wanted = rate;
    SetRate(rate == kUncapped ? kMostPictures : std::max(rate, 0));
    g_show = show;
    g_way = show == kShowAuto ? kShowNoLock : show;
    g_goodShows = g_badShows = g_slowReports = 0;
    g_refused = false;
    g_flips = kFlipsFirst;
    g_screen = nullptr;
    g_tickTime = g_next = 0;
    g_thread = 0;
    g_window = -1;
    g_stats = Stats();
    const MH_STATUS init = MH_Initialize();
    MH_STATUS status = init == MH_ERROR_ALREADY_INITIALIZED ? MH_OK : init;
    size_t made = 0;
    for (; status == MH_OK && made < std::size(kHooks); ++made) {
        const Hook& h = kHooks[made];
        status = MH_CreateHook(reinterpret_cast<void*>(h.target), h.detour, h.original);
        if (status == MH_OK) status = MH_QueueEnableHook(reinterpret_cast<void*>(h.target));
    }
    if (status == MH_OK) status = MH_ApplyQueued();
    g_installed = true;
    meter::g_meter.on = status == MH_OK;
    if (status == MH_OK) return true;
    Uninstall();
    error = std::string("Peggle could not be hooked: ") + MH_StatusToString(status);
    return false;
}

void Uninstall() {
    if (!g_installed) return;
    OwnLock(false);
    for (const Hook& h : kHooks) {
        MH_DisableHook(reinterpret_cast<void*>(h.target));
        MH_RemoveHook(reinterpret_cast<void*>(h.target));
    }
    g_installed = meter::g_meter.on = false;
    g_rate = 0;
    Forget();
}

void Follow() {
    void* app = App();
    if (!app || (g_window == At<uint8_t>(app, 0x344) && g_tickCount++ % 50)) return;
    const HMONITOR monitor = MonitorFromWindow(At<HWND>(app, 0x350), MONITOR_DEFAULTTOPRIMARY);
    if (g_window == At<uint8_t>(app, 0x344) && monitor == g_monitor) return;    // reading it takes long on some PCs, so not each time
    g_window = At<uint8_t>(app, 0x344);
    g_monitor = monitor;
    g_display = ReadRate(monitor);
    if (g_wanted == kScreenRate) SetRate(std::min(g_display, static_cast<double>(kMaxRate)));
}

void Tick() {
    if (!g_installed) return;
    void* app = App();
    void* board = app ? Board(app) : nullptr;
    if (!g_thread) {
        g_thread = GetCurrentThreadId();
        OwnLock(true);                          // here, because this thread is not showing a picture now
    }
    Follow();
    if (app && At<uint8_t>(app, 0x4CF)) g_flips = kFlipsFirst;      // minimized: perhaps no picture until it is back
    if (board != g_board) Forget();
    if (board) Look(board);
    // The game counts whole milliseconds, so its ticks come a little early or late, and later when
    // something took long just before. The pictures need the even beat behind that.
    double now = Now();
    if (app && !*NotByClock(app)) {
        const double late = std::max(0.0, -ToTick(app));
        g_stats.late = std::max(g_stats.late, late);
        now -= late;
    }
    const double expected = g_tickTime + kTickUs;
    g_tickTime = std::fabs(now - expected) > 12000 ? now : expected + (now - expected) * 0.1;
    ++g_stats.ticks;
    if (const char* reason = app ? NoExtra(app) : ""; *reason) Count(reason);
}

const char* Problem() {
    void* app = App();
    return g_installed && g_wanted != kOnlyMeasure && g_wanted != kOnlyTimer && app && g_thread ? Obstacle(app) : "";
}

void Restart() {
    g_stats = Stats();
    g_stats.since = Now();
    g_stats.processor = ProcessorTime();
}

std::string Report() {
    if (!g_installed) return {};
    const Stats s = g_stats;
    const double time = std::max(Now() - s.since, 1.0);
    const double processor = s.processor ? static_cast<double>(ProcessorTime() - s.processor) / 10 : 0;
    const int way = g_way;
    Restart();
    void* app = App();
    if (!app || !s.ticks) return {};
    const auto ms = [](double us) { return us / 1000; };
    const double shows = std::max(s.shows, 1);
    std::string text;
    char part[480];
    const auto each = [&](const Stats::Time& t) { return ms(t.sum / shows); };
    _snprintf_s(part, _TRUNCATE, "extra pictures: %d tried, %d drawn, %d shown in %d ticks; showing a picture %.2f ms, at most %.1f "
                "(end of 3D %.2f, at most %.1f; lock %.2f, at most %.1f; copy %.2f, at most %.1f; flip %.2f, at most %.1f), %s; "
                "ticks at most %.1f ms late; longest sleep of the game %.1f ms; Peggle uses %.0f%% of one processor",
                s.tried, s.drawn, s.shown, s.ticks, each(s.show), ms(s.show.most), each(s.scene), ms(s.scene.most), each(s.lock), ms(s.lock.most),
                each(s.copy), ms(s.copy.most), each(s.flip), ms(s.flip.most),
                way == kShowGame ? "the game's way" : way == kShowCopy ? "copied straight to the screen" : "flip without the lock",
                ms(s.late), ms(s.sleep), processor * 100 / time);
    text = part;
    const Reason* most = nullptr;
    for (const Reason& r : s.reasons) {
        if (!r.text) break;
        _snprintf_s(part, _TRUNCATE, "; none in %d ticks: %s", r.ticks, r.text);
        text += part;
        if (!Harmless(r.text) && (!most || r.ticks > most->ticks)) most = &r;
    }
    _snprintf_s(part, _TRUNCATE, "; %s, by the %s, display %.2f Hz, wanted %d (344=%d 5B4=%d 5B8=%d 5B9=%d 5C8=%d 5C9=%d 4FC=%d)",
                At<uint8_t>(app, 0x344) ? "window" : "full screen",
                At<uint8_t>(app, 0x5B8) && !At<uint8_t>(app, 0x5B9) ? "display" : "clock",
                g_display, g_rate, At<uint8_t>(app, 0x344), At<int>(app, 0x5B4), At<uint8_t>(app, 0x5B8),
                At<uint8_t>(app, 0x5B9), At<uint8_t>(app, 0x5C8), At<uint8_t>(app, 0x5C9), At<uint8_t>(app, 0x4FC));
    text += part;
    if (g_wanted == kOnlyMeasure || g_wanted == kOnlyTimer) return text;
    // While things move there should be g_rate pictures for 100 ticks. Less than a tenth of what
    // that adds is as good as nothing.
    int resting = 0;
    for (const Reason& r : s.reasons) if (r.text && Harmless(r.text)) resting += r.ticks;
    const int moving = s.ticks - resting;
    // "auto": flips that still wait for the display more than once per picture are no better.
    if (g_show == kShowAuto && g_way == kShowNoLock && moving >= 400 && !At<uint8_t>(app, 0x344)) {
        const int aim = g_display ? std::min(g_rate, ScreenRate()) : g_rate;
        g_slowReports = s.shown < moving * (aim - 100) / 100 * 7 / 10 ? g_slowReports + 1 : 0;
        if (g_slowReports >= 3) {
            g_way = kShowCopy;
            g_goodShows = g_badShows = 0;
            text += "\npictures per second: still held back without the lock, from now on copied straight to the screen";
        }
    }
    if (moving < 100 || s.shown >= moving * (std::max(g_rate, kMinRate) - 100) / 100 / 10) return text;
    if (most && most->ticks > moving / 2) _snprintf_s(part, _TRUNCATE, "%s", most->text);
    else if (s.tried && s.shown < s.tried / 2) _snprintf_s(part, _TRUNCATE, "they are asked for but not shown");
    else _snprintf_s(part, _TRUNCATE, "no time is left, showing one picture takes %.1f ms", each(s.show));
    return text + "\nTHE OPTION GIVES (ALMOST) NO MORE PICTURES: " + part;
}
void SetDrawSurface(void* (*of)(void* display)) { g_drawSurface = of; }
void SetTable(bool (*showing)()) { g_table = showing; }
bool ShiftOf(void* object, float& dx, float& dy) { return ShiftNow(object, dx, dy); }
bool BetweenTicks() {
    void* app = App();
    return g_installed && g_thread && app && !*NoExtra(app);
}
bool TakeRefused() { return std::exchange(g_refused, false); }
int Rate() { return g_installed ? g_rate : 0; }
int ScreenRate() { return static_cast<int>(std::lround(g_display)); }
void LookAgain() { g_window = -1; }

} // namespace smooth
} // namespace pvp
