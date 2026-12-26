// Bucket Brigade: three buckets instead of one.
//
// The two others are copies of all parts of Peggle's own bucket, under the same names. The game does everything by these
// names: catching, the cover of the fire and spooky balls, how far they go with a power, and how they sink for Fever.
// Only the pyramid stays with the first bucket. With three of them no ball could get past.
#include "rules.h"

namespace pvp {
namespace chaos {
namespace {

constexpr int kBuckets = 3;
// While they are not needed they have other names, so the game leaves them alone.
constexpr struct { const char *name, *spare; } kParts[] = {{"freeball", "chaosbucket"}, {"freeballcover", "chaoscover"}};
void Start() {
    std::vector<void*> parts;
    for (const auto& p : kParts) {
        const std::vector<void*> own = Named(p.name), spare = Named(p.spare);
        if (spare.empty()) { parts.insert(parts.end(), own.begin(), own.end()); continue; }
        // They come right behind their originals, see Copy.
        for (size_t i = 0; i < spare.size() && i / (kBuckets - 1) < own.size(); ++i) {
            Follow(spare[i], own[i / (kBuckets - 1)]);
            Shift(spare[i], static_cast<float>(i % (kBuckets - 1) + 1) / kBuckets);
            Rename(spare[i], p.name);
        }
    }
    for (int i = 1; i < kBuckets && !parts.empty(); ++i)
        for (void* o : Copy(parts)) Shift(o, static_cast<float>(i) / kBuckets);
}
void Stop() {
    for (const auto& p : kParts) {
        const std::vector<void*> all = Named(p.name);
        for (size_t i = 0; i < all.size(); ++i) {
            if (i % kBuckets == 0) continue;            // the original
            Switch(all[i], false);
            Rename(all[i], p.spare);
        }
    }
}
Part Make() {
    Part p;
    p.start = Start;
    p.stop = Stop;
    return p;
}

} // namespace
const Part kBucketBrigade = Make();
} // namespace chaos
} // namespace pvp
