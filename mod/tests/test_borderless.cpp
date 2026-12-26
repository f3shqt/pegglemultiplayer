// Offline test for borderless.cpp. The windows are real, but never shown; the screens are made up, and
// the game's own code (its memory image, see test_game.cpp) is asked where it then sees the mouse.
#define NOMINMAX
#include <windows.h>
#define main TraceMain
#include "test_duel_trace.cpp"
#undef main
#include "../src/borderless.cpp"
namespace bl = pvp::borderless;

namespace {
struct FakeScreen { RECT real; double scale; };     // the real pixels, and how much Windows enlarges programs that do not know
FakeScreen g_screen;
bool g_aware = false, g_canBeAware = true;
int g_switches = 0;
std::vector<RECT> g_bars;
std::vector<uint8_t> g_app(0x1000), g_dd(0xE00), g_manager(0x200);
void* g_list[3];
int g_dirty = 0;

RECT Seen() {
    const double s = g_aware ? 1 : g_screen.scale;
    const RECT& r = g_screen.real;
    return {long(r.left / s), long(r.top / s), long(r.left / s) + std::lround((r.right - r.left) / s), long(r.top / s) + std::lround((r.bottom - r.top) / s)};
}
BOOL WINAPI Info(HMONITOR, LPMONITORINFO info) { info->rcMonitor = info->rcWork = Seen(); return TRUE; }
int Real(const wchar_t*) { return g_screen.real.right - g_screen.real.left; }
void NoteFill(HWND, const RECT& r) { g_bars.push_back(r); }

HWND NewWindow() {
    RECT r = {0, 0, 800, 600};
    AdjustWindowRect(&r, 0x82CA0000, FALSE);
    return CreateWindowExW(0, L"STATIC", L"", 0x82CA0000, 100, 80, r.right - r.left, r.bottom - r.top, nullptr, nullptr, nullptr, nullptr);     // no WS_VISIBLE
}
void ResetDisplay() {           // as 52B360 leaves it
    At<bl::Box>(g_dd.data(), 0xB0) = {0, 0, 800, 600};
    At<uint8_t>(g_dd.data(), 0x9C) = 0;
    At<int>(g_dd.data(), 0xA0) = 800; At<int>(g_dd.data(), 0xA4) = 600;
    Call(bl::kPlaceMouse, g_manager.data(), static_cast<void*>(&g_app[0x5DC]), static_cast<void*>(&g_dd[0xB0]));
}
void MakeGameWindow(bool window) {
    if (HWND old = At<HWND>(g_app.data(), 0x350)) DestroyWindow(old);
    At<HWND>(g_app.data(), 0x350) = NewWindow();
    g_app[0x344] = g_dd[0xCE4] = window;
    ResetDisplay();
}
void __fastcall SwitchModeFake(void* app, void*, uint32_t window, uint32_t, uint32_t force) {
    ++g_switches;
    if ((At<uint8_t>(app, 0x344) != 0) == ((window & 255) != 0) && !(force & 255)) return;
    MakeGameWindow((window & 255) != 0);
}
void __fastcall Dirty(void*, void*) { ++g_dirty; }
DPI_AWARENESS_CONTEXT WINAPI SetContextFake(DPI_AWARENESS_CONTEXT c) {
    const auto was = g_aware ? DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE : DPI_AWARENESS_CONTEXT_UNAWARE;
    if (!g_canBeAware) return nullptr;
    g_aware = c == DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE;
    return was;
}

HWND Window() { return At<HWND>(g_app.data(), 0x350); }
bl::Box Shown() { return At<bl::Box>(g_dd.data(), 0xB0); }
RECT Place() { RECT r; GetWindowRect(Window(), &r); return r; }
bool Same(const RECT& a, const RECT& b) { return EqualRect(&a, &b) != 0; }
void Ticks(int n) { while (n--) bl::Tick(); }

// Where the game sees the mouse when it is at this place on the window.
void Mouse(int x, int y, int& gameX, int& gameY) {
    gameX = x; gameY = y;
    Call(0x53E3F0, g_manager.data(), &gameX, &gameY);
}
void CheckMouse() {
    const bl::Box p = Shown();
    int wrong = 0;
    const auto in = [](int game, int own, int size, int of) { return game * size <= own * of && own * of < (game + 1) * size; };
    for (int i = 0; i < std::max(p.w, p.h); ++i) {      // each pixel of the window lies in the pixel of the game that it is taken for
        const int ownX = i % p.w, ownY = i % p.h;
        int x, y;
        Mouse(p.x + ownX, p.y + ownY, x, y);
        wrong += !in(x, ownX, p.w, 800) || !in(y, ownY, p.h, 600);
    }
    CHECK(wrong == 0);
}

void TestScreens() {
    const struct { FakeScreen screen; bl::Box picture; } cases[] = {
        {{{0, 0, 1920, 1080}, 1}, {240, 0, 1440, 1080}}, {{{0, 0, 2560, 1440}, 1}, {320, 0, 1920, 1440}},
        {{{-2560, 200, 0, 1640}, 1}, {320, 0, 1920, 1440}}, {{{1920, -300, 3200, 724}, 1}, {0, 32, 1280, 960}},      // 5:4, bars above and below
        {{{0, 0, 1080, 1920}, 1}, {0, 555, 1080, 810}}, {{{0, 0, 1024, 768}, 1}, {0, 0, 1024, 768}},
        {{{0, 0, 3440, 1440}, 1}, {760, 0, 1920, 1440}}, {{{0, 0, 1366, 768}, 1}, {171, 0, 1024, 768}},
        {{{0, 0, 1920, 1080}, 1.25}, {240, 0, 1440, 1080}}, {{{0, 0, 3840, 2160}, 1.5}, {480, 0, 2880, 2160}}};
    for (const auto& c : cases) {
        g_screen = c.screen;
        g_aware = false;
        g_switches = 0;
        MakeGameWindow(true);
        const HWND before = Window();
        const RECT place = Place();
        const LONG_PTR style = GetWindowLongPtrW(before, GWL_STYLE);
        At<int>(g_app.data(), 0xB8) = 104; At<int>(g_app.data(), 0xBC) = 111;
        Ticks(3);
        CHECK(!bl::On() && Same(Place(), place) && g_dirty == 0);           // nothing without the switch
        g_bars.clear();
        bl::Want(true);
        bl::Tick();
        CHECK(bl::On() && bl::Why().empty() && Same(Place(), g_screen.real) && Shown() == c.picture && g_dd[0x9C] == 1);
        CHECK(!(GetWindowLongPtrW(Window(), GWL_STYLE) & (WS_CAPTION | WS_THICKFRAME)) && !IsWindowVisible(Window()));
        CHECK(g_switches == (c.screen.scale > 1) && g_aware == (c.screen.scale > 1));
        CheckMouse();
        // The bars and the picture fill the window exactly.
        long long area = static_cast<long long>(c.picture.w) * c.picture.h;
        for (const RECT& b : g_bars) {
            area += static_cast<long long>(b.right - b.left) * (b.bottom - b.top);
            RECT p = {c.picture.x, c.picture.y, c.picture.x + c.picture.w, c.picture.y + c.picture.h}, both;
            CHECK(!IntersectRect(&both, &p, &b));
        }
        CHECK(area == static_cast<long long>(g_screen.real.right - g_screen.real.left) * (g_screen.real.bottom - g_screen.real.top));
        At<int>(g_app.data(), 0xB8) = g_screen.real.left;                   // the game noticed the move
        Ticks(1);
        CHECK(At<int>(g_app.data(), 0xB8) == 104 && At<int>(g_app.data(), 0xBC) == 111);
        int w = 0, h = 0;
        CHECK(bl::Picture(w, h) && w == c.picture.w && h == c.picture.h);

        ResetDisplay();                                                     // the display was lost, or 3D switched
        g_bars.clear();
        bl::Tick();
        CHECK(Shown() == c.picture && g_dd[0x9C] == 1);
        CheckMouse();

        // Minimized: nothing is measured, moved or painted, however long; then the bars come back at once.
        g_app[0x4CF] = 1;
        g_bars.clear();
        const RECT there = Place();
        SetWindowPos(Window(), nullptr, -32000, -32000, 160, 28, SWP_NOZORDER | SWP_NOACTIVATE);
        ResetDisplay();
        Ticks(200);
        CHECK(g_bars.empty() && Place().left == -32000 && bl::On());
        SetWindowPos(Window(), nullptr, there.left, there.top, there.right - there.left, there.bottom - there.top, SWP_NOZORDER | SWP_NOACTIVATE);
        g_app[0x4CF] = 0;
        bl::Tick();
        CHECK(Shown() == c.picture && (c.picture.w == g_screen.real.right - g_screen.real.left || !g_bars.empty()));

        bl::Want(false);
        bl::Tick();
        CHECK(!bl::On() && !bl::Picture(w, h) && Shown() == (bl::Box{0, 0, 800, 600}) && g_dd[0x9C] == 0 && !g_aware);
        if (c.screen.scale == 1) CHECK(Window() == before && Same(Place(), place) && GetWindowLongPtrW(before, GWL_STYLE) == style);
        CheckMouse();
        g_dirty = 0;
        g_switches = 0;
    }
}

void TestChanges() {
    g_screen = {{0, 0, 1920, 1080}, 1};
    g_aware = false;
    MakeGameWindow(true);
    bl::Want(true);
    Ticks(1);
    // Another resolution, or another screen.
    g_screen = {{1920, 0, 1920 + 2560, 1440}, 1};
    Ticks(bl::kLookTicks + 1);
    CHECK(Same(Place(), g_screen.real) && Shown() == (bl::Box{320, 0, 1920, 1440}));
    CheckMouse();
    // Alt+Enter: Peggle's full screen and back. In full screen nothing of ours touches the display.
    MakeGameWindow(false);
    ResetDisplay();
    Ticks(100);
    CHECK(!bl::On() && Shown() == (bl::Box{0, 0, 800, 600}) && bl::Fullscreen());
    MakeGameWindow(true);
    Ticks(1);
    CHECK(bl::On() && Shown() == (bl::Box{320, 0, 1920, 1440}));
    // F11 or our own page: the same as Peggle's switch.
    g_switches = 0;
    bl::SetFullscreen(false); CHECK(g_switches == 0);
    bl::SetFullscreen(true); CHECK(g_switches == 1 && bl::Fullscreen());
    bl::SetFullscreen(false); Ticks(1); CHECK(bl::On());
    // While it loads, closes, or has no display.
    for (size_t field : {0x4FBu, 0x341u}) {
        const uint8_t was = g_app[field];
        g_app[field] = !was;
        ResetDisplay(); Ticks(60); CHECK(Shown() == (bl::Box{0, 0, 800, 600}));
        g_app[field] = was;
        Ticks(1); CHECK(Shown() == (bl::Box{320, 0, 1920, 1440}));
    }
    g_dd[0xCDC] = 0; ResetDisplay(); Ticks(60); CHECK(Shown() == (bl::Box{0, 0, 800, 600}));
    g_dd[0xCDC] = 1; Ticks(1); CHECK(Shown() == (bl::Box{320, 0, 1920, 1440}));
    bl::Leave();
    CHECK(!bl::On() && Shown() == (bl::Box{0, 0, 800, 600}));

    // A screen that Windows enlarges, on a Windows that can not leave that: a clear no, and all as before.
    g_screen = {{0, 0, 1920, 1080}, 1.25};
    g_canBeAware = false;
    MakeGameWindow(true);
    const RECT place = Place();
    bl::Want(true);
    Ticks(5);
    CHECK(!bl::On() && !bl::Why().empty() && Same(Place(), place) && Shown() == (bl::Box{0, 0, 800, 600}));
    puts(bl::Why().c_str());
    g_canBeAware = true;
    bl::Want(true);
    Ticks(1);
    CHECK(bl::On() && bl::Why().empty());
    bl::Leave();
    fputs(bl::News().c_str(), stdout);
}
} // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (argc > 1 && !GetEnvironmentVariableW(L"PVP_TEST_CHILD", nullptr, 0)) return RunWithReservedImage();
    if (argc < 2) { puts("skipped: no memory image given"); return 0; }
    const std::vector<char> image = ReadAll(argv[1]);
    if (image.size() < kImageSize || !VirtualAlloc(reinterpret_cast<void*>(kImageBase), kImageSize, MEM_COMMIT, PAGE_EXECUTE_READWRITE)) return 2;
    memcpy(reinterpret_cast<void*>(kImageBase), image.data(), kImageSize);
    std::string error;
    CHECK(bl::Known(error));
    *reinterpret_cast<uint8_t*>(bl::kDrawAll) ^= 1;
    CHECK(!bl::Known(error) && !error.empty());
    *reinterpret_cast<uint8_t*>(bl::kDrawAll) ^= 1;

    Redirect(bl::kSwitchMode, reinterpret_cast<void*>(&SwitchModeFake));
    bl::Fill = NoteFill;
    bl::ScreenInfo = Info;
    bl::RealWidth = Real;
    bl::Context = SetContextFake;
    static void* table[0x100 / 4];
    table[0x44 / 4] = reinterpret_cast<void*>(&Dirty);
    At<void*>(g_manager.data(), 0) = table;
    g_list[0] = g_list[1] = g_list;                 // no widgets
    At<void*>(g_manager.data(), 8) = g_list;
    InitializeCriticalSection(&At<CRITICAL_SECTION>(g_dd.data(), 0x3C));
    *reinterpret_cast<void**>(bl::kAppPtr) = g_app.data();
    At<void*>(g_app.data(), 0x36C) = g_dd.data();
    At<void*>(g_app.data(), 0x320) = g_manager.data();
    g_app[0x4FB] = g_dd[0xCDC] = g_dd[0x38] = 1;
    At<int>(g_dd.data(), 0x7C) = 800; At<int>(g_dd.data(), 0x80) = 600;
    At<bl::Box>(g_app.data(), 0x5DC) = {0, 0, 800, 600};
    CHECK(bl::Fit(0, 5) == bl::Box() && bl::Fit(4, 3) == (bl::Box{0, 0, 4, 3}));
    TestScreens();
    TestChanges();
    if (Window()) DestroyWindow(Window());
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
