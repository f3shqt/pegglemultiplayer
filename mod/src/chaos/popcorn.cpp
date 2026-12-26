// Popcorn: a blue peg that was hit pops back up in the same shot, and can be hit again.
#include "rules.h"
#include <algorithm>

namespace pvp {
namespace chaos {
namespace {

constexpr int kSteps = 180;             // after the hit
constexpr int kEach = 3;                // times for one peg in a shot
constexpr uint32_t kLast = 3000;        // steps after the launch. No more from then on, so that every shot ends
constexpr float kRoom = 4;              // between the peg and a ball, or it waits

std::vector<uint8_t> g_popped;          // how often, for each peg of the level's list

void Forget() { g_popped.clear(); }

bool Free(void* peg, const std::vector<void*>& balls) {
    const Box box = BoxOf(peg);
    for (void* ball : balls) {
        const Point p = Center(ball);
        const float x = std::max({box.left - p.x, p.x - box.right, 0.0f}), y = std::max({box.top - p.y, p.y - box.bottom, 0.0f});
        const float room = Radius(ball) + kRoom;
        if (x * x + y * y < room * room) return false;
    }
    return true;
}

// A peg that Peggle has already taken away, because a ball was stuck on it, stays away. The rest of them just stay lit
// when the shot ends, as ever.
void Step() {
    if (!Flying() || Fever() || chaos::Step() > kLast) return;
    const std::vector<void*> balls = Balls();
    if (balls.empty()) return;
    for (const Peg& p : Pegs(true)) {
        if (TypeOf(p.object) != Blue || !Lit(p.object) || SinceHit(p.object) < kSteps) continue;
        const size_t id = static_cast<size_t>(p.id);
        if (g_popped.size() <= id) g_popped.resize(id + 1);
        if (g_popped[id] >= kEach || !Free(p.object, balls) || !Unlight(p.object)) continue;
        ++g_popped[id];
        Glow(p.object);
        const Point at = Center(p.object);
        for (const float x : {-1.4f, 0.0f, 1.4f}) Spark({at.x + 5 * x, at.y - 8}, {x, x == 0 ? -1.8f : -1.1f}, 0xFFFFFF, 16);
        Tone(14, 0.25f);
    }
}
Part Make() {
    Part p;
    p.begin = p.loaded = Forget;
    p.step = Step;
    return p;
}

} // namespace
const Part kPopcorn = Make();
} // namespace chaos
} // namespace pvp
