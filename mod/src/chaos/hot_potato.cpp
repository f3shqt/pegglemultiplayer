// Hot Potato: every new peg burns the ball's fuse. At the ninth it explodes like a Space Blast, and is gone.
#include "rules.h"
#include "../pvp.h"

namespace pvp {
namespace chaos {
namespace {

constexpr int kPegs = 9;

struct Fuse { Mark ball; int left; void* last; };   // the peg that burned the rest of it, from where it explodes
std::vector<Fuse> g_fuses;          // one for each ball of this shot that has hit a peg

void Forget() { g_fuses.clear(); }

// Only what a ball touches itself counts. So neither the explosion nor another power sets one off.
void Hit(void* ball, void* peg, bool byPower, bool first) {
    if (byPower || !first || Fever()) return;
    const Mark mark = MarkOf(ball);
    for (Fuse& f : g_fuses) {
        if (!(f.ball == mark)) continue;
        if (f.left > 0 && !--f.left) f.last = peg;
        return;
    }
    g_fuses.push_back({mark, kPegs - 1, nullptr});
}

// Not right in the hit: the game is still going through what its balls touch.
void Step() {
    if (!Flying()) return;
    for (void* ball : Balls()) {
        const Mark mark = MarkOf(ball);
        for (Fuse& f : g_fuses) {
            if (!(f.ball == mark) || f.left > 0 || Fever()) continue;
            Explode(ball, f.last);
            SayAt("Boom!", {Center(ball).x, Center(ball).y - 20});
            if (Fever()) break;             // it has lit the last orange peg, and the game needs its ball for the buckets
            if (Returns(ball)) { FallOut(ball); f.left = kPegs; }   // a Spooky Ball starts again, with a new fuse
            else RemoveBall(ball);
            break;
        }
    }
}
void Show(void* graphics) {
    if (!Flying() || Fever() || Closeup()) return;
    for (void* ball : Balls()) {
        const Mark mark = MarkOf(ball);
        int left = kPegs;
        for (const Fuse& f : g_fuses) if (f.ball == mark) left = f.left;
        if (left <= 0) continue;
        const Point at = OnScreen(Center(ball));
        game::DrawText(graphics, static_cast<int>(at.x) + 9, static_cast<int>(at.y) - 28, std::to_string(left),
                       left < 4 ? 0xFFFF8A6A : 0xFFFFFFFF, game::TextSize::Plain);
    }
}
Part Make() {
    Part p;
    p.begin = p.loaded = Forget;
    p.hit = Hit;
    p.step = Step;
    p.draw = Show;
    return p;
}

} // namespace
const Part kHotPotato = Make();
} // namespace chaos
} // namespace pvp
