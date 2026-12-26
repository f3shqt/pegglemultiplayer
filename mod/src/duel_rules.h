// The settings of a Duel, all in one table: the settings page, the messages, the checks, the
// practice bot and the tests go by it. The normal ones are Peggle's own rules, but for GoAgain.
//
// A setting travels and is stored as the number of its option, so a new option belongs at the
// end of its list or needs another version number.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace pvp {
namespace duel {

enum Rule { GoAgain, Balls, Greens, MissCosts, Seconds, BucketSpeed, BestOf, RandomLevel, HeadStart, Chaos, ChaosEvery, ChaosWheels, ChaosStack, RuleCount };
// The last ones are for Chaos Mode, which has a place and a page of its own. The page with the settings lists the others.
constexpr int kListedRules = Chaos, kChaosRules = RuleCount - ChaosEvery;

// `brief` says it without the name of the setting, for where only the changed ones are listed.
struct Option { int value; const char *label, *brief; };
struct RuleInfo { const char* name; uint8_t normal; uint8_t count; Option options[13]; };

constexpr RuleInfo kRules[RuleCount] = {
    {"Bucket: go again", 1, 2, {{0, "Off", "no extra go"}, {1, "On", "extra go"}}},
    {"Balls for each player", 3, 13, {{3, "3", "3 balls"}, {4, "4", "4 balls"}, {5, "5", "5 balls"}, {6, "6", "6 balls"},
        {7, "7", "7 balls"}, {8, "8", "8 balls"}, {9, "9", "9 balls"}, {10, "10", "10 balls"}, {11, "11", "11 balls"},
        {12, "12", "12 balls"}, {13, "13", "13 balls"}, {14, "14", "14 balls"}, {15, "15", "15 balls"}}},
    // In the whole game. Peggle shows one at a time.
    {"Green pegs (powers)", 2, 5, {{0, "None", "no powers"}, {1, "1", "1 green peg"}, {2, "2", "2 green pegs"},
        {3, "3", "3 green pegs"}, {4, "4", "4 green pegs"}}},
    {"Missing every orange", 0, 2, {{1, "Costs 25%", "misses cost 25%"}, {0, "Is free", "misses are free"}}},
    {"Time for each shot", 0, 4, {{0, "No limit", "no time limit"}, {15, "15 seconds", "15 seconds"},
        {30, "30 seconds", "30 seconds"}, {60, "60 seconds", "60 seconds"}}},
    // Ticks for the way there and back, 0: whatever Peggle wants. It uses 260, and 130 to 200 for some powers.
    {"Bucket speed", 0, 3, {{0, "Normal", "normal bucket"}, {400, "Slow", "slow bucket"}, {160, "Fast", "fast bucket"}}},
    {"Match", 0, 3, {{1, "One game", "one game"}, {3, "Best of 3", "best of 3"}, {5, "Best of 5", "best of 5"}}},
    {"Level", 0, 2, {{0, "As chosen", "chosen level"}, {1, "Random", "random levels"}}},
    // Points. Below 0: for the joiner.
    {"Head start", 0, 9, {{0, "Nobody", "no head start"}, {10000, "10,000", "+10,000"}, {25000, "25,000", "+25,000"},
        {50000, "50,000", "+50,000"}, {100000, "100,000", "+100,000"}, {-10000, "10,000", "+10,000"}, {-25000, "25,000", "+25,000"},
        {-50000, "50,000", "+50,000"}, {-100000, "100,000", "+100,000"}}},
    {"Chaos Mode", 0, 2, {{0, "Off", "no chaos"}, {1, "On", "Chaos Mode"}}},
    // In the order of chaos::Every.
    {"The wheel spins", 0, 5, {{0, "Every game", "every game"}, {1, "Every round", "every round"}, {2, "Every turn", "every turn"},
        {3, "Every 2nd ball", "every 2nd ball"}, {4, "Every ball", "every ball"}}},
    {"Wheels at once", 0, 4, {{1, "1", "1 wheel"}, {2, "2", "2 wheels"}, {4, "4", "4 wheels"}, {8, "8", "8 wheels"}}},
    {"Stack effects", 0, 2, {{0, "Off", "no stacking"}, {1, "On", "stacking"}}},
};

using Rules = std::array<uint8_t, RuleCount>;       // the chosen option of each

constexpr Rules NormalRules() {
    return {kRules[0].normal, kRules[1].normal, kRules[2].normal, kRules[3].normal, kRules[4].normal,
            kRules[5].normal, kRules[6].normal, kRules[7].normal, kRules[8].normal, kRules[9].normal,
            kRules[10].normal, kRules[11].normal, kRules[12].normal};
}
inline bool ValidRules(const Rules& r) {
    for (int i = 0; i < RuleCount; ++i) if (r[static_cast<size_t>(i)] >= kRules[i].count) return false;
    return true;
}
constexpr const Option& Chosen(const Rules& r, Rule rule) {
    const uint8_t n = r[rule];
    return kRules[rule].options[n < kRules[rule].count ? n : kRules[rule].normal];
}
constexpr int ValueOf(const Rules& r, Rule rule) { return Chosen(r, rule).value; }
constexpr int WinsNeeded(const Rules& r) { return ValueOf(r, BestOf) / 2 + 1; }
constexpr int HeadStartOf(const Rules& r, int player) {
    const int n = ValueOf(r, HeadStart);
    return player == 0 ? (n > 0 ? n : 0) : (n < 0 ? -n : 0);
}
inline std::string RuleDigits(const Rules& r) {     // for the log and the ini file
    std::string s;
    for (const uint8_t n : r) s += (s.empty() ? "" : " ") + std::to_string(n);
    return s;
}

} // namespace duel
} // namespace pvp
