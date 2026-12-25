// Stands in for PegglePvP.dll: its own MinHook copy, a hook on the frame
// function (0x42D2D0) and a subclass of the game window that uses F8.
#include <windows.h>
#include "MinHook.h"

using Frame = void(__fastcall*)(void*, void*);
static Frame oFrame;
static WNDPROC gOld;
static HWND gWindow;
extern "C" {
__declspec(dllexport) volatile LONG frames = 0, messages = 0, f8 = 0, f11 = 0;
}

static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    InterlockedIncrement(&messages);
    if (m == WM_KEYDOWN && w == VK_F8) { InterlockedIncrement(&f8); return 0; }
    if (m == WM_KEYDOWN && w == VK_F11) InterlockedIncrement(&f11);
    return CallWindowProcW(gOld, h, m, w, l);
}

static void __fastcall hkFrame(void* app, void*) {
    InterlockedIncrement(&frames);
    const HWND h = *reinterpret_cast<HWND*>(static_cast<char*>(app) + 0x350);
    if (h && h != gWindow) {
        gWindow = h;
        gOld = reinterpret_cast<WNDPROC>(SetWindowLongPtrA(h, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Proc)));
    }
    oFrame(app, nullptr);
}

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, void*) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    return MH_Initialize() == MH_OK &&
           MH_CreateHook(reinterpret_cast<void*>(0x42D2D0), reinterpret_cast<void*>(&hkFrame), reinterpret_cast<void**>(&oFrame)) == MH_OK &&
           MH_EnableHook(MH_ALL_HOOKS) == MH_OK;
}
