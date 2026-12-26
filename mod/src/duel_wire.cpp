// Bytes of a duel::Packet: u8 kind, then the fields below, little-endian. One layout serves
// both directions, so the two can't drift apart. Decode treats its input as hostile. Encode
// limits values so that Decode accepts the result; only the angles go out as they are.
#include "duel.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace pvp {
namespace duel {
namespace {

constexpr int32_t kMaxPoints = INT32_MAX;  // as far as Peggle can count. Chaos Mode is meant to get there
constexpr int32_t kMaxTurnBalls = 99;
constexpr int kMostWins = 2;                // in a match that still goes on: best of 5

class Writer {
public:
    explicit Writer(std::vector<uint8_t>& b) : b_(b) {}
    bool U32(uint32_t v) {
        for (int i = 0; i < 4; ++i) b_.push_back(uint8_t(v >> (8 * i)));
        return true;
    }
    bool Byte(int v, int max) { b_.push_back(uint8_t(std::clamp(v, 0, max))); return true; }
    bool Flag(bool v) { return Byte(v, 1); }
    bool Int(int32_t v) { return U32(uint32_t(v)); }
    bool Count(int32_t v, int32_t max) { return Int(std::clamp(v, 0, max)); }
    bool Angle(float v) { uint32_t u; std::memcpy(&u, &v, 4); return U32(u); }
    bool Winner(int8_t v) { return Byte(v + 1, kPlayers); }
    bool Board(const State& s) {            // one that is too big goes without its bytes
        const size_t n = s.bytes.size() <= kMaxState ? s.bytes.size() : 0;
        U32(s.hash);
        U32(uint32_t(n));
        b_.insert(b_.end(), s.bytes.begin(), s.bytes.begin() + ptrdiff_t(n));
        return true;
    }
private:
    std::vector<uint8_t>& b_;
};

class Reader {
public:
    explicit Reader(const std::vector<uint8_t>& b) : p_(b.data()), left_(b.size()) {}
    bool U32(uint32_t& v) {
        if (left_ < 4) return false;
        v = uint32_t(p_[0]) | uint32_t(p_[1]) << 8 | uint32_t(p_[2]) << 16 | uint32_t(p_[3]) << 24;
        Skip(4);
        return true;
    }
    template <class T> bool Byte(T& v, int max) {
        if (left_ < 1 || *p_ > max) return false;
        v = T(*p_);
        Skip(1);
        return true;
    }
    bool Flag(bool& v) { uint8_t b; if (!Byte(b, 1)) return false; v = b != 0; return true; }
    bool Int(int32_t& v) { uint32_t u; if (!U32(u)) return false; v = int32_t(u); return true; }
    bool Count(int32_t& v, int32_t max) { return Int(v) && v >= 0 && v <= max; }
    bool Angle(float& v) {
        uint32_t u;
        if (!U32(u)) return false;
        std::memcpy(&v, &u, 4);
        return std::isfinite(v);
    }
    bool Winner(int8_t& v) { if (!Byte(v, kPlayers)) return false; --v; return true; }
    bool Board(State& s) {                  // always the last field, so its size must fit exactly
        uint32_t n;
        if (!U32(s.hash) || !U32(n) || n > kMaxState || n != left_) return false;
        s.bytes.assign(p_, p_ + n);
        Skip(n);
        return true;
    }
    size_t Left() const { return left_; }
private:
    void Skip(size_t n) { p_ += n; left_ -= n; }
    const uint8_t* p_;
    size_t left_;
};

template <class Io, class R> bool RuleFields(Io& io, R& rules) {
    for (int i = 0; i < RuleCount; ++i)
        if (!io.Byte(rules[size_t(i)], kRules[i].count - 1)) return false;
    return true;
}

template <class Io, class S> bool SetupFields(Io& io, S& s) {
    return io.U32(s.id) && io.Byte(s.level.stage, kStages - 1) && io.Byte(s.level.level, kStageLevels - 1) &&
           io.U32(s.level.seed) && io.Byte(s.character[0], kCharacters - 1) && io.Byte(s.character[1], kCharacters - 1) &&
           io.Byte(s.first, kPlayers - 1) && io.Flag(s.inOrder) && io.Flag(s.pool) && RuleFields(io, s.rules) &&
           io.Byte(s.series[0], kMostWins) && io.Byte(s.series[1], kMostWins) &&
           io.U32(s.played) && s.played <= chaos::kAllEffects;
}

template <class Io, class R> bool ResultFields(Io& io, R& r) {
    if (!io.U32(r.turn)) return false;
    for (auto& s : r.score)
        if (!io.Count(s.points, kMaxPoints) || !io.Count(s.balls, kMaxTurnBalls)) return false;
    return io.Byte(r.next, kPlayers - 1) && io.Flag(r.over) && io.Winner(r.winner) &&
           io.Flag(r.again) && io.Board(r.after);
}

template <class Io, class P> bool Fields(Io& io, P& p) {
    switch (p.kind) {
    case Kind::Setup:
    case Kind::Start:      return SetupFields(io, p.setup);
    case Kind::Character:  return io.Byte(p.character, kCharacters - 1) && io.Flag(p.noBoard);
    case Kind::Agree:
    case Kind::LoadFailed:
    case Kind::Leave:      return io.U32(p.id);
    case Kind::Loaded:     return io.U32(p.id) && io.Board(p.state);
    case Kind::Aim:        return io.U32(p.aim.turn) && io.Angle(p.aim.angle);
    case Kind::Shot:       return io.U32(p.shot.turn) && io.Angle(p.shot.angle) && io.Board(p.shot.before);
    case Kind::Input:      return io.U32(p.input.turn) && io.U32(p.input.tick) && io.Byte(p.input.kind, 255) &&
                                  io.Int(p.input.value);
    case Kind::Result:     return ResultFields(io, p.result);
    case Kind::Done:       return io.U32(p.turn);
    case Kind::Tick:       return io.U32(p.turn) && io.U32(p.tick);
    }
    return false;
}

} // namespace

std::vector<uint8_t> Encode(const Packet& p) {
    std::vector<uint8_t> out{uint8_t(p.kind)};
    Writer w(out);
    if (!Fields(w, p)) return {};
    return out;
}

bool Decode(const std::vector<uint8_t>& bytes, Packet& out) {
    Reader r(bytes);
    Packet p;
    if (!r.Byte(p.kind, uint8_t(Kind::Tick)) || !Fields(r, p) || r.Left() != 0) return false;
    out = std::move(p);
    return true;
}

} // namespace duel
} // namespace pvp
