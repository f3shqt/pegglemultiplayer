// Encore: every ball that falls out drops in from the top once more, as a Spooky Ball does.
#include "rules.h"
#include <algorithm>

namespace pvp {
namespace chaos {
namespace {

std::vector<Mark> g_had;            // the balls that have had theirs in this shot

void Forget() { g_had.clear(); }

// Peggle looks for Spooky Balls below the board in each step, and takes other balls away 10 lower. So a ball becomes one
// only when it is as good as out. The bucket stays open and can still catch it before that, and Renfield's own Spooky Ball
// comes on top: that one returns first.
void Step() {
    if (!Flying() || Fever()) return;
    for (void* ball : Balls()) {
        const float speed = Speed(ball).y;
        if (Returns(ball) || speed <= 0 || Center(ball).y - Radius(ball) < Height() - std::max(12.0f, 2 * speed + 2)) continue;
        const Mark mark = MarkOf(ball);
        if (std::find(g_had.begin(), g_had.end(), mark) != g_had.end()) continue;
        g_had.push_back(mark);
        MakeReturn(ball);
        SayAt("Encore!", {Center(ball).x, 40});
    }
}
Part Make() {
    Part p;
    p.begin = Forget;
    p.loaded = Forget;
    p.step = Step;
    return p;
}

} // namespace
const Part kEncore = Make();
} // namespace chaos
} // namespace pvp
