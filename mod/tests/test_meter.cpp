// meter.h with a clock that the test sets.
#define NOMINMAX
#include "../src/meter.h"

#include <cstring>

using namespace pvp::meter;

static int g_checks = 0, g_failed = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static int64_t g_time = 1000000;
static int64_t Now() { return g_time; }
static bool Has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

// One tick of 1 ms, of which 0.2 ms are ours, and a picture that takes 2 ms.
static void Frame(int late = 0, int extraOurs = 0) {
    {
        Time tick(Tick);
        g_time += 800;
        Time ours(Ours);
        g_time += 100;
        { Time nested(Ours); g_time += 100; }       // counts once
        g_time += extraOurs;
    }
    { Time drawing(Drawing); g_time += 2000; g_meter.Picture(); }
    g_time += 7000 - extraOurs + late;
}

int main() {
    { const auto before = Clock(), after = Clock(); CHECK(before > 0 && before <= after); }   // in this order
    g_clock = Now;
    Frame();                                        // off: nothing is counted
    CHECK(g_meter.Report(true).empty() && !g_meter.pictures && !g_meter.ticks && !g_meter.since);
    g_meter.on = true;
    CHECK(g_meter.Report(true).empty());
    std::string s;
    int frames = 0;
    while (s.empty() && frames < 1000) { Frame(); ++frames; s = g_meter.Report(true); }
    CHECK(frames == 500);
    CHECK(Has(s, "100.0 pictures and 100.0 ticks a second, nothing new to draw 0 times"));
    CHECK(Has(s, "longest gap 10.0 ms (ticks 1.0, drawing 2.0, showing 0.0, waiting 0.0, rest 7.0; ours 0.20 of it; nothing new 0 times)"));
    CHECK(Has(s, "ours 2.00% of the time, at most 0.20 ms at once"));

    // One long gap is found, with what it was spent on, and only in its own 5 seconds.
    for (int i = 0; i < 100; ++i) Frame();
    Frame(30000, 5000);
    s.clear();
    while (s.empty()) { Frame(); s = g_meter.Report(true); }
    CHECK(Has(s, "longest gap 35.0 ms (ticks 1.0, drawing 2.0, showing 0.0, waiting 0.0, rest 32.0") && Has(s, "at most 5.20 ms at once"));
    s.clear();
    while (s.empty()) { Frame(); s = g_meter.Report(true); }
    CHECK(Has(s, "longest gap 10.0 ms"));

    // Two ticks after which nothing on screen had changed: a long gap, but nobody can see it.
    for (int i = 0; i < 2; ++i) { { Time tick(Tick); g_time += 1000; } g_meter.NothingNew(); g_time += 9000; }
    s.clear();
    while (s.empty()) { Frame(); s = g_meter.Report(true); }
    CHECK(Has(s, "nothing new to draw 2 times; longest gap 30.0 ms") && Has(s, "nothing new 2 times)"));
    s.clear();
    while (s.empty()) { Frame(); s = g_meter.Report(true); }
    CHECK(Has(s, "nothing new to draw 0 times; longest gap 10.0 ms") && Has(s, "nothing new 0 times)"));

    // Time without a level does not count.
    Frame();
    CHECK(g_meter.Report(false).empty());
    g_time += 60000000;
    CHECK(g_meter.Report(false).empty() && g_meter.Report(true).empty());
    s.clear();
    while (s.empty()) { Frame(); s = g_meter.Report(true); }
    CHECK(Has(s, "longest gap 10.0 ms"));

    // Showing the picture and waiting on their own.
    s.clear();
    while (s.empty()) {
        { Time showing(Swap); g_time += 1500; }
        { Time waiting(Wait); g_time += 1000; }
        g_meter.Add(Wait, 500);
        g_time -= 2500;
        Frame();
        s = g_meter.Report(true);
    }
    CHECK(Has(s, "longest gap 10.0 ms (ticks 1.0, drawing 2.0, showing 1.5, waiting 1.5, rest 4.0; ours 0.20 of it; nothing new 0 times)"));

    g_meter.End(Ours);                              // an end without a beginning does nothing
    CHECK(g_meter.depth[Ours] == 0);
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed != 0;
}
