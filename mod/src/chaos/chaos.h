// Chaos Mode: before each game of a Duel, Peggle's Lucky Spin wheel picks one of 21 effects for both players. The
// host can have more wheels, let them spin during the game too, and let the effects pile up. Two abilities come from the green pegs besides.
//
// Both PCs play every shot themselves and must end it with the same board. So whatever changes the game
// may depend only on the board, on Saved below and on Random. Never on the clock, on drawing, on a
// pointer's value (the game's sets are sorted by it) or on what only one of the two PCs knows.
//
// Nothing in here knows the game, so tests can use it alone.
#pragma once
#include <array>
#include <cstdint>

namespace pvp {
namespace chaos {

// The numbers travel between the PCs as bits of Setup::played.
enum Effect : uint8_t {
    PegParade, LightsOut, BucketBrigade, MusicalPegs, RubberRoom, Popcorn, HotPotato, FeverRush, TugOfWar, MysteryPegs,
    ChainReaction, MagnetBucket, TwinCannons, WindyDay, PowerShuffle, FeverFloor, SecondLaunch, RunawayPeg, RobinHood,
    BumperCars, Encore, EffectCount, NoEffect = 255
};
constexpr uint32_t kAllEffects = (1u << EffectCount) - 1;

struct Info {
    const char *first, *second;     // its name, on two lines of a slice of the wheel. The second may be empty
    const char* line;               // what it does, for under the name
};
constexpr Info kEffects[EffectCount] = {
    {"Peg", "Parade", "The pegs slowly circle the board"},
    {"Lights", "Out", "It's dark, except around the ball"},
    {"Bucket", "Brigade", "Three buckets instead of one"},
    {"Musical", "Pegs", "The pegs swap colors after every shot"},
    {"Rubber", "Room", "The ball bounces much harder"},
    {"Popcorn", "", "Blue pegs pop back up and score again"},
    {"Hot", "Potato", "The ball explodes on its ninth peg"},
    {"Fever", "Rush", "The last five orange pegs count triple"},
    {"Tug of", "War", "Pull the bar all the way to win at once"},
    {"Mystery", "Pegs", "Every peg is gray until you hit it"},
    {"Chain", "Reaction", "A peg lights up neighbors of its color"},
    {"Magnet", "Bucket", "The bucket pulls the ball in"},
    {"Twin", "Cannons", "A second ball mirrors your shot"},
    {"Windy", "Day", "The wind changes after every shot"},
    {"Power", "Shuffle", "A surprise power on every shot"},
    {"Fever", "Floor", "Fever's point buckets on every shot"},
    {"Second", "Launch", "Stick to your first peg and aim again"},
    {"Runaway", "Peg", "Catch the gold peg. It moves every shot"},
    {"Robin", "Hood", "Whoever is behind scores double"},
    {"Bumper", "Cars", "Bumpers drive across the board"},
    {"Encore", "", "Every ball drops in once more"},
};

enum Ability : uint8_t { Butterfingers = 1, Bodyguard = 2 };     // bits

inline uint32_t Mix(uint32_t h, uint32_t v) {
    h = (h ^ v) * 0x9E3779B1u;
    return h ^ h >> 15;
}

// How a Duel plays Chaos Mode. The host's choice.
enum class Every { Game, Round, Turn, OtherBall, Ball };        // when the wheels spin again. A round: both have had a turn
constexpr int kMostWheels = 8;
struct Plan {
    uint32_t seed = 0, played = 0;  // of the level; the effects that this match has had
    Every every = Every::Game;
    int wheels = 1;
    bool stack = false;             // new effects join the ones that are on. Else they take their place
};

// What a wheel shows and where it stops. Both PCs work it out from the seed of the game and the effects that
// there have been, so there is nothing to send and nothing to argue about.
struct Spin {
    std::array<uint8_t, 4> slot{};  // clockwise from the top of the wheel at rest. Four different effects
    uint8_t winner = 0;             // of the slots
    uint8_t Result() const { return slot[winner]; }
};
struct Spins {                      // of all wheels at once. No two have the same winner
    int count = 0;
    std::array<Spin, kMostWheels> wheel{};
    uint32_t Results() const {
        uint32_t all = 0;
        for (int i = 0; i < count; ++i) all |= 1u << wheel[static_cast<size_t>(i)].Result();
        return all;
    }
};

// The only ones that can't be on together: Fever Floor takes the bucket away.
inline uint32_t Clashing(uint32_t on) {
    constexpr uint32_t kFloor = 1u << FeverFloor, kBuckets = 1u << BucketBrigade | 1u << MagnetBucket;
    return (on & kFloor ? kBuckets : 0) | (on & kBuckets ? kFloor : 0);
}
// The bar of Tug of War needs a whole game.
inline uint32_t Unfit(const Plan& p) { return p.every != Every::Game && !p.stack ? 1u << TugOfWar : 0; }

// `had`: they come again only when nothing else is left. `now`: they are on. Fewer wheels if there is not enough for all.
inline Spins SpinsFor(const Plan& plan, uint32_t seed, uint32_t had, uint32_t now) {
    uint32_t h = Mix(seed, 0x43484F53);
    const auto pick = [&](uint32_t from) {      // one of these bits
        uint32_t n = 0;
        for (uint32_t e = 0; e < EffectCount; ++e) n += from >> e & 1;
        h = Mix(h, n + 1);
        uint32_t left = (h >> 8) % n;
        for (uint8_t e = 0;; ++e) if (from >> e & 1 && !left--) return e;
    };
    Spins s;
    uint32_t taken = plan.stack ? now : 0;
    while (s.count < plan.wheels && s.count < kMostWheels) {
        const uint32_t free = kAllEffects & ~taken & ~Clashing(taken) & ~Unfit(plan);
        if (!free) break;
        const uint32_t fresh = free & ~had & ~now, other = free & ~now;
        const uint8_t winner = pick(fresh ? fresh : other ? other : free);
        taken |= 1u << winner;
        Spin& w = s.wheel[static_cast<size_t>(s.count++)];
        w.winner = static_cast<uint8_t>(pick(15));
        uint32_t shown = 1u << winner;          // the others only stand there: new ones if there are any
        for (uint8_t i = 0; i < 4; ++i) {
            if (i == w.winner) { w.slot[i] = winner; continue; }
            const uint32_t good = fresh & ~shown, any = kAllEffects & ~shown;
            w.slot[i] = pick(good ? good : any);
            shown |= 1u << w.slot[i];
        }
    }
    return s;
}
inline Spins FirstSpins(const Plan& p) { return SpinsFor(p, p.seed, p.played, 0); }     // before the game

// What Peggle's own saved board has no room for. It travels behind the board's bytes and is part of its hash.
struct Own { std::array<int32_t, 6> data{}; };      // one effect's. Whole numbers, or the bits of a float
struct Saved {
    uint32_t on = 0;                        // the effects, as bits
    uint32_t had = 0;                       // the wheels have stopped at these in this game
    uint16_t spins = 0;                     // how often they have turned again
    uint8_t balls = 0;                      // since then
    uint8_t last = 0, first = 0;            // whose turn it was, and who began
    uint8_t now = 0;                        // abilities on this turn, from the other player
    std::array<uint8_t, 2> waiting{};       // and on each player's next one
    std::array<Own, EffectCount> own{};
};
static_assert(sizeof(Saved) == 16 + EffectCount * 24, "it travels as it is, and has no gaps");

} // namespace chaos
} // namespace pvp
