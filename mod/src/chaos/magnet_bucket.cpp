// Magnet Bucket: the bucket pulls the balls to its side, more the lower they are. High up they don't feel it.
#include "rules.h"
#include <algorithm>
#include <cmath>
#include "../pool/pool_art.h"

namespace pvp {
namespace chaos {
namespace {

// Pixels in a second, faster each second. Gravity is 500.
constexpr float kByDistance = 4.2f, kMost = 900;
constexpr float kFrom = 190, kFull = 440;           // the height where it begins, and where all of it is there

Point Pull(void* ball) {
    void* bucket = Bucket();
    if (!bucket) return {};
    const Point at = Center(ball);
    const float side = std::clamp((Center(bucket).x - at.x) * kByDistance, -kMost, kMost);
    return {side * std::clamp((at.y - kFrom) / (kFull - kFrom), 0.0f, 1.0f) / 10000, 0};    // both for a hundredth of a second
}

// Faint streaks fall into the bucket from both sides, and its mouth glows.
void Draw(void* graphics) {
    namespace art = pool::art;
    void* bucket = Bucket();
    if (!bucket || Covered()) return;
    const Point mouth = OnScreen(Center(bucket));
    const double now = Seconds();
    art::Place glow;
    glow.x = mouth.x;
    glow.y = mouth.y - 12;
    glow.sx = 3.4;
    glow.sy = 1.1;
    glow.tint = static_cast<uint32_t>(150 + 30 * std::sin(now * 2.4)) << 24 | 0x9CD0FF;
    glow.add = true;
    art::DrawAt(graphics, art::Pic::Glow, 0, glow);
    constexpr int kStreaks = 16;
    for (int i = 0; i < kStreaks; ++i) {
        const double age = now * 0.45 + i * 0.618, t = age - std::floor(age), left = 1 - t * t;
        const double side = (i % 2 ? 1 : -1) * (30 + i * 37 % 100), high = 60 + i * 53 % 90;
        // On a bow: first to the middle, then down.
        const double x = mouth.x + side * left * left, y = mouth.y - 16 - high * left;
        if (x < 88 || x > 712) continue;
        art::Place p;
        p.x = x;
        p.y = y;
        p.angle = std::atan2(high, -2 * side * left);
        p.sx = 1.1 + 1.3 * t;
        p.sy = 0.2;
        p.tint = static_cast<uint32_t>(110 * std::sin(3.14159 * t)) << 24 | 0xCFE8FF;
        art::DrawAt(graphics, art::Pic::Disc12, 0, p);
    }
}

Part Make() {
    Part p;
    p.pull = Pull;
    p.draw = Draw;
    return p;
}

} // namespace
const Part kMagnetBucket = Make();
} // namespace chaos
} // namespace pvp
