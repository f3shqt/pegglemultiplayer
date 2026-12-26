// See wheel.h. Peggle's own wheel (IMAGE_SPIN_... in resources.xml, drawn in 496150) is loaded with the game and
// stays. pool_art.cpp checks each picture before each use; without one, something plainer of Peggle's is drawn.
#include "wheel.h"
#define NOMINMAX
#include <windows.h>
#undef DrawText
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include "../pool/pool_art.h"
#include "../pvp.h"
#include "../widescreen.h"

namespace pvp {
namespace chaos {
namespace wheel {
namespace {
namespace art = pool::art;
using art::Pic;
using art::Place;
using art::Sound;
using game::TextSize;

constexpr double kPi = 3.14159265358979, kTurn = 2 * kPi, kQuarter = kPi / 2;
constexpr int kBulbs = 40;
constexpr double kBulb = kTurn / kBulbs;

// Seconds. The spin is as long as Peggle's own sound for it.
struct Show { double pause, spin, read, turns, apart; double End() const { return pause + spin + read; } };
constexpr Show kLong = {0.9, 3.9, 3.3, 3, 0.3}, kShort = {0.25, 1.6, 1.5, 1, 0.17};   // before a game, and in the middle of one
constexpr double kPop = 0.33, kLeave = 0.25;        // the wheel grows and shrinks
constexpr double kLongest = 12;                     // by the clock, whatever happens
// More turns would light each slice more than three times in the first second. That is hard on some eyes.
constexpr double kOff = 0.55;                       // at most this far from the middle of a slice. Its line is at 0.785

// Peggle multiplies these with the player's own setting. 1 is then 0 dB, 0.1 is -17, and below 0.043 it is silent.
// All of this together stays 7 dB below the Lucky Spin power, which is played at 1.
constexpr double kLuckVolume = 0.3, kGongVolume = 0.15, kBellVolume = 0.2, kTickLow = 0.08, kTickHigh = 0.12;
constexpr double kTickGap = 0.045;
constexpr double kBellFirst = 0.35, kBellGap = 0.17;
constexpr double kBellPitch[] = {0, 4, 7, 12};      // half tones

// On the screen. The picture of the wheel is 350 wide, and sizes in it are given in its pixels.
constexpr double kX = 400, kY = 318, kScale = 205.0 / 175;
struct Spot { double x, y, size; };
Spot SpotOf(int i, int count) {
    if (count <= 1) return {kX, kY, 1};
    if (count == 2) return {i ? 594.0 : 206.0, kY, 0.93};
    if (count <= 4) return {i % 2 ? 545.0 : 255.0, i / 2 ? 432.0 : 206.0, 0.54};
    return {100.0 + i % 4 * 200, i / 4 ? 420.0 : 212.0, 0.475};
}
constexpr double kRim = 158;                        // from the middle to the bulbs
constexpr double kWords = 1.05;                     // size of the words on the wheel
constexpr uint32_t kGold = 0xFFFFD23A, kIce = 0xFFBFE4FF, kHot = 0xFFFFF7C0, kWhite = 0xFFFFFFFF;

double Clock() {
    static const double tick = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return 1.0 / static_cast<double>(f.QuadPart); }();
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return static_cast<double>(now.QuadPart) * tick;
}
double (*g_time)() = Clock;                                                 // both replaced by the test
bool (*g_play)(Sound, double, double, double) = art::Play;

struct One {                                        // of the wheels
    Spin spin;
    double to = 0;                                  // where the arrow stops
    int bulb = 0;
    std::array<double, 4> glow{};                   // of the slices
    std::array<double, kBulbs> lit{};
};
struct State {
    bool on = false;
    Show show = kLong;
    int count = 0;
    std::array<One, kMostWheels> wheel{};
    double began = 0, last = 0, age = 0;
    int still = 0;                                  // so many frames without a move of the clock
    int bells = 0;
    bool spun = false, landed = false;              // all of them
    double ticked = -1;
} g;
double Late(int i) { return i * g.show.apart; }     // several wheels start one after the other, and stop like that
double AllLanded() { return g.show.pause + g.show.spin + Late(g.count - 1); }
double EndOf() { return g.show.End() + Late(g.count - 1); }
bool g_quiet = false;

double Clamp(double v, double lo = 0, double hi = 1) { return v < lo ? lo : v > hi ? hi : v; }
double Ease(double t) { t = Clamp(t); return t * t * (3 - 2 * t); }
uint32_t Alpha(uint32_t color, double alpha) {
    return (color & 0xFFFFFF) | static_cast<uint32_t>(Clamp(alpha) * (color >> 24) + 0.5) << 24;
}
// Always the same for the same i and k, so that nothing has to be kept.
double Any(uint32_t i, uint32_t k, double lo, double hi) { return lo + (hi - lo) * (Mix(Mix(0x57484C, i), k) >> 8) / 16777216.0; }

void Hear(Sound s, double volume, double pitch = 0) { if (!g_quiet) g_play(s, volume, 0, pitch); }

double Part(int i, double age) { return Clamp((age - g.show.pause - Late(i)) / g.show.spin); }     // of its spin
double ArrowAt(int i, double age) {
    const double left = 1 - Part(i, age);
    return g.wheel[static_cast<size_t>(i)].to * (1 - left * left * left);
}
int Under(double angle) { return static_cast<int>(std::floor(std::fmod(angle + kQuarter / 2, kTurn) / kQuarter)) % 4; }

// ------------------------------------------------------------- the picture
// Something at (x, y) on the wheel, from its middle and before the wheel is turned by `turn`.
struct Canvas {
    void* gr;
    double grown;                                   // 0 to 1, while the wheel comes and goes. Smaller wheels never get to 1
    double midX, midY;
    bool Pin(Pic p, int cell, double x, double y, double turn, double scale, uint32_t tint = kWhite, bool add = false,
             const art::Part& part = {}) const {
        Place at;
        const double k = kScale * grown, c = std::cos(turn), s = std::sin(turn);
        at.x = midX + (c * x - s * y) * k;
        at.y = midY + (s * x + c * y) * k;
        at.sx = at.sy = scale * k;
        at.angle = turn;
        at.tint = tint;
        at.add = add;
        return art::DrawAt(gr, p, cell, at, part);
    }
};

// (x, y): the middle of the text's upper edge. Everything around (aroundX, aroundY).
void Say(void* gr, const std::string& text, double x, double y, TextSize size, uint32_t color, double scale = 1,
         double angle = 0, double aroundX = NAN, double aroundY = NAN) {
    if (std::isnan(aroundX)) { aroundX = x; aroundY = y; }
    const art::Tilt tilt(aroundX, aroundY, angle, scale);
    if (!tilt && !(aroundX == x && aroundY == y)) {             // then upright, where it would have been
        const double dx = (x - aroundX) * scale, dy = (y + 11 - aroundY) * scale;
        x = aroundX + std::cos(angle) * dx - std::sin(angle) * dy;
        y = aroundY + std::sin(angle) * dx + std::cos(angle) * dy - 11;
    }
    game::DrawText(gr, static_cast<int>(std::lround(x - game::TextWidth(text, size) / 2.0)), static_cast<int>(std::lround(y)), text, color, size);
}

void DrawBeams(void* gr, double age, double strength) {
    // The game cuts everything at its 800 pixels. With more beside them the light goes on there.
    int* const clip = reinterpret_cast<int*>(static_cast<uint8_t*>(gr) + 0x20);
    const int was[2] = {clip[0], clip[2]}, more = static_cast<int>(widescreen::g_beside);
    if (was[0] == 0 && was[1] == 800 && more > 0) { clip[0] = -more; clip[2] = 800 + 2 * more; }
    constexpr int kBeams = 14;
    for (int i = 0; i < kBeams; ++i) {
        Place at;
        at.angle = i * kTurn / kBeams + age * 0.16 + std::max(0.0, age - AllLanded()) * 0.3;
        at.sx = 1.15; at.sy = 1.1;
        at.x = kX + std::sin(at.angle) * 250 * at.sy;
        at.y = kY - std::cos(at.angle) * 250 * at.sy;
        at.tint = Alpha(0xFFFFC46A, strength);
        at.add = true;
        art::DrawAt(gr, Pic::Beam, 0, at);
    }
    clip[0] = was[0]; clip[2] = was[1];
}

// Three of the four slices have the names of Lucky Spin's own prizes on them. The bottom one is empty: it covers
// the others, turned. Its shape has to be made of rectangles; their ends lie on the bars between the slices.
void DrawBlankSlices(const Canvas& c) {
    const int kStep = c.grown < 0.7 ? 2 : 1;
    constexpr int kOver = 1;                        // each a row longer, so that no gap can show
    constexpr double kInner = 55.5, kOuter = 146.75, kReach = 0.705;
    const double most = std::tan(kReach);
    for (int slice = 1; slice < 4; ++slice) {
        const double turn = slice * kQuarter;
        for (int y = 40; y < 146; y += kStep) {
            const double mid = y + kStep / 2.0;
            const int half = static_cast<int>(std::min(mid * most, std::sqrt(std::max(0.0, kOuter * kOuter - mid * mid))));
            const int hole = mid < kInner ? static_cast<int>(std::ceil(std::sqrt(kInner * kInner - mid * mid))) : 0;
            const int rows = std::min(kStep + kOver, 147 - y);
            const auto strip = [&](int left, int right) {
                if (right <= left) return;
                c.Pin(Pic::Wheel, 0, (left + right) / 2.0, y + rows / 2.0, turn, 1, kWhite, false, {175 + left, 175 + y, right - left, rows});
            };
            if (hole) { strip(-half, -hole); strip(hole, half); }
            else strip(-half, half);
        }
    }
}

// Without the game's wheel: discs and bars, all from Peggle's round shadow and its white disc.
void DrawPlainWheel(const Canvas& c) {
    if (!c.Pin(Pic::Disc101, 0, 0, 0, 0, 340.0 / 101, 0xFF9A5CE0)) return;
    c.Pin(Pic::Disc101, 0, 0, 0, 0, 296.0 / 101, 0xFF16249C);
    for (int i = 0; i < 4; ++i) for (int r = 56; r < 146; r += 9) c.Pin(Pic::Disc101, 0, 0, -r, kQuarter / 2 + i * kQuarter, 0.13, 0xFF9A5CE0);
    c.Pin(Pic::Disc101, 0, 0, 0, 0, 1, 0xFFE8C88A);
    c.Pin(Pic::Disc101, 0, 0, 0, 0, 0.88, 0xFFA01810);
    for (int i = 0; i < kBulbs; ++i) c.Pin(Pic::Disc12, 0, 0, -kRim, i * kBulb, 1, 0xFF401070);
}

void DrawSlice(const Canvas& c, const Spin& spin, int slot, double lit) {
    const double turn = slot * kQuarter;
    if (lit > 0.01 && !c.Pin(Pic::WheelLit, 0, 0, 94, turn + kPi, 1, Alpha(kWhite, lit)))
        c.Pin(Pic::Disc101, 0, 0, -100, turn, 0.8, Alpha(0xFFFF7A10, lit));
    const Info& name = kEffects[spin.slot[static_cast<size_t>(slot)] % EffectCount];
    const uint32_t color = lit > 0.5 ? kHot : kIce;
    const double size = kWords * c.grown;
    const auto line = [&](const char* text, double above) {
        Say(c.gr, text, c.midX, c.midY - above / kWords, TextSize::Large, color, size, turn, c.midX, c.midY);
    };
    if (*name.second) { line(name.first, 142); line(name.second, 117); }
    else line(name.first, 131);
}

void DrawArrow(const Canvas& c, double angle) {
    // It turns around the bolt in its foot, 30.5 below the middle of the picture.
    constexpr double kArrow = 1.24 / kScale;
    if (c.Pin(Pic::WheelArrow, 0, 0, -30.5 * kArrow, angle, kArrow)) return;
    for (int i = 0; i < 6; ++i) c.Pin(Pic::Peg, 3, 0, -14.0 * i, angle, i == 5 ? 1.7 : 1);
}

// Peggle's balls fly out of the middle.
void DrawBalls(void* gr, double won) {
    for (uint32_t i = 0; i < 60; ++i) {
        const double t = won - Any(i, 1, 0, 0.8);
        if (t < 0) continue;
        Place at;
        const Spot from = SpotOf(static_cast<int>(i) % std::max(1, g.count), g.count);
        at.x = from.x + Any(i, 2, -30, 30) + Any(i, 3, -330, 330) * t;
        at.y = from.y + Any(i, 4, -760, -420) * t + 560 * t * t;
        if (at.y > 620 || at.x < 0 || at.x > 800) continue;
        at.sx = at.sy = Any(i, 5, 1, 1.7);
        if (!art::DrawAt(gr, Pic::GameBall, 0, at)) art::DrawAt(gr, Pic::Peg, static_cast<int>(i % 4), at);
    }
}

} // namespace

void Start(const Spins& spins, bool quick) {
    g = State();
    g.show = quick ? kShort : kLong;
    g.count = std::clamp(spins.count, 0, kMostWheels);
    if (!g.count) return;
    for (int i = 0; i < g.count; ++i) {
        One& w = g.wheel[static_cast<size_t>(i)];
        w.spin = spins.wheel[static_cast<size_t>(i)];
        for (uint8_t& e : w.spin.slot) if (e >= EffectCount) e = 0;
        w.spin.winner %= 4;
        uint32_t h = static_cast<uint32_t>(i);
        for (const uint8_t e : w.spin.slot) h = Mix(h, e);
        w.to = g.show.turns * kTurn + w.spin.winner * kQuarter + kOff * (2.0 * (Mix(h, w.spin.winner) >> 8) / 16777215 - 1);
    }
    g.began = g.last = g_time();
    g.on = true;
}

void Stop() { g.on = false; }

bool Showing() { return g.on; }

void Update() {
    if (!g.on) return;
    const double now = g_time();
    double step = now - g.last;
    g.last = now;
    if (!(step > 0)) step = ++g.still > 20 ? 0.01 : 0;      // the clock stands. The game's own steps are this long
    else g.still = 0;
    step = std::min(step, 0.1);                             // after a halt it goes on where it was
    const double before = g.age;
    g.age += step;
    if (g.age >= EndOf() || now - g.began > kLongest || now < g.began) { g.on = false; return; }

    int newest = 0;
    while (newest + 1 < g.count && g.age >= g.show.pause + Late(newest + 1)) ++newest;
    for (int n = 0; n < g.count; ++n) {
        One& w = g.wheel[static_cast<size_t>(n)];
        for (double& v : w.glow) v *= std::exp(-7 * step);
        for (double& v : w.lit) v *= std::exp(-4.5 * step);
        if (g.age < g.show.pause || Part(n, before) >= 1) continue;
        const double t = Part(n, g.age), angle = ArrowAt(n, g.age);
        const int bulb = static_cast<int>(std::floor(angle / kBulb + 0.5));
        // Fainter while it is fast, so that nothing flickers.
        double& glow = w.glow[static_cast<size_t>(Under(angle))];
        glow = std::max(glow, 1 - 0.45 * (1 - t) * (1 - t));
        for (int i = std::max(w.bulb + 1, bulb - kBulbs); i <= bulb; ++i) w.lit[static_cast<size_t>(i % kBulbs)] = 1;
        // Only the one that started last is heard.
        if (n == newest && bulb != w.bulb && t < 1 && g.age - g.ticked >= kTickGap) {
            g.ticked = g.age;
            Hear(Sound::Flip, kTickLow + (kTickHigh - kTickLow) * t, -2 + 6 * t);
        }
        w.bulb = bulb;
    }
    if (g.age < g.show.pause) return;
    // The sound of the power is as long as the long show.
    if (!g.spun) { g.spun = true; if (g.show.spin >= kLong.spin) Hear(Sound::LuckySpin, kLuckVolume); }
    if (g.age < AllLanded()) return;
    if (!g.landed) { g.landed = true; Hear(Sound::Gong, kGongVolume); }
    if (g.bells < static_cast<int>(std::size(kBellPitch)) && g.age - AllLanded() >= kBellFirst + g.bells * kBellGap)
        Hear(Sound::Bell, kBellVolume, kBellPitch[g.bells++]);
}

std::string NameOf(const Spin& spin) {
    const Info& name = kEffects[spin.Result()];
    return std::string(name.first) + (*name.second ? " " : "") + name.second;
}

void Draw(void* gr) {
    if (!g.on || !gr) return;
    // Pictures can come more often than the game's steps.
    const double end = EndOf(), age = std::min(g.age + Clamp(g_time() - g.last, 0, 0.02), end), won = age - AllLanded();
    const double shown = std::min(Ease(age / std::min(kPop, g.show.pause)), Ease((end - age) / kLeave));
    game::FillRect(gr, 0, 0, 800, 600, Alpha(0xC2050828, shown));
    if (shown < 0.02) return;
    // Peggle's own "<name>'s Turn" stands beside the title. A darker band with soft edges hides it.
    for (int y = 34; y < 94; y += 2) game::FillRect(gr, 0, y, 800, 2, Alpha(0xE8050828, shown * std::min(1.0, 1.6 * std::sin((y - 33) * kPi / 60))));
    DrawBeams(gr, age, shown * (g.landed ? 0.2 + 0.22 * Clamp(won * 3) : 0.12 + 0.08 * Clamp((age - g.show.pause) * 3)));
    Say(gr, "Chaos Mode", kX, 58, TextSize::Huge, Alpha(kGold, shown), 1.1);

    for (int n = 0; n < g.count; ++n) {
        const One& w = g.wheel[static_cast<size_t>(n)];
        const Spot spot = SpotOf(n, g.count);
        const Canvas c = {gr, shown * spot.size, spot.x, spot.y};
        const double still = age - g.show.pause - g.show.spin - Late(n);        // so long
        const bool done = still >= 0;
        if (c.Pin(Pic::Wheel, 0, 0, 0, 0, 1)) DrawBlankSlices(c);
        else DrawPlainWheel(c);
        for (int i = 0; i < 4; ++i)
            DrawSlice(c, w.spin, i, done && i == w.spin.winner ? 0.86 + 0.14 * std::cos(still * 13) : w.glow[static_cast<size_t>(i)]);
        for (int i = 0; i < kBulbs; ++i) {
            const double v = w.lit[static_cast<size_t>(i)], size = i % 10 == 5 ? 1.64 : 1.24;       // four of them are larger
            if (v < 0.02) continue;
            if (!c.Pin(Pic::WheelBulb, 0, 0, -kRim, i * kBulb, size, Alpha(kWhite, v), true)) {
                c.Pin(Pic::Disc12, 0, 0, -kRim, i * kBulb, 1, Alpha(0xFFFFE070, v), true);
                continue;
            }
            c.Pin(Pic::WheelBulb, 0, 0, -kRim, i * kBulb, 2 * size, Alpha(kWhite, v * 0.35), true);
        }
        if (done && still < 0.6)
            if (!c.Pin(Pic::Burst, 0, 0, 0, 0, 350.0 / 128 * (1.1 + still * 2.2), Alpha(kWhite, (1 - still / 0.6) * 0.35), true))
                c.Pin(Pic::Glow, 0, 0, 0, 0, 350.0 / 48 * (1.1 + still * 2.2), Alpha(kWhite, (1 - still / 0.6) * 0.35), true);
        DrawArrow(c, ArrowAt(n, age));
    }
    if (!g.landed) return;
    DrawBalls(gr, won);
    const double pop = 1 + 0.29 * std::max(0.0, 1 - won * 4);
    if (g.count == 1) {
        const Spin& spin = g.wheel[0].spin;
        Say(gr, NameOf(spin) + "!", kX, 527, TextSize::Huge, Alpha(kGold, shown), 1.2 * pop);
        Say(gr, kEffects[spin.Result()].line, kX, 570, TextSize::Large, Alpha(kWhite, shown), 0.85);
        return;
    }
    const int rows = g.count > 4 ? 2 : 1, each = (g.count + rows - 1) / rows;
    for (int row = 0; row < rows; ++row) {
        std::string text;
        for (int n = row * each; n < std::min(g.count, (row + 1) * each); ++n) text += (text.empty() ? "" : " + ") + NameOf(g.wheel[static_cast<size_t>(n)].spin);
        const double most = g.count == 2 ? 1.3 : 1.0, wide = game::TextWidth(text, TextSize::Large);
        Say(gr, text, kX, rows == 2 ? 531 + 27 * row : 552, TextSize::Large, Alpha(kGold, shown), std::min(most, 730 / std::max(1.0, wide)) * pop);
    }
}

void Quiet(bool on) { g_quiet = on; }

} // namespace wheel
} // namespace chaos
} // namespace pvp
