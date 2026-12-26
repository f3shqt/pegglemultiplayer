// A simulated Duel for testing duel_match.cpp without Peggle: a small board, a bucket that
// moves all the time, two players with the balls and other settings of the Setup. As in Peggle, a shot only goes the same
// way on both PCs if both have just loaded the same saved bytes, use the same seed and turn,
// and get extra inputs at the same tick.
//
// It also does main.cpp's part: what happens on the board is reported straight to `match`.
#pragma once
#include "../src/duel.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <random>

namespace pvp {
namespace duel {

struct Faults {
    int drift = 0;              // shots in 1000 that go slightly differently on this PC only
    int spoil = 0;              // points too many after the last shot, on this PC only
    int loadTicks = 0;          // how long a level takes to load
    bool neverLoads = false;
    bool startDiffers = false;  // the level comes out differently on this PC
    // The first call that fails, counted from 1 (0: none), and whether all later ones fail too.
    int failStart = 0, failSave = 0, failLoad = 0;
    bool failForever = false;
};

constexpr float kDown = 4.712389f;  // straight down, in radians counterclockwise, as in Peggle

struct FakeRules {
    uint32_t level = 1;         // which board; the same on both PCs
    bool extraBalls = false;    // a green peg can give the player another ball
    bool extraTurns = false;    // a green peg gives the same player another turn (not in Peggle)
    int bucket = 50;            // half its width. It gives the player another go if the ball has hit a peg
    bool plainScores = false;   // 100 for each orange peg and nothing else, so that ties happen
    bool looks = false;         // equal boards are saved as different bytes
    bool noEndBoard = false;    // no saved board with the last result
    size_t padding = 0;         // makes saved boards larger
};

class FakeGame : public IGame {
public:
    static constexpr int kPegs = 40, kBucketTicks = 640, kMaxShotTicks = 600, kWidth = 640;

    IMatch* match = nullptr;
    int me = 0;
    Faults faults;
    FakeRules rules;
    std::mt19937 rng;           // for faults only

    // What the tests look at
    Setup setup;
    std::array<std::string, kPlayers> names;
    bool locked = false;
    float aim = 0;              // where the cannon was last shown
    int starts = 0;
    int scoresShown = 0;
    int loads = 0, loadsFailed = 0, savesFailed = 0;
    int lateInputs = 0;         // reached this game after their tick had passed
    uint32_t firedFrom = 0;     // hash of the board the latest shot started from
    int fired = 0, settled = 0; // shots in this game
    float cannon = kDown;       // where this player points, for FireNow
    int timeUps = 0;            // shots that FireNow made
    Result last;                // of the latest shot, with the true hash
    std::string misuse;         // the first broken promise of the IGame contract

    bool Open() const { return open_; }
    bool Flying() const { return flying_; }
    int Shooter() const { return b_.shooter; }
    bool IsOver() const { return b_.over != 0; }
    Score ScoreOf(int p) const { return {b_.points[p], b_.balls[p]}; }
    uint32_t Hash() const { return HashOf(b_); }
    uint32_t HashNoBucket() const { Board b = b_; b.bucket = 0; return HashOf(b); }
    int ShotTick() const { return tick_; }

    // ------------------------------------------------ the player at this PC
    bool Click(float angle) {
        if (locked || !CanShoot()) return false;
        Shot s;
        s.angle = angle;
        if (!Write(s.before) || !Load(s.before)) return false;  // the shooter loads them too
        const uint32_t turn = match->Get().turn;
        match->Fired(s);                        // Match fills in the turn
        s.turn = turn;
        if (open_) Launch(s);
        return true;
    }
    void Press(int32_t kick) {                  // the flippers
        if (!flying_ || shown_) return;
        Input i;
        i.turn = match->Get().turn;
        i.tick = uint32_t(tick_);
        i.kind = 1;
        i.value = kick;
        Kick(i);
        match->Pressed(i);
    }
    void Quit() {                               // to the main menu, or a restart
        if (!open_ && !loading_) return;
        Close();
        match->Aborted();
    }

    void Tick() {
        if (loading_ > 0 && !faults.neverLoads && --loading_ == 0) {
            open_ = true;
            match->Loaded(true, "");
            return;
        }
        if (!open_ || b_.over || (shown_ && uint32_t(tick_) >= limit_)) return;    // held: nothing moves
        b_.bucket = (b_.bucket + 1 + setup.rules[BucketSpeed]) % kBucketTicks;
        ++age_;
        if (!flying_) return;
        const bool gone = Fly();
        if (!shown_) match->Ticked(uint32_t(tick_));
        if (gone && open_) Land();
    }

    // ------------------------------------------------ IGame
    bool Start(const Setup& s, const std::array<std::string, kPlayers>& n) override {
        ++starts;
        Close();
        if (Fails(starts, faults.failStart)) return false;
        if (s.first >= kPlayers) Misuse("Start: nobody shoots first");
        setup = s;
        names = n;
        b_ = Board();
        // Match also makes up a random level, so that is not looked at either.
        const uint32_t level = ValueOf(s.rules, RandomLevel) ? 0 : s.level.stage * 100u + s.level.level;
        std::mt19937 r(rules.level * 7919u + level);
        for (int i = 0; i < 12; ++i) b_.orange |= 1ull << (r() % kPegs);
        for (int i = 0; i < 6; ++i) b_.green |= 1ull << (r() % kPegs);
        b_.green &= ~b_.orange;
        if (!ValueOf(s.rules, Greens)) b_.green = 0;
        for (int p = 0; p < kPlayers; ++p) { b_.points[p] = HeadStartOf(s.rules, p); b_.balls[p] = ValueOf(s.rules, Balls); }
        b_.bucket = int32_t(r() % kBucketTicks);
        b_.purple = int32_t(r() % kPegs);
        if (faults.startDiffers) b_.green ^= 1ull << (r() % kPegs), b_.orange &= ~b_.green;
        b_.shooter = s.first;
        loading_ = 1 + faults.loadTicks;
        limit_ = kNoLimit;
        fired = settled = loads = 0;
        return true;
    }
    void Leave() override { Close(); }
    bool CanShoot() const override { return open_ && !flying_ && !b_.over; }
    bool Save(State& out) override {
        if (!CanShoot()) { Misuse("Save: the board is not still"); return false; }
        return Write(out);
    }
    bool Load(const State& s) override {
        Board b;
        if (Fails(++loadCalls_, faults.failLoad)) { ++loadsFailed; return false; }
        if (!open_ || flying_ || s.bytes.size() != sizeof b + rules.padding) return false;
        std::memcpy(&b, s.bytes.data(), sizeof b);
        if (HashOf(b) != s.hash || !Sane(b)) return false;
        ++loads;
        b_ = b;
        loaded_ = s.bytes;
        age_ = 0;
        return true;
    }
    void ShowScores(const std::array<Score, kPlayers>& s) override {
        if (!open_ || flying_) Misuse("ShowScores: the board is not still");
        for (int p = 0; p < kPlayers; ++p) { b_.points[p] = s[p].points; b_.balls[p] = s[p].balls; }
        SetWinner();                            // Peggle keeps none: it follows from the points
        ++scoresShown;
    }
    void LockInput(bool on) override { locked = on; }
    void ShowAim(float angle) override {
        if (!std::isfinite(angle)) Misuse("ShowAim: bad angle");
        if (open_ && !flying_ && !b_.over && b_.shooter == me) Misuse("ShowAim: moved the player's own cannon");
        aim = angle;
    }
    bool Fire(const Shot& s) override {
        if (!CanShoot()) { Misuse("Fire: the board is not still"); return false; }
        if (b_.shooter == me) Misuse("Fire: it is this player's own turn");
        if (age_ || loaded_ != s.before.bytes) Misuse("Fire: Shot::before was not loaded just before");
        shown_ = true;
        shownTurn_ = s.turn;
        Launch(s);
        return true;
    }
    void RunTo(uint32_t tick) override { limit_ = tick; }
    void FireNow() override { if (b_.shooter == me && Click(cannon)) ++timeUps; }
    void Play(const Input& i) override {
        if (!fired || shownTurn_ != i.turn) { Misuse("Play: that shot was never shown"); return; }
        if (!flying_ || !shown_) return;        // it ended earlier here
        if (int(i.tick) < tick_) ++lateInputs;
        if (int(i.tick) <= tick_) Kick(i); else inputs_.push_back(i);
    }

private:
    struct Board {
        uint64_t alive = (1ull << kPegs) - 1, orange = 0, green = 0;
        int32_t points[kPlayers] = {}, balls[kPlayers] = {};
        int32_t bucket = 0, shooter = 0, over = 0, winner = -1, purple = 0;
        uint32_t looks = 0;                     // sparks and the like: saved, but not part of the hash
    };
    static constexpr int kUnit = 256, kHeight = 480;

    static uint32_t HashOf(Board b) {
        b.looks = 0;
        const uint8_t* p = reinterpret_cast<const uint8_t*>(&b);
        uint32_t h = 2166136261u;
        for (size_t i = 0; i < sizeof b; ++i) h = (h ^ p[i]) * 16777619u;
        return h;
    }
    static bool Sane(const Board& b) {
        for (int p = 0; p < kPlayers; ++p)
            if (b.balls[p] < 0 || b.balls[p] > 31 || b.points[p] < 0) return false;
        return b.shooter >= 0 && b.shooter < kPlayers && b.bucket >= 0 && b.bucket < kBucketTicks &&
               b.winner >= -1 && b.winner < kPlayers && b.purple >= 0 && b.purple < kPegs;
    }
    bool Fails(int call, int first) const { return first && (faults.failForever ? call >= first : call == first); }
    void Misuse(const char* what) { if (misuse.empty()) misuse = what; }
    void Close() { open_ = flying_ = shown_ = false; loading_ = 0; inputs_.clear(); }
    bool Write(State& out) {
        out = State();
        out.hash = Hash();
        if (Fails(++saveCalls_, faults.failSave)) { ++savesFailed; return false; }
        if (rules.looks) b_.looks = rng();
        out.bytes.assign(sizeof b_ + rules.padding, 0);
        std::memcpy(out.bytes.data(), &b_, sizeof b_);
        return true;
    }

    void Launch(const Shot& s) {
        // Peggle would use level.seed, but Match makes that one up, and test runs must repeat.
        dice_.seed(rules.level * 31 + s.turn);
        ++fired;
        firedFrom = Hash();
        flying_ = true;
        tick_ = 0;
        hits_ = 0;
        x_ = kWidth / 2 * kUnit;
        y_ = 40 * kUnit;
        vx_ = int(std::lround(std::cos(s.angle) * 1600));
        vy_ = int(std::lround(-std::sin(s.angle) * 1600));
        if (age_ || loaded_ != s.before.bytes) vx_ += 2;    // the last digits of a live board differ
        driftAt_ = int(rng() % 1000) < faults.drift ? 1 + int(rng() % 60) : 0;
    }
    void SetWinner() { b_.winner = b_.points[0] == b_.points[1] ? -1 : b_.points[0] > b_.points[1] ? 0 : 1; }
    void Kick(const Input& i) { if (i.kind == 1) vx_ += std::clamp(i.value, -800, 800); }

    bool Fly() {                                // true when the ball is gone
        for (size_t i = 0; i < inputs_.size();)
            if (int(inputs_[i].tick) <= tick_) { Kick(inputs_[i]); inputs_.erase(inputs_.begin() + i); } else ++i;
        ++tick_;
        if (tick_ == driftAt_) {
            const int kind = int(rng() % 5);
            if (kind == 0) b_.bucket = (b_.bucket + 1) % kBucketTicks;
            else if (kind == 1) b_.points[b_.shooter] += 10;
            else if (kind == 2) b_.balls[1 - b_.shooter] ^= 1;
            else vx_ += kind == 3 ? 1 : 150;
        }
        vy_ += 13;
        x_ += vx_;
        y_ += vy_;
        if (x_ < 0 || x_ > kWidth * kUnit) { vx_ = -vx_; x_ = std::clamp(x_, 0, kWidth * kUnit); }
        if (y_ < 0) { vy_ = std::abs(vy_); y_ = 0; }
        for (int i = 0; i < kPegs; ++i) {
            if (!(b_.alive >> i & 1)) continue;
            const int row = i / 8;
            const int64_t dx = x_ / kUnit - (60 + i % 8 * 70 + row % 2 * 35), dy = y_ / kUnit - (150 + row * 60);
            const int64_t d = dx * dx + dy * dy;
            if (d >= 18 * 18) continue;
            b_.alive &= ~(1ull << i);
            hits_ |= 1ull << i;
            const int64_t in = vx_ * dx + vy_ * dy;
            if (in >= 0) continue;              // moving away, or at the very center
            vx_ -= int(19 * in * dx / (10 * d));
            vy_ -= int(19 * in * dy / (10 * d));
        }
        return y_ > kHeight * kUnit || tick_ >= kMaxShotTicks;
    }

    void Land() {
        const int p = b_.shooter, other = 1 - p;
        const uint64_t orange = hits_ & b_.orange;
        int32_t count = 0, base = 0;
        for (int i = 0; i < kPegs; ++i)
            if (hits_ >> i & 1) { ++count; base += orange >> i & 1 ? 100 : rules.plainScores ? 0 : i == b_.purple ? 500 : 10; }
        const bool caught = count && std::abs(x_ / kUnit - std::abs(b_.bucket - kBucketTicks / 2) * 2) < rules.bucket;
        const bool goesOn = ValueOf(setup.rules, GoAgain) && caught && (b_.alive & b_.orange);
        if (rules.plainScores) b_.points[p] += base;
        else {
            b_.points[p] += base * count;
            if (caught) b_.points[p] += 250;
            if (!orange && ValueOf(setup.rules, MissCosts)) b_.points[p] -= b_.points[p] / 4;
        }
        if (hits_) b_.purple = int32_t(dice_() % kPegs);
        if (rules.extraBalls && (hits_ & b_.green) && dice_() % 2 && b_.balls[p] < 2 * ValueOf(setup.rules, Balls)) ++b_.balls[p];
        if (!goesOn) --b_.balls[p];
        const bool again = goesOn || (rules.extraTurns && (hits_ & b_.green) && b_.balls[p] > 0);
        if (!again && b_.balls[other] > 0) b_.shooter = other;
        if (!(b_.alive & b_.orange) || (!b_.balls[0] && !b_.balls[1])) {
            b_.over = 1;
            b_.points[p] += faults.spoil;
            SetWinner();
        }
        flying_ = shown_ = false;
        inputs_.clear();
        ++settled;

        Result r;
        r.turn = match->Get().turn;
        for (int i = 0; i < kPlayers; ++i) r.score[i] = ScoreOf(i);
        r.next = uint8_t(b_.shooter);
        r.over = b_.over != 0;
        r.winner = int8_t(b_.winner);
        r.again = goesOn;
        last = r;
        last.after.hash = Hash();
        if (r.over && rules.noEndBoard) r.after.hash = Hash(); else Write(r.after);
        match->Settled(r);
    }

    Board b_;
    bool open_ = false, flying_ = false, shown_ = false;
    int loading_ = 0, tick_ = 0, driftAt_ = 0;
    int x_ = 0, y_ = 0, vx_ = 0, vy_ = 0;
    uint64_t hits_ = 0;
    uint32_t shownTurn_ = 0;
    std::vector<Input> inputs_;
    uint32_t limit_ = kNoLimit;
    int age_ = 0;               // ticks since the last Load
    std::vector<uint8_t> loaded_;
    std::mt19937 dice_;         // the game's own random numbers
    int saveCalls_ = 0, loadCalls_ = 0;
};

} // namespace duel
} // namespace pvp
