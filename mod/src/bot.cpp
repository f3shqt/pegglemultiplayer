#include "bot.h"
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <iterator>

namespace pvp {
namespace bot {
namespace {

using duel::Kind;

// Radians, counterclockwise, as logic+0xE0 in the game. Read from the game's code, not tried.
constexpr float kStraightDown = 4.712389f, kWidest = 1.1f;

// Peggle's own Easy and Normal, and its Master, the only one that never errs on purpose. Counted by test_duel_computer
// on ten of Peggle's levels, a shot hits about 2.9 orange pegs at random, and 3.8, 4.6 and 5.6 with these.
constexpr int kDifficulty[Levels] = {-1, 0, 10};
constexpr double kGiveUp = 8;           // seconds for Peggle's search; it needs about 1.5

duel::Packet Make(Kind k) { duel::Packet p; p.kind = k; return p; }

} // namespace

Bot::Bot(const Options& o, std::function<void(const Message&)> send)
    : opt_(o), send_(std::move(send)), rng_(o.seed), fine_(std::clamp(int(o.speed / pool::Player::kSteps / .04), 1, 100)),
      player_(o.seed, fine_, o.level == Easy ? pool::Skill::Easy : o.level == Hard ? pool::Skill::Hard : pool::Skill::Normal),
      from_(kStraightDown), to_(kStraightDown) {}

void Bot::Say(const char* format, ...) {
    if (!opt_.say) return;
    char text[512];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);
    opt_.say(text);
}

void Bot::Send(const duel::Packet& p) {
    Message m;
    m.type = MsgType::Duel;
    m.data = duel::Encode(p);
    send_(m);
}

void Bot::Connected() {
    playing_ = myTurn_ = false;
    agreed_ = game_ = 0;
    breaks_ = -1;
    pool_.reset();
    end_ = End::No;
    Message hello;
    hello.type = MsgType::Hello;
    hello.name = opt_.name;
    send_(hello);
}

void Bot::Step() {
    if (end_ != End::No) return;
    if (myTurn_) Play();
    if (pool_) PlayPool();
}

void Bot::Receive(const Message& m) {
    duel::Packet p;
    if (m.type == MsgType::Bye) {
        if (playing_) Over(1);
        if (end_ == End::No) end_ = End::Left;
    } else if (m.type == MsgType::Hello) {
        if (m.version != kProtocolVersion) {
            Say("The other player has a different mod version (theirs %u, ours %u).", m.version, kProtocolVersion);
            end_ = End::Version;
            return;
        }
        them_ = m.name.empty() ? "Opponent" : m.name;
        Say("Opponent: %s", them_.c_str());
        duel::Packet c = Make(Kind::Character);
        c.character = uint8_t(opt_.character >= 0 ? opt_.character : duel::kPlayable[rng_() % std::size(duel::kPlayable)]);
        c.noBoard = true;
        Send(c);
    } else if (m.type == MsgType::Duel && duel::Decode(m.data, p)) {
        Follow(p);
    } else if (m.type == MsgType::Pool && pool_) {
        pool_->Receive(m.data.data(), m.data.size());
    }
}

void Bot::Follow(const duel::Packet& p) {
    switch (p.kind) {
    case Kind::Setup:               // whatever the host likes
        if (p.setup.id <= agreed_) return;
        agreed_ = p.setup.id;
        if (!p.setup.pool) Read(p.setup.rules);     // they are Duel's
        if (!pool_ || !playing_) Agree();   // else once the balls lie still here too
        return;
    case Kind::Start:
        if (pool_ && playing_) Over(pool_->Winner());   // we are still showing its last shot
        pool_.reset();
        game_ = p.setup.id;
        if (p.setup.pool) { StartPool(p.setup); return; }
        turn_ = 0;
        first_ = p.setup.first;
        limit_ = duel::ValueOf(p.setup.rules, duel::Seconds);
        playing_ = true;
        myTurn_ = false;
        Say("Level %d-%d started. %s first.", p.setup.level.stage + 1, p.setup.level.level + 1,
            first_ ? "The bot shoots" : (them_ + " shoots").c_str());
        return;
    case Kind::Loaded: {
        if (!playing_ || turn_ || p.id != game_) return;
        duel::Packet l = Make(Kind::Loaded);
        l.id = game_;
        l.state.hash = p.state.hash;
        Send(l);
        Turn(first_);
        return;
    }
    case Kind::Shot:
        if (playing_ && p.shot.turn == turn_) Say("  %s shoots.", them_.c_str());
        return;
    case Kind::Result:
        if (playing_ && p.result.turn == turn_) Result(p.result);
        return;
    case Kind::LoadFailed:
        if (!playing_ || p.id != game_) return;
        playing_ = myTurn_ = false;
        Say("%s could not go on with this game.", them_.c_str());
        return;
    case Kind::Leave:
        if (!playing_ || p.id != game_) return;
        Say("%s left the game.", them_.c_str());
        Over(1);
        return;
    default:
        return;
    }
}

void Bot::Agree() {
    duel::Packet a = Make(Kind::Agree);
    a.id = agreed_;
    Send(a);
}

// The settings that are not the normal ones, once for each change.
void Bot::Read(const duel::Rules& rules) {
    std::string s;
    for (int i = 0; i < duel::RuleCount; ++i)
        if (rules[size_t(i)] != duel::kRules[i].normal) s += (s.empty() ? "" : ", ") + std::string(duel::Chosen(rules, duel::Rule(i)).brief);
    if (s == rules_) return;
    if (!s.empty() || rules_ != "\n") Say("Settings: %s.", s.empty() ? "normal rules" : s.c_str());
    rules_ = s;
}

void Bot::Result(const duel::Result& r) {
    duel::Packet d = Make(Kind::Done);
    d.turn = turn_;
    Send(d);
    Say("  Score: bot %d, %s %d. Balls left: %d and %d.", r.score[1].points, them_.c_str(), r.score[0].points,
        r.score[1].balls, r.score[0].balls);
    if (r.again) Say("  In the bucket: %s again.", r.next == 1 ? "the bot goes" : (them_ + " goes").c_str());
    if (r.over) Over(r.winner);
    else Turn(r.next);
}

void Bot::Turn(int shooter) {
    ++turn_;
    myTurn_ = shooter == 1;
    if (!myTurn_) return;
    from_ = to_;
    do to_ = kStraightDown + float(Rand(-kWidest, kWidest)); while (std::fabs(to_ - from_) < 0.15f);
    mind_ = opt_.think ? Mind::Pause : Mind::Random;
    thinkAt_ = After(opt_.speed * Rand(0.2, 0.45));
    giveUp_ = After(limit_ > 0 ? std::clamp(limit_ - 5, 0., kGiveUp) : kGiveUp);
    double wait = opt_.speed * Rand(0.7, 1.3);
    if (limit_ > 0) wait = std::clamp(wait, 0., limit_ - 2);  // its own clock: nobody else ends its turn
    nextAim_ = opt_.clock();
    shootAt_ = After(wait);
    aimFor_ = std::min(wait * 0.6, 2.0);
}

void Bot::Shoot(float angle) {
    duel::Packet p = Make(Kind::Shot);
    p.shot.turn = turn_;
    p.shot.angle = to_ = angle;
    Send(p);
    myTurn_ = false;
    Say("  The bot shoots.");
}

void Bot::Play() {
    if (mind_ == Mind::Pause && Due(thinkAt_) && opt_.think(kDifficulty[opt_.level])) mind_ = Mind::Thinking;
    if (mind_ == Mind::Thinking) {              // Peggle itself turns the cannon there
        float angle = 0;
        const duel::Thought t = opt_.thinking(angle);
        // At once: on a level that moves, the shot was worked out for this moment.
        if (t == duel::Thought::Done) { Shoot(angle); return; }
        if (t == duel::Thought::None) mind_ = Mind::Pause;      // the board was not ready after all
    }
    if (mind_ != Mind::Random) {
        if (!Due(giveUp_)) return;
        if (opt_.note) opt_.note("bot: Peggle's computer player gave no shot, so this one is random");
        mind_ = Mind::Random;
        aimFor_ = 1;
        shootAt_ = After(1.2);
        nextAim_ = opt_.clock();
    }
    // Swings the cannon to its aim, waits a moment, and shoots.
    if (Due(shootAt_)) {
        Shoot(to_);
    } else if (Due(nextAim_)) {
        nextAim_ = After(0.05);
        const double left = int32_t(shootAt_ - opt_.clock()) / 1000.0;
        const double part = std::clamp(1.2 - left / std::max(aimFor_, 0.01), 0.0, 1.0);
        duel::Packet p = Make(Kind::Aim);
        p.aim.turn = turn_;
        p.aim.angle = from_ + (to_ - from_) * float(part);
        Send(p);
    }
}

// The first to break comes from the seed, and then they take turns, as in the match.
void Bot::StartPool(const duel::Setup& s) {
    breaks_ = breaks_ < 0 ? int(s.level.seed >> 16 & 1) : 1 - breaks_;
    pool_ = std::make_unique<pool::Session>(s.id, s.level.seed, 1, breaks_, pool::Tuning());
    playing_ = true;
    myTurn_ = false;
    stepped_ = opt_.clock();
    nextStep_ = 0;
    Say("8-ball pool started. %s.", breaks_ ? "The bot breaks" : (them_ + " breaks").c_str());
}

void Bot::PlayPool() {
    const uint32_t now = opt_.clock(), passed = now - stepped_;
    stepped_ = now;
    nextStep_ -= passed;
    pool_->Update(uint32_t(std::min<uint64_t>(uint64_t(passed) * opt_.hurry, 1000)));
    if (!playing_ || !pool_->Mine()) nextStep_ = std::clamp(opt_.speed * 200, 5., 1000.);     // a moment to look at the table
    for (int i = 0; i < 10 && playing_ && pool_->Mine() && nextStep_ <= 0; ++i) {
        nextStep_ += opt_.speed * 1000 / pool::Player::kSteps / fine_;
        player_.Step(*pool_);
    }
    for (pool::Bytes& b : pool_->TakeOutgoing()) {
        Message m;
        m.type = MsgType::Pool;
        m.data = std::move(b);
        send_(m);
    }
    for (const pool::Record& r : pool_->TakeRecords()) {
        int left[3] = {};
        for (int i = 1; i < pool::kBalls; ++i) if (i != 8 && r.after.balls.b[i].in) ++left[pool::ColorOf(i)];
        Say("  %s: %d orange and %d blue balls left%s.", r.shooter ? "The bot shoots" : (them_ + " shoots").c_str(), left[1], left[2],
            r.after.game.foul != pool::Foul::None ? ", foul" : "");
        if (r.otherBefore || r.otherAfter) Say("  The two tables were not the same. The one of %s counts.", them_.c_str());
    }
    if (pool_->Broken() != pool::Trouble::None) {
        Say("This game can't go on: %s.", pool_->Broken() == pool::Trouble::Stuck ? "no answer" : "a message makes no sense");
        playing_ = false;
        pool_.reset();
        end_ = End::Broken;
    } else if (playing_ && pool_->Over()) {
        Over(pool_->Winner());
        if (end_ == End::No && agreed_ > game_) Agree();
    }
}

void Bot::Over(int winner) {
    if (pool_ && pool_->Winner() >= 0) winner = pool_->Winner();    // decided before the other one left
    playing_ = myTurn_ = false;
    ++(winner < 0 ? drawn_ : winner == 1 ? won_ : lost_);
    Say("%s", winner < 0 ? "It's a tie." : winner == 1 ? "The bot wins." : (them_ + " wins.").c_str());
    if (opt_.games && Games() >= opt_.games) end_ = End::Enough;
}

// ------------------------------------------------------------- the other end of nothing
namespace {
class BotNet final : public INet {
public:
    explicit BotNet(const Options& o) : bot_(o, [this](const Message& m) { waiting_.push_back(m); }) {}
    bool Host(uint16_t) override {
        state_ = NetState::Connected;
        bot_.Connected();
        return true;
    }
    bool Join(const std::string&, uint16_t) override { return false; }
    void Send(const Message& m) override { if (state_ == NetState::Connected) bot_.Receive(m); }
    bool Poll(Message& out) override {
        if (waiting_.empty() && state_ == NetState::Connected) {
            bot_.Step();
            if (bot_.Ended() != Bot::End::No) state_ = NetState::Closed;
        }
        if (waiting_.empty()) return false;
        out = std::move(waiting_.front());
        waiting_.pop_front();
        return true;
    }
    NetState State() const override { return state_; }
    std::string Error() const override { return state_ == NetState::Closed ? "The bot has stopped." : ""; }
    void Close() override { state_ = NetState::Idle; waiting_.clear(); }
private:
    std::deque<Message> waiting_;       // for the player. Before bot_, which writes into it
    Bot bot_;
    NetState state_ = NetState::Idle;
};
} // namespace

std::unique_ptr<INet> CreateBotNet(const Options& o) { return std::make_unique<BotNet>(o); }

} // namespace bot
} // namespace pvp
