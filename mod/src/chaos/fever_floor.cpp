// Fever Floor: Fever's five point buckets catch the ball on every shot. There is no free ball bucket.
//
// Every level has them, hidden until the last orange peg is gone. The game's own catching, its burst and its sound go
// with them. They are ordinary objects, so the saved board has them as well.
#include "rules.h"
#include <algorithm>

namespace pvp {
namespace chaos {
namespace {

template <class T> T& At(void* p, size_t offset) { return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + offset); }

constexpr size_t kBuckets = 5;
// The bucket's picture has numbers for 5,000, 10,000, 25,000, 50,000 and 100,000 only.
constexpr int kSide = 5000, kMiddle = 10000;
constexpr int kPyramid = 4;                 // one of the game's powers. It widens the bucket that isn't there
constexpr uint32_t kSetClock = 0x479980;    // object: (int). Puts it where its mover is at that time

enum { Before = kBuckets };                 // In Data().data: what each is worth in Fever, from left to right. Then how all was before
constexpr const char* kHidden[] = {"freeballcover", "bumperhole"};     // two bits for each, and above them the clock of the buckets
constexpr int kClock = 4, kLatest = 100000;
std::vector<void*> Buckets(const std::vector<void*>& all) {
    std::vector<void*> b;
    for (void* o : all) if (At<int>(o, 0x10) == 1 && Named(o, "fever")) b.push_back(o);
    std::sort(b.begin(), b.end(), [](void* p, void* q) { return At<float>(p, 0xF4) < At<float>(q, 0xF4); });
    b.resize(std::min(b.size(), kBuckets));
    return b;
}
int& Worth(void* bucket) { return At<int>(bucket, 0xF0); }

// Again in each step, because the pyramid, the last orange peg and a loaded board change some of it.
void Step() {
    const std::vector<void*> all = Objects(), buckets = Buckets(all);
    if (buckets.empty()) return;            // a level without them keeps its ordinary bucket
    for (void* o : all) {
        if (Named(o, "fever")) {
            if (At<uint8_t>(o, 0x24) && At<uint8_t>(o, 0x25)) continue;
            At<uint8_t>(o, 0x24) = At<uint8_t>(o, 0x25) = 1;
            if (void* mover = At<void*>(o, 0x48))       // half of its way is all the way up
                reinterpret_cast<void(__thiscall*)(void*, int)>(kSetClock)(o, At<int>(mover, 0x1C) / 2);
        } else if (Named(o, "freeball") || Named(o, "bumperhole")) {    // freeballcover too
            At<uint8_t>(o, 0x24) = At<uint8_t>(o, 0x25) = 0;
        }
    }
    const bool fever = Fever(), wide = TurnsLeft(kPyramid) > 0;
    for (size_t i = 0; i < buckets.size(); ++i) {
        const bool best = i == 2 || (wide && (i == 1 || i == 3));
        Worth(buckets[i]) = fever ? Data().data[i] : best ? kMiddle : kSide;
    }
}
void Start() {
    const std::vector<void*> buckets = Buckets(Objects());
    for (size_t i = 0; i < buckets.size(); ++i) Data().data[i] = Worth(buckets[i]);
    int before = buckets.empty() ? 0 : std::clamp(At<int>(buckets[0], 0x4C), 0, kLatest) << kClock;
    for (int i = 0; i < 2; ++i)
        for (void* o : Named(kHidden[i])) before |= (At<uint8_t>(o, 0x24) ? 1 : 0) << 2 * i | (At<uint8_t>(o, 0x25) ? 2 : 0) << 2 * i;
    Data().data[Before] = before;
    Step();
}
void Stop() {
    const std::vector<void*> all = Objects(), buckets = Buckets(all);
    if (buckets.empty()) return;
    for (size_t i = 0; i < buckets.size(); ++i) Worth(buckets[i]) = Data().data[i];
    const int before = Data().data[Before];
    for (void* o : all) {
        if (!Named(o, "fever")) continue;
        At<uint8_t>(o, 0x24) = At<uint8_t>(o, 0x25) = 0;
        if (At<void*>(o, 0x48)) reinterpret_cast<void(__thiscall*)(void*, int)>(kSetClock)(o, before >> kClock);
    }
    for (void* o : Named("freeball")) Switch(o, true);
    for (int i = 0; i < 2; ++i)
        for (void* o : Named(kHidden[i])) {
            At<uint8_t>(o, 0x24) = before >> 2 * i & 1;
            At<uint8_t>(o, 0x25) = before >> (2 * i + 1) & 1;
        }
    ShowBucket();
}
bool Valid(const Own& s) {
    for (size_t i = 0; i < s.data.size(); ++i) if (s.data[i] < 0 || s.data[i] > (i < kBuckets ? 100000 : i == Before ? (kLatest << kClock) + 15 : 0)) return false;
    return true;
}
Part Make() {
    Part p;
    p.start = Start;
    p.stop = Stop;
    p.step = Step;
    p.valid = Valid;
    return p;
}

} // namespace
const Part kFeverFloor = Make();
} // namespace chaos
} // namespace pvp
