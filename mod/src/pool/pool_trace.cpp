// See pool_trace.h. One line for each thing, its name first.
#include "pool_trace.h"
#include <cstdarg>
#include <cstdio>
namespace pool {
namespace trace {
namespace {
void Add(std::string& s, const char* format, ...) {
    char b[160]; va_list a; va_start(a, format); const int n = vsnprintf(b, sizeof b, format, a); va_end(a);
    if (n > 0) { s += b; s += '\n'; }
}
} // namespace

std::string FileName(const Record& r) {
    char b[48]; snprintf(b, sizeof b, "pool-%08X-%04u.txt", unsigned(r.seed), unsigned(r.number)); return b;
}

std::string Text(const Record& r) {
    std::string s; const Stroke& k = r.stroke; const pool::Game& g = r.after.game;
    Add(s, "pool 1");
    Add(s, "game %08X", unsigned(r.seed));
    Add(s, "shot %u", unsigned(r.number));
    Add(s, "player %d", r.shooter + 1);
    if (r.timeUp) Add(s, "time up");
    else {
        if (k.placed) Add(s, "placed %d %d", int(k.place.x), int(k.place.y));
        Add(s, "speed %d %d", int(k.v.x), int(k.v.y));
        Add(s, "tuning %d %d %d", int(k.tuning.rollPerMille), int(k.tuning.powerPerMille), int(k.tuning.pocketPerMille));
    }
    Add(s, "before %016llX", static_cast<unsigned long long>(HashOf(r.before)));
    Add(s, "ticks %d", r.ticks);
    Add(s, "after %016llX", static_cast<unsigned long long>(HashOf(r.after)));
    Add(s, "next %d", g.turn + 1);
    Add(s, "colors %d %d", g.color[0], g.color[1]);
    Add(s, "foul %d", int(g.foul));
    if (g.over) Add(s, "winner %d", g.winner + 1);
    for (int i = 0; i < kBalls; ++i) if (r.after.balls.b[i].in) Add(s, "ball %d %d %d", i, int(r.after.balls.b[i].at.x), int(r.after.balls.b[i].at.y));
    // Only about this PC, so the comparison leaves it out
    Add(s, "here %d", r.me + 1);
    if (r.otherBefore || r.otherAfter) Add(s, "here took the other table%s%s", r.otherBefore ? " before" : "", r.otherAfter ? " after" : "");
    return s;
}
} // namespace trace
} // namespace pool
