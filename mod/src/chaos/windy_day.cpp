// Windy Day: a side wind blows on every ball. After each shot it comes from anew.
#include "rules.h"
#include <algorithm>
#include <cmath>
#include "../pool/pool_art.h"

namespace pvp {
namespace chaos {
namespace {

enum { Wind };                      // in Data().data: pixels in a second, faster each second. Below 0: to the left
constexpr int kLeast = 70, kMost = 190;     // gravity is 500

void Change() {
    const int strength = kLeast + static_cast<int>(Random(0x57494E44) >> 8) % (kMost - kLeast + 1);
    Data().data[Wind] = Random(0x57494E45) >> 16 & 1 ? strength : -strength;
}
Point Pull(void*) { return {static_cast<float>(Data().data[Wind]) / 10000, 0}; }     // both for a hundredth of a second
bool Valid(const Own& s) {
    for (size_t i = 1; i < s.data.size(); ++i) if (s.data[i]) return false;
    const int wind = s.data[Wind];
    return std::abs(wind) >= kLeast && std::abs(wind) <= kMost;
}

// Light streaks drift across the board, faster and longer in a stronger wind. When it changes they slow down and turn.
void Draw(void* graphics) {
    namespace art = pool::art;
    static double last = 0, shown = 0, way = 0;
    const double now = Seconds(), passed = std::clamp(now - last, 0.0, 0.1), wind = Data().data[Wind];
    last = now;
    shown += (wind - shown) * (1 - std::exp(-3 * passed));
    way += shown * 2.2 * passed;
    if (Covered()) return;
    constexpr double kLeft = 88, kRight = 712, kWide = kRight - kLeft;      // inside the walls, on the screen
    constexpr int kStreaks = 18;
    const double length = std::abs(shown) * 0.36;
    for (int i = 0; i < kStreaks; ++i) {
        // Not all equally fast, so that they don't look like one picture.
        const double at = i * 173 + way * (0.8 + i % 5 * 0.1), x = at - std::floor(at / kWide) * kWide;
        const double y = 110 + i * 97 % 420 + 5 * std::sin(x / 55 + i);
        const double cannon = std::hypot(kLeft + x - 400, y - 70);      // to its middle: none are drawn over it
        const double edge = std::clamp(std::min({x / 70, (kWide - x) / 70, (cannon - 60) / 30}) - length / 140, 0.0, 1.0);
        const int alpha = static_cast<int>(edge * (95 + i % 3 * 25));
        if (alpha <= 0) continue;
        art::Place p;
        p.x = kLeft + x;
        p.y = y;
        p.sx = std::max(length, 4.0) / 14;
        p.sy = 0.26;
        p.angle = 0.09 * std::cos(x / 55 + i);      // along its way
        p.tint = static_cast<uint32_t>(alpha) << 24 | 0xFFFFFF;
        art::DrawAt(graphics, art::Pic::Disc12, 0, p);
        // Its front is brighter and thicker, so it is clear where it blows.
        const double ahead = (shown < 0 ? -1 : 1) * length * 0.3;
        p.x += ahead * std::cos(p.angle);
        p.y += ahead * std::sin(p.angle);
        p.sx *= 0.4;
        p.sy = 0.36;
        art::DrawAt(graphics, art::Pic::Disc12, 0, p);
    }
}

Part Make() {
    Part p;
    p.start = p.turn = Change;
    p.valid = Valid;
    p.pull = Pull;
    p.draw = Draw;
    return p;
}

} // namespace
const Part kWindyDay = Make();
} // namespace chaos
} // namespace pvp
