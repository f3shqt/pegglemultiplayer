// Tests for the layout, the mouse mapping and the scaler.
//   unit_test.exe [memory image of the game]   the image adds a run of the
//   game's own RemapMouse code, copied out of it, against the same numbers.
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include "layout.h"
#include "presenter.h"
using namespace display;

static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

// WidgetManager::RemapMouse, 0x53E3F0.
static POINT Remap(const Box& picture, int x, int y) {
    return {(x - picture.x) * kGameW / picture.w, (y - picture.y) * kGameH / picture.h};
}

static void TestLayout() {
    struct { int w, h; Box want; } cases[] = {
        {1920, 1080, {240, 0, 1440, 1080}}, {2560, 1440, {320, 0, 1920, 1440}}, {3840, 2160, {480, 0, 2880, 2160}},
        {1366, 768, {171, 0, 1024, 768}},   {1280, 1024, {0, 32, 1280, 960}},   {1920, 1200, {160, 0, 1600, 1200}},
        {3440, 1440, {760, 0, 1920, 1440}}, {1080, 1920, {0, 555, 1080, 810}},  {800, 600, {0, 0, 800, 600}},
        {1536, 864, {192, 0, 1152, 864}},   // 1920x1080 at 125% for a program that is not DPI aware
    };
    for (const auto& c : cases) {
        const Box b = GameBox(c.w, c.h);
        CHECK(b == c.want);
        const Box l = SideBar(c.w, c.h, b, 0), r = SideBar(c.w, c.h, b, 1);
        CHECK(l.w + b.w + r.w == c.w);
        CHECK(abs(l.w - r.w) <= 1);
    }
    CHECK(GameBox(0, 0).w == 0);
    const Box bar = SideBar(1920, 1080, GameBox(1920, 1080), 1);
    CHECK((bar == Box{1680, 0, 240, 1080}));
    CHECK((PanelBox(bar, 156, 194) == Box{1722, 443, 156, 194}));
    CHECK((PanelBox(bar, 480, 600) == Box{1680, 390, 240, 300}));
    CHECK(PanelBox({0, 0, 0, 1080}, 10, 10).w == 0);
}

static void TestMouse(const char* image) {
    using Fn = void(__fastcall*)(void*, void*, int*, int*);
    Fn real = nullptr;
    if (image) {
        FILE* f = nullptr;
        if (fopen_s(&f, image, "rb") == 0 && f) {
            void* code = VirtualAlloc(nullptr, 0x5C, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
            fseek(f, 0x53E3F0 - 0x400000, SEEK_SET);
            if (code && fread(code, 1, 0x5C, f) == 0x5C) real = reinterpret_cast<Fn>(code);
            fclose(f);
        }
        CHECK(real != nullptr);
    }
    const int sizes[][2] = {{1920, 1080}, {2560, 1440}, {3840, 2160}, {1366, 768}, {1280, 1024}, {3440, 1440}, {1536, 864}, {1080, 1920}};
    for (const auto& s : sizes) {
        const Box b = GameBox(s[0], s[1]);
        std::vector<char> wm(0x200);
        int* dest = reinterpret_cast<int*>(&wm[0xBC]);
        const int rects[8] = {0, 0, kGameW, kGameH, b.x, b.y, b.w, b.h};
        memcpy(dest, rects, sizeof(rects));
        bool same = true, exact = true, barsOutside = true;
        for (int i = 0; i < s[0]; ++i) {
            const POINT p = Remap(b, i, b.y);
            if (real) { int x = i, y = b.y; real(wm.data(), nullptr, &x, &y); same &= x == p.x && y == p.y; }
            // Position, rounded down, without drift across the picture.
            const bool inside = i >= b.x && i < b.x + b.w;
            if (inside) exact &= p.x == static_cast<int>(std::floor((i - b.x) * 800.0 / b.w));
            else if (i < b.x) barsOutside &= p.x <= 0;
            else barsOutside &= p.x >= kGameW;
        }
        CHECK(same); CHECK(exact); CHECK(barsOutside);
        // The game rounds down from the left edge of a screen pixel, the picture
        // is sampled at its center: never more than one game pixel apart.
        bool close = true;
        for (int i = b.x; i < b.x + b.w; ++i) {
            const int shown = static_cast<int>((i - b.x + 0.5) * kGameW / b.w), reported = Remap(b, i, b.y).x;
            close &= shown - reported >= 0 && shown - reported <= 1;
        }
        CHECK(close);
        // All four corners are reachable, and every game pixel can be hit.
        CHECK(Remap(b, b.x, b.y).x == 0 && Remap(b, b.x, b.y).y == 0);
        const POINT end = Remap(b, b.x + b.w - 1, b.y + b.h - 1);
        CHECK(end.x == kGameW - 1 && end.y == kGameH - 1);
        std::vector<char> hit(kGameW);
        for (int i = b.x; i < b.x + b.w; ++i) hit[Remap(b, i, 0).x] = 1;
        bool all = true;
        for (char h : hit) all &= h != 0;
        CHECK(all);
    }
    printf("mouse mapping checked against %s\n", real ? "the game's own code" : "a copy of its formula only");
}

static uint32_t Mix(uint32_t a, uint32_t b) { return static_cast<uint32_t>(abs(int(a & 255) - int(b & 255))); }

static void SaveBmp(const char* name, const std::vector<uint32_t>& p, int w, int h) {
    BITMAPFILEHEADER fh{}; BITMAPINFOHEADER ih{};
    ih.biSize = sizeof(ih); ih.biWidth = w; ih.biHeight = -h; ih.biPlanes = 1; ih.biBitCount = 32;
    fh.bfType = 0x4D42; fh.bfOffBits = sizeof(fh) + sizeof(ih); fh.bfSize = fh.bfOffBits + w * h * 4;
    FILE* f = nullptr;
    if (fopen_s(&f, name, "wb") == 0 && f) { fwrite(&fh, sizeof(fh), 1, f); fwrite(&ih, sizeof(ih), 1, f); fwrite(p.data(), 4, p.size(), f); fclose(f); }
}

static void TestScaler() {
    const int W = 1920, H = 1080;
    // Never shown, so nothing appears on the screen.
    HWND window = CreateWindowExW(WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP, 0, 0, W, H, nullptr, nullptr, nullptr, nullptr);
    CHECK(window != nullptr);
    std::vector<uint32_t> src(kGameW * kGameH);
    for (int y = 0; y < kGameH; ++y)
        for (int x = 0; x < kGameW; ++x)
            src[y * kGameW + x] = x < 400 ? (((x / 8 + y / 8) & 1) ? 0xFFFFFF : 0x202020)
                                          : (uint32_t(x * 255 / 799) << 16 | uint32_t(y * 255 / 599) << 8 | ((x ^ y) & 1 ? 255 : 0));
    src[0] = 0xFF0000; src[kGameW - 1] = 0x00FF00; src[(kGameH - 1) * kGameW] = 0x0000FF;
    Panel panel;
    panel.w = 156; panel.h = 194; panel.version = 1; panel.pixels.assign(156 * 194, 0x3366CC);
    const Box g = GameBox(W, H);
    for (int sharp = 0; sharp < 2; ++sharp) {
        Presenter p;
        const HRESULT hr = p.Open(window, W, H);
        if (FAILED(hr)) { printf("SKIPPED scaler: Direct3D 11 0x%08lX\n", hr); ++failures; break; }
        CHECK(SUCCEEDED(p.Upload(src.data(), kGameW * 4, kGameW, kGameH)));
        CHECK(SUCCEEDED(p.SetPanel(1, panel)));
        CHECK(SUCCEEDED(p.Draw(g, sharp != 0)));
        std::vector<uint32_t> out;
        CHECK(SUCCEEDED(p.Capture(out)));
        CHECK(SUCCEEDED(p.Show()));
        if (out.size() != size_t(W) * H) { CHECK(!"capture"); break; }
        const auto at = [&](int x, int y) { return out[size_t(y) * W + x] & 0xFFFFFF; };
        CHECK(at(0, 0) == 0 && at(239, 540) == 0 && at(1680, 10) == 0 && at(1919, 1079) == 0); // bars
        CHECK(at(240, 0) == 0xFF0000);              // corners are not cut off or shifted
        CHECK(at(1679, 0) == 0x00FF00);
        CHECK(at(240, 1079) == 0x0000FF);
        CHECK(at(1800, 540) == 0x3366CC && at(1722, 443) == 0x3366CC && at(1721, 443) == 0); // panel
        // Each screen pixel shows the game pixel under its center, blended at
        // most half with a neighbor.
        int wrong = 0, blended = 0;
        for (int y = 100; y < 900; y += 3)
            for (int x = g.x + 20; x < g.x + 700; ++x) {
                const int gx = static_cast<int>((x - g.x + 0.5) * kGameW / g.w), gy = static_cast<int>((y - g.y + 0.5) * kGameH / g.h);
                const uint32_t d = Mix(at(x, y), src[gy * kGameW + gx]);
                if (d > 130) ++wrong;
                if (d > 4) ++blended;
            }
        printf("%s: %d blended, %d wrong of %d\n", sharp ? "sharp " : "smooth", blended, wrong, 267 * 680);
        CHECK(wrong == 0);
        SaveBmp(sharp ? "scaled_sharp.bmp" : "scaled_smooth.bmp", out, W, H);
        LARGE_INTEGER a, b, f; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
        for (int i = 0; i < 200; ++i) { p.Upload(src.data(), kGameW * 4, kGameW, kGameH); p.Draw(g, sharp != 0); p.Show(); }
        QueryPerformanceCounter(&b);
        printf("  %.2f ms a frame\n", 1000.0 * double(b.QuadPart - a.QuadPart) / double(f.QuadPart) / 200);
    }
    DestroyWindow(window);
}

int main(int argc, char** argv) {
    TestLayout();
    TestMouse(argc > 1 ? argv[1] : nullptr);
    TestScaler();
    printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
