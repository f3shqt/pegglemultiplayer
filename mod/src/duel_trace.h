// Records one shot at a time, so that two recordings show the first tick and the first
// value in which two PCs played it differently. tools/duel_trace_diff.cpp compares them.
//
// Off unless there is a folder "trace" next to the mod. Each shot then becomes a file
// shot-0001.trace in it. With a folder "echo" inside "trace", every shot is played twice from
// the same saved board. That is for one PC only and stops while connected to someone.
//
// A recording holds numbers of the shot only: no names, paths, addresses or level data
// except hashes and positions.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace pvp {
namespace trace {

// Everything is a 32-bit word. Positions, speeds and angles are the exact bits of a float.

// What was set before the shot.
enum Start {
    AimAsked,           // the aim in the game's logic
    AimUsed, GunX, GunY, GunSpeed,  // what the cannon fired with; it can be a slightly older aim
    Random1, Random2,   // two numbers the game draws for each shot
    RandomHash, RandomIndex,        // the generator just before the first tick
    SseMaths,           // the C library uses SSE2 for sine and the like
    IsDuel, Player, Powers, Balls1, Balls2,
    kStart
};

// One tick. Then kBallWords for each ball and one word, its tick, for each moving object.
enum Column {
    Tick,               // the game's count for this shot
    X87, Sse,           // control words when the tick began, without the status bits of SSE
    SlowMotion, Inputs, // how far into a slow tick; presses of the flippers so far
    BucketTick, BucketX, BucketY,
    MoverHash,          // places and angles of all moving objects
    PegHash, PegsHit, LastPeg,      // state of all pegs; LastPeg is its number from 1, 0 = none
    RandomTaken, RandomWord,        // numbers taken since the shot began; changes with the state
    BoardTick,          // ticks since the level began
    BallCount, MoverCount,
    kColumns
};
enum BallWord { BallX, BallY, BallSpeedX, BallSpeedY, kBallWords };

constexpr uint32_t kMaxBalls = 32, kMaxMovers = 1024, kMaxObjects = 4096;
constexpr uint32_t kMaxFrame = kColumns + kMaxBalls * kBallWords + kMaxMovers;
constexpr uint32_t kMaxWords = 1 << 20;     // of all ticks: 80 seconds in the fullest level

enum Flag : uint32_t { Cut = 1, Full = 2, EchoFirst = 4, EchoSecond = 8 };

struct Recording {
    uint32_t flags = 0;
    std::vector<uint32_t> start;                // kStart words
    std::vector<uint32_t> objects;              // a hash of each object of the level
    std::vector<std::vector<uint32_t>> frames;  // [0] is the moment before the first tick
};

inline uint32_t Mix(uint32_t h, uint32_t w) {   // MurmurHash3
    w *= 0xCC9E2D51; w = w << 15 | w >> 17; w *= 0x1B873593;
    h ^= w; h = h << 13 | h >> 19;
    return h * 5 + 0xE6546B64;
}

// ---- file format. Most values stay the same or go up steadily, so each word is stored as
// its distance from a straight line through the last two ticks, and runs of zeros as a count.
constexpr uint32_t kMagic = 0x31525450;         // "PTR1"

inline uint32_t Predict(const uint32_t* last, const uint32_t* older, uint32_t n, uint32_t i) {
    const auto has = [&](const uint32_t* f) { return f && (i < kColumns || f[-1] == n); };
    if (!has(last)) return 0;
    return has(older) ? 2 * last[i] - older[i] : last[i];
}

// frames: for each tick its number of words, then the words. put(byte) must not fail.
template <class Put>
void Encode(uint32_t flags, const uint32_t* start, const uint32_t* objects, uint32_t objectCount,
            const uint32_t* frames, uint32_t frameCount, Put put) {
    uint32_t sum = 0;
    uint64_t zeros = 0;
    const auto number = [&](uint64_t v) {
        for (;; v >>= 7) {
            const uint8_t b = static_cast<uint8_t>((v & 0x7F) | (v > 0x7F ? 0x80 : 0));
            sum = Mix(sum, b);
            put(b);
            if (v <= 0x7F) return;
        }
    };
    const auto flush = [&] { if (zeros) number(zeros << 1); zeros = 0; };
    const auto word = [&](uint32_t d) {
        if (!d) { ++zeros; return; }
        flush();
        number(uint64_t(d << 1 ^ (d >> 31 ? ~0u : 0u)) << 1 | 1);
    };
    for (int i = 0; i < 4; ++i) put(static_cast<uint8_t>(kMagic >> 8 * i));
    number(flags);
    for (int i = 0; i < kStart; ++i) number(start[i]);
    number(objectCount);
    for (uint32_t i = 0; i < objectCount; ++i) number(objects[i]);
    number(frameCount);
    const uint32_t *last = nullptr, *older = nullptr;
    for (uint32_t f = 0; f < frameCount; ++f) {
        const uint32_t n = *frames++;
        word(n - (last ? last[-1] : 0));
        for (uint32_t i = 0; i < n; ++i) word(frames[i] - Predict(last, older, n, i));
        older = last;
        last = frames;
        frames += n;
    }
    flush();
    const uint32_t check = sum;
    for (int i = 0; i < 4; ++i) put(static_cast<uint8_t>(check >> 8 * i));
}

// Files come from another PC: anything odd fails cleanly.
inline bool Decode(const std::vector<uint8_t>& file, Recording& out) {
    out = Recording();
    if (file.size() < 8) return false;
    const auto fixed = [&](size_t at) {
        return file[at] | file[at + 1] << 8 | file[at + 2] << 16 | uint32_t(file[at + 3]) << 24;
    };
    const size_t end = file.size() - 4;
    uint32_t sum = 0;
    for (size_t i = 4; i < end; ++i) sum = Mix(sum, file[i]);
    if (fixed(0) != kMagic || fixed(end) != sum) return false;
    size_t at = 4;
    bool ok = true;
    const auto number = [&]() -> uint64_t {
        uint64_t v = 0;
        for (int shift = 0; at < end && shift < 63; shift += 7) {
            const uint8_t b = file[at++];
            v |= uint64_t(b & 0x7F) << shift;
            if (!(b & 0x80)) return v;
        }
        ok = false;
        return 0;
    };
    uint64_t zeros = 0;
    const auto word = [&]() -> uint32_t {
        if (zeros) { --zeros; return 0; }
        const uint64_t v = number();
        if (!(v & 1)) { ok = ok && v; zeros = v / 2 - (v != 0); return 0; }
        const uint32_t z = static_cast<uint32_t>(v >> 1);
        return z >> 1 ^ (z & 1 ? ~0u : 0u);
    };
    out.flags = static_cast<uint32_t>(number());
    for (int i = 0; i < kStart; ++i) out.start.push_back(static_cast<uint32_t>(number()));
    const uint64_t objects = number();
    if (!ok || objects > kMaxObjects) return false;
    for (uint64_t i = 0; i < objects; ++i) out.objects.push_back(static_cast<uint32_t>(number()));
    const uint64_t frames = number();
    if (!ok || !frames || frames > kMaxWords / kColumns) return false;
    std::vector<uint32_t> last, older;          // [0] is the number of words
    uint64_t total = 0;
    for (uint64_t f = 0; f < frames; ++f) {
        const uint32_t n = word() + (f ? last[0] : 0);
        if (!ok || n < kColumns || n > kMaxFrame || (total += n + 1) > kMaxWords) return false;
        std::vector<uint32_t> now(n + 1);
        now[0] = n;
        for (uint32_t i = 0; i < n; ++i)
            now[i + 1] = word() + Predict(f ? &last[1] : nullptr, f > 1 ? &older[1] : nullptr, n, i);
        const uint32_t balls = now[1 + BallCount], movers = now[1 + MoverCount];
        if (!ok || balls > kMaxBalls || movers > kMaxMovers || n != kColumns + balls * kBallWords + movers) return false;
        out.frames.emplace_back(now.begin() + 1, now.end());
        older = std::move(last);
        last = std::move(now);
    }
    return at == end && !zeros;
}

// ---- the game side, on the game's main thread
// Does nothing and succeeds when the folder does not exist. Call after game::Install.
bool Install(const std::wstring& folder, std::string& error);
void Uninstall();
void Frame(bool alone); // for the echo: once per frame, outside the board's own code

} // namespace trace
} // namespace pvp
