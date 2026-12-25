// Where the 800x600 game picture goes inside a window. Pure math, unit tested.
#pragma once

namespace display {

constexpr int kGameW = 800, kGameH = 600;

struct Box { int x = 0, y = 0, w = 0, h = 0; };

inline bool operator==(const Box& a, const Box& b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

// Largest w:h box centered in outer.
inline Box Fit(const Box& outer, int w, int h) {
    Box r;
    if (outer.w <= 0 || outer.h <= 0 || w <= 0 || h <= 0) return r;
    if (static_cast<long long>(outer.w) * h >= static_cast<long long>(outer.h) * w) {
        r.h = outer.h;
        r.w = static_cast<int>(static_cast<long long>(outer.h) * w / h);
    } else {
        r.w = outer.w;
        r.h = static_cast<int>(static_cast<long long>(outer.w) * h / w);
    }
    if (r.w < 1) r.w = 1;
    if (r.h < 1) r.h = 1;
    r.x = outer.x + (outer.w - r.w) / 2;
    r.y = outer.y + (outer.h - r.h) / 2;
    return r;
}

inline Box GameBox(int clientW, int clientH) { return Fit({0, 0, clientW, clientH}, kGameW, kGameH); }

// side 0 = left bar, 1 = right bar. Empty when there is no bar.
inline Box SideBar(int clientW, int clientH, const Box& game, int side) {
    if (side == 0) return {0, 0, game.x, clientH};
    const int x = game.x + game.w;
    return {x, 0, clientW - x, clientH};
}

// A panel keeps its own size when it fits, and shrinks when it does not.
inline Box PanelBox(const Box& bar, int w, int h) {
    if (bar.w <= 0 || bar.h <= 0 || w <= 0 || h <= 0) return {};
    if (w <= bar.w && h <= bar.h) return {bar.x + (bar.w - w) / 2, bar.y + (bar.h - h) / 2, w, h};
    return Fit(bar, w, h);
}

} // namespace display
