// Wire format. Every frame is:
//   u32 length   (bytes after this field: type + body)
//   u8  type     (MsgType)
//   ...body      (little-endian, layout below)
// Decode treats the input as hostile. Encode clamps values so that whatever it
// produces is always accepted by Decode.
#include "duel.h"

namespace pvp {
namespace {

constexpr size_t kMaxName = 24;
constexpr size_t kMaxFrame = 32 * 1024;   // type + body
constexpr size_t kMaxDuelFrame = duel::kMaxState + 1024;    // no Duel packet has more than one State

class Writer {
public:
    explicit Writer(std::vector<uint8_t>& b) : b_(b) {}
    void U8(uint8_t v) { b_.push_back(v); }
    void U16(uint16_t v) { U8(uint8_t(v)); U8(uint8_t(v >> 8)); }
    void U32(uint32_t v) { U16(uint16_t(v)); U16(uint16_t(v >> 16)); }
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
    bool Rest(std::vector<uint8_t>& v) {    // at least one byte
        if (left_ == 0) return false;
        v.assign(p_, p_ + left_);
        left_ = 0;
        return true;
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
    case MsgType::Duel:                     // duel::Decode checks what is inside
    case MsgType::Pool:                     // and pool::Session::Receive
        return r.Rest(m.data);
    case MsgType::Bye:
    case MsgType::Ping:
    case MsgType::Pong:
        return true;
    }
    return false;
}

} // namespace

std::vector<uint8_t> Encode(const Message& m) {
    std::vector<uint8_t> out;
    if (m.type == MsgType::Duel && (m.data.empty() || m.data.size() >= kMaxDuelFrame)) return out;  // nothing to send
    if (m.type == MsgType::Pool && (m.data.empty() || m.data.size() >= kMaxFrame)) return out;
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
    case MsgType::Duel:
    case MsgType::Pool:
        out.insert(out.end(), m.data.begin(), m.data.end());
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
    if (len < 1 || len > kMaxDuelFrame) return DecodeResult::Bad;
    if (buf.size() < 5) return DecodeResult::NeedMore;
    if (buf[4] < uint8_t(MsgType::Hello) || buf[4] > uint8_t(MsgType::Pool)) return DecodeResult::Bad;
    if (len > kMaxFrame && buf[4] != uint8_t(MsgType::Duel)) return DecodeResult::Bad;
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
