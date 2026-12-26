// Artwork for the two margins, generated once when a wide display is made.
// Both sides fit in two 512 x 512 textures with a texel of padding at every edge.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace pvp {
namespace frame {

constexpr int kWidth = 510, kHeight = 1020, kSide = 254;
using Ink = uint32_t;
inline float Clamp(float t) { return std::clamp(t, 0.0f, 1.0f); }
inline Ink Mix(Ink a, Ink b, float t) {
    const unsigned f = unsigned(256 * Clamp(t));
    unsigned rb = (a & 0xFF00FF) * (256 - f) + (b & 0xFF00FF) * f;
    unsigned green = (a & 0xFF00) * (256 - f) + (b & 0xFF00) * f;
    return 0xFF000000 | ((rb >> 8) & 0xFF00FF) | ((green >> 8) & 0xFF00);
}

// Draw in local coordinates from the board outwards.
struct Studio {
    std::vector<Ink>& image;
    bool right;
    unsigned seed;
    // A local sequence, deliberately separate from game and C runtime state.
    float Rand() {
        seed = seed * 1664525u + 1013904223u;
        return (seed >> 12) * (1.0f / 1048576);
    }
    Ink& Pixel(int x, int y) { return image[size_t(y) * kWidth + (right ? kWidth - kSide + x : kSide - 1 - x)]; }
    template<class Paint> void Area(float left, float top, float rightEdge, float bottom, Paint paint) {
        const int x1 = std::min(kSide, int(rightEdge) + 1), y1 = std::min(kHeight, int(bottom) + 1);
        for (int y = std::max(0, int(top)); y < y1; ++y)
            for (int x = std::max(0, int(left)); x < x1; ++x)
                paint(Pixel(x, y), float(x), float(y));
    }
    void Oval(float x, float y, float rx, float ry, Ink ink, float alpha = 1, float feather = 1) {
        const float edge = std::min(rx, ry) / feather;
        Area(x - rx, y - ry, x + rx, y + ry, [=](Ink& p, float i, float j) {
            const float a = (i - x) / rx, b = (j - y) / ry, q = a * a + b * b;
            if (q < 1) p = Mix(p, ink, alpha * Clamp((1 - std::sqrt(q)) * edge));
        });
    }
    void Halo(float x, float y, float r, Ink color, float brightness) {
        Oval(x, y, r, r, color, brightness, r);
    }
    void Line(float x, float y, float u, float v, float weight, Ink ink, float alpha = 1) {
        const float dx = u - x, dy = v - y, inv = 1 / std::max(0.01f, dx * dx + dy * dy), edge = (1 + weight) / 2;
        Area(std::min(x, u) - edge, std::min(y, v) - edge, std::max(x, u) + edge, std::max(y, v) + edge, [=](Ink& p, float i, float j) {
            const float t = Clamp(((i - x) * dx + (j - y) * dy) * inv);
            const float a = i - x - t * dx, b = j - y - t * dy;
            p = Mix(p, ink, alpha * Clamp(edge - std::sqrt(a * a + b * b)));
        });
    }
    void Light(float x, float y, float r, Ink ink, float strength) {
        Halo(x, y, r * 2, ink, strength * 0.46f);
        Area(x - r, y - r, x + r, y + r, [=](Ink& p, float i, float j) {
            const float dx = std::fabs(i - x), dy = std::fabs(j - y);
            const float h = Clamp(1.1f - (dx * 1.3f + dy + 12 * dx * dy / r) / r);
            p = Mix(p, ink, strength * h);
        });
        Oval(x, y, 1 + r * 0.13f, 1 + r * 0.13f, 0xFFFFFF, strength);
    }
    void Starlight() {
        Area(0, 0, kSide, kHeight, [](Ink& p, float x, float y) {
            const float h = (y + x * 0.16f) / 1020;
            p = h < 0.58f ? Mix(0x05112F, 0x2E428E, h / 0.58f) : Mix(0x2E428E, 0xDE6996, (h - 0.58f) / 0.42f);
        });
        Halo(246, 193, 227, 0x2656BA, 0.6f);
        Halo(90, 458, 205, 0x743BAC, 0.5f);
        for (int i = 0; i < 192; ++i) {
            const float x = 12 + Rand() * 242, y = Rand() * 833, r = 0.6f + Rand() * 1.5f;
            Oval(x, y, r, r, 0xBDE9FF, Rand() * 0.9f + 0.1f);
        }
        const auto comet = [&](float x, float y, float extent, float rise, float strength) {
            for (int j = 0; j < 61; ++j) {
                const float t = float(j) / 60, u = x + extent * t, v = y - rise * (t + 0.38f * t * t);
                Halo(u, v, 10, 0x72B2FF, (1 - t) * strength * 0.22f);
                Oval(u, v, 2.4f, 1.65f, 0xC1F0FF, strength * (1 - t));
            }
            Light(x, y, 27, 0xE5FCFF, strength);
        };
        comet(64, right ? 259.0f : 136.0f, 147, 76, 0.96f);
        comet(177, right ? 335.0f : 228.0f, 117, 51, 0.63f);
        for (int i = 0; i < 9; ++i) {
            const float x = 30 + Rand() * 200, y = 65 + Rand() * 687, r = 5 + Rand() * 12;
            Light(x, y, r, 0xB8ECEF, 0.65f);
        }
        // A wandering little constellation.
        const float left[][2] = {{55, 418}, {132, 373}, {198, 414}, {158, 494}, {101, 518}, {136, 608}, {200, 644}};
        const float east[][2] = {{124, 408}, {60, 479}, {118, 509}, {180, 459}, {124, 408}, {101, 549}, {176, 604}};
        const auto points = right ? east : left;
        for (int i = 1; i < 7; ++i) Line(points[i - 1][0], points[i - 1][1], points[i][0], points[i][1], 1.2f, 0x9DEEFF, 0.34f);
        for (int i = 0; i < 7; ++i) Light(points[i][0], points[i][1], i % 3 ? 11.0f : 19.0f, i % 3 ? 0x9EE4FF : 0xFFEFC2, 0.89f);

        // Several banks of backlit clouds. Find the upper silhouette of the overlapping lobes first.
        for (int row = 0; row < 4; ++row) {
            const float base = 749 + row * 76.0f;
            float tops[kSide];
            for (float& v : tops) v = base + 78;
            for (int i = -1; i <= 5; ++i) {
                const float x = i * 55.0f + Rand() * 30, r = 38 + Rand() * 46;
                const float y = base + Rand() * 39 + (row % 2 ? 1 : -1) * (x - 127) * 0.31f;
                for (int j = 0; j < kSide; ++j) {
                    const float u = (j - x) / r;
                    if (std::fabs(u) < 1) tops[j] = std::min(tops[j], y + r * (1 - std::sqrt(1 - u * u)));
                }
            }
            const Ink body = Mix(0x55499B, 0x07143D, row / 3.0f), rim = Mix(0xFFBDA2, 0x424798, row / 3.0f);
            Area(0, base - 115, kSide, kHeight, [&](Ink& p, float x, float y) {
                const float d = y - tops[int(x)];
                if (d < 0) return;
                p = Mix(p, Mix(body, rim, 15 / (15 + d)), Clamp(d));
            });
        }
        Area(0, 0, kSide, kHeight, [](Ink& p, float x, float) {
            p = Mix(p, 0x04102C, std::max(Clamp(1 - x / 69), Clamp((x - 187) / 157)));
            if (x == 8 || x == 12) p = Mix(p, 0x8AC8FF, x == 8 ? 0.5f : 0.25f);
        });
    }
};

inline std::vector<Ink> Paint() {
    std::vector<Ink> image(size_t(kWidth) * kHeight);
    for (bool right : {false, true}) {
        Studio side{image, right, right ? 72u : 4u};
        side.Starlight();
        for (int y = 0; y < kHeight; ++y) image[size_t(y) * kWidth + (right ? kWidth - kSide - 1 : kSide)] = side.Pixel(0, y);
    }
    return image;
}

} // namespace frame
} // namespace pvp
