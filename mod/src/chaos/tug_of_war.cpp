// Tug of War: one bar for both. Whoever pulls it all the way wins at once.
#define NOMINMAX
#include <windows.h>
#undef DrawText
#include <algorithm>
#include <cmath>
#include "rules.h"
#include "../pvp.h"

namespace pvp {
namespace chaos {
namespace {

// One has to pull so many points further than the other player: with 3 balls, and more for each ball above that. With
// more than 7 the orange pegs run out before the balls do. About half of the boards end by the bar with these.
constexpr int kLimit = 20000, kMorePerBall = 4000, kMostBalls = 7;

enum { Gap, Limit, First };         // in Data().data. Gap: the head start, player 1's minus player 2's

void Start() {
    auto& d = Data().data;
    d[Gap] = ScoreOf(0) - ScoreOf(1);
    d[Limit] = kLimit + kMorePerBall * std::clamp(std::max(BallsOf(0), BallsOf(1)) - 3, 0, kMostBalls - 3);
    d[First] = Player();
}
// The winner is whoever has more points. So against a head start one has to pull at least as far as to be in the lead.
int Way(const Own& s, int player) {
    const int start = player == 0 ? -s.data[Gap] : s.data[Gap];     // it can begin in the middle of a game, with any lead
    return std::max(s.data[Limit], std::min(start, INT32_MAX - 1) + 1);
}
// From -1, player 2 has won, to 1, player 1 has. A head start only moves the ends: the bar begins in the middle.
double Pull(int points) {
    const Own& s = Data();
    const int64_t d = int64_t(points) - s.data[Gap];
    return std::clamp(static_cast<double>(d) / Way(s, d < 0), -1.0, 1.0);
}
// Only when both have had the same number of turns.
bool Decided() {
    return Player() != Data().data[First] && std::fabs(Pull(ScoreOf(0) - ScoreOf(1))) >= 1;
}
bool Valid(const Own& s) {
    for (size_t i = 3; i < s.data.size(); ++i) if (s.data[i]) return false;
    return s.data[Gap] >= -INT32_MAX && s.data[Limit] >= kLimit && s.data[Limit] <= 100000 &&
           (s.data[First] == 0 || s.data[First] == 1);
}

// ------------------------------------------------------------- the bar
// Behind the pegs, so that it hides none of them, and just lower than the cannon reaches.
constexpr int kX = 175, kY = 119, kWide = 300, kHigh = 13;
double g_shown = 0, g_last = 0;

double Clock() {
    LARGE_INTEGER f, t;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) / static_cast<double>(f.QuadPart);
}
// It moves with the points of the shot that is on, as they come.
void Draw(void* g) {
    if (!Data().data[Limit]) return;                    // the board is still being made
    int points = ScoreOf(0) - ScoreOf(1);
    if (Flying() && Counting()) points += Player() == 0 ? ShotScore() : -ShotScore();
    const double to = Pull(points), now = Clock(), dt = std::clamp(now - g_last, 0.0, 0.1);
    g_last = now;
    g_shown += (to - g_shown) * (1 - std::exp(-7 * dt));
    if (std::fabs(to - g_shown) < 0.002) g_shown = to;
    const int left = static_cast<int>(std::lround(kWide * (1 + g_shown) / 2));
    if (!game::DrawArt(g, game::Art::Plate, 0, kX - 5, kY - 5, kWide + 10, kHigh + 10, 0xE0101F5C))
        game::FillRect(g, kX - 2, kY - 2, kWide + 4, kHigh + 4, 0xE0101F5C);
    game::FillRect(g, kX, kY, left, kHigh, kPlayer1Color);
    game::FillRect(g, kX + left, kY, kWide - left, kHigh, kPlayer2Color);
    game::FillRect(g, kX, kY + 1, kWide, 4, 0x60FFFFFF);            // light from above, as on the game's own tubes
    game::FillRect(g, kX, kY + kHigh - 4, kWide, 4, 0x38000020);
    game::FillRect(g, kX + kWide / 2 - 1, kY, 2, kHigh, 0x70101F5C);
    const int knob = kX + left;
    if (!game::DrawArt(g, game::Art::Ball, 0, knob - 11, kY + kHigh / 2 - 11, 22, 22))
        game::FillRect(g, knob - 3, kY - 3, 6, kHigh + 6, 0xFFFFFFFF);
}
Part Make() {
    Part p;
    p.start = Start;
    p.decided = Decided;
    p.valid = Valid;
    p.behind = Draw;
    return p;
}

} // namespace
const Part kTugOfWar = Make();
} // namespace chaos
} // namespace pvp
