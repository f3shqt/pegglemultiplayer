// Rubber Room: a ball keeps 99% of its speed when it bounces, not about 80% as in Peggle.
#include "rules.h"

namespace pvp {
namespace chaos {
namespace {

// After kEasing steps of a shot the walls and pegs get softer, and after kSoft they are Peggle's own again, so that
// every shot ends.
constexpr float kKeep = 0.99f, kPeggles = 0.8f;
constexpr uint32_t kEasing = 1000, kSoft = 2500;

float Bounce(void*, void*) {
    const uint32_t step = Step();
    if (step <= kEasing) return kKeep;
    if (step >= kSoft) return 0;
    return kKeep - (kKeep - kPeggles) * static_cast<float>(step - kEasing) / static_cast<float>(kSoft - kEasing);
}

Part Make() {
    Part p;
    p.bounce = Bounce;
    return p;
}

} // namespace
const Part kRubberRoom = Make();
} // namespace chaos
} // namespace pvp
