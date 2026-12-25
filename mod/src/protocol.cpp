// Wire format. Every frame is:
//   u32 length   (bytes after this field: type + body)
//   u8  type     (MsgType)
//   ...body      (little-endian, layout below)
// Decode treats the input as hostile. Encode clamps values so that whatever it
// produces is always accepted by Decode.
#include "pvp.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace pvp {
namespace {

constexpr size_t kMaxName = 24;
constexpr size_t kMaxPegs = 2048;
constexpr size_t kPegBytes = 2 + 1 + 1 + 4 + 4;
constexpr size_t kBoardHeader = 4 + 4 + 4 + 2;
constexpr size_t kMaxFrame = 32 * 1024;   // type + body
constexpr float kMaxCoord = 100000.0f;
constexpr int kMaxCount = 65535;          // orange / balls
constexpr uint32_t kMaxTally = 100000;    // shots / free balls in one level
constexpr uint32_t kMaxFlightMs = 60 * 60 * 1000;
constexpr float kFlightMargin = 50;       // how far outside the board a ball may be
constexpr float kFlightUnits = 16;        // steps per board unit

static_assert(1 + kBoardHeader + kMaxPegs * kPegBytes <= kMaxFrame, "a full board must fit in one frame");

class Writer {
public:
    explicit Writer(std::vector<uint8_t>& b) : b_(b) {}
    void U8(uint8_t v) { b_.push_back(v); }
    void U16(uint16_t v) { U8(uint8_t(v)); U8(uint8_t(v >> 8)); }
    void U32(uint32_t v) { U16(uint16_t(v)); U16(uint16_t(v >> 16)); }
    void F32(float v) { uint32_t u; std::memcpy(&u, &v, 4); U32(u); }
private:
    std::vector<uint8_t>& b_;
};

class Reader {
public:
    Reader(const uint8_t* p, size_t n) : p_(p), left_(n) {}
    bool U8(uint8_t& v) {
        if (left_ < 1) return false;
        v = *p_++; --left_;
        return true;
    }
    bool U16(uint16_t& v) {
        uint8_t a, b;
        if (!U8(a) || !U8(b)) return false;
        v = uint16_t(a | (b << 8));
        return true;
    }
    bool U32(uint32_t& v) {
        uint16_t a, b;
        if (!U16(a) || !U16(b)) return false;
        v = uint32_t(a) | (uint32_t(b) << 16);
        return true;
    }
    // Non-negative integer no larger than max.
    bool Int(int& v, int max) {
        uint32_t u;
        if (!U32(u) || u > uint32_t(max)) return false;
        v = int(u);
        return true;
    }
    bool Coord(float& v) {
        uint32_t u;
        if (!U32(u)) return false;
        std::memcpy(&v, &u, 4);
        return std::isfinite(v) && std::fabs(v) <= kMaxCoord;
    }
    size_t Left() const { return left_; }
private:
    const uint8_t* p_;
    size_t left_;
};

bool IsControl(unsigned char c) { return c < 0x20 || c == 0x7f; }

std::string CleanName(const std::string& in) {
    std::string s = in.substr(0, kMaxName);
    // Do not cut a UTF-8 character in half.
    if (in.size() > kMaxName && (uint8_t(in[kMaxName]) & 0xC0) == 0x80) {
        while (!s.empty() && (uint8_t(s.back()) & 0xC0) == 0x80) s.pop_back();
        if (!s.empty()) s.pop_back();
    }
    for (char& c : s)
        if (IsControl(uint8_t(c))) c = ' ';
    return s;
}

uint32_t Clamp(int v, int max) { return uint32_t(std::clamp(v, 0, max)); }

float CleanCoord(float v) {
    return std::isfinite(v) ? std::clamp(v, -kMaxCoord, kMaxCoord) : 0.0f;
}

void WriteBoard(Writer& w, const BoardState& b) {
    w.U32(Clamp(b.orangeLeft, kMaxCount));
    w.U32(Clamp(b.ballsLeft, kMaxCount));
    w.U32(Clamp(b.score, std::numeric_limits<int>::max()));
    const size_t n = std::min(b.pegs.size(), kMaxPegs);
    w.U16(uint16_t(n));
    for (size_t i = 0; i < n; ++i) {
        const Peg& p = b.pegs[i];
        w.U16(p.id);
        w.U8(uint8_t(p.type) <= uint8_t(PegType::Green) ? uint8_t(p.type) : 0);
        w.U8(p.cleared ? 1 : 0);
        w.F32(CleanCoord(p.x));
        w.F32(CleanCoord(p.y));
    }
}

bool ReadBoard(Reader& r, BoardState& b) {
    uint16_t n;
    if (!r.Int(b.orangeLeft, kMaxCount) || !r.Int(b.ballsLeft, kMaxCount) ||
        !r.Int(b.score, std::numeric_limits<int>::max()) || !r.U16(n))
        return false;
    // Check the size before allocating anything.
    if (n > kMaxPegs || r.Left() != n * kPegBytes) return false;
    b.pegs.resize(n);
    for (Peg& p : b.pegs) {
        uint8_t type, cleared;
        if (!r.U16(p.id) || !r.U8(type) || !r.U8(cleared) || !r.Coord(p.x) || !r.Coord(p.y)) return false;
        if (type > uint8_t(PegType::Green) || cleared > 1) return false;
        p.type = PegType(type);
        p.cleared = cleared != 0;
    }
    return true;
}

bool ReadRules(Reader& r, Rules& rules) {
    uint8_t mode, attacks, order;
    if (!r.U8(mode) || !r.U8(attacks) || !r.U8(rules.bestOf) || !r.U8(rules.balls) || !r.U8(order)) return false;
    if (mode > uint8_t(Mode::Coop) || attacks > 1 || order > 1) return false;
    if (rules.bestOf != 1) return false;                    // longer matches do not exist yet
    if (rules.balls < 1 || rules.balls > kMaxBalls) return false;
    rules.mode = Mode(mode);
    rules.attacks = attacks != 0;
    rules.inOrder = order != 0;
    return true;
}

// A Deal, in Start, Next and Rematch.
void WriteDeal(Writer& w, const Message& m) {
    w.U32(Clamp(m.level.stage, kStages - 1));
    w.U32(Clamp(m.level.level, kStageLevels - 1));
    w.U32(m.level.seed);
    w.U8(m.rules.mode == Mode::Coop ? 1 : 0);
    w.U8(m.rules.attacks ? 1 : 0);
    w.U8(1);                                // best of
    w.U8(std::clamp<uint8_t>(m.rules.balls, 1, kMaxBalls));
    w.U8(m.rules.inOrder ? 1 : 0);
    w.U32(m.deal);
    w.U8(m.fresh ? 1 : 0);
}

bool ReadDeal(Reader& r, Message& m) {
    uint8_t fresh;
    if (!r.Int(m.level.stage, kStages - 1) || !r.Int(m.level.level, kStageLevels - 1) || !r.U32(m.level.seed) ||
        !ReadRules(r, m.rules) || !r.U32(m.deal) || !r.U8(fresh) || fresh > 1) return false;
    m.fresh = fresh != 0;
    return true;
}

bool ReadTally(Reader& r, Tally& t) {
    return r.U32(t.shots) && r.U32(t.done) && r.U32(t.free) && r.U32(t.seen) &&
           t.shots <= kMaxTally && t.done <= t.shots && t.free <= kMaxTally && t.seen <= kMaxTally;
}

bool InFlightArea(float x, float y) {     // also false for NaN
    return x >= -kFlightMargin && x <= kBoardWidth + kFlightMargin &&
           y >= -kFlightMargin && y <= kBoardHeight + kFlightMargin;
}

// Leaves out what the other side would refuse.
void WriteFlight(Writer& w, const Flight& f) {
    std::vector<const FlightStep*> steps;
    for (const FlightStep& s : f.steps)
        if (s.ms <= kMaxFlightMs && (steps.empty() || s.ms > steps.back()->ms)) steps.push_back(&s);
    if (steps.size() > kMaxFlightSteps) steps.erase(steps.begin(), steps.end() - kMaxFlightSteps);
    w.U32(std::min(f.shot, kMaxTally));
    w.U8(uint8_t(steps.size()));
    for (const FlightStep* s : steps) {
        std::vector<BallAt> balls;
        for (const BallAt& b : s->balls)
            if (balls.size() < kMaxFlying && InFlightArea(b.x, b.y)) balls.push_back(b);
        w.U32(s->ms);
        w.U8(uint8_t(balls.size()));
        for (const BallAt& b : balls) {
            w.U16(b.id);
            w.U16(uint16_t(int16_t(std::lround(b.x * kFlightUnits))));
            w.U16(uint16_t(int16_t(std::lround(b.y * kFlightUnits))));
        }
    }
    std::vector<uint16_t> hits;
    for (uint16_t id : f.hits)
        if (hits.size() < kMaxFlightHits && id < kMaxPegs) hits.push_back(id);
    w.U8(uint8_t(hits.size()));
    for (uint16_t id : hits) w.U16(id);
}

bool ReadFlight(Reader& r, Flight& f) {
    uint8_t steps;
    if (!r.U32(f.shot) || f.shot > kMaxTally || !r.U8(steps) || steps > kMaxFlightSteps) return false;
    f.steps.resize(steps);
    for (size_t i = 0; i < f.steps.size(); ++i) {
        FlightStep& s = f.steps[i];
        uint8_t balls;
        if (!r.U32(s.ms) || s.ms > kMaxFlightMs || (i && s.ms <= f.steps[i - 1].ms)) return false;
        if (!r.U8(balls) || balls > kMaxFlying) return false;
        s.balls.resize(balls);
        for (BallAt& b : s.balls) {
            uint16_t x, y;
            if (!r.U16(b.id) || !r.U16(x) || !r.U16(y)) return false;
            b.x = float(int16_t(x)) / kFlightUnits;
            b.y = float(int16_t(y)) / kFlightUnits;
            if (!InFlightArea(b.x, b.y)) return false;
        }
    }
    uint8_t hits;
    if (!r.U8(hits) || hits > kMaxFlightHits || r.Left() != hits * 2u) return false;
    f.hits.resize(hits);
    for (uint16_t& id : f.hits)
        if (!r.U16(id) || id >= kMaxPegs) return false;
    return true;
}

bool ReadBody(Reader& r, Message& m) {
    switch (m.type) {
    case MsgType::Hello: {
        uint8_t n;
        if (!r.U16(m.version) || !r.U8(n) || n > kMaxName || r.Left() != n) return false;
        for (uint8_t i = 0; i < n; ++i) {
            uint8_t c;
            if (!r.U8(c) || IsControl(c)) return false;
            m.name.push_back(char(c));
        }
        return true;
    }
    case MsgType::Start:
    case MsgType::Next:
    case MsgType::Rematch:
        return ReadDeal(r, m);
    case MsgType::Board:
        return ReadBoard(r, m.board);
    case MsgType::Attack:
        return r.U16(m.count) && r.U32(m.seq);
    case MsgType::Tally:
        return ReadTally(r, m.tally);
    case MsgType::Flight:
        return ReadFlight(r, m.flight);
    case MsgType::Ready:
    case MsgType::Finished:
    case MsgType::OutOfBalls:
    case MsgType::Bye:
    case MsgType::Ping:
    case MsgType::Pong:
    case MsgType::Forfeit:
        return true;
    }
    return false;
}

} // namespace

std::vector<uint8_t> Encode(const Message& m) {
    std::vector<uint8_t> out;
    Writer w(out);
    w.U32(0); // length, filled in below
    w.U8(uint8_t(m.type));
    switch (m.type) {
    case MsgType::Hello: {
        const std::string name = CleanName(m.name);
        w.U16(m.version);
        w.U8(uint8_t(name.size()));
        out.insert(out.end(), name.begin(), name.end());
        break;
    }
    case MsgType::Start:
    case MsgType::Next:
    case MsgType::Rematch:
        WriteDeal(w, m);
        break;
    case MsgType::Board:
        WriteBoard(w, m.board);
        break;
    case MsgType::Attack:
        w.U16(m.count);
        w.U32(m.seq);
        break;
    case MsgType::Tally: {
        const uint32_t shots = std::min(m.tally.shots, kMaxTally);
        w.U32(shots);
        w.U32(std::min(m.tally.done, shots));
        w.U32(std::min(m.tally.free, kMaxTally));
        w.U32(std::min(m.tally.seen, kMaxTally));
        break;
    }
    case MsgType::Flight:
        WriteFlight(w, m.flight);
        break;
    default:
        break;
    }
    const uint32_t len = uint32_t(out.size() - 4);
    for (int i = 0; i < 4; ++i) out[i] = uint8_t(len >> (8 * i));
    return out;
}

DecodeResult Decode(std::vector<uint8_t>& buf, Message& out) {
    if (buf.size() < 4) return DecodeResult::NeedMore;
    const uint32_t len = uint32_t(buf[0]) | uint32_t(buf[1]) << 8 | uint32_t(buf[2]) << 16 | uint32_t(buf[3]) << 24;
    if (len < 1 || len > kMaxFrame) return DecodeResult::Bad;
    if (buf.size() < 5) return DecodeResult::NeedMore;
    if (buf[4] < uint8_t(MsgType::Hello) || buf[4] > uint8_t(MsgType::Next)) return DecodeResult::Bad;
    if (buf.size() - 4 < len) return DecodeResult::NeedMore;

    Message m;
    m.type = MsgType(buf[4]);
    Reader r(buf.data() + 5, len - 1);
    if (!ReadBody(r, m) || r.Left() != 0) return DecodeResult::Bad;

    out = std::move(m);
    buf.erase(buf.begin(), buf.begin() + 4 + len);
    return DecodeResult::Ok;
}

} // namespace pvp
