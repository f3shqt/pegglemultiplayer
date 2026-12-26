// Plays thousands of simulated online Duels against the turn engine: two IMatch objects, two
// simulated games (duel_fake.h) and a link with delay, repeats and disconnects. Everything
// follows from the seed. One step is 10 ms.
//
//   test_duel_sim                 all seeds
//   test_duel_sim --seed 123      one of them, with a log of everything that happens
//   test_duel_sim --count 50000 --from 1
#define NOMINMAX
#include <windows.h>

#include "duel_fake.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <iterator>
#include <map>
#include <mutex>
#include <thread>

using namespace pvp;
using namespace pvp::duel;

namespace {

using duel::Phase;
using duel::End;

constexpr int kStuck = 30000;           // 5 minutes without any progress
constexpr int kPatience = 6000;         // after `slow` for so long, the player gives up and leaves
constexpr int kLimit = 400000;

enum class Event { None, Quit, BothQuit, MenuLeave, Disconnect };
const char* const kEvents[] = {"none", "quit", "both quit", "leave from the menu", "disconnect"};
const char* const kKinds[] = {"?", "Setup", "Character", "Agree", "Start", "Loaded", "Aim", "Shot", "Input",
                              "Result", "Done", "LoadFailed", "Leave", "Tick"};
const char* const kPhases[] = {"Offline", "Waiting", "Lobby", "Loading", "MyTurn", "TheirTurn", "Settling", "Over", "Ended"};

struct Plan {
    int group = 0;
    bool clean = false;                 // nothing but drift and delay: every game must be played to its end
    int games = 1, delay = 0, jitter = 0, repeats = 0, dropAims = 0;
    FakeRules rules;
    Faults faults[2];
    int freezeSide = 0, freezeAt = -1, freezeFor = 0;
    int presses = 0;                    // one in so many steps of a shot has a press; 0: never
    int sleepAt = -1;                   // the first player to think after this step takes 100 seconds
    Event event = Event::None;
    int eventSide = 0, eventAt = -1, eventAfter = -1;   // at a step, or when so many messages arrived
    int noticed[2] = {};                // steps until each side sees that the link is gone
    bool reconnect = false;
    uint32_t start = 0;                 // the clock may wrap around
};

Plan MakePlan(uint32_t seed) {
    std::mt19937 r(seed * 2654435761u + 1);
    const auto upTo = [&](int n) { return int(r() % uint32_t(n + 1)); };
    const auto one = [&](int in) { return r() % uint32_t(in) == 0; };
    Plan p;
    p.group = int(seed % 8);
    p.clean = p.group <= 2;
    p.games = 1 + upTo(2);
    p.delay = one(4) ? 0 : upTo(30);
    p.jitter = one(3) ? 0 : upTo(20);
    p.repeats = one(2) ? 0 : 1 + upTo(100);
    p.dropAims = one(2) ? 0 : upTo(500);
    p.rules.level = r();
    p.rules.extraTurns = one(2);
    if (p.rules.extraTurns) p.rules.extraTurns = one(3);
    p.rules.extraBalls = one(2);
    p.rules.plainScores = one(4);
    p.rules.bucket = one(5) ? FakeGame::kWidth : one(3) ? 200 : 50;     // 5: every shot that hits a peg goes on
    p.rules.looks = one(2);
    p.rules.noEndBoard = one(2);
    if (one(100)) p.rules.padding = one(2) ? kMaxState - 64 : 40000;
    p.presses = one(40) ? 1 : one(3) ? 30 : one(2) ? 200 : 0;
    p.start = one(8) ? 0xFFFFFFFFu - uint32_t(upTo(60000)) : r() % 1000000;
    for (Faults& f : p.faults) {
        f.loadTicks = one(3) ? upTo(1000) : upTo(50);
        if (p.group && one(2)) f.drift = one(2) ? 1000 : upTo(400);
        if (p.group && one(8)) f.startDiffers = true;
    }
    if (one(6)) p.sleepAt = upTo(4000);
    if (one(6)) { p.freezeSide = upTo(1); p.freezeAt = upTo(4000); p.freezeFor = upTo(800); }
    const auto when = [&] { if (one(2)) p.eventAt = upTo(5000); else p.eventAfter = upTo(150); };
    const int more = p.group == 7 ? 3 + upTo(3) : p.group;
    p.eventSide = upTo(1);
    if (more == 3) { p.event = Event::Quit; when(); }
    if (more == 4) {
        p.event = Event::Disconnect;
        when();
        for (int& n : p.noticed) n = one(3) ? upTo(1000) : upTo(20);
        p.reconnect = one(2);
    }
    if (more == 5 || p.group == 7) {
        Faults& f = p.faults[upTo(1)];
        switch (upTo(2)) {
        case 0: f.failStart = 1 + upTo(1); f.failForever = one(3); break;
        case 1: f.failSave = 1 + upTo(20); break;
        default: f.failLoad = 1 + upTo(20); f.failForever = one(3); f.drift = 1000; break;
        }
    }
    if (more == 6) {
        switch (upTo(3)) {
        case 0: p.event = Event::MenuLeave; when(); break;
        case 1: p.event = Event::BothQuit; when(); break;
        case 2: p.faults[upTo(1)].loadTicks = upTo(6000); break;
        default: p.faults[upTo(1)].neverLoads = true; break;
        }
        if (one(3)) { p.freezeAt = upTo(4000); p.freezeFor = upTo(6000); }
    }
    return p;
}

struct Mark {                           // the board as one side enters a turn, or at the end
    uint32_t hash = 0;
    std::array<Score, 2> board{}, view{};
    int shooter = 0;
    int winner = -1;
    bool again = false;
};
struct GameLog {
    bool newRules = false;              // the host had changed them since the game before
    std::map<uint32_t, Mark> marks[2];  // by turn; 0 = the end
    std::map<uint32_t, uint32_t> firedFrom[2], landed[2];   // hashes by turn
    Setup setup[2];
    bool started[2] = {};
    bool left = false;                  // someone quit it, so there may be no last board
};

struct Totals {
    std::atomic<long> lastScores{0};    // boards of the end that got only the score
    std::atomic<long> seeds{0}, games{0}, turns{0}, repairs{0}, messages{0}, repeated{0}, quits{0}, ends{0}, faults{0}, timeUps{0}, series{0}, random{0}, again{0}, longest{0};
};

bool InTurns(Phase p) { return p == Phase::MyTurn || p == Phase::TheirTurn || p == Phase::Settling; }
bool InGame(Phase p) { return InTurns(p) || p == Phase::Loading; }
bool Same(const Score& a, const Score& b) { return a.points == b.points && a.balls == b.balls; }
bool Same(const Setup& a, const Setup& b) {
    return a.id == b.id && a.level.stage == b.level.stage && a.level.level == b.level.level &&
           a.level.seed == b.level.seed && a.character == b.character && a.first == b.first && a.inOrder == b.inOrder &&
           a.rules == b.rules && a.series == b.series && a.played == b.played;
}
duel::Rules AnyRules(std::mt19937& r) {       // half of them as usual
    duel::Rules rules = NormalRules();
    for (int i = 0; i < RuleCount; ++i) if (r() % 2) rules[size_t(i)] = uint8_t(r() % kRules[i].count);
    return rules;
}

class Sim {
public:
    Sim(uint32_t seed, bool log, Totals& t) : seed_(seed), log_(log), plan_(MakePlan(seed)), rng_(seed ^ 0x5bd1e995), t_(t) {}
    std::string Run();                  // empty, or what went wrong
    uint32_t Digest() const { return digest_; }     // of everything both sides sent

private:
    struct Side {
        FakeGame game;
        std::unique_ptr<IMatch> match;
        int thinkUntil = -1, slowSince = -1, agreed = 0, finished = 0, failed = 0;
        float angle = 0;
        uint32_t lastId = 0, lastTurn = ~0u;
        int row = 0;                    // goes in a row that the bucket gave
        int diffs = 0, repairsAtStart = 0, starts = 0, fired = 0, settled = 0;
        bool quit = false, gone = false, chose = false, over = false;
        Setup wanted;
        std::vector<Setup> agreedTo;
        int ready = -1;                 // since when this player could shoot
        bool newRules = false;          // the host changed them after the latest game
        struct Latest { bool newRules = false, played = false; Setup last; int winner = -1; };
        bool played = false;            // `last` and `winner` are of the latest game that ended
        Setup last;
        int winner = -1;
        Latest before;                  // all that before the game that is on, in case it does not count
    };
    struct Packet_ { int due; std::vector<uint8_t> bytes; uint32_t game = 0; };
    struct Pipe { std::deque<Packet_> queue; std::vector<Packet_> late, old; int last = 0; };

    int Rand(int n) { return int(rng_() % uint32_t(n)); }
    void Log(const char* f, ...) {
        if (!log_) return;
        std::printf("%7d  ", now_);
        va_list a; va_start(a, f); std::vprintf(f, a); va_end(a);
        std::putchar('\n');
    }
    void Fail(const char* what) { if (error_.empty()) { error_ = what; Log("FAIL %s", what); } }
    void Check(bool ok, const char* what) { if (!ok) Fail(what); }
    Phase PhaseOf(int i) const { return s_[i].match->Get().phase; }
    bool Resting(int i) const { return !InGame(PhaseOf(i)) && PhaseOf(i) != Phase::Waiting; }
    bool Wants(int i) const { return s_[i].finished < plan_.games && s_[i].game.starts < plan_.games + 5 && mustLose_ < 0; }
    bool Frozen(int i) const {
        return plan_.freezeSide == i && plan_.freezeAt >= 0 && now_ >= plan_.freezeAt && now_ < plan_.freezeAt + plan_.freezeFor;
    }
    bool Closed(int i) const { return PhaseOf(i) == Phase::Ended || PhaseOf(i) == Phase::Offline; }

    void Connect();
    void Close(int first, int second);
    void After(int i);
    void Send(int i);
    bool MayRepeat(int i, std::vector<uint8_t> bytes, uint32_t game) const;
    void Deliver(int i);
    void Observe(int i);
    void Turns(int i);
    void Act(int i);
    void Events();
    void Invariants();
    bool Finished() const;
    void AtRest();

    uint32_t seed_;
    bool log_;
    Plan plan_;
    std::mt19937 rng_;
    Totals& t_;
    Side s_[2];
    Pipe to_[2];
    std::map<uint32_t, GameLog> games_;
    std::string error_;
    int now_ = 0, progress_ = 0, arrived_ = 0, reconnectAt_ = -1;
    int cutAt_[2] = {-1, -1};           // when each side learns that the link is gone
    bool hungUp_ = false;               // closed in order: what was sent before still arrives
    bool up_ = false, eventDone_ = false, slept_ = false;
    int mustLose_ = -1, leftAt_ = 0;    // the player who left in the middle of a game
    std::string key_;
    uint32_t digest_ = 0;
};

void Sim::Connect() {
    up_ = true;
    hungUp_ = false;
    games_.clear();
    cutAt_[0] = cutAt_[1] = -1;
    for (int i = 0; i < 2; ++i) {
        Side& s = s_[i];
        to_[i] = Pipe();
        s.agreed = s.finished = s.failed = 0;
        s.agreedTo.clear();
        s.lastId = 0;
        s.lastTurn = ~0u;
        s.quit = s.gone = s.chose = s.over = s.newRules = s.played = false;
        s.ready = -1;
        s.slowSince = -1;
        s.match->Begin(i == 0, i ? "Joiner" : "Host");
        Check(PhaseOf(i) == Phase::Waiting, "Begin does not lead to Waiting");
    }
    for (int i = 0; i < 2; ++i) { s_[i].match->Connected(); After(i); }
    mustLose_ = -1;
    progress_ = now_;
}

// The link is gone. Each side notices after a while.
void Sim::Close(int first, int second) {
    if (!up_) return;
    up_ = false;
    cutAt_[0] = now_ + first;
    cutAt_[1] = now_ + second;
}

void Sim::Send(int i) {
    for (Message& m : s_[i].match->TakeMessages()) {
        ++t_.messages;
        const std::vector<uint8_t> bytes = pvp::Encode(m);
        Packet p;
        const bool duel = m.type == MsgType::Duel && duel::Decode(m.data, p);
        if (m.type == MsgType::Duel) Check(duel, "Sent a packet that Decode refuses");
        Packet q = p;
        q.setup.level.seed = 0;                             // Match makes this one up
        q.setup.played = 0;                                 // and these follow from it
        if (ValueOf(q.setup.rules, RandomLevel)) q.setup.level = LevelRef();
        for (uint8_t c : duel ? duel::Encode(q) : bytes) digest_ = (digest_ ^ c) * 16777619u;
        if (log_ && !(duel && (p.kind == Kind::Aim || p.kind == Kind::Tick)))
            Log("%d sends %s id %u turn %u", i, duel ? kKinds[int(p.kind)] : m.type == MsgType::Hello ? "Hello" : m.type == MsgType::Bye ? "Bye" : "?",
                duel ? p.id + p.setup.id : 0, duel ? p.turn + p.shot.turn + p.result.turn + p.input.turn : 0);
        if (duel && p.kind == Kind::Aim && Rand(1000) < plan_.dropAims) continue;
        Pipe& to = to_[1 - i];
        if (!up_) continue;
        to.last = std::max(to.last, now_ + plan_.delay + (plan_.jitter ? Rand(plan_.jitter + 1) : 0));
        to.queue.push_back({to.last, bytes});
        if (duel) to.old.push_back({0, bytes, s_[i].game.setup.id});
    }
    s_[i].match->TakeNotices();
}

void Sim::After(int i) { Observe(i); Send(i); }

// The real link never repeats anything. Where nobody could tell an old packet from a new one,
// it is not repeated here either: a Character has no number, two equal Inputs may both be
// meant, and turns begin at 1 again in each game.
bool Sim::MayRepeat(int i, std::vector<uint8_t> bytes, uint32_t game) const {
    Message m;
    Packet p;
    if (pvp::Decode(bytes, m) != DecodeResult::Ok || !duel::Decode(m.data, p)) return true;
    if (p.kind == Kind::Character) return p.character == s_[1 - i].wanted.character[1];
    if (p.kind == Kind::Input && p.input.turn == s_[i].match->Get().turn) return false;
    const bool turn = p.kind >= Kind::Aim && p.kind <= Kind::Done;
    return !(turn || p.kind == Kind::Tick) || game == s_[i].game.setup.id;
}

void Sim::Deliver(int i) {
    Pipe& in = to_[i];
    if (!up_ && cutAt_[i] < 0) return;
    const auto give = [&](std::vector<uint8_t> bytes) {
        Message m;
        if (pvp::Decode(bytes, m) != DecodeResult::Ok || !bytes.empty()) { Fail("A message did not survive the wire"); return; }
        s_[i].match->Receive(m);
        After(i);
    };
    while (!in.queue.empty() && in.queue.front().due <= now_) {
        const std::vector<uint8_t> bytes = in.queue.front().bytes;
        in.queue.pop_front();
        ++arrived_;
        give(bytes);
        if (in.old.size() && Rand(1000) < plan_.repeats) {      // one that already arrived, or is about to
            const size_t arrived = in.old.size() - std::min(in.old.size(), in.queue.size());
            if (arrived) in.late.push_back(in.old[rng_() % arrived]);
            if (arrived) in.late.back().due = now_ + Rand(400);
        }
    }
    for (size_t k = 0; k < in.late.size();)
        if (in.late[k].due <= now_) {
            const std::vector<uint8_t> bytes = in.late[k].bytes;
            const uint32_t game = in.late[k].game;
            in.late.erase(in.late.begin() + k);
            if (!MayRepeat(i, bytes, game)) continue;
            ++t_.repeated;
            give(bytes);
        } else ++k;
}

// After every single call into a match or a game.
void Sim::Observe(int i) {
    Side& s = s_[i];
    const View& v = s.match->Get();
    Check(v.me == i, "View::me is wrong");
    Check(s.game.misuse.empty(), s.game.misuse.c_str());
    Check(!s.game.lateInputs, "An input reached the watcher after its tick");
    if (s.game.starts != s.starts) {
        s.starts = s.game.starts;
        s.fired = s.settled = 0;
        s.over = s.quit = false;
        const Setup& now = s.game.setup;
        if (v.phase == Phase::Loading) {
            GameLog& g = games_[now.id];
            Check(!g.started[i], "The same setup id was started twice");
            g.started[i] = true;
            g.setup[i] = now;
            for (const auto& old : games_)
                if (old.first != now.id && old.second.started[i])
                    Check(old.second.setup[i].level.seed != now.level.seed, "Two games had the same seed");
            Check(ValidRules(now.rules), "Started with settings that do not exist");
            for (int p = 0; p < 2; ++p)
                Check(v.score[p].points == HeadStartOf(now.rules, p) && v.score[p].balls == ValueOf(now.rules, Balls), "Wrong points or balls at the start");
            // The match goes on from the latest game, unless it was won or the rules are new.
            std::array<uint8_t, 2> series{};
            s.before = {s.newRules, s.played, s.last, s.winner};
            if (i == 0) g.newRules = s.newRules;        // the host starts first, and may change its mind before the other does
            if (s.played && !g.newRules && s.last.rules == now.rules) {
                series = s.last.series;
                if (s.winner >= 0) ++series[size_t(s.winner)];
                if (std::max(series[0], series[1]) >= WinsNeeded(now.rules)) series = {};
            }
            Check(now.series == series, "The match does not go on from the latest game");
            Check(v.series[0] == series[0] && v.series[1] == series[1] && v.toWin == WinsNeeded(now.rules), "The view shows another match");
            if (i == 0) { t_.series += series[0] + series[1] > 0; t_.random += ValueOf(now.rules, RandomLevel); }
            if (g.started[0] && g.started[1]) Check(Same(g.setup[0], g.setup[1]), "The two sides started different setups");
            Check(s.game.names[0] == "Host" && s.game.names[1] == "Joiner", "Wrong names in Start");
            const auto show = [&](const char* what, const Setup& c) {
                Log("%d %s: %u, level %d-%d, characters %d %d, first %d%s", i, what, c.id, c.level.stage + 1, c.level.level + 1,
                    c.character[0], c.character[1], c.first, c.inOrder ? ", in order" : "");
            };
            // Any of them: a change that crosses with Start on the way comes too late.
            bool agreed = false;
            for (Setup c : s.agreedTo) {
                show("agreed to", c);
                c.id = now.id;
                if (ValueOf(c.rules, RandomLevel)) c.level = now.level;
                c.level.seed = now.level.seed;
                agreed |= Same(c, now);
            }
            show("starts", now);
            Check(agreed, "Started something else than this player agreed to");
            s.agreedTo.clear();
        }
        ++t_.games;
    }
    GameLog& g = games_[s.game.setup.id];
    if (s.quit) g.left = true;
    if (s.game.fired != s.fired) {
        s.fired = s.game.fired;
        g.firedFrom[i][v.turn] = s.game.firedFrom;
        const auto other = g.firedFrom[1 - i].find(v.turn);
        const bool faults = s.game.savesFailed || s.game.loadsFailed || s_[1 - i].game.savesFailed || s_[1 - i].game.loadsFailed;
        if (other != g.firedFrom[1 - i].end() && !faults)
            Check(other->second == s.game.firedFrom, "The same shot was fired from different boards");
    }
    if (s.game.settled != s.settled) {
        s.settled = s.game.settled;
        g.landed[i][s.game.last.turn] = s.game.last.after.hash;
        Log("%d shot %u landed: %08x, %d:%d, next %d%s", i, s.game.last.turn, s.game.last.after.hash, s.game.last.score[0].points,
            s.game.last.score[1].points, s.game.last.next, s.game.last.over ? ", over" : "");
    }
    if (!s.game.names[0].empty()) Turns(i);
    if (v.phase == Phase::Over && !s.over) {
        s.over = true;
        s.newRules = false;
        ++s.finished;
        Log("%d over, winner %d, wins %d:%d", i, v.winner, v.wins[0], v.wins[1]);
    }
    if (v.phase == Phase::Over) {       // the winner can still be corrected
        s.played = true; s.last = s.game.setup; s.winner = v.winner;
        int now[2] = {s.last.series[0], s.last.series[1]};
        if (v.winner >= 0) ++now[v.winner];
        Check(v.series[0] == now[0] && v.series[1] == now[1] && v.toWin == WinsNeeded(s.last.rules), "The result shows another match");
    }
    // The time to shoot: only shown while there is a limit and nobody has shot.
    const int limit = InGame(v.phase) ? ValueOf(s.game.setup.rules, Seconds) * 1000 : 0;
    Check(v.timeLeft >= -1 && v.timeLeft <= limit, "The time left makes no sense");
    if (v.timeLeft >= 0) Check(limit && !v.shooting && InTurns(v.phase), "Time is counted at the wrong moment");
    if (v.phase != Phase::MyTurn || s.game.locked || !s.game.CanShoot()) s.ready = -1;
    else if (s.ready < 0) s.ready = now_;
    if (s.ready >= 0 && limit && plan_.freezeAt < 0 && !s.game.savesFailed && !s.game.loadsFailed)
        Check(now_ - s.ready <= limit / 10 + 2, "The time was up and nothing happened");
    if (v.phase == Phase::Lobby && s.over) {            // it could not be opened over there, so nobody has won it
        s.newRules = s.before.newRules; s.played = s.before.played; s.last = s.before.last; s.winner = s.before.winner;
    }
    if (Closed(i) && !s.gone) { s.gone = true; ++t_.ends; Log("%d ended (%d) %s", i, int(v.end), v.endText.c_str()); }
    if (!InGame(v.phase) && v.phase != Phase::Over) s.over = false;
}

// Entering a turn, or the end: both boards must be the same, and repaired only if they differed.
void Sim::Turns(int i) {
    Side& s = s_[i];
    const View& v = s.match->Get();
    const bool ended = v.phase == Phase::Over && s.game.IsOver() && !s.quit && !s_[1 - i].quit && !games_[s.game.setup.id].left;
    if (v.phase != Phase::MyTurn && v.phase != Phase::TheirTurn && !ended) return;
    if (s.game.Flying()) return;
    const uint32_t id = s.game.setup.id, turn = ended ? 0 : v.turn;
    if (id == s.lastId && turn == s.lastTurn) return;
    GameLog& g = games_[id];
    if (id != s.lastId) Check(turn == 1, "A game does not begin with turn 1");
    else if (turn) Check(turn == s.lastTurn + 1, "Turns were skipped");
    const uint32_t before = id == s.lastId ? s.lastTurn : 0;
    s.lastId = id;
    s.lastTurn = turn;
    ++t_.turns;

    const Side& o = s_[1 - i];
    const bool faults = s.game.savesFailed || s.game.loadsFailed || o.game.savesFailed || o.game.loadsFailed;

    Mark m;
    m.hash = s.game.HashNoBucket();
    m.view = v.score;
    for (int p = 0; p < 2; ++p) m.board[p] = s.game.ScoreOf(p);
    m.shooter = s.game.Shooter();
    m.winner = v.winner;
    m.again = turn && v.again;
    if (turn) {
        const auto last = g.marks[i].find(turn - 1);
        s.row = v.again ? s.row + 1 : 0;
        if (i == 0 && v.again) {
            ++t_.again;
            for (long n = t_.longest; n < s.row && !t_.longest.compare_exchange_weak(n, s.row);) {}
        }
        if (v.again) Check(ValueOf(s.game.setup.rules, GoAgain) != 0, "Another go although that is switched off");
        if (v.again) Check(last != g.marks[i].end() && last->second.shooter == m.shooter, "Another go for someone who did not shoot");
        if (v.again && last != g.marks[i].end())
            Check(last->second.board[m.shooter].balls <= m.board[m.shooter].balls, "The bucket did not give the ball back");
        Check(v.shooter == m.shooter, "View::shooter is not who the game says");
        Check((v.phase == Phase::MyTurn) == (m.shooter == i), "The wrong player has the turn");
    }
    // After the last shot too, even if its board was not sent: what the watcher's game shows must fit the result.
    const bool board = !ended || !plan_.rules.noEndBoard;
    Check(Same(m.board[0], m.view[0]) && Same(m.board[1], m.view[1]), "View::score is not the score on the board");

    if (turn == 1) { s.diffs = 0; s.repairsAtStart = v.repairs; }   // the joiner took over the host's board
    if (before && g.marks[i][before].shooter != i && g.landed[0].count(before) && g.landed[1].count(before) &&
        g.landed[0][before] != g.landed[1][before]) ++s.diffs;
    if (!faults && !ended)
        Check(v.repairs - s.repairsAtStart == s.diffs, "View::repairs is not the number of boards that differed");
    Log("%d turn %u: board %08x, %d:%d", i, turn, m.hash, m.board[0].points, m.board[1].points);
    g.marks[i][turn] = m;
    const auto it = g.marks[1 - i].find(turn);
    if (it == g.marks[1 - i].end()) return;
    const Mark& n = it->second;
    Check(Same(m.view[0], n.view[0]) && Same(m.view[1], n.view[1]), "The two views show different scores");
    Check(m.winner == n.winner, "The two sides disagree on the winner");
    if (ended) {
        if (board && !faults) Check(m.hash == n.hash, "Boards differ after the last shot");
        return;
    }
    Check(m.hash == n.hash, "Boards differ at the start of a turn");
    Check(m.shooter == n.shooter, "The two sides disagree on whose turn it is");
    Check(m.again == n.again, "The two sides disagree on why it is");
    Check(Same(m.board[0], n.board[0]) && Same(m.board[1], n.board[1]), "The two sides disagree on the score");
}

void Sim::Act(int i) {
    Side& s = s_[i];
    const View& v = s.match->Get();
    if (v.slow && s.slowSince < 0) s.slowSince = now_;
    if (!v.slow) s.slowSince = -1;
    if (s.slowSince >= 0 && now_ - s.slowSince > kPatience && !Closed(i)) {
        Log("%d has waited long enough", i);
        s.quit = true;
        s.match->Leave();
        After(i);
        return;
    }
    if ((v.phase == Phase::Lobby || v.phase == Phase::Over) && Wants(i) && Rand(20) == 0) {
        if (!s.chose || Rand(40) == 0) {                // changes their mind now and then
            s.chose = true;
            if (i == 0) {
                Setup c = v.setup;
                if (!s.agreed) { c.level.stage = Rand(kStages); c.level.level = Rand(kStageLevels); c.first = uint8_t(Rand(2)); c.inOrder = Rand(2) == 0; }
                if (!s.agreed || Rand(2)) c.rules = AnyRules(rng_);
                s.newRules |= c.rules != v.setup.rules;
                c.character[0] = kPlayable[Rand(int(std::size(kPlayable)))];
                s.wanted = c;
                s.match->Choose(c);
            } else {
                s.wanted.character[1] = kPlayable[Rand(int(std::size(kPlayable)))];
                Log("%d picks character %d", i, s.wanted.character[1]);
                s.match->ChooseCharacter(s.wanted.character[1]);
            }
            After(i);
        } else if (!v.iAgreed && v.setup.character[i] == s.wanted.character[i]) { // sees their own choice
            ++s.agreed;
            s.agreedTo.push_back(v.setup);
            if (i == 0) Check(v.setup.first == s.wanted.first || s.agreed > 1, "Not the first player the host chose");
            s.match->Agree();
            After(i);
        }
        return;
    }
    if (s.game.Flying() && v.phase == Phase::MyTurn && plan_.presses && Rand(plan_.presses) == 0) {
        s.game.Press(Rand(801) - 400);
        After(i);
    }
    if (s.game.locked || !s.game.CanShoot()) { s.thinkUntil = -1; return; }
    if (!InGame(v.phase)) return;
    if (s.thinkUntil < 0) {
        s.thinkUntil = now_ + Rand(150);
        if (plan_.sleepAt >= 0 && now_ >= plan_.sleepAt && !slept_) { slept_ = true; s.thinkUntil = now_ + 10000; Log("%d thinks for 100 seconds", i); }
        s.angle = s.game.cannon = kDown + float(Rand(2601) - 1300) / 1000.0f;
    }
    if (now_ < s.thinkUntil) {
        if (now_ % 3 == 0) { s.match->Aimed(s.angle + float(now_ % 100) / 100); After(i); }
        return;
    }
    s.thinkUntil = -1;
    const bool shot = s.game.Click(s.angle);
    After(i);
    s.failed = shot ? 0 : s.failed + 1;
    if (s.failed < 5) return;
    Log("%d can't shoot and gives up", i);
    s.failed = 0;
    s.quit = true;
    s.game.Quit();
    After(i);
}

void Sim::Events() {
    if (!eventDone_ && !Frozen(0) && !Frozen(1) && ((plan_.eventAt >= 0 && now_ >= plan_.eventAt) || (plan_.eventAfter >= 0 && arrived_ >= plan_.eventAfter))) {
        eventDone_ = true;
        const int a = plan_.eventSide;
        if (plan_.event != Event::None) { ++t_.quits; Log("event: %s, player %d", kEvents[int(plan_.event)], a); }
        if (plan_.event == Event::Quit || plan_.event == Event::MenuLeave) {
            if (InTurns(PhaseOf(0)) && InTurns(PhaseOf(1)) && s_[0].lastId == s_[1].lastId) mustLose_ = a;
        }
        if (plan_.event == Event::Quit || plan_.event == Event::BothQuit) {
            for (int i : {a, 1 - a}) {
                if (i != a && plan_.event == Event::Quit) break;
                s_[i].quit = true;
                s_[i].game.Quit();
                After(i);
            }
        }
        if (plan_.event == Event::MenuLeave) { s_[a].quit = true; s_[a].match->Leave(); After(a); }
        if (plan_.event == Event::Disconnect) Close(plan_.noticed[0], plan_.noticed[1]);
    }
    for (int i = 0; i < 2; ++i) {
        if (Frozen(i)) continue;
        if (up_ && Closed(i)) hungUp_ = true, Close(i ? 30 + Rand(1000) : 30, i ? 30 : 30 + Rand(1000));   // main.cpp hangs up
        if (cutAt_[i] >= 0 && now_ >= cutAt_[i] && (!hungUp_ || to_[i].queue.empty())) {
            cutAt_[i] = -1;
            to_[i] = Pipe();
            const View before = s_[i].match->Get();
            s_[i].match->Disconnected();
            After(i);
            const View& v = s_[i].match->Get();
            Check(Closed(i) || v.phase == Phase::Over, "Still playing after the link was lost");
            if (before.phase == Phase::Ended) Check(v.end == before.end, "Losing the link changed the reason for the end");
            else if (v.phase == Phase::Ended) Check(v.end == End::Dropped, "A lost link is not shown as Dropped");
            if (before.phase == Phase::Over) Check(v.winner == before.winner, "Losing the link changed the winner");
        }
    }
    if (!up_ && plan_.reconnect && plan_.event == Event::Disconnect && cutAt_[0] < 0 && cutAt_[1] < 0) {
        if (reconnectAt_ < 0) reconnectAt_ = now_ + 50;
        if (now_ == reconnectAt_) { plan_.reconnect = false; Log("connected again"); Connect(); }
    }
}

void Sim::Invariants() {
    int balls = 0, turns = 0;
    for (int i = 0; i < 2; ++i) {
        const Side& s = s_[i];
        const View& v = s.match->Get();
        balls += s.game.Flying() && s.game.Shooter() == i;
        turns += v.phase == Phase::MyTurn && s.game.setup.id == s_[1 - i].game.setup.id;
        if ((InGame(v.phase) || v.phase == Phase::Over) && s.game.CanShoot() && !s.game.locked)
            Check(v.phase == Phase::MyTurn && s.game.Shooter() == i, "Input is unlocked for a player whose turn it is not");
    }
    Check(balls < 2, "Two players are shooting at once");
    Check(turns < 2, "Both players have the turn");

    // A player who leaves loses. If the game ended by itself at the same moment, they only
    // have to agree.
    if (mustLose_ < 0 || InGame(PhaseOf(0)) || InGame(PhaseOf(1)) || Frozen(0) || Frozen(1)) leftAt_ = now_;
    else if (now_ - leftAt_ > 200) {
        const Side &stay = s_[1 - mustLose_], &left = s_[mustLose_];
        const View &sv = stay.match->Get(), &lv = left.match->Get();
        if (!stay.game.IsOver() && !stay.quit && sv.end != End::OutOfStep) Check(sv.winner == 1 - mustLose_, "The player who stayed did not win");
        if (lv.phase == Phase::Over && sv.phase == Phase::Over) Check(lv.winner == sv.winner, "Leaving at the end: different winners");
        if (plan_.event == Event::MenuLeave && sv.phase == Phase::Ended) Check(sv.end == End::Left, "Leaving is not shown as Left");
        mustLose_ = -1;
    }

    char key[160];
    const View &a = s_[0].match->Get(), &b = s_[1].match->Get();
    std::snprintf(key, sizeof key, "%d %u %d %u %d %d %d %u %d %u %d %d %d", int(a.phase), a.turn, a.shooting, a.setup.id, a.iAgreed,
                  a.winner, int(b.phase), b.turn, b.shooting, b.setup.id, b.iAgreed, b.winner, s_[0].game.starts + s_[1].game.starts);
    if (key != key_) {
        if (key_.empty() || log_) Log("0 %s turn %u winner %d, 1 %s turn %u winner %d", kPhases[int(a.phase)], a.turn, a.winner,
                                       kPhases[int(b.phase)], b.turn, b.winner);
        key_ = key;
        progress_ = now_;
    }
    if (now_ - progress_ > kStuck) {
        static thread_local char text[160];
        std::snprintf(text, sizeof text, "Waiting forever: host %s, joiner %s", kPhases[int(a.phase)], kPhases[int(b.phase)]);
        Fail(text);
    }
}

bool Sim::Finished() const {
    if (plan_.reconnect && plan_.event == Event::Disconnect && (eventDone_ || !Resting(0) || !Resting(1))) return false;
    if (Closed(0) && Closed(1)) return true;
    if (!Resting(0) || !Resting(1)) return false;
    if (!up_) return cutAt_[0] < 0 && cutAt_[1] < 0;
    if (Closed(0) || Closed(1)) return false;
    return !(Wants(0) && Wants(1));
}

void Sim::AtRest() {
    const View &a = s_[0].match->Get(), &b = s_[1].match->Get();
    const Event e = plan_.event;
    if (plan_.clean) {
        Check(a.phase == Phase::Over && b.phase == Phase::Over, "A normal game was not played to its end");
        Check(s_[0].finished >= plan_.games && s_[1].finished >= plan_.games, "Not all games were played");
    }
    if (plan_.group == 3) Check(up_ && !Closed(0) && !Closed(1), "Leaving a game also ended the connection");
    if (a.phase == Phase::Over && b.phase == Phase::Over && up_) {
        Check(a.winner == b.winner, e == Event::BothQuit ? "Both left at once and disagree on the winner" : "Different winners at rest");
        Check(a.wins == b.wins, "Different numbers of wins");
    }
}

std::string Sim::Run() {
    ++t_.seeds;
    if (log_) {
        std::printf("seed %u: group %d, %d games, delay %d+%d, repeats %d%s%s, event %s side %d at %d / after %d\n", seed_, plan_.group,
                    plan_.games, plan_.delay, plan_.jitter, plan_.repeats, plan_.rules.extraTurns ? ", extra turns" : "",
                    plan_.rules.noEndBoard ? ", no end board" : "", kEvents[int(plan_.event)], plan_.eventSide, plan_.eventAt, plan_.eventAfter);
        for (const Faults& f : plan_.faults)
            std::printf("  faults: drift %d, load %d%s%s, fail start %d save %d load %d%s\n", f.drift, f.loadTicks, f.neverLoads ? " never" : "",
                        f.startDiffers ? ", starts differently" : "", f.failStart, f.failSave, f.failLoad, f.failForever ? " for good" : "");
    }
    for (int i = 0; i < 2; ++i) {
        Side& s = s_[i];
        s.game.me = i;
        s.game.faults = plan_.faults[i];
        s.game.rules = plan_.rules;
        s.game.rng.seed(seed_ * 2 + i);
        s.match = CreateMatch(s.game);
        s.game.match = s.match.get();
    }
    Connect();
    int restSince = -1;
    for (now_ = 1; error_.empty() && now_ < kLimit; ++now_) {
        for (int i = 0; i < 2 && error_.empty(); ++i) {
            if (Frozen(i)) continue;
            Deliver(i);
            s_[i].game.Tick();
            After(i);
            Act(i);
            s_[i].match->Update(plan_.start + uint32_t(now_) * 10);
            After(i);
        }
        Events();
        Invariants();
        if (!Finished() || Frozen(0) || Frozen(1)) restSince = -1;
        else if (restSince < 0) restSince = now_;
        else if (now_ - restSince > 1500) break;        // quiet for longer than any message takes
    }
    if (error_.empty() && now_ >= kLimit) Fail("The simulation never came to rest");
    if (error_.empty()) AtRest();
    for (Side& s : s_) { t_.repairs += s.match->Get().repairs; t_.faults += s.game.savesFailed + s.game.loadsFailed; t_.lastScores += s.game.scoresShown; t_.timeUps += s.game.timeUps; }
    return error_;
}

// A few fixed cases that the seeds do not reach.
int Fixed() {
    int failed = 0;
    const auto check = [&](bool ok, const char* what) { if (!ok) { ++failed; std::printf("FAIL %s\n", what); } };
    for (int host = 0; host < 2; ++host) {
        FakeGame g;
        const auto m = CreateMatch(g);
        g.match = m.get();
        check(m->Get().phase == Phase::Offline, "A new match is not Offline");
        m->Begin(host == 1, "Me");
        m->Connected();
        Message hello;
        hello.type = MsgType::Hello;
        hello.version = kProtocolVersion + 1;
        hello.name = "Other";
        m->Receive(hello);
        check(m->Get().phase == Phase::Ended && m->Get().end == End::Refused, "Another version is not refused");
        check(!m->Get().endText.empty(), "No reason is given for refusing");

        // Things a hostile or confused peer could send before any game.
        m->Begin(host == 1, "Me");
        m->Connected();
        hello.version = kProtocolVersion;
        m->Receive(hello);
        check(m->Get().phase == Phase::Lobby, "Hello does not lead to the lobby");
        for (int k = int(Kind::Shot); k <= int(Kind::LoadFailed); ++k) {
            Packet p;
            p.kind = Kind(k);
            Message d;
            d.type = MsgType::Duel;
            d.data = Encode(p);
            m->Receive(d);
        }
        m->Update(10);
        check(m->Get().phase == Phase::Lobby && g.starts == 0 && g.misuse.empty(), "Early packets are not ignored");
        m->Receive(hello);
        check(m->Get().phase == Phase::Lobby, "A second Hello breaks the lobby");
    }
    return failed;
}

} // namespace

int main(int argc, char** argv) {
    SetPriorityClass(GetCurrentProcess(), IDLE_PRIORITY_CLASS);     // it keeps every core busy: only when nobody else needs them
    uint32_t from = 1, count = 15000, only = 0, threads = std::max(1u, std::thread::hardware_concurrency());
    for (int i = 1; i + 1 < argc; i += 2) {
        const uint32_t n = uint32_t(std::strtoul(argv[i + 1], nullptr, 10));
        if (!std::strcmp(argv[i], "--seed")) only = n;
        else if (!std::strcmp(argv[i], "--count")) count = n;
        else if (!std::strcmp(argv[i], "--from")) from = n;
        else if (!std::strcmp(argv[i], "--threads")) threads = std::max(1u, n);
    }
    Totals t;
    if (only) {
        const std::string e = Sim(only, true, t).Run();
        std::printf("seed %u: %s\n", only, e.empty() ? "ok" : e.c_str());
        return !e.empty();
    }
    int failed = Fixed();
    for (uint32_t n = 1; n <= 40; ++n) {
        Sim a(n, false, t), b(n, false, t);
        a.Run();
        b.Run();
        if (a.Digest() != b.Digest()) { ++failed; std::printf("FAIL seed %u does not repeat, so seeds are no use\n", n); break; }
    }
    std::map<std::string, std::vector<uint32_t>> bad;
    std::mutex lock;
    std::atomic<uint32_t> next{0};
    std::vector<std::thread> pool;
    for (unsigned k = 0; k < threads; ++k)
        pool.emplace_back([&] {
            for (uint32_t n; (n = next++) < count;) {
                const std::string e = Sim(from + n, false, t).Run();
                if (e.empty()) continue;
                std::lock_guard<std::mutex> hold(lock);
                bad[e].push_back(from + n);
            }
        });
    for (std::thread& p : pool) p.join();
    for (auto& b : bad) {
        failed += int(b.second.size());
        std::sort(b.second.begin(), b.second.end());
        std::printf("FAIL %s: %u times, seeds", b.first.c_str(), unsigned(b.second.size()));
        for (size_t i = 0; i < std::min<size_t>(6, b.second.size()); ++i) std::printf(" %u", b.second[i]);
        std::printf("\n");
    }
    if (count >= 1000 && !t.lastScores) { ++failed; std::printf("FAIL no last shot ever went differently\n"); }
    if (count >= 1000 && (!t.timeUps || !t.series || !t.random)) { ++failed; std::printf("FAIL some settings were never used\n"); }
    std::printf("%ld shots because the time was up, %ld games that went on with a match, %ld on random levels\n", t.timeUps.load(), t.series.load(), t.random.load());
    std::printf("%ld last shots that differed and got only the score\n", t.lastScores.load());
    std::printf("%ld matches, %ld games started, %ld turns, %ld repairs, %ld messages, %ld repeated, %ld events, "
                "%ld endings, %ld failed saves and loads, %ld second goes by the bucket, at most %ld in a row\n%s\n", t.seeds.load(), t.games.load(), t.turns.load(), t.repairs.load(),
                t.messages.load(), t.repeated.load(), t.quits.load(), t.ends.load(), t.faults.load(), t.again.load(), t.longest.load(), failed ? "FAILED" : "All passed");
    return failed != 0;
}
