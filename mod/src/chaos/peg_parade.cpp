// Peg Parade: the pegs circle the board, once in 39 seconds.
#include "rules.h"
#include <cmath>

namespace pvp {
namespace chaos {
namespace {

enum { Phase };                     // in Data().data: steps of this lap
constexpr int kLap = 3927;          // 0.16 of a radian in a second
constexpr double kPi = 3.14159265358979;

// They move along rectangles with round corners, all of them around the same middle and with the same shape. So a peg
// never leaves the outermost one, which keeps clear of the walls and the bucket, and neighbors stay neighbors.
constexpr double kX = 325, kY = 310, kWide = 314, kHigh = 203, kCorner = 100;    // half its size
constexpr double kFlatX = kWide - kCorner, kFlatY = kHigh - kCorner, kBend = kPi / 2 * kCorner, kQuarter = kFlatX + kFlatY + kBend;

// Around the cannon they all have a dent. A ball leaves it 92 from its hinge at (325, 30), and has to get past.
double Dent(double x) { return 40 * std::exp(-(x - kX) * (x - kX) / 5625) / (2 * kHigh); }
struct Place { double x, y; };
Place Dented(Place p) { return {p.x, p.y + Dent(p.x) * (kY + kHigh - p.y)}; }
Place Undented(Place p) { return {p.x, (p.y - Dent(p.x) * (kY + kHigh)) / (1 - Dent(p.x))}; }

// What part of the outermost rectangle's size the one through this place has. Seen from the middle.
double SizeAt(double x, double y) {
    x = std::fabs(x);
    y = std::fabs(y);
    if (x * kFlatY >= y * kWide) return x / kWide;
    if (y * kFlatX >= x * kHigh) return y / kHigh;
    const double pp = x * x + y * y, pc = x * kFlatX + y * kFlatY, cc = kFlatX * kFlatX + kFlatY * kFlatY - kCorner * kCorner;
    return pp / (pc + std::sqrt(std::fmax(0, pc * pc - pp * cc)));
}
// How far along the outermost one it is, clockwise from the middle of the right side.
double WayTo(double x, double y) {
    const double ax = std::fabs(x), ay = std::fabs(y);
    const double way = ay <= kFlatY ? ay : ax <= kFlatX ? kFlatY + kBend + kFlatX - ax : kFlatY + kCorner * std::atan2(ay - kFlatY, ax - kFlatX);
    return x >= 0 ? y >= 0 ? way : 4 * kQuarter - way : y >= 0 ? 2 * kQuarter - way : 2 * kQuarter + way;
}
struct Spot { double x, y, turn; };                 // and which way it goes there
Spot After(double way) {
    way = std::fmod(way, 4 * kQuarter);
    const int quarter = static_cast<int>(way / kQuarter) & 3;
    way -= quarter * kQuarter;
    if (quarter & 1) way = kQuarter - way;
    Spot s{kWide, way, kPi / 2};
    if (way >= kFlatY + kBend) s = {kFlatX - (way - kFlatY - kBend), kHigh, kPi};
    else if (way > kFlatY) {
        const double bend = (way - kFlatY) / kCorner;
        s = {kFlatX + kCorner * std::cos(bend), kFlatY + kCorner * std::sin(bend), bend + kPi / 2};
    }
    if (quarter == 1) return {-s.x, s.y, 2 * kPi - s.turn};
    if (quarter == 2) return {-s.x, -s.y, s.turn + kPi};
    if (quarter == 3) return {s.x, -s.y, 3 * kPi - s.turn};
    return s;
}

// Where each peg of the level was at the start. Both PCs find the same, and the phase says all the rest, so nothing is
// ever added up. A peg on a path of its own keeps it, and its path takes part.
struct Marcher { bool on = false; double size = 0, way = 0, turn = 0; float angle = 0; };
std::vector<Marcher> g_pegs;

void Start() {
    g_pegs.clear();
    for (const Peg& peg : Pegs(true)) {
        const Stand s = StandOf(peg.object);
        const Place at = Undented({s.at.x, s.at.y});
        const double x = at.x - kX, y = at.y - kY;
        Marcher m;
        m.size = SizeAt(x, y);
        // The rest stands still, like the pegs high up beside the cannon. They are outside of all this.
        m.on = !s.tied && m.size > 0.001 &&
               (s.wide || s.high ? m.size * kWide + s.wide <= kWide + 6 && m.size * kHigh + s.high <= kHigh + 12 &&
                                       m.size * kHigh + s.high <= 170 + 20 * (1 + m.size) : m.size <= 1);      // under the cannon
        if (m.on) {
            m.way = WayTo(x / m.size, y / m.size);
            m.turn = After(m.way).turn;
            m.angle = s.angle;
        }
        g_pegs.push_back(m);
    }
}

// They stay where they are.
void Stop() {
    const std::vector<Peg> pegs = Pegs(true);
    if (pegs.size() != g_pegs.size()) return;
    for (const Peg& peg : pegs) {
        const Stand s = StandOf(peg.object);
        if (g_pegs[static_cast<size_t>(peg.id)].on) SetStand(peg.object, s.at, s.angle);
    }
}
void March() {
    if (!Moving()) return;
    int& phase = Data().data[Phase];
    phase = (phase + 1) % kLap;
    const std::vector<Peg> pegs = Pegs(true);
    if (pegs.size() != g_pegs.size()) return;
    for (const Peg& peg : pegs) {
        const Marcher& m = g_pegs[static_cast<size_t>(peg.id)];
        if (!m.on) continue;
        const Spot s = After(m.way + 4 * kQuarter * phase / kLap);
        const Place at = Dented({kX + s.x * m.size, kY + s.y * m.size});
        SetStand(peg.object, {static_cast<float>(at.x), static_cast<float>(at.y)},
                 static_cast<float>(m.angle + s.turn - m.turn));
    }
}

bool Valid(const Own& s) {
    for (size_t i = 1; i < s.data.size(); ++i) if (s.data[i]) return false;
    return s.data[Phase] >= 0 && s.data[Phase] < kLap;
}

Part Make() {
    Part p;
    p.start = Start;
    p.stop = Stop;
    p.step = March;
    p.valid = Valid;
    return p;
}

} // namespace
const Part kPegParade = Make();
} // namespace chaos
} // namespace pvp
