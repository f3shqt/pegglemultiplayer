// Bodyguard: on the turn of the player who got it, a small bumper circles the purple peg and keeps the ball away.
//
// It is there on every board of Chaos Mode, but switched off, so nothing has to be added in the middle of a match.
#include "rules.h"

namespace pvp {
namespace chaos {
namespace {

constexpr char kName[] = "chaosguard";
constexpr float kRadius = 12;
constexpr int kReach = 33, kPeriod = 203;           // 3.1 radians in a second
constexpr uint32_t kColor = 0xFFE07CFF, kGlow = 0x650370, kBounce = 0x6502BC;
constexpr float kVolume = 0.3f;

float g_glow = 0;                                   // only for the picture

void* Guard() {
    const std::vector<void*> all = Named(kName);
    return all.empty() ? nullptr : all[0];
}
void* PurplePeg() {
    for (const Peg& p : Pegs()) if (TypeOf(p.object) == Purple) return p.object;
    return nullptr;
}

void Start() {
    void* guard = AddBumper(kName, {325, 300}, kRadius, kColor);
    Drive(guard, Around, {325, 300}, kReach, kPeriod);
    Switch(guard, false);
    g_glow = 0;
}
void Turn() {
    void* const guard = Guard();
    void* const peg = Now(Bodyguard) ? PurplePeg() : nullptr;
    if (!guard) return;
    Switch(guard, peg != nullptr);
    if (!peg) return;
    const Point p = Center(peg);
    Steer(guard, p);
    Shift(guard, 0);
    SayAt("Bodyguard!", {p.x, p.y - 45}, 0xFFFF9CFF);
    g_glow = 1;
}
void Step() {
    g_glow = g_glow > 0.02f ? g_glow - 0.02f : 0;
    void* const guard = Guard();
    if (!guard || !Solid(guard)) return;
    if (void* peg = PurplePeg()) Steer(guard, Center(peg));     // some pegs move
    else Switch(guard, false);                      // hit: its work is done
}
void Contact(void*, void* object) {
    if (object != Guard()) return;
    g_glow = 1;
    Sound(kBounce, kVolume, 3);
}
void Paint(void* g) {
    void* const guard = g_glow > 0 ? Guard() : nullptr;
    if (guard && Solid(guard)) Picture(g, kGlow, Shown(guard), 26, static_cast<uint32_t>(g_glow * 200) << 24 | (kColor & 0xFFFFFF), true);
}
Part Make() {
    Part p;
    p.start = Start;
    p.turn = Turn;
    p.step = Step;
    p.contact = Contact;
    p.paint = Paint;
    return p;
}

} // namespace
const Part kBodyguard = Make();
} // namespace chaos
} // namespace pvp
