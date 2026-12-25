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
constexpr int kMaxStage = 9999;           // stage / level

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
        return r.Int(m.level.stage, kMaxStage) && r.Int(m.level.level, kMaxStage) && r.U32(m.level.seed);
    case MsgType::Board:
        return ReadBoard(r, m.board);
    case MsgType::Attack:
        return r.U16(m.count) && r.U32(m.seq);
    case MsgType::Ready:
    case MsgType::Finished:
    case MsgType::OutOfBalls:
    case MsgType::Rematch:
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
        w.U32(Clamp(m.level.stage, kMaxStage));
        w.U32(Clamp(m.level.level, kMaxStage));
        w.U32(m.level.seed);
        break;
    case MsgType::Board:
        WriteBoard(w, m.board);
        break;
    case MsgType::Attack:
        w.U16(m.count);
        w.U32(m.seq);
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
    if (buf[4] < uint8_t(MsgType::Hello) || buf[4] > uint8_t(MsgType::Forfeit)) return DecodeResult::Bad;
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
