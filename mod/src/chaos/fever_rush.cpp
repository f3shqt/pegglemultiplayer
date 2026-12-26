// Fever Rush: 11 orange pegs instead of 25, and the last five count triple.
#include "rules.h"

namespace pvp {
namespace chaos {
namespace {

// Peggle's own multiplier goes by the pegs that are left, so with 11 it begins at x2, and soon there is x3, x5 and x10.
constexpr int kOranges = 11, kTriple = 5, kPoints = 100;

int Oranges() { return kOranges; }
// Between two shots there may be more. The game counts them by their color.
void Start() {
    if (!Started()) return;
    std::vector<Peg> orange;
    for (const Peg& p : Pegs()) if (TypeOf(p.object) == Orange) orange.push_back(p);
    for (uint32_t n = 0; orange.size() > static_cast<size_t>(kOranges); ++n) {
        const auto one = orange.begin() + Random(0x700 + n) % orange.size();
        SetType(one->object, Blue);
        Glow(one->object);
        orange.erase(one);
    }
}
void Hit(void*, void* peg, bool, bool first) {
    if (!first || !Lit(peg) || TypeOf(peg) != Orange || OrangesLeft() >= kTriple) return;
    AddToPeg(2 * kPoints * Multiplier());
    const Point p = Center(peg);
    SayAt("x3", {p.x, p.y - 18}, 0xFFFFD23A);
}
Part Make() {
    Part p;
    p.oranges = Oranges;
    p.start = Start;
    p.hit = Hit;
    return p;
}

} // namespace
const Part kFeverRush = Make();
} // namespace chaos
} // namespace pvp
