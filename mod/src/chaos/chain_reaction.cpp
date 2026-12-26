// Chain Reaction: a peg that a ball hits lights its nearest neighbors of the same color, and those light theirs.
#include "rules.h"
#include <algorithm>

namespace pvp {
namespace chaos {
namespace {

constexpr float kReach = 62;
constexpr size_t kNeighbors = 2;
constexpr int kDeep = 3;
constexpr uint32_t kSteps = 11;     // from one to the next

struct Next { void* peg; int depth; uint32_t step; };
std::vector<Next> g_next;           // in the order in which they light up

void Forget() { g_next.clear(); }

void Spread(void* peg, int depth) {
    const Point from = Center(peg);
    const int type = TypeOf(peg);
    struct Near { float far; void* peg; Point at; };
    std::vector<Near> near;
    for (const Peg& p : Pegs()) {
        if (p.object == peg || TypeOf(p.object) != type) continue;
        if (std::any_of(g_next.begin(), g_next.end(), [&](const Next& n) { return n.peg == p.object; })) continue;
        const Point at = Center(p.object);
        const float x = at.x - from.x, y = at.y - from.y, far = x * x + y * y;
        if (far < kReach * kReach) near.push_back({far, p.object, at});
    }
    // At the same distance the level's order counts.
    std::stable_sort(near.begin(), near.end(), [](const Near& a, const Near& b) { return a.far < b.far; });
    if (near.size() > kNeighbors) near.resize(kNeighbors);
    for (const Near& n : near) {
        g_next.push_back({n.peg, depth, chaos::Step() + kSteps});
        const float part = 1.0f / kSteps;
        Spark(from, {(n.at.x - from.x) * part, (n.at.y - from.y) * part}, type == Orange ? 0xFFAA44 : 0x88BBFF, kSteps + 4);
    }
}

void Hit(void*, void* peg, bool byPower, bool first) {
    if (!byPower && first && !Fever()) Spread(peg, 1);
}
// What is still to come when the last ball is gone does not happen any more, nor after the last orange peg.
void Step() {
    if (!Flying() || g_next.empty()) return;
    const std::vector<void*> balls = Balls();
    if (balls.empty() || Fever()) { Forget(); return; }
    const uint32_t now = chaos::Step();
    while (!g_next.empty() && g_next.front().step <= now) {
        const Next n = g_next.front();
        g_next.erase(g_next.begin());
        if (Lit(n.peg)) continue;
        Light(balls.front(), n.peg);
        if (Fever()) { Forget(); return; }
        Tone(static_cast<float>(4 * n.depth), 0.4f);
        if (n.depth < kDeep) Spread(n.peg, n.depth + 1);
    }
}
Part Make() {
    Part p;
    p.begin = p.loaded = Forget;
    p.hit = Hit;
    p.step = Step;
    return p;
}

} // namespace
const Part kChainReaction = Make();
} // namespace chaos
} // namespace pvp
