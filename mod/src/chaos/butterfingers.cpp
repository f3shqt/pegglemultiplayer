// Butterfingers, from a green peg of the other player: this turn the cannon sways, slowly enough to time the shot.
#include "rules.h"
#include <cmath>

namespace pvp {
namespace chaos {
namespace {

double Sway(double seconds) { return 0.17 * std::sin(2.3 * seconds) + 0.07 * std::sin(3.9 * seconds); }     // radians

// Only on this PC, where the shot's angle comes from. It travels with the shot.
struct {
    int steps = 0;                  // of this turn's swaying
    float middle = 0, set = 0;      // where the player aims, and where we have turned the cannon
    int say = 0;                    // steps until this turn's text
} g;

void Turn() {
    g = {};
    if (Now(Butterfingers)) g.say = 40;             // the board has settled, and the other PC's has been compared
}
void Tick() {
    if (g.say && !Flying() && --g.say == 0) SayAt("Butterfingers!", {325, 130}, 0xFFC8FF8A);
}
void Loaded() { g.steps = 0; }

// The mouse sets the middle, and so do the keys and the wheel, which add to the present angle.
void Aiming() {
    if (!Now(Butterfingers)) return;
    if (AimAtMouse() || !g.steps) g.middle = Aim();
    else if (Aim() != g.set) g.middle = SetAim(g.middle + Aim() - g.set);
    g.set = SetAim(g.middle + static_cast<float>(Sway(++g.steps / 100.0)));
}
// The bot looks for its shot on a cannon that stands still. So it shoots as at some moment of the swaying.
float Slip() { return Now(Butterfingers) ? static_cast<float>(Sway(Random(0x42555454) % 5000 / 100.0)) : 0; }

Part Make() {
    Part p;
    p.turn = Turn;
    p.step = Tick;
    p.loaded = Loaded;
    p.aiming = Aiming;
    p.slip = Slip;
    return p;
}

} // namespace
const Part kButterfingers = Make();
} // namespace chaos
} // namespace pvp
