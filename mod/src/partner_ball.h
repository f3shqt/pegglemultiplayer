// Co-op: turns the ball positions the partner sends into smooth movement on screen.
// Pure drawing data: nothing here can reach the match rules or the game.
//
// Positions arrive about 20 times a second, unevenly, and some never do. So the
// partner's ball is shown a little in the past, where the positions on both sides of
// that moment are usually known, and moves in a straight line between them.
#pragma once
#include <algorithm>
#include <cstdint>
#include <deque>
#include <vector>

#include "pvp.h"

namespace pvp {

class PartnerBall {
public:
    static constexpr double kDelayMs = 150;     // how far in the past: evens out late messages
    static constexpr double kHoldMs = 250;      // no news for this long: hide the ball
    static constexpr double kMaxGapMs = 400;    // do not draw a line through a longer gap
    static constexpr double kTrailStepMs = 14;
    static constexpr int kTrail = 6;

    struct Point { float x, y; };
    struct Ball {
        uint16_t id;
        std::vector<Point> trail;               // where it is now, then where it was
    };

    void Clear() { *this = PartnerBall(); }

    // now: any steady clock in milliseconds. It may wrap around.
    void Add(const Flight& f, uint32_t now) {
        if (known_ && f.shot < shot_) return;   // left over from an earlier shot
        if (!known_ || f.shot > shot_) {
            Clear();
            known_ = true;
            shot_ = f.shot;
            start_ = now;
        }
        const double at = Since(now);
        for (const FlightStep& s : f.steps) {
            if (!steps_.empty() && s.ms <= steps_.back().step.ms) continue;
            steps_.push_back({s, at - s.ms});
        }
        while (steps_.size() > kMaxSteps) steps_.pop_front();
    }

    // Call once per drawn frame, with a clock that never goes back.
    std::vector<Ball> At(uint32_t now) {
        std::vector<Ball> out;
        if (steps_.empty()) return out;
        Advance(Since(now));
        const FlightStep* s = Before(play_);
        if (!s) return out;
        for (const BallAt& b : s->balls) {
            Point p;
            if (!Find(b.id, play_, p)) continue;
            Ball ball{b.id, {p}};
            for (int i = 1; i <= kTrail && Find(b.id, play_ - i * kTrailStepMs, p); ++i) ball.trail.push_back(p);
            out.push_back(std::move(ball));
        }
        return out;
    }

private:
    static constexpr size_t kMaxSteps = 96;     // about two seconds
    struct Arrived {
        FlightStep step;
        double lag;                             // our clock minus the sender's
    };

    double Since(uint32_t now) const { return static_cast<double>(static_cast<int32_t>(now - start_)); }

    // Moves play_, the sender's time being shown. The message that travelled fastest
    // tells how the two clocks compare; the others were only held up on the way.
    void Advance(double now) {
        double lag = steps_.back().lag;
        for (const Arrived& a : steps_) lag = std::min(lag, a.lag);
        const double want = now - lag - kDelayMs;
        const double passed = std::max(0.0, now - last_);
        last_ = now;
        if (!playing_ || want - play_ > kMaxGapMs) {    // just begun, or after a long break
            playing_ = true;
            play_ = want;
            return;
        }
        // Normal speed, or up to a fifth faster or slower to catch up. Never backwards.
        play_ += std::clamp(want - play_, passed * 0.8, passed * 1.2);
    }

    const FlightStep* Before(double ms) const {
        for (size_t i = steps_.size(); i-- > 0;)
            if (steps_[i].step.ms <= ms) return &steps_[i].step;
        return nullptr;
    }

    static const BallAt* Get(const FlightStep& s, uint16_t id) {
        for (const BallAt& b : s.balls) if (b.id == id) return &b;
        return nullptr;
    }

    bool Find(uint16_t id, double ms, Point& out) const {
        size_t i = steps_.size();
        while (i > 0 && steps_[i - 1].step.ms > ms) --i;
        if (i == 0) return false;
        const FlightStep& a = steps_[i - 1].step;
        const BallAt* from = Get(a, id);
        if (!from) return false;
        out = {from->x, from->y};
        if (i == steps_.size()) return ms - a.ms <= kHoldMs;    // no news yet: wait a moment
        const FlightStep& b = steps_[i].step;
        if (b.ms - a.ms > kMaxGapMs) return ms - a.ms <= kHoldMs;
        if (const BallAt* to = Get(b, id)) {
            const float t = static_cast<float>((ms - a.ms) / (b.ms - a.ms));
            out.x += (to->x - from->x) * t;
            out.y += (to->y - from->y) * t;
        }
        return true;                            // the last moment before it was gone
    }

    bool known_ = false, playing_ = false;
    uint32_t shot_ = 0, start_ = 0;
    double play_ = 0, last_ = 0;
    std::deque<Arrived> steps_;
};

// Pegs the partner's ball has hit in the shot that is still running. They are only marked:
// the shot could still end without counting, for example when the partner leaves.
class TakenPegs {
public:
    // The shot the partner is in, or 0 when their ball is not moving. Call after every message.
    void Follow(uint32_t shot) {
        if (shot == shot_) return;
        shot_ = shot;
        pegs_.clear();
    }
    void Add(const Flight& f, size_t pegsInLevel) {
        if (!shot_ || f.shot != shot_) return;      // too late, or not a shot we know of
        for (uint16_t id : f.hits)
            if (id < pegsInLevel && !Has(id)) pegs_.push_back(id);
    }
    bool Has(uint16_t id) const { return std::find(pegs_.begin(), pegs_.end(), id) != pegs_.end(); }
    const std::vector<uint16_t>& Pegs() const { return pegs_; }

private:
    uint32_t shot_ = 0;
    std::vector<uint16_t> pegs_;
};

} // namespace pvp
