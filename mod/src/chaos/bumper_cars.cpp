// Bumper Cars: three bumpers with the faces of Peggle's characters drive from side to side.
//
// They are Peggle's own round bumpers with the bucket's way of moving, so a ball meets them as it meets a bumper of a
// level. They drive over the pegs, and only balls hit them. Each lane is where it covers the fewest pegs.
#include "rules.h"

#include <algorithm>
#include <cmath>

namespace pvp {
namespace chaos {
namespace {

constexpr char kName[] = "chaoscar";
constexpr int kCars = 3, kFaces = 10;                       // in Data().data: whose face each car has
constexpr float kRadius = 21;
constexpr float kLanes[kCars] = {210, 320, 430}, kNear = 40, kTop = 165, kBottom = 445, kApart = 72;
constexpr uint32_t kColors[kCars] = {0xFFFF5A4A, 0xFF4AD0FF, 0xFFFFD23A};
constexpr float kMiddle = 325;
constexpr int kReach = 284;                                 // leaves 20 pixels to the wall. A ball needs 12
constexpr uint32_t kSlowest = 75, kFastest = 100;           // pixels in a second, on average. Half as much again in the middle
constexpr float kPush = 3.3f, kCarry = 0.9f;                // pixels in a step: at least so fast away, and so much with the car

constexpr uint32_t kFacePictures = 0x64FF64, kFace = 61, kRing = 0x650164, kGlow = 0x650370, kDisc = 0x650474;
constexpr uint32_t kBounce = 0x6502BC;                      // SOUND_RICHOCHET, Peggle's sound for bumpers
constexpr float kVolume = 0.35f;

struct Looks { float hit = 0; float way = 1; } g_looks[kCars];     // only for the picture

// How many pegs a car on this lane drives over. Other things of the level count too.
int Covered(const std::vector<void*>& solids, float y) {
    int n = 0;
    for (void* o : solids) {
        const Box b = BoxOf(o);
        if (b.left > -5 && b.right < 655) n += b.top < y + kRadius && b.bottom > y - kRadius;
    }
    return n;
}

void Start() {
    const std::vector<void*> solids = Solids(), parked = Named(kName);     // from the last time, and not solid
    const uint32_t faces = Random(0x801) % kFaces;
    float above = 0;
    for (int i = 0; i < kCars; ++i) {
        const uint32_t n = 0x810 + 0x10 * static_cast<uint32_t>(i);
        int best = 1 << 20;
        uint32_t equal = 0;
        float lane = kLanes[i];
        for (float y = std::max({kTop, kLanes[i] - kNear, above + kApart}); y <= std::min(kBottom, kLanes[i] + kNear); y += 4) {
            const int covered = Covered(solids, y);
            if (covered > best) continue;
            if (covered < best) { best = covered; equal = 0; }
            ++equal;
            if (Random(n + 0x100 + equal) % equal == 0) lane = y;           // each of the equal ones is as likely
        }
        above = lane;
        const uint32_t speed = kSlowest + Random(n) % (kFastest - kSlowest + 1);
        const int period = static_cast<int>(4 * kReach * 100 / speed);
        void* car = static_cast<size_t>(i) < parked.size() ? parked[static_cast<size_t>(i)] : AddBumper(kName, {kMiddle, lane}, kRadius, kColors[i]);
        Switch(car, true);
        Drive(car, Across, {kMiddle, lane}, kReach, period, static_cast<int>(Random(n + 1) % static_cast<uint32_t>(period)));
        Data().data[static_cast<size_t>(i)] = static_cast<int>((faces + static_cast<uint32_t>(i) * 3) % kFaces);
        g_looks[i] = {};
    }
}
void Stop() { for (void* car : Named(kName)) Switch(car, false); }
void Step() {
    const std::vector<void*> cars = Named(kName);
    for (size_t i = 0; i < cars.size() && i < kCars; ++i) {
        const float x = Speed(cars[i]).x;
        g_looks[i].hit = std::max(0.f, g_looks[i].hit - 0.04f);
        g_looks[i].way += (std::clamp(x * 4, -1.f, 1.f) - g_looks[i].way) * 0.2f;
    }
}
void Contact(void* ball, void* object) {
    const std::vector<void*> cars = Named(kName);
    for (size_t i = 0; i < cars.size() && i < kCars; ++i) {
        if (cars[i] != object) continue;
        const Point c = Center(object), b = Center(ball);
        const float dx = b.x - c.x, dy = b.y - c.y, far = std::sqrt(dx * dx + dy * dy);
        if (!(far > 1)) return;
        Point v = Speed(ball);
        const float more = std::max(0.f, kPush - (v.x * dx + v.y * dy) / far);
        v.x += more * dx / far + (Speed(object).x < 0 ? -kCarry : kCarry);
        v.y += more * dy / far;
        SetSpeed(ball, v);
        g_looks[i].hit = 1;
        Sound(kBounce, kVolume);
        return;
    }
}
bool Valid(const Own& s) {
    for (size_t i = 0; i < s.data.size(); ++i) if (s.data[i] < 0 || s.data[i] >= (i < kCars ? kFaces : 1)) return false;
    return true;
}
// The game has drawn its bumper there already. The face covers its middle, and the ring once more the face's corners.
void Paint(void* g) {
    const std::vector<void*> cars = Named(kName);
    for (size_t i = 0; i < cars.size() && i < kCars; ++i) {
        const Point p = Shown(cars[i]);
        const Looks& l = g_looks[i];
        const float big = 1 + 0.18f * l.hit;
        const int face[4] = {Data().data[i] * static_cast<int>(kFace), 0, kFace, kFace};
        for (const float y : {-7.f, 7.f}) Picture(g, kDisc, {p.x + l.way * 20 * big, p.y + y}, 3.5f, 0xFFFFF6C0);
        Picture(g, kFacePictures, p, 14 * big, 0xFFFFFFFF, false, face);
        Picture(g, kRing, p, kRadius * big, kColors[i]);
        if (l.hit > 0) Picture(g, kGlow, p, 38 * big, static_cast<uint32_t>(l.hit * 200) << 24 | (kColors[i] & 0xFFFFFF), true);
    }
}
Part Make() {
    Part p;
    p.start = Start;
    p.stop = Stop;
    p.step = Step;
    p.contact = Contact;
    p.valid = Valid;
    p.paint = Paint;
    return p;
}

} // namespace
const Part kBumperCars = Make();
} // namespace chaos
} // namespace pvp
