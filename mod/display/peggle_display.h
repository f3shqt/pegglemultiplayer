// Optional interface of PeggleDisplay.dll, for other mods in the same process.
//
// Do not link against it: look it up at run time, because the player may not
// have the display mod.
//   HMODULE m = GetModuleHandleW(L"PeggleDisplay.dll");
//   auto getLayout = (PeggleDisplay_GetLayoutFn)GetProcAddress(m, "PeggleDisplay_GetLayout");
//   auto setPanel  = (PeggleDisplay_SetPanelFn)GetProcAddress(m, "PeggleDisplay_SetPanel");
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PeggleDisplayLayout {
    uint32_t size;                  // set to sizeof(PeggleDisplayLayout) before the call
    int32_t clientW, clientH;       // the whole window
    int32_t gameX, gameY;           // where the 800x600 picture is drawn in it
    int32_t gameW, gameH;
} PeggleDisplayLayout;

// Returns 1 and fills `out` while the borderless view is on, else 0.
// The side bars are gameX pixels wide each; that is 0 on a 4:3 monitor, so
// always keep a way to draw inside the game picture.
typedef int(__cdecl* PeggleDisplay_GetLayoutFn)(PeggleDisplayLayout* out);

// Shows a picture in a side bar. side: 0 left, 1 right. Pixels are 0x00RRGGBB,
// top row first, `strideBytes` apart, and are copied before the call returns.
// It is centered in the bar, and shrunk to fit if it is larger. pixels = null
// removes it. Can be called from any thread. Returns 1 on success.
// Call it when the picture changes, not every frame.
typedef int(__cdecl* PeggleDisplay_SetPanelFn)(int side, int width, int height,
                                               const uint32_t* pixels, int strideBytes);

#ifdef __cplusplus
}
#endif
