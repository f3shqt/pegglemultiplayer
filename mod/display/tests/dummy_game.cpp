// A small stand-in for Peggle Deluxe 1.01, to test PeggleDisplay.dll without
// the game. It puts code with the game's first bytes at the game's addresses,
// draws an 800x600 DirectDraw picture the same way, and then checks the mod.
//   dummy_game.exe            runs every scenario
// Its window stays behind all others and never takes the focus.
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <ddraw.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#include "layout.h"
#include "peggle_display.h"
using namespace display;

constexpr DWORD kBase = 0x400000, kSize = 0x2A0000;
constexpr UINT kRecreate = WM_APP + 1;   // wParam 1 = windowed, 0 = "fullscreen"

static char* gApp; static char* gDD; static char* gWM;
static void* gVtable[0x80];
static IDirectDraw7* gDraw; static IDirectDrawSurface* gPrimary; static IDirectDrawSurface* gBack; static IDirectDrawClipper* gClipper;
static std::atomic<int> gFrames{0}, gInits{0}, gDdrawShows{0}, gPaused{0}, gAltUps{0}, gF11Seen{0};
static std::atomic<bool> gFailOnce{false}, gQuit{false};
static std::atomic<int> gClickX{0}, gClickY{0};
static int gFailures, gChecks;
#define CHECK(x) do { ++gChecks; if (!(x)) { ++gFailures; printf("  FAIL line %d: %s\n", __LINE__, #x); } } while (0)
template <class T> static T& F(char* base, DWORD offset) { return *reinterpret_cast<T*>(base + offset); }
static HWND Window() { return F<HWND>(gApp, 0x350); }

// ------------------------------------------------------------ the fake game
static void __fastcall Noop(void*) {}
static void __fastcall Frame(void*, void*) { ++gFrames; }
static void __fastcall Resize(char* wm, void*, const Box* dest, const Box* source) { F<Box>(wm, 0xBC) = *dest; F<Box>(wm, 0xCC) = *source; }

static void Release() {
    if (gClipper) gClipper->Release();
    if (gBack) gBack->Release();
    if (gPrimary) gPrimary->Release();
    gClipper = nullptr; gBack = nullptr; gPrimary = nullptr;
}

static int __fastcall InitDD(char* app, void*) {
    ++gInits;
    Release();
    IDirectDraw* dd1 = nullptr;
    if (!gDraw) {
        if (DirectDrawCreateEx(nullptr, reinterpret_cast<void**>(&gDraw), IID_IDirectDraw7, nullptr) != DD_OK) return 1;
    }
    if (gDraw->QueryInterface(IID_IDirectDraw, reinterpret_cast<void**>(&dd1)) != S_OK) return 2;
    dd1->SetCooperativeLevel(Window(), DDSCL_NORMAL);
    DDSURFACEDESC d{}; d.dwSize = sizeof(d); d.dwFlags = DDSD_CAPS; d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    HRESULT hr = dd1->CreateSurface(&d, &gPrimary, nullptr);
    if (hr == DD_OK) {
        d = {}; d.dwSize = sizeof(d); d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
        d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY; d.dwWidth = kGameW; d.dwHeight = kGameH;
        hr = dd1->CreateSurface(&d, &gBack, nullptr);
    }
    if (hr == DD_OK) hr = dd1->CreateClipper(0, &gClipper, nullptr);
    dd1->Release();
    if (hr != DD_OK) { printf("  DirectDraw error 0x%08lX (primary %p, back %p)\n", hr, static_cast<void*>(gPrimary), static_cast<void*>(gBack)); return 3; }
    gClipper->SetHWnd(0, Window());
    gPrimary->SetClipper(gClipper);
    F<IDirectDrawSurface*>(gDD, 0x60) = gPrimary;
    F<IDirectDrawSurface*>(gDD, 0x68) = gBack;
    F<HWND>(gDD, 0xCE0) = Window();
    F<bool>(gDD, 0xCE4) = F<bool>(app, 0x344);
    F<bool>(gDD, 0xCDC) = true;
    F<int>(gDD, 0xA0) = kGameW; F<int>(gDD, 0xA4) = kGameH;
    F<Box>(gDD, 0xB0) = {0, 0, kGameW, kGameH};
    F<Box>(app, 0x5DC) = {0, 0, kGameW, kGameH};
    Resize(gWM, nullptr, &F<Box>(app, 0x5DC), &F<Box>(gDD, 0xB0));
    return 0;
}

static bool __fastcall Redraw(char* dd, void*, const int* clip) {
    if (gFailOnce.exchange(false)) return false;
    ++gDdrawShows;
    RECT source{0, 0, kGameW, kGameH}, dest;
    if (!clip || F<bool>(dd, 0x9C)) {
        const Box b = F<Box>(dd, 0xB0);
        dest = {b.x, b.y, b.x + b.w, b.y + b.h};
    } else {
        source = dest = {clip[0], clip[1], clip[0] + clip[2], clip[1] + clip[3]};
    }
    POINT o{0, 0};
    ClientToScreen(Window(), &o);
    OffsetRect(&dest, o.x, o.y);
    const HRESULT hr = gPrimary->Blt(&dest, gBack, &source, DDBLT_WAIT, nullptr);
    return hr == DD_OK || hr == DDERR_NOCLIPLIST;
}

static LRESULT CALLBACK GameProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (h != Window()) return DefWindowProcA(h, m, w, l);
    switch (m) {
    case WM_ACTIVATEAPP: gPaused = w ? 0 : 1; break;
    case WM_MOVE: F<int>(gApp, 0xB8) = static_cast<short>(LOWORD(l)); F<int>(gApp, 0xBC) = static_cast<short>(HIWORD(l)); break;
    case WM_ERASEBKGND: return 1;
    case WM_APP + 2: return reinterpret_cast<int(__fastcall*)(void*, void*)>(0x52B360)(gApp, nullptr);
    case WM_KEYUP: if (w == VK_MENU) ++gAltUps; break;
    case WM_KEYDOWN: if (w == VK_F11) ++gF11Seen; break;
    case WM_LBUTTONDOWN: {
        const Box to = F<Box>(gWM, 0xBC), from = F<Box>(gWM, 0xCC);
        gClickX = (static_cast<short>(LOWORD(l)) - from.x) * to.w / from.w + to.x;
        gClickY = (static_cast<short>(HIWORD(l)) - from.y) * to.h / from.h + to.y;
        return 0;
    }
    }
    return DefWindowProcA(h, m, w, l);
}

// Real first bytes, then a clean jump to the stand-in above.
static void Stub(DWORD address, std::vector<BYTE> bytes, std::vector<BYTE> undo, const void* target) {
    BYTE* p = reinterpret_cast<BYTE*>(address);
    memcpy(p, bytes.data(), bytes.size()); p += bytes.size();
    memcpy(p, undo.data(), undo.size()); p += undo.size();
    if (target) { *p = 0xE9; *reinterpret_cast<int*>(p + 1) = static_cast<int>(reinterpret_cast<DWORD>(target) - reinterpret_cast<DWORD>(p) - 5); }
}

static void WriteGame() {
    Stub(0x4DED10, {0x55,0x8B,0xEC,0x6A,0xFF,0x68,0x18,0x72,0x5C,0x00,0x64,0xA1,0,0,0,0}, {0x8B,0xE5,0x5D}, &Redraw);
    Stub(0x52B360, {0x53,0x56,0x8B,0xF1,0x8B,0x06,0x8B,0x90,0xC8,0,0,0}, {0x5E,0x5B}, &InitDD);
    Stub(0x534490, {0x55,0x8B,0xEC,0x81,0xEC,0x7C,0x01,0,0,0xA1,0xFC,0xE6,0x64,0}, {0x8B,0xE5,0x5D}, &GameProc);
    Stub(0x4DCAD0, {0x56,0x8B,0xF1,0x80,0x7E,0x3C,0,0x74,0x1D,0x8B,0x46,0x20}, {0x5E,0xC3}, nullptr);
    memcpy(reinterpret_cast<void*>(0x4DCAF6), "\x5E\xC3", 2);
    Stub(0x53E5A0, {0x55,0x8B,0xEC,0x8B,0x45,0x08,0x8B,0x10,0x56,0x8B,0x70,0x08}, {0x5E,0x5D}, &Resize);
    Stub(0x541F50, {0x53,0x56,0x8B,0xF1,0x8B,0x06,0x8B,0x50,0x44,0x57,0xFF,0xD2}, {0x5F,0x5E,0x5B,0xC3}, nullptr);
    Stub(0x53E3F0, {0x55,0x8B,0xEC,0x56,0x8B,0xB1,0xD4,0,0,0,0x85,0xF6}, {}, nullptr);
    Stub(0x4EAFD0, {0x55,0x8B,0xEC,0x6A,0xFF,0x68,0x29,0x7E,0x5C,0x00,0x64,0xA1}, {}, nullptr);
    Stub(0x42D2D0, {0x55,0x8B,0xEC,0x83,0xEC,0x08}, {0x8B,0xE5,0x5D}, &Frame);
}

static void MakeWindow(bool windowed) {
    const HWND old = Window();
    F<HWND>(gApp, 0x350) = nullptr;
    if (old) { SetWindowLongPtrA(old, GWLP_USERDATA, 0); DestroyWindow(old); }
    F<bool>(gApp, 0x344) = windowed;
    RECT r{0, 0, kGameW, kGameH};
    const DWORD style = windowed ? 0x82CA0000 : 0x80000000;
    AdjustWindowRect(&r, style, FALSE);
    const HWND h = CreateWindowExA(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, "DummyMainWindow", "Dummy", style, 200, 120,
                                   r.right - r.left, r.bottom - r.top, nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
    F<HWND>(gApp, 0x350) = h;
    SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    reinterpret_cast<int(__fastcall*)(void*, void*)>(0x52B360)(gApp, nullptr);
}

static void Paint(int frame) { // white border, red/green/blue corners, a square that changes color
    DDSURFACEDESC d{}; d.dwSize = sizeof(d);
    if (gBack->Lock(nullptr, &d, DDLOCK_WAIT, nullptr) != DD_OK) return;
    for (int y = 0; y < kGameH; ++y) {
        auto* row = reinterpret_cast<uint32_t*>(static_cast<char*>(d.lpSurface) + y * d.lPitch);
        for (int x = 0; x < kGameW; ++x) row[x] = (x < 8 || y < 8 || x >= kGameW - 8 || y >= kGameH - 8) ? 0xFFFFFF : 0x204060;
        for (int x = 0; x < 20; ++x) {
            if (y < 20) { row[x] = 0xFF0000; row[kGameW - 1 - x] = 0x00FF00; }
            if (y >= kGameH - 20) row[x] = 0x0000FF;
        }
        if (y >= 280 && y < 320) for (int x = 380; x < 420; ++x) row[x] = (frame / 10 & 1) ? 0xFFFF00 : 0xFF00FF;
    }
    gBack->Unlock(nullptr);
}

static void Tick() {
    static int frame;
    if (!Window() || !gBack) return;
    reinterpret_cast<void(__fastcall*)(void*, void*)>(0x42D2D0)(gApp, nullptr);
    if (gPaused || IsIconic(Window())) return;
    Paint(++frame);
    const int all[4] = {0, 0, kGameW, kGameH};
    if (!reinterpret_cast<bool(__fastcall*)(void*, void*, const int*)>(0x4DED10)(gDD, nullptr, all))
        reinterpret_cast<int(__fastcall*)(void*, void*)>(0x52B360)(gApp, nullptr);
}

// ------------------------------------------------------------ the checks
struct Shot { int w = 0, h = 0; std::vector<uint32_t> p; uint32_t at(int x, int y) const { return p.empty() ? 0xDEAD : p[size_t(y) * w + x] & 0xFFFFFF; } };

static Shot Grab(const char* save = nullptr) {
    Shot s; RECT r; GetClientRect(Window(), &r); s.w = r.right; s.h = r.bottom;
    HDC dc = GetDC(Window()), mem = CreateCompatibleDC(dc);
    BITMAPINFO bi{}; bi.bmiHeader = {sizeof(BITMAPINFOHEADER), s.w, -s.h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp) {
        HGDIOBJ old = SelectObject(mem, bmp);
        BitBlt(mem, 0, 0, s.w, s.h, dc, 0, 0, SRCCOPY);
        GdiFlush();
        s.p.assign(static_cast<uint32_t*>(bits), static_cast<uint32_t*>(bits) + size_t(s.w) * s.h);
        SelectObject(mem, old); DeleteObject(bmp);
    }
    DeleteDC(mem); ReleaseDC(Window(), dc);
    if (save && !s.p.empty()) {
        BITMAPFILEHEADER fh{}; fh.bfType = 0x4D42; fh.bfOffBits = sizeof(fh) + sizeof(BITMAPINFOHEADER); fh.bfSize = fh.bfOffBits + DWORD(s.p.size() * 4);
        if (FILE* f = fopen(save, "wb")) { fwrite(&fh, sizeof(fh), 1, f); fwrite(&bi.bmiHeader, sizeof(BITMAPINFOHEADER), 1, f); fwrite(s.p.data(), 4, s.p.size(), f); fclose(f); }
    }
    return s;
}

static bool Until(const std::function<bool()>& f, int ms = 3000) {
    for (int i = 0; i < ms / 10; ++i) { if (f()) return true; Sleep(10); }
    return f();
}

static bool Near(uint32_t a, uint32_t b) {
    for (int s = 0; s < 24; s += 8) if (abs(int(a >> s & 255) - int(b >> s & 255)) > 6) return false;
    return true;
}

static RECT Monitor() { MONITORINFO m{}; m.cbSize = sizeof(m); GetMonitorInfoA(MonitorFromWindow(Window(), MONITOR_DEFAULTTONEAREST), &m); return m.rcMonitor; }
static bool IsBorderless() {
    RECT r, m = Monitor();
    return Window() && GetWindowRect(Window(), &r) && EqualRect(&r, &m) && !(GetWindowLongA(Window(), GWL_STYLE) & WS_CAPTION);
}
static POINT Click(int x, int y) { SendMessageA(Window(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y)); return {gClickX, gClickY}; }
static void Key(int key) { PostMessageA(Window(), WM_KEYDOWN, key, 1); PostMessageA(Window(), WM_KEYUP, key, 0xC0000001); }

static void CheckBorderless(const char* what, const char* save = nullptr) {
    printf("  borderless: %s\n", what);
    CHECK(Until(IsBorderless));
    if (!gBack) printf("  no DirectDraw: is another program in exclusive full screen?\n");
    const int before = gFrames; Until([&] { return gFrames > before + 8; });
    RECT c; GetClientRect(Window(), &c);
    const Box g = GameBox(c.right, c.bottom);
    CHECK(F<Box>(gDD, 0xB0) == g); CHECK(F<Box>(gWM, 0xCC) == g);
    CHECK((F<Box>(gWM, 0xBC) == Box{0, 0, kGameW, kGameH}));
    CHECK(F<int>(gDD, 0xA0) == c.right && F<int>(gDD, 0xA4) == c.bottom);
    const auto good = [&] {
        const Shot s = Grab();
        const int right = g.x + g.w - 1, bottom = g.y + g.h - 1;
        const bool bars = g.x == 0 || (s.at(2, c.bottom / 2) == 0 && s.at(g.x - 2, 5) == 0 && s.at(right + 3, bottom - 5) == 0);
        return bars && Near(s.at(g.x + 3, g.y + 3), 0xFF0000) && Near(s.at(right - 3, g.y + 3), 0x00FF00) &&
               Near(s.at(g.x + 3, bottom - 3), 0x0000FF) && Near(s.at(right - 3, bottom - 3), 0xFFFFFF) && Near(s.at(g.x + g.w / 4, g.y + g.h / 4), 0x204060);
    };
    CHECK(Until(good, 1500));
    if (save) Grab(save);
    POINT p = Click(g.x, g.y); CHECK(p.x == 0 && p.y == 0);
    p = Click(g.x + g.w - 1, g.y + g.h - 1); CHECK(p.x == kGameW - 1 && p.y == kGameH - 1);
    p = Click(g.x + g.w / 2, g.y + g.h / 2); CHECK(p.x == 400 && p.y == 300);
    if (g.x > 20) { p = Click(g.x - 20, 300); CHECK(p.x < 0); p = Click(g.x + g.w + 20, 300); CHECK(p.x >= kGameW); }
}

static void CheckNormal(const char* what, const RECT& old, LONG style) {
    printf("  normal: %s\n", what);
    CHECK(Until([&] { RECT r; GetWindowRect(Window(), &r); return EqualRect(&r, &old) != 0; }));
    CHECK(GetWindowLongA(Window(), GWL_STYLE) == style);
    // Set on the game's thread just after the window moves, so allow it a moment.
    CHECK(Until([] { return F<Box>(gWM, 0xCC) == Box{0, 0, kGameW, kGameH}; }, 200));
    CHECK((F<Box>(gDD, 0xB0) == Box{0, 0, kGameW, kGameH}) && F<int>(gDD, 0xA0) == kGameW);
    CHECK(Until([] { const Shot s = Grab(); return Near(s.at(3, 3), 0xFF0000) && Near(s.at(796, 3), 0x00FF00) && Near(s.at(3, 596), 0x0000FF); }));
    const uint32_t a = Grab().at(400, 300);
    CHECK(Until([&] { return Grab().at(400, 300) != a; })); // still updating
    const POINT p = Click(123, 456); CHECK(p.x == 123 && p.y == 456);
}

static void WriteIni(bool start, const char* filter, const char* renderer, bool keep) {
    if (FILE* f = fopen("PeggleDisplay.ini", "wb")) {
        fprintf(f, "[Display]\r\nStartBorderless=%d\r\nFilter=%s\r\nRenderer=%s\r\nKeepRunning=%d\r\n", start, filter, renderer, keep);
        fclose(f);
    }
}

static HMODULE Load(const char* name, bool expectReady = true) {
    const std::string tag = "Local\\PeggleDisplay-" + std::to_string(GetCurrentProcessId());
    HANDLE e[2] = {CreateEventA(nullptr, TRUE, FALSE, (tag + "-ready").c_str()), CreateEventA(nullptr, TRUE, FALSE, (tag + "-failed").c_str())};
    char full[MAX_PATH]; GetFullPathNameA(name, MAX_PATH, full, nullptr);
    const HMODULE m = LoadLibraryA(full);
    CHECK(m != nullptr);
    if (m && strstr(name, "PeggleDisplay")) CHECK(WaitForMultipleObjects(2, e, FALSE, 5000) == (expectReady ? WAIT_OBJECT_0 : WAIT_OBJECT_0 + 1));
    CloseHandle(e[0]); CloseHandle(e[1]);
    return m;
}

static void Script(int scenario) {
    Until([] { return gFrames > 10; });
    RECT old; GetWindowRect(Window(), &old);
    const LONG style = GetWindowLongA(Window(), GWL_STYLE);
    const int savedX = F<int>(gApp, 0xB8), savedY = F<int>(gApp, 0xBC);
    CheckNormal("before loading", old, style);

    if (scenario == 3) { // another build of the game
        WriteIni(true, "smooth", "auto", true);
        *reinterpret_cast<BYTE*>(0x52B36B) = 1;
        BYTE before[16]; memcpy(before, reinterpret_cast<void*>(0x4DED10), 16);
        Load("PeggleDisplay.dll", false);
        Sleep(300);
        CHECK(memcmp(before, reinterpret_cast<void*>(0x4DED10), 16) == 0);
        CheckNormal("refused, untouched", old, style);
        return;
    }
    const bool direct3d = scenario != 1, keep = scenario != 2;
    WriteIni(scenario != 2, scenario == 0 ? "sharp" : "smooth", direct3d ? "auto" : "game", keep);
    HMODULE other = scenario == 1 ? Load("other_mod.dll") : nullptr;
    const HMODULE mod = Load("PeggleDisplay.dll");
    if (scenario == 2) {
        Sleep(300);
        CheckNormal("waits for F11", old, style);
        Key(VK_F11);
    }
    if (!other) other = Load("other_mod.dll");
    const char* names[] = {"borderless_d3d.bmp", "borderless_ddraw.bmp", nullptr};
    CheckBorderless("first time", names[scenario]);
    const int shows = gDdrawShows; Sleep(300);
    CHECK((gDdrawShows == shows) == direct3d);
    CHECK(F<int>(gApp, 0xB8) == savedX && F<int>(gApp, 0xBC) == savedY); // window position the game saves

    const auto counter = [&](const char* n) { return *reinterpret_cast<volatile LONG*>(GetProcAddress(other, n)); };
    CHECK(Until([&] { return counter("messages") > 0; }) && counter("frames") > 0);
    Key(VK_F8); CHECK(Until([&] { return counter("f8") == 1; }));

    const auto layout = reinterpret_cast<PeggleDisplay_GetLayoutFn>(GetProcAddress(mod, "PeggleDisplay_GetLayout"));
    const auto panel = reinterpret_cast<PeggleDisplay_SetPanelFn>(GetProcAddress(mod, "PeggleDisplay_SetPanel"));
    CHECK(layout && panel);
    PeggleDisplayLayout l{}; CHECK(layout(&l) == 0); l.size = sizeof(l); CHECK(layout(&l) == 1);
    if (l.gameX > 20) {
        const std::vector<uint32_t> pixels(156 * 194, 0x3366CC);
        CHECK(panel(1, 156, 194, pixels.data(), 156 * 4) == 1);
        const int x = l.gameX + l.gameW + l.gameX / 2;
        CHECK(Until([&] { return Grab().at(x, l.clientH / 2) == 0x3366CC; }));
        CHECK(panel(1, 0, 0, nullptr, 0) == 1);
        CHECK(Until([&] { return Grab().at(x, l.clientH / 2) == 0; }));
        CHECK(panel(2, 1, 1, pixels.data(), 4) == 0 && panel(0, 10, 10, pixels.data(), 4) == 0);
    }

    const int alt = gAltUps;
    SendMessageA(Window(), WM_ACTIVATEAPP, 0, 0); // click on another program
    CHECK(gPaused == (keep ? 0 : 1)); CHECK(gAltUps == alt + (keep ? 1 : 0));
    CHECK(!IsIconic(Window()) && IsBorderless());
    const int f = gFrames; Sleep(200); CHECK(gFrames > f + 5);
    SendMessageA(Window(), WM_ACTIVATEAPP, 1, 0); CHECK(gPaused == 0);

    Key(VK_F11); CheckNormal("F11", old, style);
    CHECK(gF11Seen == 0); l.size = sizeof(l); CHECK(layout(&l) == 0);
    Key(VK_F11); CheckBorderless("F11 again");

    int inits = gInits; gFailOnce = true;
    if (!direct3d) CHECK(Until([&] { return gInits > inits; }));
    gFailOnce = false;
    SendMessageA(Window(), WM_APP + 2, 0, 0); // the game sets up DirectDraw again
    CheckBorderless("DirectDraw set up again");
    SendMessageA(Window(), WM_DISPLAYCHANGE, 32, 0); CheckBorderless("display change");

    ShowWindow(Window(), SW_SHOWMINNOACTIVE); CHECK(Until([] { return IsIconic(Window()) != 0; }));
    ShowWindow(Window(), SW_SHOWNOACTIVATE); SetWindowPos(Window(), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    CheckBorderless("minimized and restored");

    HWND h = Window(); PostMessageA(h, kRecreate, 1, 0);
    CHECK(Until([&] { return Window() && Window() != h; })); CheckBorderless("new window");
    h = Window(); PostMessageA(h, kRecreate, 0, 0); // full screen: must be left alone
    CHECK(Until([&] { return Window() && Window() != h; })); Sleep(300);
    CHECK(!IsBorderless()); CHECK((F<Box>(gDD, 0xB0) == Box{0, 0, kGameW, kGameH}));
    h = Window(); PostMessageA(h, kRecreate, 1, 0);
    CHECK(Until([&] { return Window() && Window() != h; })); CheckBorderless("back from full screen");
    Key(VK_F8); CHECK(Until([&] { return counter("f8") == 2; }));
    GetWindowRect(Window(), &old); Key(VK_F11);
    CHECK(Until([] { return !IsBorderless(); }));
    CHECK(GetWindowLongA(Window(), GWL_STYLE) == style);
}

static int Child(int scenario) {
    const char* titles[] = {"Direct3D sharp, other mod second", "game scaling, other mod first", "start in a window, no KeepRunning", "wrong build"};
    printf("%s\n", titles[scenario]);
    WriteGame();
    for (void*& v : gVtable) v = reinterpret_cast<void*>(&Noop);
    gApp = static_cast<char*>(calloc(1, 0x1000)); gDD = static_cast<char*>(calloc(1, 0x1000)); gWM = static_cast<char*>(calloc(1, 0x1000));
    for (char* o : {gApp, gDD, gWM}) *reinterpret_cast<void***>(o) = gVtable;
    InitializeCriticalSection(&F<CRITICAL_SECTION>(gDD, 0x3C));
    F<char*>(gApp, 0x36C) = gDD; F<char*>(gApp, 0x320) = gWM;
    *reinterpret_cast<char**>(0x687394) = gApp;
    WNDCLASSA wc{}; wc.lpfnWndProc = reinterpret_cast<WNDPROC>(0x534490); wc.hInstance = GetModuleHandleA(nullptr); wc.lpszClassName = "DummyMainWindow"; wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassA(&wc);
    MakeWindow(true);
    if (!gBack) { printf("  DirectDraw is not usable now (0x887600E1: another program is in exclusive full screen)\n"); return 1; }
    const HANDLE script = CreateThread(nullptr, 0, [](void* p) -> DWORD { Script(static_cast<int>(reinterpret_cast<INT_PTR>(p))); gQuit = true; return 0; },
                                       reinterpret_cast<void*>(static_cast<INT_PTR>(scenario)), 0, nullptr);
    while (!gQuit) {
        MSG m;
        while (PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE)) {
            if (m.message == kRecreate) MakeWindow(m.wParam != 0);
            else DispatchMessageA(&m);
        }
        Tick();
        Sleep(10);
    }
    WaitForSingleObject(script, INFINITE);
    printf("  %d checks, %d failed\n", gChecks, gFailures);
    return gFailures;
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 2 && !strcmp(argv[1], "--child")) return Child(atoi(argv[2]));
    int failed = 0;
    for (int scenario = 0; scenario < 4; ++scenario) {
        // The game's address range has to be free, so take it before the
        // child's own start-up code runs.
        PROCESS_INFORMATION pi{};
        bool ready = false;
        for (int attempt = 0; attempt < 30 && !ready; ++attempt) {
            char self[MAX_PATH]; GetModuleFileNameA(nullptr, self, MAX_PATH);
            std::string command = "\"" + std::string(self) + "\" --child " + std::to_string(scenario);
            STARTUPINFOA si{}; si.cb = sizeof(si);
            if (!CreateProcessA(self, command.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED, nullptr, nullptr, &si, &pi)) return 1;
            ready = VirtualAllocEx(pi.hProcess, reinterpret_cast<void*>(kBase), kSize, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr;
            if (!ready) { TerminateProcess(pi.hProcess, 1); CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
        }
        if (!ready) { printf("could not reserve the game's addresses\n"); return 1; }
        ResumeThread(pi.hThread);
        DWORD code = 1;
        if (WaitForSingleObject(pi.hProcess, 90000) == WAIT_TIMEOUT) { printf("  timed out\n"); TerminateProcess(pi.hProcess, 1); }
        else GetExitCodeProcess(pi.hProcess, &code);
        if (code) { ++failed; printf("  exit code 0x%lX\n", code); }
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    }
    printf("%s\n", failed ? "FAILED" : "all scenarios passed");
    return failed;
}
