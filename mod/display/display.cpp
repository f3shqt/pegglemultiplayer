// PeggleDisplay.dll: borderless, scaled-up view for Peggle Deluxe 1.01.
//
// The game keeps drawing its normal 800x600 picture. This module makes the
// window borderless and fills the monitor, tells the game's own mouse mapping
// where the picture is, and scales the finished frame. If Direct3D 11 is not
// usable, the game's own DirectDraw scaling is used instead.
//
// Addresses and offsets: see README.md in this folder. All hooks run on the
// game's main thread. Nothing is ever unhooked; the DLL stays loaded.
#include <windows.h>
#include <ddraw.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include "MinHook.h"
#include "layout.h"
#include "peggle_display.h"
#include "presenter.h"

static_assert(sizeof(void*) == 4, "Peggle is a 32-bit game.");
using namespace display;

namespace {

// ------------------------------------------------------------------ the game
struct Signature { DWORD address; BYTE bytes[12]; };
const Signature kSignatures[] = {
    {0x004DED10, {0x55,0x8B,0xEC,0x6A,0xFF,0x68,0x18,0x72,0x5C,0x00,0x64,0xA1}}, // DDInterface::Redraw
    {0x0052B360, {0x53,0x56,0x8B,0xF1,0x8B,0x06,0x8B,0x90,0xC8,0x00,0x00,0x00}}, // SexyAppBase::InitDDInterface
    {0x00534490, {0x55,0x8B,0xEC,0x81,0xEC,0x7C,0x01,0x00,0x00,0xA1,0xFC,0xE6}}, // window procedure
    {0x004DCAD0, {0x56,0x8B,0xF1,0x80,0x7E,0x3C,0x00,0x74,0x1D,0x8B,0x46,0x20}}, // D3DInterface::Flush
    {0x0053E5A0, {0x55,0x8B,0xEC,0x8B,0x45,0x08,0x8B,0x10,0x56,0x8B,0x70,0x08}}, // WidgetManager::Resize
    {0x00541F50, {0x53,0x56,0x8B,0xF1,0x8B,0x06,0x8B,0x50,0x44,0x57,0xFF,0xD2}}, // WidgetManager::MarkAllDirty
    {0x0053E3F0, {0x55,0x8B,0xEC,0x56,0x8B,0xB1,0xD4,0x00,0x00,0x00,0x85,0xF6}}, // WidgetManager::RemapMouse
    {0x004EAFD0, {0x55,0x8B,0xEC,0x6A,0xFF,0x68,0x29,0x7E,0x5C,0x00,0x64,0xA1}}, // DDInterface::Init
};

constexpr DWORD kAppPointer = 0x00687394, kD3DError = 0x0064A58C;
enum App : DWORD { kAppWidgetManager = 0x320, kAppWindowed = 0x344, kAppHwnd = 0x350, kAppDD = 0x36C, kAppScreenRect = 0x5DC };
enum DD : DWORD {
    kDdD3D = 0x30, kDdIs3D = 0x38, kDdLock = 0x3C, kDdInRedraw = 0x54, kDdExtraSurface = 0x64, kDdDrawSurface = 0x68,
    kDdUseFullRect = 0x9C, kDdWindowW = 0xA0, kDdWindowH = 0xA4, kDdPicture = 0xB0, // x, y, w, h
    kDdReady = 0xCDC, kDdHwnd = 0xCE0, kDdWindowed = 0xCE4, kDdUseExtra = 0xCFC, kDdCursorImage = 0xD1C
};

template <class T> T& At(void* base, DWORD offset) { return *reinterpret_cast<T*>(static_cast<char*>(base) + offset); }
template <class R, class... A> R Call(DWORD fn, void* self, A... a) {
    return reinterpret_cast<R(__thiscall*)(void*, A...)>(fn)(self, a...);
}
void* GameApp() { return *reinterpret_cast<void**>(kAppPointer); }

using RedrawFn = bool(__fastcall*)(void* dd, void* edx, const int* clip);
using InitFn = int(__fastcall*)(void* app, void* edx);
RedrawFn oRedraw;
InitFn oInitDD;
WNDPROC oWndProc;

// ------------------------------------------------------------------ state
struct Config { bool startBorderless = true, sharp = false, useDirect3D = true, keepRunning = true; };

HMODULE gSelf;
std::wstring gFolder;
Config gConfig;
UINT gApplyMessage;
enum Apply : WPARAM { kStart = 1, kToggle = 2, kRelayout = 3 };

bool gWant = false;             // the player wants borderless
HWND gOn = nullptr;             // window that is borderless now
HMONITOR gMonitor = nullptr;
LONG gOldStyle = 0, gOldExStyle = 0;
RECT gOldRect{};
bool gOldUseFullRect = false;
int gClientW = 0, gClientH = 0;
Box gGame;

Presenter gPresenter;
bool gD3DFailed = false;        // use the game's own scaling from now on
int gD3DRetries = 0;
double gCopyMs = 0;
int gCopyFrames = 0;

std::mutex gShared;             // guards the two below, used by other threads
Panel gPanels[2];
PeggleDisplayLayout gPublic{};  // size 0 = borderless is off

void Log(const char* format, ...) {
    static std::mutex m;
    std::lock_guard<std::mutex> lock(m);
    FILE* f = nullptr;
    if (_wfopen_s(&f, (gFolder + L"PeggleDisplay.log").c_str(), L"a") != 0 || !f) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(f, "%02d:%02d:%02d ", t.wHour, t.wMinute, t.wSecond);
    va_list args;
    va_start(args, format);
    vfprintf(f, format, args);
    va_end(args);
    fputc('\n', f);
    fclose(f);
}

const char kDefaultIni[] =
    "; Settings for PeggleDisplay.dll. Press F11 twice in the game to reload them.\r\n"
    "[Display]\r\n"
    "; 1 = go borderless as soon as the mod loads, 0 = wait for F11\r\n"
    "StartBorderless=1\r\n"
    "; smooth = soft, like a TV. sharp = crisp pixels\r\n"
    "Filter=smooth\r\n"
    "; auto = Direct3D 11. game = the game's own scaling (Filter is ignored)\r\n"
    "Renderer=auto\r\n"
    "; 1 = the game and its sound carry on when you click away, 0 = it pauses as usual\r\n"
    "KeepRunning=1\r\n";

void LoadConfig() {
    const std::wstring ini = gFolder + L"PeggleDisplay.ini";
    if (GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES) {
        FILE* f = nullptr;
        if (_wfopen_s(&f, ini.c_str(), L"wb") == 0 && f) {
            fwrite(kDefaultIni, 1, sizeof(kDefaultIni) - 1, f);
            fclose(f);
        }
    }
    wchar_t text[32];
    const Config defaults;
    gConfig.startBorderless = GetPrivateProfileIntW(L"Display", L"StartBorderless", defaults.startBorderless, ini.c_str()) != 0;
    gConfig.keepRunning = GetPrivateProfileIntW(L"Display", L"KeepRunning", defaults.keepRunning, ini.c_str()) != 0;
    GetPrivateProfileStringW(L"Display", L"Filter", L"smooth", text, 32, ini.c_str());
    gConfig.sharp = _wcsicmp(text, L"sharp") == 0;
    GetPrivateProfileStringW(L"Display", L"Renderer", L"auto", text, 32, ini.c_str());
    gConfig.useDirect3D = _wcsicmp(text, L"game") != 0;
}

// ------------------------------------------------------------------ geometry
// Tells the game where its picture is. The game does the same from its own
// fullscreen setup, so mouse clicks go through its normal mapping.
void SetGameRects(void* app, int windowW, int windowH, const Box& picture, bool useFullRect) {
    void* dd = At<void*>(app, kAppDD);
    void* wm = At<void*>(app, kAppWidgetManager);
    if (!dd || !wm) return;
    auto* lock = &At<CRITICAL_SECTION>(dd, kDdLock);
    EnterCriticalSection(lock);
    At<bool>(dd, kDdUseFullRect) = useFullRect;
    At<int>(dd, kDdWindowW) = windowW;  // also used to tell whether the mouse is over the window
    At<int>(dd, kDdWindowH) = windowH;
    At<Box>(dd, kDdPicture) = picture;
    LeaveCriticalSection(lock);
    Call<void>(0x0053E5A0, wm, static_cast<const void*>(&At<Box>(app, kAppScreenRect)),
               static_cast<const void*>(&At<Box>(dd, kDdPicture)));
}

void Publish() {
    std::lock_guard<std::mutex> lock(gShared);
    if (gOn) gPublic = {sizeof(gPublic), gClientW, gClientH, gGame.x, gGame.y, gGame.w, gGame.h};
    else gPublic = {};
}

void Refresh(void* app, HWND window) {
    if (void* wm = At<void*>(app, kAppWidgetManager)) Call<void>(0x00541F50, wm);
    InvalidateRect(window, nullptr, TRUE);
}

void ResetRenderer() {
    gPresenter.Close();
    gD3DFailed = !gConfig.useDirect3D;
    gD3DRetries = 0;
    gCopyMs = 0;
    gCopyFrames = 0;
}

void Enter(void* app, HWND window) {
    if (!At<bool>(app, kAppWindowed) || !At<void*>(app, kAppDD)) return; // exclusive fullscreen: leave it alone
    if (IsIconic(window)) return;                                        // retried when it is restored
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    const HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    if (!GetMonitorInfoW(monitor, &info)) return;
    const RECT& m = info.rcMonitor;

    if (gOn != window) {
        gOldStyle = GetWindowLongA(window, GWL_STYLE);
        gOldExStyle = GetWindowLongA(window, GWL_EXSTYLE);
        GetWindowRect(window, &gOldRect);
        gOldUseFullRect = At<bool>(At<void*>(app, kAppDD), kDdUseFullRect);
        gOn = window; // from here on our window procedure hides the move from the game
        SetWindowLongA(window, GWL_STYLE, gOldStyle & ~(WS_CAPTION | WS_THICKFRAME));
        SetWindowLongA(window, GWL_EXSTYLE, gOldExStyle & ~(WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_DLGMODALFRAME));
    }
    gMonitor = monitor;
    SetWindowPos(window, nullptr, m.left, m.top, m.right - m.left, m.bottom - m.top,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    RECT client{};
    GetClientRect(window, &client);
    const bool resized = client.right != gClientW || client.bottom != gClientH;
    gClientW = client.right;
    gClientH = client.bottom;
    gGame = GameBox(gClientW, gClientH);
    if (resized || !gPresenter.IsOpen()) ResetRenderer();
    SetGameRects(app, gClientW, gClientH, gGame, true);
    Publish();
    Refresh(app, window);
    Log("borderless: window %dx%d, picture %dx%d at %d,%d", gClientW, gClientH, gGame.w, gGame.h, gGame.x, gGame.y);
}

void Leave(void* app, HWND window) {
    if (gOn != window) return;
    gPresenter.Close();
    SetWindowLongA(window, GWL_STYLE, (gOldStyle & ~WS_VISIBLE) | (GetWindowLongA(window, GWL_STYLE) & WS_VISIBLE));
    SetWindowLongA(window, GWL_EXSTYLE, gOldExStyle);
    SetWindowPos(window, nullptr, gOldRect.left, gOldRect.top, gOldRect.right - gOldRect.left, gOldRect.bottom - gOldRect.top,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    gOn = nullptr;
    gClientW = gClientH = 0;
    SetGameRects(app, kGameW, kGameH, {0, 0, kGameW, kGameH}, gOldUseFullRect);
    Publish();
    Refresh(app, window);
    Log("normal window");
}

void Forget() { // the window is going away
    gPresenter.Close();
    gOn = nullptr;
    gClientW = gClientH = 0;
    Publish();
}

// ------------------------------------------------------------------ drawing
enum class Result { Shown, UseGame };

Result DrawWithD3D(void* dd) {
    if (!gPresenter.IsOpen()) {
        const HRESULT hr = gPresenter.Open(gOn, gClientW, gClientH);
        if (FAILED(hr)) {
            Log("Direct3D 11 not available (0x%08lX); using the game's scaling", hr);
            gD3DFailed = true;
            return Result::UseGame;
        }
        Log("Direct3D 11 ready, filter %s", gConfig.sharp ? "sharp" : "smooth");
    }

    HRESULT hr = E_FAIL;
    bool copied = false, wrongFormat = false;
    auto* lock = &At<CRITICAL_SECTION>(dd, kDdLock);
    EnterCriticalSection(lock);
    // The same steps the game takes before it copies the frame to the screen.
    // Anything unusual goes back to the game, which handles lost devices.
    const auto d3dBroken = [&] { return At<bool>(dd, kDdIs3D) && *reinterpret_cast<int*>(kD3DError) != 0; };
    if (At<bool>(dd, kDdReady) && !d3dBroken()) {
        if (At<bool>(dd, kDdIs3D)) Call<void>(0x004DCAD0, At<void*>(dd, kDdD3D));
        auto* surface = At<IDirectDrawSurface*>(dd, At<bool>(dd, kDdUseExtra) ? kDdExtraSurface : kDdDrawSurface);
        DDSURFACEDESC desc{};
        desc.dwSize = sizeof(desc);
        LARGE_INTEGER t0, t1, frequency;
        QueryPerformanceCounter(&t0);
        if (surface && !d3dBroken() && surface->Lock(nullptr, &desc, DDLOCK_WAIT | DDLOCK_READONLY, nullptr) == DD_OK) {
            if (desc.ddpfPixelFormat.dwRGBBitCount == 32 && desc.dwWidth >= kGameW && desc.dwHeight >= kGameH) {
                hr = gPresenter.Upload(desc.lpSurface, desc.lPitch, kGameW, kGameH);
                copied = true;
            } else {
                wrongFormat = true;
            }
            surface->Unlock(nullptr);
        }
        QueryPerformanceCounter(&t1);
        QueryPerformanceFrequency(&frequency);
        gCopyMs += 1000.0 * static_cast<double>(t1.QuadPart - t0.QuadPart) / static_cast<double>(frequency.QuadPart);
        ++gCopyFrames;
    }
    LeaveCriticalSection(lock);

    if (wrongFormat) {
        Log("the desktop is not in 32-bit color; using the game's scaling");
        gD3DFailed = true;
        gPresenter.Close();
        return Result::UseGame;
    }
    if (!copied) return Result::UseGame;

    if (SUCCEEDED(hr)) {
        std::lock_guard<std::mutex> guard(gShared);
        for (int side = 0; side < 2 && SUCCEEDED(hr); ++side) hr = gPresenter.SetPanel(side, gPanels[side]);
    }
    if (SUCCEEDED(hr)) hr = gPresenter.Draw(gGame, gConfig.sharp);
    if (SUCCEEDED(hr)) hr = gPresenter.Show();
    if (FAILED(hr)) { // for example a graphics driver restart
        Log("Direct3D 11 failed (0x%08lX), attempt %d", hr, gD3DRetries + 1);
        gPresenter.Close();
        if (++gD3DRetries >= 3) gD3DFailed = true;
        return Result::UseGame;
    }

    if (gCopyFrames == 200) {
        const double average = gCopyMs / gCopyFrames;
        Log("copying a frame takes %.2f ms", average);
        if (average > 5.0) {
            Log("that is too slow; using the game's scaling");
            gD3DFailed = true;
            gPresenter.Close();
        }
    }
    return Result::Shown;
}

// Bars and panels for the game's own scaling, which only covers the picture.
void PaintBars(HDC dc) {
    std::lock_guard<std::mutex> guard(gShared);
    for (int side = 0; side < 2; ++side) {
        const Box bar = SideBar(gClientW, gClientH, gGame, side);
        const Panel& p = gPanels[side];
        const Box b = p.pixels.empty() ? Box{} : PanelBox(bar, p.w, p.h);
        const int saved = SaveDC(dc);
        if (b.w > 0) ExcludeClipRect(dc, b.x, b.y, b.x + b.w, b.y + b.h); // no flicker under the panel
        const RECT r{bar.x, bar.y, bar.x + bar.w, bar.y + bar.h};
        FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        RestoreDC(dc, saved);
        if (b.w > 0) {
            BITMAPINFO bi{};
            bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
            bi.bmiHeader.biWidth = p.w;
            bi.bmiHeader.biHeight = -p.h;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            SetStretchBltMode(dc, HALFTONE);
            StretchDIBits(dc, b.x, b.y, b.w, b.h, 0, 0, p.w, p.h, p.pixels.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
        }
    }
    const RECT top{gGame.x, 0, gGame.x + gGame.w, gGame.y};
    const RECT bottom{gGame.x, gGame.y + gGame.h, gGame.x + gGame.w, gClientH};
    FillRect(dc, &top, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
    FillRect(dc, &bottom, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
}

bool __fastcall hkRedraw(void* dd, void*, const int* clip) {
    if (!gOn || At<HWND>(dd, kDdHwnd) != gOn || !At<bool>(dd, kDdWindowed)) return oRedraw(dd, nullptr, clip);
    // A cursor drawn by the game itself (unused in 1.01) only works in its own path.
    if (!gD3DFailed && !At<void*>(dd, kDdCursorImage) && DrawWithD3D(dd) == Result::Shown) return true;
    const bool ok = oRedraw(dd, nullptr, nullptr);
    if (ok) {
        if (HDC dc = GetDC(gOn)) {
            PaintBars(dc);
            ReleaseDC(gOn, dc);
        }
    }
    return ok;
}

// ------------------------------------------------------------------ window
int __fastcall hkInitDD(void* app, void*) {
    const int result = oInitDD(app, nullptr);
    const HWND window = At<HWND>(app, kAppHwnd);
    if (result != 0 || !window || !At<bool>(app, kAppWindowed)) return result;
    if (gOn == window) SetGameRects(app, gClientW, gClientH, gGame, true); // the game reset them
    else if (gWant) PostMessageA(window, gApplyMessage, kStart, 0);        // a new window
    return result;
}

LRESULT CALLBACK hkWndProc(HWND window, UINT message, WPARAM w, LPARAM l) {
    void* app = GameApp();
    if (app && At<HWND>(app, kAppHwnd) == window) {
        if (message == gApplyMessage) {
            if (w == kToggle) {
                gWant = gOn != window;
                if (gWant) LoadConfig();
            }
            if (w == kStart) gWant = true;
            if (gWant && (w != kRelayout || gOn == window)) Enter(app, window);
            else if (!gWant) Leave(app, window);
            return 0;
        }
        if ((message == WM_KEYDOWN || message == WM_KEYUP) && w == VK_F11 && At<bool>(app, kAppWindowed)) {
            if (message == WM_KEYDOWN && !(l & 0x40000000)) PostMessageA(window, gApplyMessage, kToggle, 0);
            return 0;
        }
        if (message == WM_SIZE && w != SIZE_MINIMIZED && gWant && gOn != window)
            PostMessageA(window, gApplyMessage, kStart, 0); // was minimized when we tried
    }
    if (gOn && window == gOn) {
        switch (message) {
        case WM_ACTIVATEAPP:
            if (!w && gConfig.keepRunning) {
                // The game must not see this, or it pauses. It also misses the
                // release of Alt and Ctrl, so send those.
                CallWindowProcA(oWndProc, window, WM_KEYUP, VK_MENU, static_cast<LPARAM>(0xC0380001));
                CallWindowProcA(oWndProc, window, WM_KEYUP, VK_CONTROL, static_cast<LPARAM>(0xC01D0001));
                return DefWindowProcA(window, message, w, l);
            }
            break;
        case WM_MOVE: // the game would save this as its window position
            if (MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST) != gMonitor)
                PostMessageA(window, gApplyMessage, kRelayout, 0);
            return DefWindowProcA(window, message, w, l);
        case WM_DISPLAYCHANGE:
            PostMessageA(window, gApplyMessage, kRelayout, 0);
            break;
        case WM_ERASEBKGND:
            if (!gPresenter.IsOpen()) PaintBars(reinterpret_cast<HDC>(w));
            return 1;
        case WM_DESTROY:
            Forget();
            break;
        }
    }
    return CallWindowProcA(oWndProc, window, message, w, l);
}

// ------------------------------------------------------------------ start-up
bool SignaturesMatch() {
    for (const auto& s : kSignatures) {
        MEMORY_BASIC_INFORMATION info{};
        const void* p = reinterpret_cast<const void*>(s.address);
        if (!VirtualQuery(p, &info, sizeof(info)) || info.State != MEM_COMMIT || (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) ||
            memcmp(p, s.bytes, sizeof(s.bytes)) != 0) {
            Log("unexpected code at 0x%08lX", s.address);
            return false;
        }
    }
    return true;
}

bool Start() {
    LoadConfig();
    if (!SignaturesMatch()) {
        Log("this is not the supported Peggle Deluxe 1.01, or another mod changed the same code. Nothing was hooked.");
        return false;
    }
    gApplyMessage = RegisterWindowMessageA("PeggleDisplay.Apply");
    gWant = gConfig.startBorderless;
    if (!gApplyMessage || MH_Initialize() != MH_OK) return false;
    const auto at = [](DWORD a) { return reinterpret_cast<void*>(a); };
    if (MH_CreateHook(at(0x004DED10), reinterpret_cast<void*>(&hkRedraw), reinterpret_cast<void**>(&oRedraw)) != MH_OK ||
        MH_CreateHook(at(0x0052B360), reinterpret_cast<void*>(&hkInitDD), reinterpret_cast<void**>(&oInitDD)) != MH_OK ||
        MH_CreateHook(at(0x00534490), reinterpret_cast<void*>(&hkWndProc), reinterpret_cast<void**>(&oWndProc)) != MH_OK ||
        MH_EnableHook(MH_ALL_HOOKS) != MH_OK) {
        Log("could not hook the game; turned off");
        gWant = false;
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
        return false;
    }
    Log("loaded");
    // If the window does not exist yet, hkInitDD does this when it does.
    void* app = GameApp();
    const HWND window = app ? At<HWND>(app, kAppHwnd) : nullptr;
    if (window && gWant) PostMessageA(window, gApplyMessage, kStart, 0);
    return true;
}

DWORD WINAPI Main(void*) {
    HMODULE pinned;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                       reinterpret_cast<LPCWSTR>(&Main), &pinned);
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(gSelf, path.data(), static_cast<DWORD>(path.size())));
    gFolder = path.substr(0, path.find_last_of(L"\\/") + 1);
    DeleteFileW((gFolder + L"PeggleDisplay.log").c_str());
    const bool ok = Start();
    // Same handshake as PegglePvP.dll, so one launcher can load both.
    const std::wstring name = L"Local\\PeggleDisplay-" + std::to_wstring(GetCurrentProcessId()) + (ok ? L"-ready" : L"-failed");
    if (HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, name.c_str())) {
        SetEvent(e);
        CloseHandle(e);
    }
    return 0;
}

} // namespace

extern "C" __declspec(dllexport) int __cdecl PeggleDisplay_GetLayout(PeggleDisplayLayout* out) {
    if (!out || out->size != sizeof(PeggleDisplayLayout)) return 0;
    std::lock_guard<std::mutex> lock(gShared);
    if (!gPublic.size) return 0;
    *out = gPublic;
    return 1;
}

extern "C" __declspec(dllexport) int __cdecl PeggleDisplay_SetPanel(int side, int width, int height,
                                                                    const uint32_t* pixels, int strideBytes) {
    if (side < 0 || side > 1) return 0;
    if (pixels && (width <= 0 || height <= 0 || width > 2048 || height > 4096 || strideBytes < width * 4)) return 0;
    std::lock_guard<std::mutex> lock(gShared);
    Panel& p = gPanels[side];
    p.pixels.clear();
    p.w = pixels ? width : 0;
    p.h = pixels ? height : 0;
    if (pixels) {
        p.pixels.resize(static_cast<size_t>(width) * height);
        for (int y = 0; y < height; ++y)
            memcpy(&p.pixels[static_cast<size_t>(y) * width],
                   reinterpret_cast<const char*>(pixels) + static_cast<size_t>(y) * strideBytes, static_cast<size_t>(width) * 4);
    }
    ++p.version;
    return 1;
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        gSelf = self;
        DisableThreadLibraryCalls(self);
        if (HANDLE thread = CreateThread(nullptr, 0, Main, nullptr, 0, nullptr)) CloseHandle(thread);
    }
    return TRUE;
}
