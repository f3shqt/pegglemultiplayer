// Twin Cannons: a second ball leaves the cannon at the same moment, as a mirror image of the first.
#include "rules.h"
#include <algorithm>
#include <cmath>

namespace pvp {
namespace chaos {
namespace {

// The ball has just left the cannon and has not moved yet. If the shot goes nearly straight down, the two would start
// inside each other, so the second one leans as far to the other side as it takes for them not to touch.
void Begin() {
    const std::vector<void*> balls = Balls();
    if (balls.size() != 1) return;
    void* const ball = balls[0];
    const Point cannon = Cannon(), from = Center(ball), speed = Speed(ball);
    const float dx = from.x - cannon.x, dy = from.y - cannon.y;
    const float reach = std::sqrt(dx * dx + dy * dy), fast = std::sqrt(speed.x * speed.x + speed.y * speed.y);
    if (reach < 1) return;
    const float apart = 2 * Radius(ball) + 2;
    const bool right = dx > 0 || (dx == 0 && (Random(0x201) & 1));
    float x = std::max(std::fabs(dx), std::min(apart - std::fabs(dx), 0.7f * reach));
    Point p{-dx, dy}, v{-speed.x, speed.y};
    if (x > std::fabs(dx)) {
        if (right) x = -x;
        const float y = std::sqrt(reach * reach - x * x);
        p = {x, y};
        v = {fast * x / reach, fast * y / reach};
    }
    AddBall({cannon.x + p.x, cannon.y + p.y}, v, ball);
}
Part Make() {
    Part p;
    p.begin = Begin;
    return p;
}

} // namespace
const Part kTwinCannons = Make();
} // namespace chaos
} // namespace pvp
