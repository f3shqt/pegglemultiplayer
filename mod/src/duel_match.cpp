// Keeps two games of Peggle's Duel in step: see the contract in duel.h.
//
// Setups. Only the host proposes. Every change gets a new id, and Agree names the id, so an
// agreement never counts for something else. When both have agreed the host sends Start with
// the next id. The joiner accepts only a Start for what they agreed to.
//
// Loading. The host sends its board once the level is open. The joiner loads that board and
// answers with its hash, which also begins turn 1. Whoever gives up before sending Loaded
// sends LoadFailed and nobody wins; after it, leaving is Leave and the other player wins.
//
// Turns. Both sides count them. The shooter sends Shot n and, when the board is still, Result n.
// The watcher shows the shot. Once its own copy is still too, it loads the shooter's board if the
// two differ, and sends Done n as soon as it could shoot itself. With that the watcher is in
// turn n + 1, and the shooter is when Done n arrives. Whoever shoots then has their input unlocked.
// After the last shot nobody waits: the result shows at once, and the watcher's board follows.
//
// Rules. They are part of the setup, so any change withdraws both agreements. The host also counts
// the match (best of so many games) and sends it along. A time limit is kept by the shooter's side,
// which makes its game shoot; the watcher only shows about how much is left.
//
// Everything names its turn or setup, and counts only in the one phase that waits for it.
#include "duel.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <random>
#include <utility>

namespace pvp {
namespace duel {
namespace {

constexpr size_t kMaxName = 24;
constexpr uint32_t kAimMs = 50, kTickMs = 100;
constexpr uint32_t kFireAgainMs = 500;      // if the game would not shoot when the time was up
constexpr uint32_t kWheelMs = 12000;        // a level with the wheel before it takes that much longer to be ready
constexpr uint32_t kMaxStepMs = 1000;       // our own game standing still is not the other's fault
constexpr int kTries = 20;                  // frames to try to show a shot

// What we are waiting for, when `slow` shows, and when it ends. Fever can take a minute, and
// the watcher's copy starts later than the shot. Aiming is a person thinking.
enum class Wait { None, Hello, Start, MyLevel, TheirLevel, Aim, Shot, Done };
struct Limit { uint32_t slow, end; };
constexpr Limit kLimits[] = {{0, 0}, {10000, 30000}, {10000, 60000}, {60000, 60000}, {15000, 90000},
                             {60000, 600000}, {75000, 180000}, {15000, 180000}};

std::string CleanName(const std::string& in, const char* fallback) {
    std::string out = in.substr(0, kMaxName);
    for (char& c : out)
        if (c < 32 || c > 126) c = '?';
    return out.empty() ? fallback : out;
}

bool Valid(const Setup& s) {
    return s.level.stage >= 0 && s.level.stage < kStages && s.level.level >= 0 && s.level.level < kStageLevels &&
           Playable(s.character[0]) && Playable(s.character[1]) && s.first < kPlayers &&
           ValidRules(s.rules) && s.series[0] < WinsNeeded(s.rules) && s.series[1] < WinsNeeded(s.rules) &&
           s.played <= chaos::kAllEffects;
}

// The match after a game of it. Ties count for nobody, and neither does a game of pool: the settings are Duel's.
std::array<uint8_t, kPlayers> Counted(const Setup& s, int8_t winner) {
    std::array<uint8_t, kPlayers> n = s.series;
    if (winner >= 0 && IsDuel(s)) ++n[size_t(winner)];
    return n;
}
// And as it goes into the next game: a new one, if somebody has won it.
std::array<uint8_t, kPlayers> NextSeries(const Setup& s, int8_t winner) {
    const std::array<uint8_t, kPlayers> n = Counted(s, winner);
    const int needed = WinsNeeded(s.rules);
    return n[0] >= needed || n[1] >= needed ? std::array<uint8_t, kPlayers>{} : n;
}
// As the players see it. A game of pool is always one game.
int ToWin(const Setup& s) { return IsDuel(s) ? WinsNeeded(s.rules) : 1; }

// The effects of Chaos Mode that this match has had. A new match may bring any but the last ones.
uint32_t NextPlayed(const Setup& s, int8_t winner) {
    if (!ChaosDuel(s)) return s.played;
    const uint32_t last = SpinsOf(s).Results();
    const std::array<uint8_t, kPlayers> n = Counted(s, winner);
    const int needed = WinsNeeded(s.rules);
    return n[0] >= needed || n[1] >= needed ? last : s.played | last;
}

Setup Following(Setup s, int8_t winner) {
    if (!IsDuel(s)) return s;           // the Duel that was chosen waits as it is, with its match
    s.played = NextPlayed(s, winner);   // by the match as it was
    s.series = NextSeries(s, winner);
    if (WinsNeeded(s.rules) > 1) s.first = uint8_t(1 - s.first);
    if (!RandomDuel(s) && s.inOrder && ++s.level.level == kStageLevels) {
        s.level.level = 0;
        s.level.stage = (s.level.stage + 1) % kStages;
    }
    return s;
}

int8_t Leader(const std::array<Score, kPlayers>& s) {
    return s[0].points == s[1].points ? int8_t(-1) : s[0].points > s[1].points ? int8_t(0) : int8_t(1);
}

bool SameResult(const Result& a, const Result& b) {
    for (int i = 0; i < kPlayers; ++i)
        if (a.score[i].points != b.score[i].points || a.score[i].balls != b.score[i].balls) return false;
    return a.after.hash == b.after.hash && a.next == b.next && a.over == b.over && a.again == b.again;
}

class DuelMatch final : public IMatch {
public:
    explicit DuelMatch(IGame& game) : game_(game) {}

    void Begin(bool host, const std::string& name) override {
        out_.clear();
        Reset(Phase::Waiting);
        view_.me = host ? 0 : 1;
        view_.names[view_.me] = CleanName(name, "Player");
        poolFirst_ = -1;
    }

    void Connected() override {
        if (view_.phase != Phase::Waiting && view_.phase != Phase::Ended) return;
        Begin(Host(), std::string(view_.names[view_.me]));
        linked_ = true;
        Message m;
        m.type = MsgType::Hello;
        m.name = view_.names[view_.me];
        out_.push_back(std::move(m));
    }

    void Disconnected() override {
        if (!linked_) return;
        out_.clear();
        Gone(End::Dropped, "");
        Notice("Connection lost");
    }

    void Receive(const Message& m) override {
        if (!linked_) return;
        if (m.type == MsgType::Hello) {
            OnHello(m);
        } else if (m.type == MsgType::Bye) {
            out_.clear();
            Gone(End::Left, Them() + " left");
            Notice(view_.endText);
        } else if (m.type == MsgType::Duel && view_.phase != Phase::Waiting) {
            Packet p;
            if (Decode(m.data, p)) OnPacket(p);
            else Stop(End::Refused, Them() + "'s game sent something that makes no sense");
        }
    }

    std::vector<Message> TakeMessages() override { return std::exchange(out_, {}); }
    std::vector<std::string> TakeNotices() override {
        // A Ready can arrive just before our own change to the offer in
        // this frame. Only announce it if it still applies when displayed.
        if (std::exchange(readyNotice_, false) && InMenu() && view_.end == End::None && view_.iAgreed != view_.theyAgreed)
            Notice(view_.iAgreed ? "Waiting for " + Them() : Them() + " is ready");
        return std::exchange(notices_, {});
    }
    const View& Get() const override { return view_; }

    void Update(uint32_t nowMs) override {
        const uint32_t passed = std::min(nowMs - now_, kMaxStepMs);
        now_ = nowMs;
        ShareLevel();
        if (view_.phase == Phase::MyTurn && !view_.shooting) {
            if (locked_ && game_.CanShoot()) Lock(false);
            SendAim();
        }
        ShowShot();
        CatchUp();
        ShowEnd();
        if (view_.phase == Phase::TheirTurn && t_.newAim && !t_.shot && game_.CanShoot()) {
            t_.newAim = false;
            game_.ShowAim(*t_.aim);
        }
        Watch(passed);
        CountDown(passed);
    }

    // ------------------------------------------------------------ from the menu
    void Choose(const Setup& s) override {
        Setup n = s;
        n.character[1] = theirPick_;
        n.series = n.rules == view_.setup.rules ? view_.setup.series : std::array<uint8_t, kPlayers>{};
        n.played = view_.setup.played;
        if (!Host() || Busy() || !Valid(n) || SameChoice(n, view_.setup)) return;
        Propose(n);
    }

    void ChooseCharacter(uint8_t c) override {
        if (!Playable(c)) return;
        if (Host()) {
            Setup s = view_.setup;
            s.character[0] = c;
            Choose(s);
            return;
        }
        if (Busy()) return;
        myPick_ = c;
        if (view_.setup.character[1] == c) return;
        view_.setup.character[1] = c;
        view_.iAgreed = false;
        SendPick();
    }

    void Agree() override {
        if (!linked_ || !InMenu() || view_.iAgreed || (!Host() && view_.setup.id == 0)) return;
        view_.iAgreed = true;
        SendAgree();
        if (!view_.theyAgreed) readyNotice_ = true;
        else if (Host()) StartNext();
    }

    void Leave() override {
        if (Playing() && Decided()) TakeResult();
        if (Playing() || (view_.phase == Phase::Loading && g_.shared)) SendId(Kind::Leave);
        else if (view_.phase == Phase::Loading) SendId(Kind::LoadFailed);
        SendBye();
        linked_ = false;
        Reset(Phase::Offline);
    }

    // ------------------------------------------------------------ from the game
    void Loaded(bool ok, const std::string& why) override {
        if (view_.phase != Phase::Loading || g_.opened) return;
        g_.opened = ok;
        if (!ok) FailLevel(why.empty() ? "The level could not be opened" : why);
    }

    void Aimed(float angle) override {
        if (view_.phase != Phase::MyTurn || view_.shooting || locked_ || !std::isfinite(angle)) return;
        if (t_.aim && *t_.aim == angle) return;
        t_.aim = angle;
        t_.newAim = true;
        SendAim();
    }

    void Fired(const duel::Shot& s) override {
        if (view_.phase != Phase::MyTurn || view_.shooting || !std::isfinite(s.angle)) return;
        view_.shooting = true;              // input stays unlocked: some shots can be steered
        view_.timeLeft = -1;
        Packet p = Make(Kind::Shot);
        p.shot = s;
        p.shot.turn = view_.turn;
        Send(p);
        tickSentAt_ = now_;
    }

    void Ticked(uint32_t tick) override {
        if (view_.phase == Phase::MyTurn && view_.shooting && now_ - tickSentAt_ >= kTickMs) SendTick(tick);
    }

    void Pressed(const duel::Input& i) override {
        if (view_.phase != Phase::MyTurn || !view_.shooting || t_.pressed == kMaxInputs) return;
        ++t_.pressed;
        SendTick(i.tick);
        Packet p = Make(Kind::Input);
        p.input = i;
        p.input.turn = view_.turn;
        Send(p);
    }

    void Settled(const duel::Result& r) override {
        if (view_.phase == Phase::TheirTurn && t_.shown && !noBoard_) {
            view_.shooting = false;
            view_.phase = Phase::Settling;
            t_.mine = r;
            CatchUp();
        } else if ((view_.phase == Phase::MyTurn || view_.phase == Phase::TheirTurn) && view_.shooting) {
            Packet p = Make(Kind::Result);
            p.result = r;
            p.result.turn = view_.turn;
            p.result.winner = r.over ? Leader(r.score) : int8_t(-1);
            p.result.again = r.again && !r.over && r.next == view_.shooter;
            Send(p);
            view_.shooting = false;
            view_.score = r.score;
            next_ = r.next;
            again_ = p.result.again;
            Lock(true);
            if (r.over) Finish(p.result.winner);
            else view_.phase = Phase::Settling;
        } else if (view_.phase == Phase::Over && t_.shown && t_.theirs && !t_.mine) {
            t_.mine = r;                    // the result was known before our copy got there
            ShowEnd();
        }
    }

    void Aborted() override {
        inLevel_ = false;
        if (Playing() && t_.theirs && t_.theirs->over) {
            TakeResult();
        } else if (Playing() || (view_.phase == Phase::Loading && g_.shared)) {
            SendId(Kind::Leave);
            g_.iLeft = true;
            Notice("You left the game");
            Finish(int8_t(1 - view_.me));
        } else if (view_.phase == Phase::Loading) {
            FailLevel("Start cancelled");
        }
        Lock(false);                        // whatever they play now is their own
    }

    void PoolWon(int winner, bool ended) override {
        if (view_.phase != Phase::Pool || winner < 0 || winner >= kPlayers) return;
        poolWinner_ = int8_t(winner);
        if (ended) TakeResult();
    }

    void PoolBroken(End why, const std::string& text) override {
        if (view_.phase == Phase::Pool) Stop(why, text);
    }


private:
    struct Game {
        Setup setup;
        bool opened = false;                // our level is there
        bool shared = false;                // we sent Loaded
        std::optional<State> host;          // joiner: the board to load
        bool iLeft = false;
    };
    struct Turn {
        std::optional<float> aim;           // the shooter's latest
        bool newAim = false;                // not sent or shown yet
        std::optional<duel::Shot> shot;     // theirs
        int tries = 0;
        bool shown = false, skipped = false;
        bool ended = false;                 // the last board has been dealt with
        uint32_t tick = 0;                  // how far the shooter is known to be
        size_t pressed = 0;
        std::vector<duel::Input> inputs;    // theirs
        uint32_t clock = 0, fireAt = 0;     // ms spent aiming; when to shoot for the player
        std::optional<duel::Result> mine, theirs;   // watcher: our copy's result, and the real one
    };

    bool Host() const { return view_.me == 0; }
    bool MyShot() const { return view_.shooter == view_.me; }
    bool Decides() const { return MyShot() || noBoard_; }   // our board is the real one
    const std::string& Them() const { return view_.names[1 - view_.me]; }
    bool InMenu() const { return view_.phase == Phase::Lobby || view_.phase == Phase::Over; }
    bool Playing() const {
        return view_.phase == Phase::MyTurn || view_.phase == Phase::TheirTurn || view_.phase == Phase::Settling ||
               view_.phase == Phase::Pool;
    }
    bool Decided() const { return poolWinner_ >= 0 || (t_.theirs && t_.theirs->over); }
    bool Busy() const { return Playing() || view_.phase == Phase::Loading; }

    void Notice(const std::string& s) { notices_.push_back(s); }

    void Lock(bool on) {
        if (!on && !locked_) return;
        locked_ = on;
        game_.LockInput(on);
    }

    void ExitLevel() {
        if (std::exchange(inLevel_, false)) game_.Leave();
        Lock(false);
    }

    void Reset(Phase p) {                   // the host's choice stays, and so does each player's character
        linked_ = false;
        View v;
        v.phase = p;
        v.me = view_.me;
        v.names[v.me] = view_.names[v.me];
        v.setup = view_.setup;
        v.setup.id = 0;
        v.setup.series = {};
        view_ = v;
        readyNotice_ = false;
        theirPick_ = v.setup.character[1];
        noBoard_ = false;
        offer_ = Setup();
        agreedId_ = theirAgree_ = 0;
        g_ = Game();
        t_ = Turn();
        ExitLevel();
    }

    // ------------------------------------------------------------ sending
    static Packet Make(Kind k) { Packet p; p.kind = k; return p; }

    void Send(const Packet& p) {
        if (!linked_ || view_.phase == Phase::Waiting) return;
        Message m;
        m.type = MsgType::Duel;
        m.data = Encode(p);
        out_.push_back(std::move(m));
    }
    void SendId(Kind k) {                   // about the game that is on
        Packet p = Make(k);
        p.id = g_.setup.id;
        Send(p);
    }
    void SendBye() {
        if (!linked_) return;
        Message m;
        m.type = MsgType::Bye;
        out_.push_back(std::move(m));
    }
    void SendPick() {
        Packet p = Make(Kind::Character);
        p.character = view_.setup.character[1];
        Send(p);
    }
    // The joiner waits with this until the host has repeated their latest character.
    void SendAgree() {
        if (!Host() && !SameChoice(view_.setup, offer_)) return;
        agreedId_ = view_.setup.id;
        Packet p = Make(Kind::Agree);
        p.id = agreedId_;
        Send(p);
    }
    void SendAim() {
        if (!t_.newAim || now_ - aimSentAt_ < kAimMs) return;
        t_.newAim = false;
        aimSentAt_ = now_;
        Packet p = Make(Kind::Aim);
        p.aim = {view_.turn, *t_.aim};
        Send(p);
    }
    void SendTick(uint32_t tick) {
        if (tick <= t_.tick) return;
        t_.tick = tick;
        tickSentAt_ = now_;
        Packet p = Make(Kind::Tick);
        p.turn = view_.turn;
        p.tick = tick;
        Send(p);
    }

    // ------------------------------------------------------------ the end
    // Keeps a finished game's result, and gives us the win if they left an unfinished one.
    void Gone(End e, const std::string& text) {
        linked_ = false;
        view_.end = e;
        view_.endText = text;
        view_.iAgreed = view_.theyAgreed = view_.slow = false;
        if (Playing() && Decided()) TakeResult();
        else if (Playing() && e == End::Left) Finish(int8_t(view_.me));
        if (view_.phase == Phase::Over) return;
        view_.phase = Phase::Ended;
        view_.shooting = false;
        view_.timeLeft = -1;
        ExitLevel();
    }

    void Stop(End e, const std::string& text) {
        if (Busy()) SendId(Kind::LoadFailed);
        SendBye();
        Gone(e, text);
        Notice(text);
    }

    void CountWin(int by) {
        if (view_.winner >= 0) view_.wins[view_.winner] += by;
    }

    // Only while the shooter really can shoot, so a slow PC or line costs nobody any time.
    void CountDown(uint32_t passed) {
        const uint32_t limit = uint32_t(ValueOf(g_.setup.rules, Seconds)) * 1000;
        const bool mine = view_.phase == Phase::MyTurn;
        const bool aiming = limit && !view_.shooting && (mine || (view_.phase == Phase::TheirTurn && !t_.shot));
        view_.timeLeft = -1;
        if (!aiming) return;
        if (mine ? !locked_ : game_.CanShoot()) t_.clock += passed;
        view_.timeLeft = t_.clock < limit ? int(limit - t_.clock) : 0;
        if (!mine || locked_ || t_.clock < std::max(limit, t_.fireAt)) return;
        t_.fireAt = t_.clock + kFireAgainMs;
        game_.FireNow();
    }

    // The second time in one game, this corrects the result.
    void Finish(int8_t winner) {
        const bool first = view_.phase != Phase::Over;
        if (!first) CountWin(-1);
        view_.phase = Phase::Over;
        view_.winner = winner;
        view_.shooting = view_.slow = false;
        view_.timeLeft = -1;
        CountWin(1);
        const auto series = IsDuel(g_.setup) ? Counted(g_.setup, winner) : std::array<uint8_t, kPlayers>{};
        view_.series = {series[0], series[1]};
        view_.toWin = ToWin(g_.setup);
        Lock(inLevel_);                     // pool has no board
        if (t_.shown) game_.RunTo(kNoLimit);
        Notice(winner < 0 ? "It's a tie!" : winner == view_.me ? "You win!" : Them() + " wins!");
        if (!first) {                       // the choice may have changed since, but not who won
            Setup s = view_.setup;
            s.series = s.rules == g_.setup.rules ? NextSeries(g_.setup, winner) : s.series;
            if (Host() && s.series != view_.setup.series) Propose(s);
            return;
        }
        if (Host()) {
            Propose(Following(g_.setup, winner));
            return;
        }
        const uint32_t id = view_.setup.id; // the host's proposal will most likely be the same
        view_.setup = Following(g_.setup, winner);
        view_.setup.id = id;
        TakeOffer();
    }

    void TakeResult() {
        if (poolWinner_ >= 0) { Finish(poolWinner_); return; }
        view_.score = t_.theirs->score;
        Finish(t_.theirs->winner);
        ShowEnd();
    }

    // Watcher: behind the result Peggle still shows our own copy, which may have another score.
    // Only for the eye, so it never holds anything up, and failing changes nothing.
    void ShowEnd() {
        if (view_.phase != Phase::Over || !inLevel_ || t_.ended || !t_.theirs || !(t_.mine || t_.skipped)) return;
        const State& after = t_.theirs->after;
        if (!(t_.mine && SameResult(*t_.mine, *t_.theirs))) {
            if (!game_.CanShoot() && !(t_.mine && t_.mine->over)) return;   // not still yet
            if (after.bytes.empty() || !game_.Load(after)) game_.ShowScores(t_.theirs->score);
            ++view_.repairs;
        }
        t_.ended = true;
    }

    // Back to the lobby with the same level, because one of us could not open it.
    void CancelStart(const std::string& why) {
        if (view_.phase == Phase::Over) CountWin(-1);
        view_.phase = Phase::Lobby;
        view_.winner = -1;
        ExitLevel();
        view_.endText = why;                // a notice is soon gone
        Notice(why);
        if (Host()) Propose(g_.setup);
        else TakeOffer();
    }

    void FailLevel(const std::string& why) {
        SendId(Kind::LoadFailed);
        CancelStart(why);
    }

    // ------------------------------------------------------------ setups
    void Propose(Setup s) {
        s.id = view_.setup.id + 1;
        s.character[1] = theirPick_;
        view_.setup = s;
        view_.iAgreed = view_.theyAgreed = false;
        Packet p = Make(Kind::Setup);
        p.setup = s;
        Send(p);
    }

    // Joiner: an older echo must not undo a newer character click. Keep the host's exact
    // proposal in offer_ for validating Start. SendAgree waits for an echo of our latest pick.
    void TakeOffer() {
        if (!InMenu()) return;
        if (myPick_ >= 0) view_.setup.character[1] = uint8_t(myPick_);  // a pick that crossed Start
        if (offer_.id <= view_.setup.id) return;
        Setup shown = offer_;
        if (myPick_ >= 0) shown.character[1] = uint8_t(myPick_);
        view_.iAgreed = view_.iAgreed && SameChoice(shown, view_.setup);
        view_.setup = shown;
        if (shown.character[1] != offer_.character[1]) SendPick();
        if (view_.iAgreed) SendAgree();
        SeeAgreement();
    }

    void SeeAgreement() {
        const bool before = view_.theyAgreed;
        view_.theyAgreed = InMenu() && theirAgree_ != 0 && theirAgree_ == view_.setup.id;
        if (!view_.theyAgreed || before) return;
        if (!view_.iAgreed) readyNotice_ = true;
        else if (Host()) StartNext();
    }

    void StartNext() {
        Setup s = view_.setup;
        ++s.id;
        std::random_device random;
        s.level.seed = random();
        if (RandomDuel(s)) {                // any but the last one
            const uint32_t all = kStages * kStageLevels, last = uint32_t(s.level.stage * kStageLevels + s.level.level);
            const uint32_t n = (last + 1 + random() % (all - 1)) % all;
            s.level.stage = int(n) / kStageLevels;
            s.level.level = int(n) % kStageLevels;
        }
        Packet p = Make(Kind::Start);
        p.setup = s;
        Send(p);
        StartGame(s);
    }

    void StartGame(const Setup& s) {
        View v;
        v.phase = Phase::Loading;
        v.me = view_.me;
        v.names = view_.names;
        v.wins = view_.wins;
        v.setup = s;
        if (IsDuel(s)) {
            for (int p = 0; p < kPlayers; ++p) v.score[p] = {HeadStartOf(s.rules, p), ValueOf(s.rules, Balls)};
            v.series = {s.series[0], s.series[1]};
        }
        v.toWin = ToWin(s);
        v.shooter = s.first;
        view_ = v;
        agreedId_ = theirAgree_ = 0;
        g_ = Game();
        g_.setup = s;
        t_ = Turn();
        poolWinner_ = -1;
        if (s.pool) {                       // no level to open, and each deals the same balls for itself
            ExitLevel();                    // of a Duel before it
            poolFirst_ = poolFirst_ < 0 ? int(s.level.seed >> 16 & 1) : 1 - poolFirst_;
            view_.shooter = poolFirst_;
            view_.phase = Phase::Pool;
            return;
        }
        inLevel_ = true;
        Lock(true);
        if (!game_.Start(s, view_.names)) Loaded(false, "");
    }

    // ------------------------------------------------------------ in the game
    void ShareLevel() {
        if (view_.phase != Phase::Loading || !g_.opened || g_.shared || !game_.CanShoot()) return;
        Packet p = Make(Kind::Loaded);
        p.id = g_.setup.id;
        if (Host()) {
            if (!game_.Save(p.state)) return;
            hash_ = p.state.hash;
        } else {
            if (!g_.host) return;
            if (!game_.Load(*g_.host)) { FailLevel("The host's board could not be loaded"); return; }
            p.state.hash = g_.host->hash;
            g_.host.reset();
        }
        g_.shared = true;
        Send(p);
        if (!Host()) NextTurn(g_.setup.first, false);
    }

    void NextTurn(int shooter, bool again) {
        ++view_.turn;
        view_.again = again;
        view_.shooter = shooter;
        view_.shooting = false;
        view_.phase = MyShot() ? Phase::MyTurn : Phase::TheirTurn;
        t_ = Turn();
        wait_ = Wait::None;                 // a new wait, even if it is for the same thing
        Lock(true);                         // until the board is ready
    }

    // Watcher: the same board and then the same shot, with no step of the game in between.
    void ShowShot() {
        if (view_.phase != Phase::TheirTurn || !t_.shot || t_.shown || t_.skipped || !game_.CanShoot()) return;
        const bool loaded = (!noBoard_ || game_.Save(t_.shot->before)) && game_.Load(t_.shot->before);
        if (loaded) game_.RunTo(t_.theirs || noBoard_ ? kNoLimit : t_.tick);
        t_.shot->byBot = noBoard_;
        if (loaded && game_.CanShoot() && game_.Fire(*t_.shot)) {
            t_.shown = view_.shooting = true;
            for (const duel::Input& i : t_.inputs) game_.Play(i);
        } else if (!loaded || ++t_.tries == kTries) {
            if (noBoard_) Stop(End::OutOfStep, "The bot's shot could not be shown");
            t_.skipped = true;              // the Result puts it right
        }
    }

    // Watcher: ends the turn once both the real result and our own copy's are there.
    void CatchUp() {
        if (!Playing() || MyShot() || !t_.theirs || !(t_.mine || t_.skipped)) return;
        const duel::Result& r = *t_.theirs;
        if (r.over) { TakeResult(); return; }
        if (!t_.mine || !SameResult(*t_.mine, r)) {
            if (!game_.CanShoot() && !(t_.mine && t_.mine->over)) return;
            if (!game_.Load(r.after)) {
                Stop(End::OutOfStep, Them() + "'s board could not be loaded");
                return;
            }
            ++view_.repairs;
            t_.mine = r;
        }
        view_.score = r.score;
        if (!game_.CanShoot()) return;
        Packet p = Make(Kind::Done);
        p.turn = view_.turn;
        Send(p);
        NextTurn(r.next, r.again);
    }

    // ------------------------------------------------------------ receiving
    void OnHello(const Message& m) {
        if (view_.phase != Phase::Waiting) return;
        std::string& them = view_.names[1 - view_.me];
        them = CleanName(m.name, "Opponent");
        if (m.version != kProtocolVersion) {
            Stop(End::Refused, m.version < kProtocolVersion
                ? them + " has an older version of the mod. They need yours."
                : "Your version of the mod is older. Get the one " + them + " has.");
            return;
        }
        view_.phase = Phase::Lobby;
        Notice(them + " joined");
        if (Host()) {
            Propose(view_.setup);
        } else if (myPick_ >= 0) {
            view_.setup.character[1] = uint8_t(myPick_);
            SendPick();
        }
    }

    void OnPacket(Packet& p) {
        const bool thisGame = p.id == g_.setup.id;
        if (p.kind == Kind::Tick && p.turn == 0) return;    // another version says what else it can play
        const bool watching = view_.phase == Phase::TheirTurn;      // and our copy has not settled
        const bool setup = p.kind == Kind::Setup || p.kind == Kind::Start;
        if ((setup && !Host() && !(Playable(p.setup.character[0]) && Playable(p.setup.character[1]))) ||
            (p.kind == Kind::Character && Host() && !Playable(p.character))) {
            Stop(End::Refused, Them() + " chose a character that can't play online yet. Please both use the newest version of the mod.");
            return;
        }
        if (setup && !Host() && !Valid(p.setup)) {
            Stop(End::Refused, Them() + "'s game sent settings that make no sense");
            return;
        }
        switch (p.kind) {
        case Kind::Setup:
            if (Host() || p.setup.id <= offer_.id) return;
            offer_ = p.setup;
            TakeOffer();
            return;

        case Kind::Character:
            if (!Host()) return;
            if (InMenu()) noBoard_ = p.noBoard; // never in the middle of a game
            theirPick_ = p.character;
            if (InMenu() && view_.setup.character[1] != theirPick_) Propose(view_.setup);
            return;

        case Kind::Agree:
            theirAgree_ = p.id;
            SeeAgreement();
            return;

        case Kind::Start:
            if (Host() || !InMenu() || p.setup.id <= view_.setup.id) return;
            if (agreedId_ == 0 || agreedId_ != offer_.id || p.setup.id != agreedId_ + 1 || !SameChoice(p.setup, offer_)) {
                Stop(End::Refused, "The two games no longer agree on the level");
                return;
            }
            StartGame(p.setup);
            return;

        case Kind::Loaded:
            if (view_.phase != Phase::Loading || !thisGame) return;
            if (!Host()) {
                if (!g_.host) g_.host = std::move(p.state);
            } else if (g_.shared) {
                if (p.state.hash == hash_) NextTurn(g_.setup.first, false);
                else Stop(End::OutOfStep, "The two boards are different");
            }
            return;

        case Kind::LoadFailed:
            if (!thisGame) return;
            if (view_.phase == Phase::Loading || (view_.phase == Phase::Over && view_.turn == 0 && g_.iLeft)) {
                CancelStart(Them() + " could not open the level");
            } else if (Playing()) {
                out_.clear();
                Gone(End::OutOfStep, "The two games were no longer in step");
                Notice(view_.endText);
            }
            return;

        case Kind::Leave:
            if (!thisGame) return;
            if (view_.phase == Phase::Over && std::exchange(g_.iLeft, false)) {
                Finish(-1);                 // both at the same moment
            } else if (view_.phase == Phase::Loading || (Playing() && !Decided())) {
                Notice(Them() + " left the game");
                Finish(int8_t(view_.me));
            }
            return;

        case Kind::Aim:
            if (!watching || t_.shot || p.aim.turn != view_.turn) return;
            t_.aim = p.aim.angle;
            t_.newAim = true;
            wait_ = Wait::None;             // someone is there
            return;

        case Kind::Shot:
            if (!watching || t_.shot || p.shot.turn != view_.turn) return;
            t_.shot = std::move(p.shot);
            view_.timeLeft = -1;
            ShowShot();
            return;

        case Kind::Tick:
            if (!watching || !t_.shot || t_.theirs || p.turn != view_.turn || p.tick <= t_.tick) return;
            t_.tick = p.tick;
            if (t_.shown) game_.RunTo(t_.tick);
            return;

        case Kind::Input: {
            const duel::Input& i = p.input;
            if (!watching || !t_.shot || t_.theirs || i.turn != view_.turn || t_.inputs.size() == kMaxInputs) return;
            if (!t_.inputs.empty()) {
                const duel::Input& last = t_.inputs.back();
                if (i.tick < last.tick || (i.tick == last.tick && i.kind == last.kind && i.value == last.value)) return;
            }
            t_.inputs.push_back(i);
            if (t_.shown) game_.Play(i);
            return;
        }

        case Kind::Result:
            if (p.result.turn != view_.turn || Decides() || !t_.shot || t_.theirs) return;
            if (!Playing() && !(view_.phase == Phase::Over && g_.iLeft && p.result.over)) return;
            if ((p.result.over && p.result.winner != Leader(p.result.score)) ||
                (p.result.again && (p.result.over || p.result.next != view_.shooter))) {
                Stop(End::Refused, Them() + "'s game sent an impossible result");
                return;
            }
            t_.theirs = std::move(p.result);
            if (view_.phase == Phase::Over) {   // it had ended before we left
                g_.iLeft = false;
                TakeResult();
                return;
            }
            if (t_.shown) game_.RunTo(kNoLimit);
            CatchUp();
            return;

        case Kind::Done:
            if (view_.phase == Phase::Settling && Decides() && p.turn == view_.turn) NextTurn(next_, again_);
            return;
        }
    }

    // ------------------------------------------------------------ time limits
    Wait Waiting() const {
        switch (view_.phase) {
        case Phase::Waiting:   return linked_ ? Wait::Hello : Wait::None;
        case Phase::Lobby:
        case Phase::Over:      return !Host() && view_.iAgreed && view_.theyAgreed ? Wait::Start : Wait::None;
        case Phase::Loading:   return g_.shared || (g_.opened && !Host() && !g_.host) ? Wait::TheirLevel : Wait::MyLevel;
        case Phase::TheirTurn: return t_.shot ? Wait::Shot : Wait::Aim;
        case Phase::Settling:  return Decides() ? Wait::Done : Wait::Shot;
        default:               return Wait::None;     // MyTurn: the other side has the limits
        }
    }

    void Watch(uint32_t passed) {
        const Wait w = Waiting();
        waited_ = w == wait_ ? waited_ + passed : 0;
        wait_ = w;
        const Limit limit = kLimits[int(w)];
        const uint32_t show = view_.phase == Phase::Loading && ChaosDuel(view_.setup) ? kWheelMs : 0;
        view_.slow = w != Wait::None && waited_ >= limit.slow + show;
        if (w == Wait::None || waited_ < limit.end) return;
        view_.slow = false;
        if (Playing() && Decided()) { TakeResult(); return; }
        switch (w) {
        case Wait::MyLevel:
            FailLevel("The level took too long to open");
            return;
        case Wait::Hello:
        case Wait::Start:
            Stop(End::Dropped, "The other game does not answer");
            return;
        case Wait::Aim:
            Stop(End::Dropped, Them() + " has not moved for 10 minutes");
            return;
        default:
            Stop(End::OutOfStep, "Waited too long for " + Them() + "'s game");
        }
    }

    IGame& game_;
    View view_;
    std::vector<Message> out_;
    std::vector<std::string> notices_;
    bool readyNotice_ = false;
    bool linked_ = false;
    bool locked_ = false;
    bool inLevel_ = false;                  // a level that we opened is still up

    bool noBoard_ = false;                  // host: the joiner is a practice bot
    uint8_t theirPick_ = 0;                 // host: the joiner's character
    int myPick_ = -1;                       // joiner: latest choice, even if the host hasn't seen it yet
    Setup offer_;                           // joiner: the host's latest proposal
    uint32_t agreedId_ = 0, theirAgree_ = 0;

    Game g_;
    Turn t_;
    uint32_t hash_ = 0;                     // host: of the board both begin with
    int next_ = 0;                          // shooter: who is next once the watcher is done
    bool again_ = false;                    // and whether the bucket is why

    int poolFirst_ = -1;                    // who broke in the last game of pool
    int8_t poolWinner_ = -1;                // of the one that is on, once it is decided

    uint32_t now_ = 0, waited_ = 0;
    Wait wait_ = Wait::None;
    uint32_t aimSentAt_ = 0, tickSentAt_ = 0;
};

} // namespace

std::unique_ptr<IMatch> CreateMatch(IGame& game) { return std::make_unique<DuelMatch>(game); }

} // namespace duel
} // namespace pvp
