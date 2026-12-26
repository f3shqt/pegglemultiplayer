// Shared by the tests of 8-ball pool.
#pragma once
#include "../src/pool/pool_player.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
using namespace pool;

static int g_checks = 0, g_failed = 0;
#define CHECK(c) do { ++g_checks; if (!(c) && ++g_failed <= 30) std::printf("  FAILED line %d: %s\n", __LINE__, #c); } while (0)
inline int Done() { std::printf("%s: %d checks, %d failed\n", g_failed ? "FAILED" : "PASSED", g_checks, g_failed); return g_failed ? 1 : 0; }

inline double Far(Point a, Point b) { return std::hypot(a.x - b.x, a.y - b.y); }
inline void Pull(IPlay& p, double angle, double power, double reach = 200) {       // aims and pulls, without letting go
    const Point c = p.Now().balls[0].at; const double x = c.x + std::cos(angle) * reach, y = c.y + std::sin(angle) * reach;
    p.MouseMove(x, y); p.MouseDown(x, y); p.MouseMove(x - std::cos(angle) * 140 * power, y - std::sin(angle) * 140 * power);
}
inline void Shoot(IPlay& p, double angle, double power, double reach = 200) {
    Pull(p, angle, power, reach);
    const Point c = p.Now().balls[0].at; const double r = reach - 140 * power; p.MouseUp(c.x + std::cos(angle) * r, c.y + std::sin(angle) * r);
}
inline int Roll(IPlay& p, double step = .1) { int n = 0; while (p.Now().phase == Phase::Rolling && n < 100000) { p.Advance(step); ++n; } return n; }
inline void Spot(IPlay& p) { if (p.Now().phase == Phase::Placing) { p.MouseDown(260, 312); p.MouseUp(260, 312); } }        // where the cue ball lies for the break
inline void Begin(IPlay& p, uint32_t seed, int who) { p.New(seed, who); Spot(p); }
inline std::unique_ptr<IPlay> Begun() { auto p = CreatePlay(); Spot(*p); return p; }
inline void Place(IPlay& p, Random& r) {
    for (int k = 0; k < 10000 && p.Now().phase == Phase::Placing; ++k) { const double x = r.In(kTableX, kTableX + 560), y = r.In(kTableY, kTableY + 280); p.MouseDown(x, y); p.MouseUp(x, y); }
}
