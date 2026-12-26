// Runaway Peg: a gold peg that is worth ten orange ones and moves to another place after every shot. Once caught it is gone.
//
// It is a round object of the board that the game does not know as a peg, so it never has to be cleared.
#include "rules.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace pvp {
namespace chaos {
namespace {

constexpr char kName[] = "chaosgold";
enum { X, Y };                                      // in Data().data: where it is, in whole pixels
constexpr int kPoints = 1000;                       // before Fever's multiplier. An orange peg has 100
constexpr float kRadius = 11;
constexpr int kLeft = 35, kRight = 615, kTop = 150, kBottom = 450, kGrid = 10;   // it can be here
constexpr int kColumns = 65, kRows = 46;            // of the whole board above the bucket, for the ways of a ball
constexpr float kBall = 6, kGap = 13;               // room around it, enough for a ball
constexpr float kAway = 120;                        // so far at least from its last place, if it can
constexpr int kSamples = 16;                        // of the way of something that moves
constexpr float kGlide = 77;                        // steps, only in the picture

constexpr uint32_t kRing = 0x650164, kDisc = 0x650474, kBurst = 0x650354, kSparkles = 0x6500F0, kAward = 0x6500B0;
constexpr float kVolume = 0.4f;

struct Looks {                                      // only for the picture
    Point from, caught;
    float moved = kGlide, age = 0, burst = 0;
} g_looks;

void* Gold() {
    const std::vector<void*> all = Named(kName);
    return all.empty() ? nullptr : all[0];
}

struct Obstacle { bool round; Box box; Point middle; float radius; };
std::vector<Obstacle> Obstacles(void* gold) {
    std::vector<Obstacle> all;
    for (void* o : Solids()) {
        if (o == gold) continue;
        const Box b = BoxOf(o);
        Obstacle one{Round(o), b, {(b.left + b.right) / 2, (b.top + b.bottom) / 2}, (b.right - b.left) / 2};
        if (Turns(o)) {                             // the circle that it turns in
            one.round = true;
            one.radius = std::sqrt((b.right - b.left) * (b.right - b.left) + (b.bottom - b.top) * (b.bottom - b.top)) / 2;
        }
        all.push_back(one);
        for (int i = 1; i < kSamples; ++i) {
            const Point p = Later(o, static_cast<float>(i) / kSamples);
            if (p.x == 0 && p.y == 0) continue;
            Obstacle then = one;
            then.middle = {one.middle.x + p.x, one.middle.y + p.y};
            then.box = {b.left + p.x, b.top + p.y, b.right + p.x, b.bottom + p.y};
            all.push_back(then);
        }
    }
    return all;
}
bool Free(const std::vector<Obstacle>& all, float x, float y, float room) {
    for (const Obstacle& o : all) {
        const float dx = o.round ? x - o.middle.x : std::max({o.box.left - x, 0.f, x - o.box.right});
        const float dy = o.round ? y - o.middle.y : std::max({o.box.top - y, 0.f, y - o.box.bottom});
        const float need = room + (o.round ? o.radius : 0);
        if (dx * dx + dy * dy < need * need) return false;
    }
    return true;
}

// Which places a ball can get to from the cannon, without hitting anything on the way: a peg in a closed ring of bricks
// would be no fun.
std::vector<char> Reached(const std::vector<Obstacle>& all) {
    std::vector<char> known(kColumns * kRows);      // 0: not looked at yet, 1: open, 2: closed
    std::vector<int> next;
    const auto look = [&](int c, int r) {
        if (c < 1 || c >= kColumns || r < 5 || r >= kRows || known[static_cast<size_t>(r * kColumns + c)]) return;
        const bool open = Free(all, static_cast<float>(c * kGrid), static_cast<float>(r * kGrid), kBall);
        known[static_cast<size_t>(r * kColumns + c)] = open ? 1 : 2;
        if (open) next.push_back(r * kColumns + c);
    };
    for (int c = 1; c < kColumns; ++c) look(c, 5);
    while (!next.empty()) {
        const int at = next.back(), c = at % kColumns, r = at / kColumns;
        next.pop_back();
        look(c - 1, r); look(c + 1, r); look(c, r - 1); look(c, r + 1);
    }
    return known;
}

// Another free place. If there is none, less room will do. On a very full board it stays where it is.
void Place(bool first) {
    void* const gold = Gold();
    if (!gold) return;
    const std::vector<Obstacle> all = Obstacles(gold);
    const std::vector<char> reached = Reached(all);
    const Point was = Center(gold);
    std::vector<Point> places;
    for (const float gap : {kGap, kGap, 7.f, 2.f}) {
        const bool far = !first && places.empty() && gap == kGap;
        for (int y = kTop; y <= kBottom; y += kGrid)
            for (int x = (kLeft + kGrid - 1) / kGrid * kGrid; x <= kRight; x += kGrid) {
                if (reached[static_cast<size_t>(y / kGrid * kColumns + x / kGrid)] != 1) continue;
                const Point p = {static_cast<float>(x), static_cast<float>(y)};
                const float dx = p.x - was.x, dy = p.y - was.y;
                if (far && dx * dx + dy * dy < kAway * kAway) continue;
                if (Free(all, p.x, p.y, kRadius + gap)) places.push_back(p);
            }
        if (!places.empty()) break;
    }
    if (places.empty()) { if (first) SwitchSolid(gold, false); return; }
    const Point to = places[Random(0x901) % places.size()];
    Move(gold, to);
    Data().data[X] = static_cast<int32_t>(to.x);
    Data().data[Y] = static_cast<int32_t>(to.y);
    g_looks.from = first ? to : was;
    g_looks.moved = first ? kGlide : 0;
}

void Start() {
    void* gold = Gold();
    if (gold) Move(gold, {325, 300});               // from the last time
    else gold = AddBumper(kName, {325, 300}, kRadius, 0xFFFFD23A);
    Switch(gold, false);                            // drawn below
    SwitchSolid(gold, true);
    g_looks = {};
    Data().data[X] = 325;
    Data().data[Y] = 300;
    Place(true);
}
void Stop() { if (void* gold = Gold()) SwitchSolid(gold, false); }
void Turn() {
    void* const gold = Gold();
    if (gold && Solid(gold)) Place(false);
}
void Step() {
    ++g_looks.age;
    g_looks.moved = std::min(kGlide, g_looks.moved + 1);
    g_looks.burst = std::max(0.f, g_looks.burst - 0.02f);
}
void Contact(void*, void* object) {
    if (object != Gold() || !Solid(object)) return;
    SwitchSolid(object, false);
    AddPeg(kPoints);
    std::string points = std::to_string(kPoints * Multiplier());
    points.insert(points.size() - 3, ",");
    const Point p = Center(object);
    SayAt("Runaway Peg! " + points, {std::clamp(p.x, 110.f, 540.f), p.y - 20}, 0xFFFFD84A);
    Sound(kAward, kVolume);
    g_looks.caught = p;
    g_looks.burst = 1;
}
bool Valid(const Own& s) {
    for (size_t i = 2; i < s.data.size(); ++i) if (s.data[i]) return false;
    return s.data[X] >= 0 && s.data[X] <= 650 && s.data[Y] >= 0 && s.data[Y] <= 560;
}

void Paint(void* g) {
    const Looks& l = g_looks;
    if (l.burst > 0) {
        const uint32_t light = static_cast<uint32_t>(l.burst * 230) << 24;
        Picture(g, kBurst, l.caught, 20 + 45 * (1 - l.burst), light | 0xFFC84A, true);
        for (int i = 0; i < 8; ++i) {
            const float angle = 0.785398f * static_cast<float>(i) + 0.3f, far = 12 + 40 * (1 - l.burst);
            const int cell[4] = {std::min(13, static_cast<int>((1 - l.burst) * 14)) * 20, 0, 20, 20};
            Picture(g, kSparkles, {l.caught.x + std::cos(angle) * far, l.caught.y + std::sin(angle) * far}, 10, light | 0xFFFFFF, true, cell);
        }
    }
    void* const gold = Gold();
    if (!gold || !Solid(gold)) return;
    Point p = Center(gold);
    const float t = l.moved / kGlide, left = (1 - t) * (1 - t) * (1 + 2 * t);       // starts and ends gently
    p = {p.x + (l.from.x - p.x) * left, p.y + (l.from.y - p.y) * left};
    const float pulse = 0.5f + 0.5f * std::sin(l.age * 0.05f);
    Picture(g, kBurst, p, 21 + 3 * pulse, static_cast<uint32_t>(130 + 60 * pulse) << 24 | 0xFFBE3C, true);
    Picture(g, kDisc, p, kRadius * 0.85f, 0xFFFFBE1E);
    Picture(g, kRing, p, kRadius * 0.6f, 0xFFFFE16E);
    Picture(g, kRing, p, kRadius, 0xFFFFCD32);
}
Part Make() {
    Part p;
    p.start = Start;
    p.stop = Stop;
    p.turn = Turn;
    p.step = Step;
    p.contact = Contact;
    p.valid = Valid;
    p.paint = Paint;
    return p;
}

} // namespace
const Part kRunawayPeg = Make();
} // namespace chaos
} // namespace pvp
