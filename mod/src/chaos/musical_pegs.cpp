// Musical Pegs: after every shot the pegs that are left swap their colors.
#include "rules.h"
#include <utility>

namespace pvp {
namespace chaos {
namespace {

// The game has just moved the purple peg and brought the next green one. Both take part, and so nothing of that is seen.
// Level makers mark the pegs that can become orange. The others may be out of reach, so they keep what they have.
void Turn() {
    std::vector<Peg> pegs;
    std::vector<int> types;
    for (const Peg& p : Pegs()) {
        if (!CanBeOrange(p.object)) continue;
        pegs.push_back(p);
        types.push_back(TypeOf(p.object));
    }
    for (size_t i = types.size(); i > 1; --i) std::swap(types[i - 1], types[Random(0x800 + static_cast<uint32_t>(i)) % i]);
    bool any = false;
    for (size_t i = 0; i < pegs.size(); ++i) {
        if (TypeOf(pegs[i].object) == types[i]) continue;
        SetType(pegs[i].object, types[i]);
        Glow(pegs[i].object);
        any = true;
    }
    if (!any) return;
    const float notes[] = {0, 4, 7, 12};
    for (int i = 0; i < 4; ++i) Tone(notes[i], 0.35f, 7 * i);
}
Part Make() {
    Part p;
    p.turn = Turn;
    return p;
}

} // namespace
const Part kMusicalPegs = Make();
} // namespace chaos
} // namespace pvp
