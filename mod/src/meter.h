// How smoothly the game runs: pictures and ticks per second, the longest time without a new
// picture and where it went, and how much of the time this mod itself used. All on the game's
// main thread. It reads the clock and adds up, nothing else, and that only while smooth.cpp is on.
#pragma once
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>

namespace pvp {
namespace meter {

inline int64_t Clock() {                        // in microseconds
    static const int64_t perSecond = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f.QuadPart; }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart / perSecond * 1000000 + t.QuadPart % perSecond * 1000000 / perSecond;
}
inline int64_t (*g_clock)() = Clock;            // replaced by the test

constexpr int64_t kEvery = 5000000;             // a line for each 5 seconds

// Ours lies within the first two. Swap is showing the finished picture, Wait is for the next tick
// or picture.
enum Part { Tick, Drawing, Ours, Swap, Wait, kParts };

struct Meter {
    int64_t since = 0, lastPicture = 0;
    int64_t started[kParts] = {}, inGap[kParts] = {};
    int depth[kParts] = {};
    int pictures = 0, ticks = 0;
    int64_t ours = 0, oursLongest = 0;
    int64_t gap = 0, gapParts[kParts] = {};
    int same = 0, sameInGap = 0, gapSame = 0;   // the game looked, but nothing on screen had changed
    bool on = false;                            // set by smooth.cpp. Off: nothing is measured

    void Begin(Part p) { if (on && !depth[p]++) started[p] = g_clock(); }
    void End(Part p) {
        if (!depth[p] || --depth[p]) return;    // only the outermost one counts
        const int64_t took = g_clock() - started[p];
        inGap[p] += took;
        if (p == Tick) ++ticks;
        if (p == Ours) { ours += took; oursLongest = std::max(oursLongest, took); }
    }
    void Add(Part p, int64_t took) { inGap[p] += took; }
    void Picture() {
        if (!on) return;
        const int64_t now = g_clock();
        if (lastPicture && now - lastPicture > gap) {
            gap = now - lastPicture;
            std::copy(inGap, inGap + kParts, gapParts);
            gapSame = sameInGap;
        }
        lastPicture = now;
        ++pictures;
        sameInGap = 0;
        std::fill(inGap, inGap + kParts, 0);
    }
    void NothingNew() { if (on) { ++same; ++sameInGap; } }
    void Restart(int64_t now) {
        since = now;
        pictures = ticks = same = gapSame = 0;
        ours = oursLongest = gap = 0;
        std::fill(gapParts, gapParts + kParts, 0);
    }
    // Once per tick. The text for the log when the time is up, or nothing. Without a level on
    // screen the game draws only when something changes, so then there is nothing to say.
    std::string Report(bool playing) {
        if (!on) return {};
        const int64_t now = g_clock();
        if (!playing || !since) {
            Restart(now);
            lastPicture = 0;
            sameInGap = 0;
            std::fill(inGap, inGap + kParts, 0);
            return {};
        }
        const int64_t time = now - since;
        if (time < kEvery) return {};
        const auto ms = [](int64_t us) { return us / 1000.0; };
        const int64_t rest = gap - gapParts[Tick] - gapParts[Drawing] - gapParts[Swap] - gapParts[Wait];
        char text[400];
        std::snprintf(text, sizeof text,
                      "smoothness: %.1f pictures and %.1f ticks a second, nothing new to draw %d times; longest gap %.1f ms "
                      "(ticks %.1f, drawing %.1f, showing %.1f, waiting %.1f, rest %.1f; ours %.2f of it; nothing new %d times); ours %.2f%% of the time, at most %.2f ms at once",
                      pictures * 1e6 / time, ticks * 1e6 / time, same, ms(gap), ms(gapParts[Tick]), ms(gapParts[Drawing]), ms(gapParts[Swap]), ms(gapParts[Wait]),
                      ms(std::max<int64_t>(rest, 0)), ms(gapParts[Ours]), gapSame, 100.0 * ours / time, ms(oursLongest));
        Restart(now);
        return text;
    }
};
inline Meter g_meter;

// Counts the time until the end of the block.
struct Time {
    Part part;
    explicit Time(Part p) : part(p) { g_meter.Begin(p); }
    ~Time() { g_meter.End(part); }
    Time(const Time&) = delete;
    Time& operator=(const Time&) = delete;
};

} // namespace meter
} // namespace pvp
