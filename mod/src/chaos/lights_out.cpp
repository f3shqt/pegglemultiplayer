// Lights Out: it is dark, except around the balls, the lit pegs, the bucket and, before the shot, the cannon.
//
// The darkness is a net of small cells over the board, each corner as dark as it is far from the lights. Direct3D
// blends between the corners. Cells that are all dark are drawn in long strips, and the ones that are all lit not at all.
#define NOMINMAX
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>
#undef DrawText
#include <algorithm>
#include <cmath>
#include "rules.h"
#include "wheel.h"
#include "../pvp.h"

namespace pvp {
namespace chaos {
namespace {

template <class T> T& At(void* p, size_t offset) { return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + offset); }

constexpr float kBall = 105, kPeg = 24, kBucket = 70, kCannon = 150;    // how far each one shines
constexpr float kClear = 0.35f;             // of that, wholly lit
constexpr float kDarkest = 0.97f;
constexpr uint32_t kColor = 0x020314;
constexpr double kFade = 0.5;               // seconds, for the lights to go out and on again

constexpr int kCell = 5, kAcross = 650 / kCell, kDown = 560 / kCell, kRow = kAcross + 1;
float g_dark[kRow * (kDown + 1)];           // of each corner, 0 to 1
struct Corner { float x, y, z, rhw; uint32_t color, specular; float u, v; };    // as the game's own
std::vector<Corner> g_corners;
std::vector<WORD> g_index;
int g_at[kRow * (kDown + 1)];               // where a corner is in g_corners, or -1

// Between two steps of the game the balls are drawn on their way from one place to the next, see smooth.h. Their lights
// follow them softly, or they would jerk.
struct Follow { void* object; Point p; };
std::vector<Follow> g_follow, g_before;
constexpr double kBehind = 0.01;

double g_out = 0, g_cannon = 1, g_last = 0; // 1: the lights are out; the cannon shines

double Clock() {
    LARGE_INTEGER f, t;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) / static_cast<double>(f.QuadPart);
}
void Toward(double& v, bool on, double by) { v = on ? std::min(1.0, v + by) : std::max(0.0, v - by); }

void Shine(Point p, float radius, float strength = 1) {
    const int x0 = std::max(0, static_cast<int>(std::ceil((p.x - radius) / kCell)));
    const int x1 = std::min(kAcross, static_cast<int>(std::floor((p.x + radius) / kCell)));
    const int y0 = std::max(0, static_cast<int>(std::ceil((p.y - radius) / kCell)));
    const int y1 = std::min(kDown, static_cast<int>(std::floor((p.y + radius) / kCell)));
    for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
        const float dx = static_cast<float>(x * kCell) - p.x, dy = static_cast<float>(y * kCell) - p.y;
        const float away = std::sqrt(dx * dx + dy * dy) / radius;
        if (away >= 1) continue;
        float d = std::max(0.0f, (away - kClear) / (1 - kClear));
        d = d * d * (3 - 2 * d);
        g_dark[y * kRow + x] *= 1 - strength * (1 - d);
    }
}

Point Followed(void* object, double dt) {
    Point p = Center(object);
    for (const Follow& f : g_before) if (f.object == object) {
        const float dx = p.x - f.p.x, dy = p.y - f.p.y, share = static_cast<float>(1 - std::exp(-dt / kBehind));
        if (dx * dx + dy * dy < 60 * 60) p = {f.p.x + dx * share, f.p.y + dy * share};
        break;
    }
    g_follow.push_back({object, p});
    return p;
}

// The device that the game draws with, or null while it draws without 3D. And how it zooms: x' = m0 x + m1 y + m2.
struct Target { IDirect3DDevice7* device = nullptr; const float* zoom = nullptr; };
Target Find() {
    void* app = *reinterpret_cast<void**>(0x687394);
    void* display = app ? At<void*>(app, 0x36C) : nullptr;
    void* d3d = display && At<uint8_t>(display, 0x38) ? At<void*>(display, 0x30) : nullptr;
    if (!d3d) return {};
    Target t;
    t.device = At<IDirect3DDevice7*>(d3d, 0x20);
    if (At<int>(d3d, 0x54)) t.zoom = &At<float>(At<void*>(At<void*>(d3d, 0x50), 4), 8);     // the last of a list
    return t;
}

WORD CornerAt(int x, int y, const Target& t, float left, float top, float out) {
    int& at = g_at[y * kRow + x];
    if (at < 0) {
        at = static_cast<int>(g_corners.size());
        float px = static_cast<float>(x * kCell) + left, py = static_cast<float>(y * kCell) + top;
        if (const float* m = t.zoom) {
            const float zx = m[0] * px + m[1] * py + m[2];
            py = m[3] * px + m[4] * py + m[5];
            px = zx;
        }
        const uint32_t alpha = static_cast<uint32_t>(g_dark[y * kRow + x] * out * 255 + 0.5f);
        g_corners.push_back({px - 0.5f, py - 0.5f, 0, 1, alpha << 24 | kColor, 0, 0, 0});
    }
    return static_cast<WORD>(at);
}

void Mesh(const Target& t, void* graphics, float out) {
    const float left = At<float>(graphics, 8), top = At<float>(graphics, 0xC);
    g_corners.clear();
    g_index.clear();
    std::fill(std::begin(g_at), std::end(g_at), -1);
    const auto add = [&](int x0, int x1, int y) {
        const WORD a = CornerAt(x0, y, t, left, top, out), b = CornerAt(x1, y, t, left, top, out);
        const WORD c = CornerAt(x0, y + 1, t, left, top, out), d = CornerAt(x1, y + 1, t, left, top, out);
        const float* v = g_dark + y * kRow;
        // Cut along the diagonal whose ends are more alike, so that the edge of a light stays round.
        const bool down = std::fabs(v[x0] - v[kRow + x1]) < std::fabs(v[x1] - v[kRow + x0]);
        for (const WORD i : {a, c, down ? d : b, down ? a : b, down ? d : c, down ? b : d}) g_index.push_back(i);
    };
    for (int y = 0; y < kDown; ++y) for (int x = 0; x < kAcross;) {
        const float* v = g_dark + y * kRow;
        const auto all = [&](int at, float value) { return v[at] == value && v[at + 1] == value && v[at + kRow] == value && v[at + kRow + 1] == value; };
        int to = x + 1;
        if (all(x, 1)) while (to < kAcross && all(to, 1)) ++to;
        if (!all(x, 0)) add(x, to, y);
        x = to;
    }
    if (g_index.empty()) return;
    game::FillRect(graphics, 0, 0, 1, 1, 0x01000000 | kColor);      // the game sets the device up for plain colors
    t.device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0x1C4, g_corners.data(), static_cast<DWORD>(g_corners.size()),
                                   g_index.data(), static_cast<DWORD>(g_index.size()), 0);
}

// Without 3D the game fills rectangles itself, and slowly: larger cells, and as few of them as possible.
void Blocks(void* graphics, float out) {
    constexpr int kStep = 2, kShades = 12;
    for (int y = 0; y < kDown; y += kStep) for (int x = 0; x < kAcross;) {
        const auto shade = [&](int at) { return static_cast<int>(g_dark[(y + 1) * kRow + std::min(at + 1, kAcross)] * kShades + 0.5f); };
        const int s = shade(x);
        int to = x + kStep;
        while (to < kAcross && shade(to) == s) to += kStep;
        to = std::min(to, kAcross);
        const uint32_t alpha = static_cast<uint32_t>(static_cast<float>(s) / kShades * out * 255);
        if (alpha) game::FillRect(graphics, x * kCell, y * kCell, (to - x) * kCell, kStep * kCell, alpha << 24 | kColor);
        x = to;
    }
}

void Draw(void* graphics) {
    const double now = Clock(), dt = std::clamp(now - g_last, 0.0, 0.1);
    g_last = now;
    const int state = At<int>(Logic(), 4);
    Toward(g_out, !wheel::Showing() && !Fever() && state != 5, dt / kFade);
    const std::vector<void*> balls = Balls();
    Toward(g_cannon, balls.empty(), dt / 0.35);
    if (g_out <= 0) return;

    std::fill(std::begin(g_dark), std::end(g_dark), 1.0f);
    g_before.swap(g_follow);
    g_follow.clear();
    for (void* ball : balls) Shine(Followed(ball, dt), kBall);
    for (const Peg& p : Pegs(true)) if (Lit(p.object) && At<uint8_t>(p.object, 0x25)) Shine(Center(p.object), kPeg);
    if (g_cannon > 0) Shine({325, 30}, kCannon, static_cast<float>(g_cannon));
    for (void* o : Objects())
        if (At<int>(o, 0x10) == 1 && At<uint8_t>(o, 0x25) && Named(o, "freeball") && !Named(o, "freeballcover")) Shine({Followed(o, dt).x, 540}, kBucket);

    const float out = kDarkest * static_cast<float>(g_out);
    const Target t = Find();
    if (t.device) Mesh(t, graphics, out); else Blocks(graphics, out);
}
Part Make() {
    Part p;
    p.under = Draw;
    return p;
}

} // namespace
const Part kLightsOut = Make();
} // namespace chaos
} // namespace pvp
