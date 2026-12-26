// Second Launch: the ball sticks to the first peg it hits, and the player shoots it again from there, in any direction.
#include "rules.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include "../pool/pool_art.h"

namespace pvp {
namespace chaos {
namespace {

enum { State, Left, Angle };        // in Data().data: one of the next line, the steps to choose, and the bits of the choice
enum { Before, Waits, Chosen, Done };
constexpr int kTime = 800;          // for the player. Peggle's bot takes less
constexpr int kBotTime = 90;
constexpr float kPi = 3.14159265f;

// Only during the shot, in which nothing is loaded.
struct { void *ball = nullptr, *peg = nullptr; Point from; bool held = false; } g;

int& Get(int which) { return Data().data[static_cast<size_t>(which)]; }
Point Along(float angle, float speed) { return {std::sin(angle) * speed, std::cos(angle) * speed}; }     // 0 is down
float Toward(Point from, Point to) { return std::atan2(to.x - from.x, to.y - from.y); }
// Not one that Peggle has taken away since the last step.
bool Here() {
    const std::vector<void*> balls = Balls();
    return std::find(balls.begin(), balls.end(), g.ball) != balls.end();
}
bool Good(float angle) { return std::isfinite(angle) && std::fabs(angle) <= kPi + 0.001f; }

void Begin() {
    for (int i : {State, Left, Angle}) Get(i) = 0;
    g = {};
}
void Hit(void* ball, void* peg, bool byPower, bool) {
    if (Get(State) != Before || byPower || !OrangesLeft()) return;      // the last orange peg ends it all
    Get(State) = Waits;
    Get(Left) = ByBot() ? kBotTime : kTime;
    g = {ball, peg, {}, false};
}
void Choose(float angle) {
    if (Get(State) != Waits) return;
    memcpy(&Get(Angle), &angle, sizeof angle);
    Get(State) = Chosen;
}
// Nobody has: to the nearest orange peg.
void ChooseForThem() {
    const Point at = Center(g.ball);
    float nearest = 0, angle = 0;
    for (const Peg& peg : Pegs()) {
        if (TypeOf(peg.object) != Orange) continue;
        const Point p = Center(peg.object);
        const float x = p.x - at.x, y = p.y - at.y, far = x * x + y * y;
        if (nearest > 0 && far >= nearest) continue;
        nearest = far;
        angle = Toward(at, p);
    }
    Choose(angle);
}

void Tick() {
    if (!Flying() || (Get(State) != Waits && Get(State) != Chosen)) return;
    if (!Here()) { Get(State) = Done; return; }
    const Point peg = Center(g.peg);
    if (!g.held) {
        const Point ball = Center(g.ball);
        g.from = {ball.x - peg.x, ball.y - peg.y};
        g.held = true;
        if (Mine()) SayAt("Aim again!", {ball.x, ball.y - 26});
    }
    // The peg may move, in some levels even out of the board. The ball stays between the walls, or it would be gone.
    const Point at = {std::clamp(peg.x + g.from.x, 14.0f, 636.0f), std::clamp(peg.y + g.from.y, 14.0f, 530.0f)};
    Hold(g.ball, at);
    if (Get(State) == Waits) {
        const int left = --Get(Left);
        if (left <= 0 || !OrangesLeft()) ChooseForThem();
        else if (Mine() && left <= 300 && left % 100 == 0) SayAt(std::to_string(left / 100), {at.x, at.y - 26});
    }
    // Not in a step that Peggle leaves out: the choice arrives with the number of a step, and those have the same one.
    if (Get(State) != Chosen || !Moving()) return;
    float angle = 0;
    memcpy(&angle, &Get(Angle), sizeof angle);
    LetGo(g.ball, Along(angle, ShotSpeed()));
    Get(State) = Done;
}

float Aimed() { return Toward(Center(g.ball), Mouse()); }
bool Click(float& value) {
    if (Get(State) != Waits || !g.held || !Here()) return false;
    value = Aimed();
    return true;
}
bool Valid(const Own& s) {
    // What the last shot has left there.
    for (size_t i = Angle + 1; i < s.data.size(); ++i) if (s.data[i]) return false;
    float angle = 0;
    memcpy(&angle, &s.data[Angle], sizeof angle);
    return s.data[State] >= Before && s.data[State] <= Done && s.data[Left] >= 0 && s.data[Left] <= kTime && Good(angle);
}

// The ball glows while it waits. Where the player chooses, Peggle's guide dots show the way.
void Draw(void* graphics) {
    namespace art = pool::art;
    if (!Flying() || Get(State) != Waits || !g.held || !Here() || Covered()) return;
    const Point ball = Center(g.ball), on = OnScreen(ball);
    art::Place glow;
    glow.x = on.x;
    glow.y = on.y;
    glow.sx = glow.sy = 1.0 + 0.12 * std::sin(Seconds() * 6);
    glow.tint = 0xA0FFE08A;
    glow.add = true;
    art::DrawAt(graphics, art::Pic::Glow, 0, glow);
    if (!Mine()) return;
    Point at = ball, v = Along(Aimed(), ShotSpeed());
    const std::vector<Peg> pegs = Pegs(true);
    constexpr int kDots = 14, kApart = 4;           // steps between two of them
    for (int i = 1; i <= kDots * kApart; ++i) {
        v.y += 0.05f;                               // gravity
        at = {at.x + v.x, at.y + v.y};
        if (at.x < 8 || at.x > 642 || at.y < 14) return;
        if (i > 3) for (const Peg& peg : pegs) {
            const Point p = Center(peg.object);
            if (peg.object != g.peg && Visible(peg.object) && std::hypot(p.x - at.x, p.y - at.y) < 15) return;
        }
        if (i % kApart || i == kApart) continue;    // the first one would lie on the ball
        // As large as the game draws them, and in its color.
        art::Place dot;
        dot.x = OnScreen(at).x;
        dot.y = OnScreen(at).y;
        dot.sx = dot.sy = 3;
        dot.angle = std::atan2(v.y, v.x);
        dot.tint = static_cast<uint32_t>(255 - 150 * i / (kDots * kApart)) << 24 | 0x64F0E1;
        art::DrawAt(graphics, art::Pic::GuidePoint, 0, dot);
    }
}

Part Make() {
    Part p;
    p.begin = Begin;
    p.hit = Hit;
    p.step = Tick;
    p.click = Click;
    p.chosen = Choose;
    p.takes = Good;
    p.valid = Valid;
    p.draw = Draw;
    return p;
}

} // namespace
const Part kSecondLaunch = Make();
} // namespace chaos
} // namespace pvp
