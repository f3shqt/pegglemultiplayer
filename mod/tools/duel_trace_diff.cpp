// Says in plain words where two recordings of the same shot differ. See src/duel_trace.h.
//
//   duel_trace_diff <A.trace> <B.trace>
//   duel_trace_diff <folder A> <folder B>     all shots of the `trace` folders of two players
//
// Exit code: 0 identical, 1 different, 2 a file could not be read,
//            3 everything that moves is the same, but something else is not.
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>

#include "../src/duel_trace.h"

namespace pvp {
namespace trace {

inline std::string Format(const char* format, ...) {
    char text[400];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);
    return text;
}

// Two floats, their bits, and how many floats lie between them.
inline std::string Floats(uint32_t a, uint32_t b) {
    float x, y;
    memcpy(&x, &a, 4);
    memcpy(&y, &b, 4);
    std::string s = Format("%.9g in A, %.9g in B (bits %08X and %08X", x, y, a, b);
    const auto line = [](uint32_t w) { return w >> 31 ? -int64_t(w & 0x7FFFFFFF) : int64_t(w); };
    const int64_t steps = std::abs(line(a) - line(b));
    if (steps == 0) s += ", zero with a different sign";
    else if (steps == 1) s += ", the smallest possible difference";
    else if (steps < 100000) s += Format(", %d steps apart", static_cast<int>(steps));
    return s + ")";
}
inline std::string Numbers(uint32_t a, uint32_t b) { return Format("%d in A, %d in B", static_cast<int>(a), static_cast<int>(b)); }
inline std::string Ahead(uint32_t a, uint32_t b) {
    const int by = static_cast<int>(b - a);
    return Format("%d tick%s %s in B", std::abs(by), std::abs(by) == 1 ? "" : "s", by > 0 ? "ahead" : "behind");
}
inline std::string Precision(uint32_t word) {
    static const char* const kBits[] = {"24", "an unknown number of", "53", "64"};
    return Format("%s bits (%04X)", kBits[word >> 8 & 3], word);
}
inline std::string When(size_t tick) { return tick ? Format("Tick %d", static_cast<int>(tick)) : "Before the first tick"; }

struct Finding { size_t tick; bool moves; std::string text; };      // moves: part of what the players see

struct Report {
    int code = 0;
    size_t tick = 0;            // first difference in anything that moves
    std::string text;
};

inline std::vector<std::string> CompareStart(const Recording& a, const Recording& b) {
    static const char* const kNames[] = {"the aim asked for", "the aim the cannon used", "the cannon's place, x", "the cannon's place, y",
        "the speed of the shot", "the first number drawn for the shot", "the second number drawn for the shot", "", "", "", "Duel (1 = yes)",
        "the player whose turn it is", "", "balls left, player 1", "balls left, player 2"};
    static_assert(sizeof kNames / sizeof *kNames == kStart, "a name for each value");
    std::vector<std::string> out;
    for (int i = 0; i < kStart; ++i) {
        const uint32_t x = a.start[i], y = b.start[i];
        if (x == y) continue;
        if (i <= GunSpeed) out.push_back(std::string(kNames[i]) + ": " + Floats(x, y));
        else if (i == RandomHash) out.push_back("the random generator: it will give different numbers");
        else if (i == RandomIndex) {
            if (a.start[RandomHash] == b.start[RandomHash])
                out.push_back(Format("the random generator: B has taken %d numbers more than A", static_cast<int>(y - x)));
        }
        else if (i == SseMaths) out.push_back("the C library's maths: SSE2 is " + std::string(x ? "on in A, off in B" : "off in A, on in B"));
        else if (i == Powers) out.push_back("the powers of the players");
        else out.push_back(std::string(kNames[i]) + ": " + Numbers(x, y));
    }
    if (a.objects.size() != b.objects.size())
        out.push_back("objects in the level: " + Numbers(uint32_t(a.objects.size()), uint32_t(b.objects.size())));
    int different = 0;
    size_t first = 0;
    for (size_t i = std::min(a.objects.size(), b.objects.size()); i-- > 0;)
        if (a.objects[i] != b.objects[i]) { ++different; first = i; }
    if (different) out.push_back(Format("the level: %d objects differ, the first is number %d", different, static_cast<int>(first + 1)));
    return out;
}

// The first difference of each kind, by tick. In one tick causes come before results.
inline std::vector<Finding> CompareTicks(const Recording& a, const Recording& b) {
    std::vector<Finding> out;
    const size_t ticks = std::min(a.frames.size(), b.frames.size());
    const auto first = [&](bool moves, auto look) {
        for (size_t t = 0; t < ticks; ++t) {
            const std::string s = look(a.frames[t], b.frames[t]);
            if (!s.empty()) { out.push_back({t, moves, s}); return; }
        }
    };
    using F = const std::vector<uint32_t>&;
    const auto number = [&](bool moves, Column c, const char* name) {
        first(moves, [=](F x, F y) { return x[c] == y[c] ? std::string() : name + (": " + Numbers(x[c], y[c])); });
    };
    first(false, [](F x, F y) {
        return x[X87] == y[X87] ? std::string() : "the x87 control word: A calculates with " + Precision(x[X87]) + ", B with " + Precision(y[X87]);
    });
    first(false, [](F x, F y) { return x[Sse] == y[Sse] ? std::string() : Format("the SSE control word: %04X in A, %04X in B", x[Sse], y[Sse]); });
    number(false, SlowMotion, "slow motion");
    number(true, Tick, "the game's count of ticks in this shot");
    number(false, Inputs, "mouse presses so far (they matter only with flippers)");
    first(false, [](F x, F y) {
        const int more = static_cast<int>(y[RandomTaken] - x[RandomTaken]);
        return more ? Format("random numbers: %s has taken %d more", more > 0 ? "B" : "A", std::abs(more)) : std::string();
    });
    if (a.start[RandomHash] == b.start[RandomHash])
        first(false, [](F x, F y) { return x[RandomWord] != y[RandomWord] && x[RandomTaken] == y[RandomTaken] ?
            std::string("the random generator was set anew in one of them") : std::string(); });
    first(true, [](F x, F y) { return x[BucketTick] == y[BucketTick] ? std::string() : "the bucket: " + Ahead(x[BucketTick], y[BucketTick]); });
    number(true, MoverCount, "moving objects");
    first(true, [](F x, F y) {
        if (x[MoverCount] != y[MoverCount]) return std::string();
        const size_t n = x[MoverCount];
        size_t differ = 0, at = 0;
        for (size_t i = n; i-- > 0;)
            if (x[x.size() - n + i] != y[y.size() - n + i]) { ++differ; at = i; }
        return differ ? Format("%d of %d moving objects, the first is number %d: ", static_cast<int>(differ), static_cast<int>(n), static_cast<int>(at + 1)) +
                        Ahead(x[x.size() - n + at], y[y.size() - n + at]) : std::string();
    });
    first(true, [](F x, F y) { return x[MoverHash] != y[MoverHash] ? std::string("the place or angle of a moving object") : std::string(); });
    first(true, [](F x, F y) {
        if (x[BucketX] == y[BucketX] && x[BucketY] == y[BucketY]) return std::string();
        const Column c = x[BucketX] != y[BucketX] ? BucketX : BucketY;
        return std::string("the bucket's place, ") + (c == BucketX ? "x" : "y") + ": " + Floats(x[c], y[c]);
    });
    number(true, BallCount, "balls in play");
    first(true, [](F x, F y) {
        static const char* const kNames[] = {"place, x", "place, y", "speed, x", "speed, y"};
        std::string s;
        const uint32_t balls = std::min(x[BallCount], y[BallCount]);
        for (uint32_t i = 0; i < balls * kBallWords; ++i) {
            const uint32_t p = x[kColumns + i], q = y[kColumns + i];
            if (p != q) s += (s.empty() ? "" : "\n    ") + Format("ball %u, ", i / kBallWords + 1) + kNames[i % kBallWords] + ": " + Floats(p, q);
        }
        return s;
    });
    first(true, [](F x, F y) {
        if (x[PegHash] == y[PegHash] && x[PegsHit] == y[PegsHit] && x[LastPeg] == y[LastPeg]) return std::string();
        if (x[PegsHit] == y[PegsHit] && x[LastPeg] == y[LastPeg]) return std::string("the pegs: the color or state of a peg");
        return Format("the pegs: %u hit in A, last number %u; %u hit in B, last number %u", x[PegsHit], x[LastPeg], y[PegsHit], y[LastPeg]);
    });
    number(false, BoardTick, "ticks since the level began");
    std::stable_sort(out.begin(), out.end(), [](const Finding& p, const Finding& q) { return p.tick < q.tick; });
    return out;
}

inline Report Compare(const Recording& a, const Recording& b) {
    Report r;
    const auto say = [&](const std::string& s) { r.text += s + "\n"; };
    for (const Recording* x : {&a, &b}) {
        const char* name = x == &a ? "A" : "B";
        if (x->flags & Cut) say(Format("Note: %s ends before the shot was over.", name));
        if (x->flags & Full) say(Format("Note: %s ran out of space, its last ticks are missing.", name));
    }
    const std::vector<std::string> start = CompareStart(a, b);
    std::vector<Finding> found = CompareTicks(a, b);
    const auto moves = std::find_if(found.begin(), found.end(), [](const Finding& f) { return f.moves; });
    const int endA = static_cast<int>(a.frames.size()) - 1, endB = static_cast<int>(b.frames.size()) - 1;

    if (moves == found.end() && endA == endB) {
        if (start.empty() && found.empty()) {
            say(Format("Identical: all %d ticks, every value.", endA));
            return r;
        }
        r.code = 3;
        say(Format("The same shot: everything that moves is identical in all %d ticks.", endA));
        say("Only this differs:");
        for (const std::string& s : start) say("  Before the shot, " + s);
        for (const Finding& f : found) say("  " + When(f.tick) + ", " + f.text);
        return r;
    }

    r.code = 1;
    if (moves == found.end()) {
        r.tick = static_cast<size_t>(std::min(endA, endB)) + 1;
        say(Format("Different length: A has %d ticks, B has %d. Until tick %d everything that moves is identical.", endA, endB, std::min(endA, endB)));
    } else {
        r.tick = moves->tick;
        say("DIFFERENT. First difference in what moves:");
        say("  " + When(r.tick) + ", " + moves->text);
    }

    say("What led up to it:");
    bool cause = !start.empty();
    for (const std::string& s : start) say("  Before the shot, " + s);
    for (auto f = found.begin(); f != moves; ++f) { cause = true; say("  " + When(f->tick) + ", " + f->text); }
    if (!cause) say("  Nothing else: all other recorded values were the same until then.");
    if (r.tick && r.tick < a.frames.size()) {
        const std::vector<uint32_t>&was = a.frames[r.tick - 1], &is = a.frames[r.tick];
        if (is[PegsHit] != was[PegsHit]) say(Format("  In A the ball hits peg number %u in this very tick.", is[LastPeg]));
        else if (was[PegsHit] > a.frames[0][PegsHit]) say(Format("  The last peg hit before it in A was number %u.", was[LastPeg]));
    }

    bool title = false;
    for (auto f = moves; f != found.end(); ++f) {
        if (f == moves) continue;
        if (!title) say("After that:");
        title = true;
        say("  " + When(f->tick) + ", " + f->text);
    }
    for (size_t t = r.tick; t < std::min(a.frames.size(), b.frames.size()); ++t) {
        const auto &x = a.frames[t], &y = b.frames[t];
        if (!x[BallCount] || !y[BallCount]) break;
        float p[2], q[2];
        memcpy(p, &x[kColumns], sizeof p);
        memcpy(q, &y[kColumns], sizeof q);
        if (std::hypot(p[0] - q[0], p[1] - q[1]) < 1) continue;
        say("  " + When(t) + ", the first ball is more than 1 pixel off.");
        break;
    }
    if (moves != found.end() && endA != endB) say(Format("  A ends after tick %d, B after tick %d.", endA, endB));
    return r;
}

inline bool ReadRecording(const char* path, Recording& out) {
    std::ifstream file(path, std::ios::binary);
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return Decode(bytes, out);
}

// ---- two players' folders
// The lines "shot N ..." of log.txt, by game (a number both players have) and turn.
using Results = std::map<std::pair<std::string, int>, std::string>;
constexpr int kSettings = 0;        // in place of a shot: the line "rules ..." of the game
inline std::string ShotName(const std::pair<std::string, int>& key) {
    return "game " + key.first + (key.second == kSettings ? ", settings: " : ", shot " + std::to_string(key.second) + ": ");
}
inline Results ReadResults(const std::filesystem::path& folder, std::vector<std::string>& odd) {
    Results out;
    std::ifstream file(folder / "log.txt");
    std::string line, game = "?";
    while (std::getline(file, line)) {
        const size_t at = line.find(' ');                       // after the time
        const std::string said = at == std::string::npos ? "" : line.substr(at + 1);
        if (const size_t id = said.find(", game "); said.rfind("loading level ", 0) == 0 && id != std::string::npos) game = said.substr(id + 7);
        if (said.rfind("rules ", 0) == 0) out[{game, kSettings}] = said.substr(6);
        int turn = 0, used = 0;
        if (sscanf_s(said.c_str(), "shot %d: %n", &turn, &used) == 1 && used) out[{game, turn}] = said.substr(used);
        for (const char* word : {"note: ", "error in ", "no level: ", "no recordings: "}) if (said.rfind(word, 0) == 0) odd.push_back(said);
    }
    return out;
}
struct Shots { std::vector<Recording> all; std::vector<std::string> names; };
inline Shots ReadShots(const std::filesystem::path& folder, std::string& text) {
    std::vector<std::filesystem::path> files;
    std::error_code error;
    for (const auto& f : std::filesystem::directory_iterator(folder, error)) if (f.path().extension() == ".trace") files.push_back(f.path());
    std::sort(files.begin(), files.end());
    Shots s;
    for (const auto& f : files) {
        Recording r;
        const std::string name = f.filename().string();
        if (!ReadRecording(f.string().c_str(), r)) { text += name + " is not a complete recording.\n"; continue; }
        s.all.push_back(std::move(r));
        s.names.push_back(name);
    }
    return s;
}
// Exit code: 0 all the same, 1 something differs or is missing on one side, 2 nothing to compare.
inline Report CompareFolders(const std::filesystem::path& a, const std::filesystem::path& b) {
    Report out;
    int same = 0, different = 0, missing = 0;
    const auto say = [&](const std::string& s) { out.text += s + "\n"; };
    std::vector<std::string> odd[2];
    const Results ra = ReadResults(a, odd[0]), rb = ReadResults(b, odd[1]);
    say("RESULTS (log.txt)");
    for (const auto& [key, x] : ra) {
        const auto y = rb.find(key);
        const std::string name = ShotName(key);
        if (y == rb.end()) { ++missing; say("  " + name + "only in A"); }
        else if (x == y->second) { ++same; say("  " + name + "same, " + x); }
        else { ++different; say("  " + name + "DIFFERENT\n    A " + x + "\n    B " + y->second); }
    }
    for (const auto& [key, y] : rb) if (!ra.count(key)) { ++missing; say("  " + ShotName(key) + "only in B"); }
    for (int i = 0; i < 2; ++i) for (const std::string& s : odd[i]) say(std::string("  Noted in ") + (i ? "B" : "A") + ": " + s);

    // Both record every shot in the same order, but one may have a shot more, such as one cut off.
    say("SHOTS (*.trace)");
    const Shots sa = ReadShots(a, out.text), sb = ReadShots(b, out.text);
    // Player and balls can be those of the shot before, if the bucket gave the ball back. The random
    // numbers are not: they are new in each turn and the same for both players.
    std::set<uint32_t> luck[2];
    for (const Recording& r : sa.all) luck[0].insert(r.start[RandomHash]);
    for (const Recording& r : sb.all) luck[1].insert(r.start[RandomHash]);
    const auto fits = [&](size_t i, size_t j) {
        const auto &x = sa.all[i].start, &y = sb.all[j].start;
        if (x[RandomHash] != y[RandomHash] && (luck[1].count(x[RandomHash]) || luck[0].count(y[RandomHash]))) return false;
        return x[Player] == y[Player] && x[Balls1] == y[Balls1] && x[Balls2] == y[Balls2];
    };
    const auto lone = [&](const Shots& s, size_t i, const char* side) { ++missing; say("  " + s.names[i] + " only in " + side); };
    size_t i = 0, j = 0;
    while (i < sa.all.size() && j < sb.all.size()) {
        size_t skipA = 0, skipB = 0;
        for (size_t n = 0; !fits(i + skipA, j + skipB);) {      // the nearest pair
            ++n;
            size_t k = 0;
            for (; k <= n; ++k) if (i + k < sa.all.size() && j + n - k < sb.all.size() && fits(i + k, j + n - k)) break;
            if (k <= n) { skipA = k; skipB = n - k; break; }
            if (n > sa.all.size() + sb.all.size()) { skipA = sa.all.size() - i; skipB = sb.all.size() - j; break; }
        }
        while (skipA--) lone(sa, i++, "A");
        while (skipB--) lone(sb, j++, "B");
        if (i >= sa.all.size() || j >= sb.all.size()) break;
        const Report r = Compare(sa.all[i], sb.all[j]);
        const std::string pair = "  " + sa.names[i] + " / " + sb.names[j] + ": ";
        if (r.code == 0 || r.code == 3) { ++same; say(pair + "same, " + std::to_string(sa.all[i].frames.size() - 1) + " ticks"); }
        else { ++different; say(pair + r.text); }
        ++i, ++j;
    }
    while (i < sa.all.size()) lone(sa, i++, "A");
    while (j < sb.all.size()) lone(sb, j++, "B");
    say(Format("%d the same, %d different, %d on one side only", same, different, missing));
    out.code = different || missing ? 1 : same ? 0 : 2;
    return out;
}

} // namespace trace
} // namespace pvp

#ifndef DUEL_TRACE_TEST
int main(int argc, char** argv) {
    using namespace pvp::trace;
    if (argc != 3) { puts("duel_trace_diff <A.trace> <B.trace>\nduel_trace_diff <folder A> <folder B>"); return 2; }
    std::error_code error;
    if (std::filesystem::is_directory(argv[1], error) && std::filesystem::is_directory(argv[2], error)) {
        const Report all = CompareFolders(argv[1], argv[2]);
        fputs(all.text.c_str(), stdout);
        return all.code;
    }
    Recording r[2];
    for (int i = 0; i < 2; ++i)
        if (!ReadRecording(argv[i + 1], r[i])) { printf("%s is not a complete recording.\n", i ? "B" : "A"); return 2; }
    const Report report = Compare(r[0], r[1]);
    fputs(report.text.c_str(), stdout);
    return report.code;
}
#endif
