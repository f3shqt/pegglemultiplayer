#include "borderless.h"
#include <windows.h>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>

namespace pvp {
namespace borderless {
namespace {

// Peggle Deluxe 1.01
constexpr uint32_t kAppPtr = 0x687394;
constexpr uint32_t kSwitchMode = 0x405E70;      // (window, 3D, also if nothing changes)
constexpr uint32_t kPlaceMouse = 0x53E5A0;      // WidgetManager::Resize(the game's rectangle, the one on the window)
constexpr uint32_t kDrawAll = 0x541F50;         // WidgetManager::MarkAllDirty
constexpr int kSignatureSize = 12;
const struct { uint32_t address; const char* bytes; } kSignatures[] = {
    {kSwitchMode, "\x55\x8B\xEC\x53\x56\x8B\xF1\x33\xDB\x38\x9E\x46"},
    {kPlaceMouse, "\x55\x8B\xEC\x8B\x45\x08\x8B\x10\x56\x8B\x70\x08"},
    {kDrawAll, "\x53\x56\x8B\xF1\x8B\x06\x8B\x50\x44\x57\xFF\xD2"}};

constexpr LONG_PTR kBorder = WS_CAPTION | WS_THICKFRAME;
constexpr LONG_PTR kEdges = WS_EX_CLIENTEDGE | WS_EX_WINDOWEDGE | WS_EX_DLGMODALFRAME | WS_EX_STATICEDGE;
constexpr UINT kQuiet = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED;
constexpr int kLookTicks = 20, kBarTicks = 50;

template <class T> T& At(void* p, size_t offset) { return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + offset); }

void FillBlack(HWND window, const RECT& bar) {
    if (HDC dc = GetDC(window)) {
        FillRect(dc, &bar, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        ReleaseDC(window, dc);
    }
}

struct State {
    bool want = false;
    HWND window = nullptr;          // the one that is borderless
    HMONITOR monitor = nullptr;
    RECT screen = {};
    Box picture;
    LONG_PTR style = 0, edges = 0;  // as they were
    RECT place = {};
    uint8_t whole = 0;
    int saved[2] = {-1, -1};        // the place that the game keeps for its window
    bool minimized = false;
    int ticks = 0;
    DPI_AWARENESS_CONTEXT scaled = nullptr;     // of this thread, while it is changed
    std::string why, news;
} g;

// Replaced by the test.
void (*Fill)(HWND, const RECT&) = FillBlack;
BOOL (WINAPI* ScreenInfo)(HMONITOR, LPMONITORINFO) = GetMonitorInfoW;
int (*RealWidth)(const wchar_t* device) = [](const wchar_t* device) {
    DEVMODEW mode = {};
    mode.dmSize = sizeof mode;
    return EnumDisplaySettingsW(device, ENUM_CURRENT_SETTINGS, &mode) ? static_cast<int>(mode.dmPelsWidth) : 0;
};

void* App() { return *reinterpret_cast<void**>(kAppPtr); }
void* Display(void* app) { return app ? At<void*>(app, 0x36C) : nullptr; }
bool Windowed(void* app) { return At<uint8_t>(app, 0x344) != 0; }
bool Usable(void* app) {
    void* dd = Display(app);
    return dd && At<uint8_t>(app, 0x4FB) && !At<uint8_t>(app, 0x341) && At<HWND>(app, 0x350) && At<uint8_t>(dd, 0xCDC) && At<void*>(app, 0x320);
}

void Tell(const char* format, ...) {
    char text[300];
    va_list args;
    va_start(args, format);
    _vsnprintf_s(text, _TRUNCATE, format, args);
    va_end(args);
    g.news += text;
    g.news += '\n';
}

void SwitchMode(void* app, bool window, bool force) {
    reinterpret_cast<void(__thiscall*)(void*, uint32_t, uint32_t, uint32_t)>(kSwitchMode)(app, window, At<uint8_t>(Display(app), 0x38), force);
}

// Where the game puts its picture, and with it where it looks for the mouse.
bool PictureIs(void* dd, const Box& b) { return At<uint8_t>(dd, 0x9C) && At<Box>(dd, 0xB0) == b; }
void PlacePicture(void* app, const Box& b, bool whole, int w, int h) {
    void* dd = Display(app);
    CRITICAL_SECTION* lock = &At<CRITICAL_SECTION>(dd, 0x3C);
    EnterCriticalSection(lock);
    At<uint8_t>(dd, 0x9C) = whole;
    At<int>(dd, 0xA0) = w;
    At<int>(dd, 0xA4) = h;
    At<Box>(dd, 0xB0) = b;
    LeaveCriticalSection(lock);
    void* manager = At<void*>(app, 0x320);
    reinterpret_cast<void(__thiscall*)(void*, void*, void*)>(kPlaceMouse)(manager, &At<uint8_t>(app, 0x5DC), &At<uint8_t>(dd, 0xB0));
    reinterpret_cast<void(__thiscall*)(void*)>(kDrawAll)(manager);
}

int (*Beside)(int, int, int) = nullptr;
// Black beside the picture. Only if the window really is where it should be.
void Bars() {
    RECT r;
    if (!GetClientRect(g.window, &r) || r.right != g.screen.right - g.screen.left || r.bottom != g.screen.bottom - g.screen.top) return;
    const Box& p = g.picture;
    const int beside = Beside ? Beside(p.w, p.h, r.right) : 0;
    const RECT bars[] = {{0, 0, p.x - beside, r.bottom}, {p.x + p.w + beside, 0, r.right, r.bottom}, {p.x, 0, p.x + p.w, p.y}, {p.x, p.y + p.h, p.x + p.w, r.bottom}};
    for (const RECT& b : bars) if (b.right > b.left && b.bottom > b.top) Fill(g.window, b);
}

bool ScreenOf(HMONITOR monitor, MONITORINFOEXW& info) {
    info.cbSize = sizeof info;
    return monitor && ScreenInfo(monitor, &info);
}
bool Scaled(const MONITORINFOEXW& info) {       // Windows tells this program a smaller size, and enlarges its window
    const int real = RealWidth(info.szDevice);
    return real && real != info.rcMonitor.right - info.rcMonitor.left;
}

// From Windows 10 on a thread can say that it wants real pixels.
using SetContext = DPI_AWARENESS_CONTEXT(WINAPI*)(DPI_AWARENESS_CONTEXT);
SetContext Context = reinterpret_cast<SetContext>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetThreadDpiAwarenessContext")));
bool RealPixels() {
    if (!Context || g.scaled) return false;
    g.scaled = Context(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE);
    return g.scaled != nullptr;
}
void ScaledPixels() { if (g.scaled) Context(std::exchange(g.scaled, nullptr)); }

void Cover(const MONITORINFOEXW& info, HMONITOR monitor) {
    g.monitor = monitor;
    g.screen = info.rcMonitor;
    const int w = g.screen.right - g.screen.left, h = g.screen.bottom - g.screen.top;
    g.picture = Fit(w, h);
    SetWindowPos(g.window, nullptr, g.screen.left, g.screen.top, w, h, kQuiet);
}
void Show(void* app) {
    const int w = g.screen.right - g.screen.left, h = g.screen.bottom - g.screen.top;
    PlacePicture(app, g.picture, true, w, h);
    Bars();
}

void Refuse(const char* why) {
    g.why = why;
    g.want = false;
    Tell("borderless: refused. %s", why);
}

void Enter(void* app) {
    HWND window = At<HWND>(app, 0x350);
    const HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXW info;
    if (!ScreenOf(monitor, info)) { Refuse("Windows does not say how large this screen is."); return; }
    if (Scaled(info) && !g.scaled) {
        // The window keeps the measure it was made with, so the game makes it anew.
        if (RealPixels()) {
            SwitchMode(app, true, true);
            window = At<HWND>(app, 0x350);
            if (!Usable(app) || !Windowed(app) || !ScreenOf(monitor, info)) { ScaledPixels(); Refuse("Peggle could not make its window anew."); return; }
        }
        if (Scaled(info)) {
            if (g.scaled) { ScaledPixels(); SwitchMode(app, true, true); }
            Refuse("The text size of this screen does not go with it.");
            return;
        }
        Tell("borderless: in real pixels, because Windows enlarges what is on this screen");
    }
    void* dd = Display(app);
    g.window = window;
    g.style = GetWindowLongPtrW(window, GWL_STYLE);
    g.edges = GetWindowLongPtrW(window, GWL_EXSTYLE);
    GetWindowRect(window, &g.place);
    g.whole = At<uint8_t>(dd, 0x9C);
    g.saved[0] = At<int>(app, 0xB8);
    g.saved[1] = At<int>(app, 0xBC);
    g.minimized = false;
    g.ticks = 0;
    SetWindowLongPtrW(window, GWL_STYLE, g.style & ~kBorder);
    SetWindowLongPtrW(window, GWL_EXSTYLE, g.edges & ~kEdges);
    Cover(info, monitor);
    Show(app);
    Tell("borderless: on, screen %ldx%ld at %ld,%ld, picture %dx%d at %d,%d", g.screen.right - g.screen.left, g.screen.bottom - g.screen.top,
         g.screen.left, g.screen.top, g.picture.w, g.picture.h, g.picture.x, g.picture.y);
}

void Back(void* app) {
    HWND window = std::exchange(g.window, nullptr);
    void* dd = Display(app);
    if (dd && window == At<HWND>(app, 0x350)) {
        SetWindowLongPtrW(window, GWL_STYLE, g.style | (GetWindowLongPtrW(window, GWL_STYLE) & (WS_VISIBLE | WS_MINIMIZE)));
        SetWindowLongPtrW(window, GWL_EXSTYLE, g.edges);
        SetWindowPos(window, nullptr, g.place.left, g.place.top, g.place.right - g.place.left, g.place.bottom - g.place.top, kQuiet);
        const int w = At<int>(dd, 0x7C), h = At<int>(dd, 0x80);
        PlacePicture(app, {0, 0, w, h}, g.whole != 0, w, h);
        At<int>(app, 0xB8) = g.saved[0];
        At<int>(app, 0xBC) = g.saved[1];
    }
    if (g.scaled) { ScaledPixels(); if (Usable(app) && Windowed(app)) SwitchMode(app, true, true); }
    Tell("borderless: off");
}

} // namespace

Box Fit(int w, int h) {
    Box b;
    if (w <= 0 || h <= 0) return b;
    const bool wide = static_cast<long long>(w) * 3 >= static_cast<long long>(h) * 4;
    b.w = wide ? MulDiv(h, 4, 3) : w;
    b.h = wide ? h : MulDiv(w, 3, 4);
    b.x = (w - b.w) / 2;
    b.y = (h - b.h) / 2;
    return b;
}

bool Known(std::string& error) {
    for (const auto& s : kSignatures) if (memcmp(reinterpret_cast<const void*>(s.address), s.bytes, kSignatureSize) != 0) {
        char text[80];
        sprintf_s(text, "Peggle's code is different from version 1.01 (at %X).", s.address);
        error = text;
        return false;
    }
    return true;
}

void Want(bool on) {
    if (on && !g.want) g.why.clear();
    g.want = on;
}

void Tick() {
    if (!g.want && !g.window && !g.scaled) return;
    void* app = App();
    if (!app || !Usable(app)) return;
    if (g.window && g.window != At<HWND>(app, 0x350)) g.window = nullptr;       // the game has made another one
    if (!Windowed(app)) return;
    if (!g.want) { if (g.window || g.scaled) Back(app); return; }
    HWND window = At<HWND>(app, 0x350);
    // A minimized window is at -32000 and has no size. Nothing is measured, moved or painted then.
    if (IsIconic(window) || At<uint8_t>(app, 0x4CF)) { g.minimized = true; return; }
    if (!g.window) { Enter(app); return; }
    At<int>(app, 0xB8) = g.saved[0];            // our place is not the one to remember for the usual window
    At<int>(app, 0xBC) = g.saved[1];
    void* dd = Display(app);
    const bool back = std::exchange(g.minimized, false), lost = !PictureIs(dd, g.picture);
    if (++g.ticks % kLookTicks == 0 || back) {
        // Another resolution, or moved to another screen with the keys of Windows.
        const HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFOEXW info;
        RECT now;
        if (ScreenOf(monitor, info) && GetWindowRect(window, &now) && (!EqualRect(&info.rcMonitor, &g.screen) || !EqualRect(&now, &g.screen))) {
            Cover(info, monitor);
            Show(app);
            Tell("borderless: screen %ldx%ld at %ld,%ld, picture %dx%d at %d,%d", g.screen.right - g.screen.left, g.screen.bottom - g.screen.top,
                 g.screen.left, g.screen.top, g.picture.w, g.picture.h, g.picture.x, g.picture.y);
            return;
        }
    }
    if (lost) Show(app);                        // the game has made its display anew
    else if (back || g.ticks % kBarTicks == 0) Bars();
}

bool On() { return g.window != nullptr; }
bool Fullscreen() { void* app = App(); return app && Display(app) && !Windowed(app); }
bool OnlyFullscreen() { void* app = App(); return app && At<uint8_t>(app, 0x346); }
bool SetFullscreen(bool on) {
    void* app = App();
    if (!app || !Usable(app)) return false;
    if (Fullscreen() != on) SwitchMode(app, !on, false);
    return true;
}
void SetBeside(int (*beside)(int, int, int)) { Beside = beside; }
bool Picture(int& w, int& h) {
    if (!g.window) return false;
    w = g.picture.w;
    h = g.picture.h;
    return true;
}
std::string Why() { return g.why; }
std::string News() { return std::exchange(g.news, std::string()); }
void Leave() {
    g.want = false;
    Tick();
}

} // namespace borderless
} // namespace pvp
