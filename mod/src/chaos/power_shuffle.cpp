// Power Shuffle: on every shot, the first peg starts a character's power. Players see before the shot which one it will be.
#include "rules.h"
#include "../pvp.h"

namespace pvp {
namespace chaos {
namespace {

enum { Next };                      // in Data().data: the power of the current turn
// These act at once and only in this shot, and play the same on both PCs.
constexpr struct { int power; const char* name; } kPowers[] = {
    {Multiball, "Multiball"}, {SpaceBlast, "Space Blast"}, {SpookyBall, "Spooky Ball"}, {FlowerPower, "Flower Power"}};
constexpr uint32_t kCount = sizeof kPowers / sizeof *kPowers;

bool g_used = false;                // in this shot

void Choose() { Data().data[Next] = kPowers[Random(0x301) % kCount].power; }
void Ready() { g_used = false; }

// A green peg already starts the player's own power, so ours waits for the next peg.
void Hit(void* ball, void* peg, bool byPower, bool first) {
    if (g_used || byPower || !first || TypeOf(peg) == Green || Fever()) return;
    g_used = true;
    StartPower(ball, peg, Data().data[Next]);
}
void Show(void* graphics) {
    if (Flying() || !Waiting()) return;
    for (const auto& p : kPowers) {
        if (p.power != Data().data[Next]) continue;
        const std::string text = std::string("Next: ") + p.name;
        const Point at = OnScreen({Cannon().x + 72, 22});
        game::DrawText(graphics, static_cast<int>(at.x), static_cast<int>(at.y), text, 0xFFC8FF8A, game::TextSize::Medium);
    }
}
bool Valid(const Own& s) {
    for (size_t i = 1; i < s.data.size(); ++i) if (s.data[i]) return false;
    for (const auto& p : kPowers) if (s.data[Next] == p.power) return true;
    return false;
}
Part Make() {
    Part p;
    p.start = p.turn = Choose;
    p.begin = p.loaded = Ready;
    p.hit = Hit;
    p.draw = Show;
    p.valid = Valid;
    return p;
}

} // namespace
const Part kPowerShuffle = Make();
} // namespace chaos
} // namespace pvp
