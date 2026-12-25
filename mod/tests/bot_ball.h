// The practice bot's ball in co-op: a simple simulation on its copy of the board, so
// that the pegs its partner sees the ball touch are the ones that disappear. It is not
// Peggle's own physics: pegs and bricks are all circles that stand still, and walls
// inside a level are not known.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "../src/pvp.h"

namespace bot {

using pvp::Peg;

// Per tick, 100 ticks a second.
constexpr double kGravity = 0.05, kLaunch = 6.5, kBounce = 0.78, kWallBounce = 0.85;
constexpr double kBallR = 6, kPegR = 10, kCannonX = 325, kCannonY = 20, kBarrel = 45;
constexpr int kMaxTicks = 1200;
constexpr int kStuckTicks = 70;     // hardly moved for so long: the pegs it touched give way

struct Point { double x, y; };
struct FlightPath {
    std::vector<Point> path;        // one per tick
    std::vector<int> hits;          // indexes of the pegs it touches, in order
    std::vector<size_t> hitAt;      // and at which tick
    bool finished = false;          // it left the board at the bottom
};

// angle: from straight down, in radians. Positive is to the right.
inline FlightPath Fly(const std::vector<Peg>& pegs, double angle) {
    FlightPath f;
    std::vector<char> gone(pegs.size()), touched(pegs.size());
    double x = kCannonX + std::sin(angle) * kBarrel, y = kCannonY + std::cos(angle) * kBarrel;
    double vx = std::sin(angle) * kLaunch, vy = std::cos(angle) * kLaunch;
    Point rest{x, y};
    int resting = 0;
    for (size_t i = 0; i < pegs.size(); ++i) gone[i] = pegs[i].cleared;
    while (static_cast<int>(f.path.size()) < kMaxTicks) {
        f.path.push_back({x, y});
        if (y > pvp::kBoardHeight + kBallR) { f.finished = true; return f; }
        vy += kGravity;
        const int parts = 1 + static_cast<int>(std::hypot(vx, vy) / 3);     // never jump over a peg
        for (int part = 0; part < parts; ++part) {
            x += vx / parts;
            y += vy / parts;
            if (x < kBallR && vx < 0) { x = kBallR; vx = -vx * kWallBounce; }
            if (x > pvp::kBoardWidth - kBallR && vx > 0) { x = pvp::kBoardWidth - kBallR; vx = -vx * kWallBounce; }
            if (y < kBallR && vy < 0) { y = kBallR; vy = -vy * kWallBounce; }
            for (size_t i = 0; i < pegs.size(); ++i) {
                if (gone[i]) continue;
                const double dx = x - pegs[i].x, dy = y - pegs[i].y, d2 = dx * dx + dy * dy;
                if (d2 >= (kBallR + kPegR) * (kBallR + kPegR)) continue;
                if (!touched[i]) {
                    touched[i] = 1;
                    f.hits.push_back(static_cast<int>(i));
                    f.hitAt.push_back(f.path.size());
                }
                const double d = std::sqrt(d2);
                const double nx = d > 0.001 ? dx / d : 0, ny = d > 0.001 ? dy / d : -1;
                x = pegs[i].x + nx * (kBallR + kPegR);
                y = pegs[i].y + ny * (kBallR + kPegR);
                const double into = vx * nx + vy * ny;
                if (into < 0) { vx -= (1 + kBounce) * into * nx; vy -= (1 + kBounce) * into * ny; }
            }
        }
        if (std::hypot(x - rest.x, y - rest.y) > 14) { rest = {x, y}; resting = 0; }
        else if (++resting > kStuckTicks) {
            for (size_t i = 0; i < pegs.size(); ++i) if (touched[i]) gone[i] = 1;
            resting = 0;
        }
    }
    return f;
}

// When no aim gives a fitting result: arcs from one chosen peg to the next.
inline FlightPath PathThrough(const std::vector<Peg>& pegs, const std::vector<int>& chosen) {
    FlightPath f;
    f.hits = chosen;
    Point at{kCannonX, kCannonY + kBarrel};
    const auto arc = [&](Point to, double ticks) {
        const int n = std::max(1, static_cast<int>(ticks));
        const double vx = (to.x - at.x) / n, vy = (to.y - at.y) / n - kGravity * n / 2;
        for (int t = 0; t < n; ++t) f.path.push_back({at.x + vx * t, at.y + vy * t + kGravity * t * t / 2});
        at = to;
    };
    for (int i : chosen) {
        const double side = std::clamp((at.x - pegs[i].x) / 40, -0.8, 0.8);     // it arrives from there
        const Point to{std::clamp<double>(pegs[i].x + side * (kBallR + kPegR), kBallR, pvp::kBoardWidth - kBallR),
                       pegs[i].y - std::sqrt(1 - side * side) * (kBallR + kPegR)};
        arc(to, std::clamp(std::hypot(to.x - at.x, to.y - at.y) / 5, 14.0, 60.0));
        f.hitAt.push_back(f.path.size());
    }
    const double bottom = pvp::kBoardHeight + kBallR + 1;
    arc({std::clamp<double>(at.x + 40, kBallR, pvp::kBoardWidth - kBallR), bottom},
        std::sqrt(2 * std::max(1.0, bottom - at.y) / kGravity) + 10);
    f.path.push_back(at);
    f.finished = true;
    return f;
}

inline int CountOrange(const std::vector<Peg>& pegs, const std::vector<int>& hits) {
    return static_cast<int>(std::count_if(hits.begin(), hits.end(),
        [&](int i) { return pegs[i].type == pvp::PegType::Orange; }));
}

// The skill level decides which pegs the bot should get, as in 1v1. This tries many
// aims and takes the one whose result comes closest, so that a real ball does it.
template <class Rng>
FlightPath AimLike(const std::vector<Peg>& pegs, const std::vector<int>& wanted, Rng& rng, int tries = 240) {
    const int hits = static_cast<int>(wanted.size()), orange = CountOrange(pegs, wanted);
    FlightPath best;
    double bestOff = 1e9;
    for (int i = 0; i < tries && bestOff > 0; ++i) {
        const double angle = (static_cast<double>(rng() % 100000) / 100000 * 2 - 1) * 1.5;
        FlightPath f = Fly(pegs, angle);
        if (!f.finished) continue;
        const double off = std::abs(static_cast<int>(f.hits.size()) - hits) +
                           1.5 * std::abs(CountOrange(pegs, f.hits) - orange);
        if (off < bestOff) { bestOff = off; best = std::move(f); }
    }
    return bestOff <= 3 + hits * 0.25 ? best : PathThrough(pegs, wanted);
}

} // namespace bot
