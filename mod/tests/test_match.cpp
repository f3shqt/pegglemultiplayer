// Unit tests and a two-sided simulation for match.cpp.
#include "../src/pvp.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <random>

using namespace pvp;

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                              \
    do {                                                                      \
        ++g_checks;                                                           \
        if (!(c)) {                                                           \
            if (++g_failed <= 20) std::printf("FAIL line %d: %s\n", __LINE__, #c); \
        }                                                                     \
    } while (0)

// Pegs and orange pegs per shot in a level the player won.
static const int kRealGame[11][2] = {{10, 5}, {19, 4}, {4, 2}, {4, 1}, {5, 1}, {2, 1},
                                     {10, 6}, {10, 1}, {4, 1}, {2, 0}, {3, 2}};

static bool Over(Phase p) { return p == Phase::Won || p == Phase::Lost || p == Phase::Draw; }
static bool Opposite(Phase a, Phase b) {
    return (a == Phase::Won && b == Phase::Lost) || (a == Phase::Lost && b == Phase::Won) ||
           (a == Phase::Draw && b == Phase::Draw);
}

static BoardState MakeLevel(int orange = 25, int blue = 70, int balls = 10) {
    BoardState b;
    for (int i = 0; i < orange + blue + 2; ++i) {
        Peg p;
        p.id = static_cast<uint16_t>(i);
        p.type = i < orange ? PegType::Orange : i < orange + blue ? PegType::Blue : PegType::Green;
        b.pegs.push_back(p);
    }
    b.orangeLeft = orange;
    b.ballsLeft = balls;
    return b;
}

static ShotResult Shot(BoardState after, int pegs, int orange, bool green = false) {
    ShotResult r;
    r.pegsHit = pegs; r.orangeHit = orange; r.greenHit = green;
    r.after = std::move(after);
    return r;
}

static int CountType(const std::vector<Message>& v, MsgType t) {
    return static_cast<int>(std::count_if(v.begin(), v.end(), [t](const Message& m) { return m.type == t; }));
}
static std::vector<Message> held_;
static Message Msg(MsgType t) { Message m; m.type = t; return m; }
static Message Atk(uint32_t seq, uint16_t n) { Message m = Msg(MsgType::Attack); m.seq = seq; m.count = n; return m; }

// Passes everything between the two until both are quiet; returns host's and client's other actions.
static void Pump(Match& a, Match& b, MatchActions* ka = nullptr, MatchActions* kb = nullptr) {
    for (int i = 0; i < 50; ++i) {
        MatchActions x = a.TakeActions(), y = b.TakeActions();
        if (ka) { ka->convertBlue += x.convertBlue; if (x.loadLevel) { ka->loadLevel = true; ka->level = x.level; } }
        if (kb) { kb->convertBlue += y.convertBlue; if (y.loadLevel) { kb->loadLevel = true; kb->level = y.level; } }
        if (x.send.empty() && y.send.empty()) return;
        for (auto& m : x.send) b.OnMessage(m);
        for (auto& m : y.send) a.OnMessage(m);
    }
    CHECK(!"messages never settle");
}

static void ToLobby(Match& h, Match& c) {
    h.Begin(true, "Ann"); c.Begin(false, "Bob");
    h.OnConnected(); c.OnConnected();
    Pump(h, c);
}
static void ToPlaying(Match& h, Match& c, const BoardState& lvl) {
    ToLobby(h, c);
    LevelRef l; l.stage = 2; l.level = 3; l.seed = 7;
    h.HostStart(l);
    Pump(h, c);
    h.OnLevelLoaded(lvl); c.OnLevelLoaded(lvl);
    Pump(h, c);
}

static void TestUnits() {
    // Attack table
    CHECK(Match::AttackFor(0, 0) == 0);   CHECK(Match::AttackFor(7, 4) == 0);
    CHECK(Match::AttackFor(8, 0) == 1);   CHECK(Match::AttackFor(13, 4) == 1);
    CHECK(Match::AttackFor(14, 0) == 2);  CHECK(Match::AttackFor(20, 0) == 3);
    CHECK(Match::AttackFor(28, 0) == 4);  CHECK(Match::AttackFor(5, 5) == 1);
    CHECK(Match::AttackFor(100, 25) == 4);
    { // a real winning game, recorded from Peggle
        int total = 0, weak = 0;
        for (auto& s : kRealGame) {
            const int n = Match::AttackFor(s[0], s[1]);
            total += n;
            if (s[0] <= 5) weak += n;
        }
        std::printf("recorded game: %d attack pegs from 11 shots\n", total);
        CHECK(total >= 6 && total <= 9);
        CHECK(weak == 0);
    }

    const BoardState lvl = MakeLevel();
    { // handshake, start, ready
        Match h, c; ToLobby(h, c);
        CHECK(h.View().phase == Phase::Lobby && c.View().phase == Phase::Lobby);
        CHECK(h.View().theirName == "Bob" && c.View().theirName == "Ann");
        LevelRef l; l.stage = 4; l.seed = 9;
        c.HostStart(l); CHECK(c.View().phase == Phase::Lobby); // only the host starts
        h.HostStart(l);
        MatchActions ka, kb; Pump(h, c, &ka, &kb);
        CHECK(ka.loadLevel && kb.loadLevel && kb.level.stage == 4 && kb.level.seed == 9);
        h.OnLevelLoaded(lvl); Pump(h, c);
        CHECK(h.View().phase == Phase::Loading); // waits for both
        c.OnLevelLoaded(lvl); Pump(h, c);
        CHECK(h.View().phase == Phase::Playing && c.View().phase == Phase::Playing);
        CHECK(h.View().theirs.orangeLeft == 25);
    }
    { // wrong version
        Match h; h.Begin(true, "Ann"); h.OnConnected(); h.TakeActions();
        Message m = Msg(MsgType::Hello); m.version = kProtocolVersion + 1;
        h.OnMessage(m);
        CHECK(h.View().phase == Phase::Disconnected);
        CHECK(CountType(h.TakeActions().send, MsgType::Bye) == 1);
        h.OnConnected(); h.OnMessage(Msg(MsgType::Hello)); // a new peer can still connect
        CHECK(h.View().phase == Phase::Lobby && h.View().theirName == "Opponent");
    }
    { // attacks queue, wait for our shot to end, then land
        Match h, c; ToPlaying(h, c, lvl);
        h.OnShotFinished(Shot(lvl, 22, 0));
        MatchActions kb; Pump(h, c, nullptr, &kb);
        CHECK(kb.convertBlue == 0 && c.View().incoming == 3 && h.View().sentTotal == 3);
        c.OnShotFinished(Shot(lvl, 3, 0)); Pump(h, c, nullptr, &kb);
        CHECK(kb.convertBlue == 3 && c.View().incoming == 0);
        CHECK(c.View().mine.orangeLeft == 28 && h.View().theirs.orangeLeft == 28);
    }
    { // our attack cancels incoming first; only the rest is sent
        Match h, c; ToPlaying(h, c, lvl);
        c.OnMessage(Atk(1, 1));
        c.OnShotFinished(Shot(lvl, 22, 0));
        MatchActions a = c.TakeActions();
        CHECK(a.convertBlue == 0 && c.View().incoming == 0 && c.View().sentTotal == 2);
        c.OnMessage(Atk(2, 4));
        c.OnShotFinished(Shot(lvl, 12, 0)); a = c.TakeActions();
        CHECK(a.convertBlue == 3 && CountType(a.send, MsgType::Attack) == 0);
    }
    { // green blocks all incoming and leaves our attack whole
        Match h, c; ToPlaying(h, c, lvl);
        c.OnMessage(Atk(1, 4)); c.OnMessage(Atk(2, 4));
        c.OnShotFinished(Shot(lvl, 16, 0, true));
        MatchActions a = c.TakeActions();
        CHECK(a.convertBlue == 0 && c.View().incoming == 0 && c.View().sentTotal == 2);
    }
    { // duplicates, stale seq, oversized counts, queue and landing caps
        Match h, c; ToPlaying(h, c, lvl);
        c.OnMessage(Atk(5, 1)); c.OnMessage(Atk(5, 1)); c.OnMessage(Atk(4, 1)); c.OnMessage(Atk(0, 1));
        CHECK(c.View().incoming == 1);
        c.OnMessage(Atk(6, 60000)); CHECK(c.View().incoming == 5);
        c.OnMessage(Atk(7, 4)); c.OnMessage(Atk(8, 4)); CHECK(c.View().incoming == 8);
        c.OnShotFinished(Shot(lvl, 1, 0));
        CHECK(c.TakeActions().convertBlue == 4 && c.View().incoming == 4);
        BoardState few = MakeLevel(10, 1);
        c.OnShotFinished(Shot(few, 1, 0));
        CHECK(c.TakeActions().convertBlue == 1 && c.View().mine.orangeLeft == 11); // only one blue left
    }
    { // clearing the board wins, and lands nothing
        Match h, c; ToPlaying(h, c, lvl);
        h.OnMessage(Atk(1, 4));
        BoardState done = lvl; done.orangeLeft = 0;
        h.OnShotFinished(Shot(done, 12, 5)); h.OnBoardCleared(); h.OnBoardCleared();
        MatchActions a = h.TakeActions();
        CHECK(a.convertBlue == 0 && CountType(a.send, MsgType::Finished) == 1);
        for (auto& m : a.send) c.OnMessage(m);
        CHECK(h.View().phase == Phase::Won && c.View().phase == Phase::Lost);
        c.OnShotFinished(Shot(done, 9, 9)); c.OnBoardCleared(); // shot was in the air
        CHECK(c.View().phase == Phase::Lost && c.TakeActions().send.empty());
    }
    { // both clear before hearing from each other: score decides, then draw
        for (int extra = -1; extra <= 1; ++extra) {
            Match h, c; ToPlaying(h, c, lvl);
            BoardState x = lvl, y = lvl; x.orangeLeft = y.orangeLeft = 0; x.score = 1000 + extra; y.score = 1000;
            h.OnShotFinished(Shot(x, 5, 3)); c.OnShotFinished(Shot(y, 5, 3));
            CHECK(h.View().phase == Phase::Won && c.View().phase == Phase::Won);
            Pump(h, c);
            CHECK(h.View().phase == (extra > 0 ? Phase::Won : extra < 0 ? Phase::Lost : Phase::Draw));
            CHECK(Opposite(h.View().phase, c.View().phase));
        }
    }
    { // the clear is reported mid-shot, the shot ends much later: either order, or one side of each
        for (int order = 0; order < 4; ++order)
            for (int extra = -1; extra <= 1; ++extra) {
                Match h, c; ToPlaying(h, c, lvl);
                int side = 0;
                for (Match* m : {&h, &c}) {
                    const bool early = (order >> side) & 1;
                    BoardState b = lvl; b.orangeLeft = 0; b.score = 1000 + (side == 0 ? extra : 0);
                    if (early) { m->OnBoardChanged(b); m->OnBoardCleared(); }
                    else { m->OnShotFinished(Shot(b, 30, 9)); m->OnBoardCleared(); }
                    CHECK(m->View().phase == Phase::Won); // at once, before any reply
                    ++side;
                }
                MatchActions a = h.TakeActions(), b = c.TakeActions();
                CHECK(CountType(a.send, MsgType::Finished) == 1 && CountType(b.send, MsgType::Finished) == 1);
                CHECK(CountType(a.send, MsgType::Attack) == 0);
                for (auto& m : a.send) c.OnMessage(m);
                for (auto& m : b.send) h.OnMessage(m);
                const Phase want = extra > 0 ? Phase::Won : extra < 0 ? Phase::Lost : Phase::Draw;
                CHECK(h.View().phase == want && Opposite(h.View().phase, c.View().phase));
                // Fever ends with a huge bonus: too late to matter.
                BoardState fever = lvl; fever.orangeLeft = 0; fever.score = 999999;
                h.TakeActions(); c.TakeActions();
                h.OnShotFinished(Shot(fever, 40, 9)); c.OnShotFinished(Shot(fever, 40, 9)); h.OnBoardCleared();
                CHECK(h.TakeActions().send.empty() && c.TakeActions().send.empty());
                CHECK(h.View().phase == want && h.View().mine.score == 1000 + extra);
            }
    }
    { // the orange count may still read 1 when the last peg is hit
        Match h, c; ToPlaying(h, c, lvl);
        BoardState b = lvl; b.orangeLeft = 1; b.score = 5;
        h.OnBoardChanged(b); h.OnBoardCleared(); Pump(h, c);
        CHECK(h.View().phase == Phase::Won && c.View().phase == Phase::Lost && c.View().theirs.score == 5);
    }
    { // a cleared peg can come back: boards are replaced, not merged
        Match h, c; ToPlaying(h, c, lvl);
        BoardState b = lvl; b.pegs[30].cleared = true;
        h.OnShotFinished(Shot(b, 1, 0)); Pump(h, c); CHECK(c.View().theirs.pegs[30].cleared);
        h.OnShotFinished(Shot(lvl, 1, 0)); Pump(h, c); CHECK(!c.View().theirs.pegs[30].cleared);
    }
    { // out of balls: other plays on; then orange, score, draw
        struct { int ho, hs, co, cs; Phase want; } t[] = {
            {5, 0, 6, 9, Phase::Won}, {7, 9, 6, 0, Phase::Lost}, {5, 2, 5, 1, Phase::Won}, {5, 1, 5, 1, Phase::Draw}};
        for (auto& k : t) {
            Match h, c; ToPlaying(h, c, lvl);
            BoardState x = lvl, y = lvl; x.orangeLeft = k.ho; x.score = k.hs; y.orangeLeft = k.co; y.score = k.cs;
            h.OnShotFinished(Shot(x, 3, 1)); h.OnOutOfBalls(); h.OnOutOfBalls(); Pump(h, c);
            CHECK(h.View().phase == Phase::Playing && c.View().phase == Phase::Playing);
            c.OnShotFinished(Shot(y, 30, 1)); // no attack at a player who is out
            CHECK(c.View().sentTotal == 0);
            c.OnOutOfBalls(); Pump(h, c);
            CHECK(h.View().phase == k.want && Opposite(h.View().phase, c.View().phase));
        }
    }
    { // rematch needs both, keeps the level, changes the seed; HostStart can pick another
        Match h, c; ToPlaying(h, c, lvl);
        h.OnBoardCleared(); Pump(h, c);
        MatchActions ka, kb;
        c.RequestRematch(); c.RequestRematch(); Pump(h, c, &ka, &kb);
        CHECK(h.View().phase == Phase::Won && !kb.loadLevel);
        h.RequestRematch(); Pump(h, c, &ka, &kb);
        CHECK(h.View().phase == Phase::Loading && c.View().phase == Phase::Loading);
        CHECK(ka.loadLevel && kb.loadLevel && kb.level.stage == 2 && kb.level.level == 3 && kb.level.seed != 7);
        CHECK(ka.level.seed == kb.level.seed);
        h.OnLevelLoaded(lvl); c.OnLevelLoaded(lvl); Pump(h, c);
        CHECK(h.View().phase == Phase::Playing && c.View().phase == Phase::Playing && h.View().sentTotal == 0);
        c.OnBoardCleared(); Pump(h, c);
        LevelRef other; other.stage = 8; h.HostStart(other); Pump(h, c);
        CHECK(h.View().phase == Phase::Lost); // not without the opponent
        MatchActions k2; c.RequestRematch(); Pump(h, c, nullptr, &k2);
        CHECK(k2.loadLevel && k2.level.stage == 8);
    }
    { // the real board after an attack replaces our prediction on both sides
        Match h, c; ToPlaying(h, c, lvl);
        c.OnMessage(Atk(1, 3)); c.OnShotFinished(Shot(lvl, 2, 0));
        CHECK(c.View().mine.orangeLeft == 28);
        BoardState real = MakeLevel(27, 68); // one peg fell short
        c.OnBoardChanged(real); Pump(h, c);
        CHECK(c.View().mine.orangeLeft == 27 && h.View().theirs.orangeLeft == 27);
        h.OnBoardCleared(); Pump(h, c);
        c.OnBoardChanged(lvl); CHECK(c.TakeActions().send.empty()); // too late to matter
    }
    { // no attack lands after the last ball
        Match h, c; ToPlaying(h, c, lvl);
        c.OnMessage(Atk(1, 3));
        c.OnShotFinished(Shot(MakeLevel(20, 70, 0), 2, 0)); c.OnOutOfBalls();
        CHECK(c.TakeActions().convertBlue == 0 && c.View().mine.orangeLeft == 20);
    }
    { // leaving mid-match loses, on both sides, and a rematch still works
        Match h, c; ToPlaying(h, c, lvl);
        c.OnLevelAborted(); c.OnLevelAborted();
        CHECK(c.View().phase == Phase::Lost);
        Pump(h, c);
        CHECK(h.View().phase == Phase::Won && c.View().phase == Phase::Lost);
        h.RequestRematch(); c.RequestRematch(); Pump(h, c);
        CHECK(h.View().phase == Phase::Loading && c.View().phase == Phase::Loading);
        h.OnLevelLoaded(lvl); c.OnLevelLoaded(lvl); Pump(h, c);
        CHECK(h.View().phase == Phase::Playing && c.View().phase == Phase::Playing);
        h.OnLevelAborted(); c.OnLevelAborted(); Pump(h, c); // both at once
        CHECK(h.View().phase == Phase::Draw && c.View().phase == Phase::Draw);
    }
    { // one leaves while the other is still loading, who then leaves too before hearing of it
        Match h, c; ToLobby(h, c); h.HostStart(LevelRef()); Pump(h, c);
        c.OnLevelLoaded(lvl); MatchActions c1 = c.TakeActions();
        c.OnLevelAborted(); MatchActions c2 = c.TakeActions();
        h.OnLevelLoaded(lvl);
        for (auto& m : c1.send) h.OnMessage(m);
        CHECK(h.View().phase == Phase::Playing && c.View().phase == Phase::Lost);
        h.OnLevelAborted();
        for (auto& m : c2.send) h.OnMessage(m);
        Pump(h, c);
        CHECK(h.View().phase == Phase::Draw && c.View().phase == Phase::Draw);
    }
    { // cleared before the opponent was ready: the rest of that shot is ignored too
        Match h, c; ToLobby(h, c); h.HostStart(LevelRef()); Pump(h, c);
        h.OnLevelLoaded(lvl); h.OnBoardCleared(); h.TakeActions();
        h.OnShotFinished(Shot(lvl, 9, 1));
        CHECK(h.TakeActions().send.empty() && h.View().mine.orangeLeft == 0);
    }
    { // leaving after our last ball is not a forfeit; leaving after the end changes nothing
        Match h, c; ToPlaying(h, c, lvl);
        BoardState x = MakeLevel(3, 70, 0);
        h.OnShotFinished(Shot(x, 2, 0)); h.OnOutOfBalls(); h.OnLevelAborted(); Pump(h, c);
        CHECK(h.View().phase == Phase::Playing && c.View().phase == Phase::Playing);
        c.OnOutOfBalls(); Pump(h, c);
        CHECK(h.View().phase == Phase::Won && c.View().phase == Phase::Lost);
        c.OnLevelAborted(); h.OnLevelAborted(); Pump(h, c);
        CHECK(h.View().phase == Phase::Won && c.View().phase == Phase::Lost);
    }
    { // a failed load returns both to the lobby, whoever failed, and the next start works
        for (int who = 0; who < 3; ++who)
            for (int otherReady = 0; otherReady < 2; ++otherReady) {
                Match h, c; ToLobby(h, c);
                h.HostStart(LevelRef()); Pump(h, c);
                if (otherReady && who == 0) c.OnLevelLoaded(lvl);
                if (otherReady && who == 1) h.OnLevelLoaded(lvl);
                if (who != 1) h.OnLoadFailed("no");
                if (who != 0) c.OnLoadFailed("no");
                if (who != 1) { // the host may not restart until the other side has answered
                    h.TakeActions().send.swap(held_); h.HostStart(LevelRef());
                    CHECK(h.View().phase == Phase::Lobby);
                    for (auto& m : held_) c.OnMessage(m);
                    held_.clear();
                }
                Pump(h, c);
                CHECK(h.View().phase == Phase::Lobby && c.View().phase == Phase::Lobby);
                h.HostStart(LevelRef()); Pump(h, c);
                h.OnLevelLoaded(lvl); c.OnLevelLoaded(lvl); Pump(h, c);
                CHECK(h.View().phase == Phase::Playing && c.View().phase == Phase::Playing);
            }
    }
    { // every message in every phase, then a disconnect: no crash, no illegal result
        for (int phase = 0; phase < 6; ++phase)
            for (int t = 0; t <= 13; ++t) {
                Match h, c;
                if (phase == 1) c.Begin(false, "Bob");
                if (phase == 2) ToLobby(h, c);
                if (phase == 3) { ToLobby(h, c); h.HostStart(LevelRef()); Pump(h, c); }
                if (phase >= 4) ToPlaying(h, c, lvl);
                if (phase == 5) { h.OnBoardCleared(); Pump(h, c); }
                const Phase before = c.View().phase;
                Message m = Msg(static_cast<MsgType>(t)); m.seq = 1; m.count = 2; m.board = lvl;
                c.OnMessage(m);
                if (phase < 4 && t != 9) CHECK(!Over(c.View().phase));
                if (phase == 0) CHECK(c.View().phase == Phase::Offline);
                if (phase == 5 && t != 9) CHECK(c.View().phase == before);
                c.TakeActions();
                c.OnDisconnected();
                CHECK(c.View().phase == (phase == 0 ? Phase::Offline : Phase::Disconnected));
                c.TakeActions();
                c.OnShotFinished(Shot(lvl, 40, 9)); c.OnBoardCleared(); c.OnOutOfBalls(); c.RequestRematch();
                MatchActions a = c.TakeActions();
                CHECK(a.send.empty() && a.convertBlue == 0 && !a.loadLevel);
            }
    }
}

// ------------------------------------------------------------- simulation
struct Stats {
    long games = 0, shots = 0, crossed = 0, bothOut = 0, draws = 0, corrected = 0;
    long sent = 0, landed = 0, blocked = 0, disconnects = 0, staleDelivered = 0, earlyShots = 0;
    int maxLandedInGame = 0;
    long earlyClears = 0, crossedEarly = 0, crossedMixed = 0;
    long forfeits = 0, bothForfeit = 0, loadFailed = 0, shortfalls = 0;
};

struct Side {
    Match m;
    BoardState board;
    std::deque<std::pair<long, Message>> inbox; // delivery time, ordered
    long lastDelivery = 0;
    long loadAt = -1, shotAt = -1, rematchAt = -1;
    bool out = false, cleared = false, early = false;
    long finishAt = -1; // the shot that cleared the board is still running
    ShotResult late;
    int landed = 0;
};

class Sim {
public:
    Sim(uint32_t seed, Stats& s) : rng_(seed), st_(s) {
        // Some links are slow enough that finishes often cross.
        maxDelay_ = R(0, 3) == 0 ? R(300, 2000) : R(1, 80);
    }

    void Run(int games) {
        s_[0].m.Begin(true, "H"); s_[1].m.Begin(false, "C");
        s_[0].m.OnConnected(); s_[1].m.OnConnected();
        Drain(0, false); Drain(1, false);
        const bool drop = R(0, 9) == 0;
        const long dropAt = drop ? R(0, 60000) : -1;
        int done = 0;
        for (now_ = 0; now_ < 3000000; ++now_) {
            if (now_ == dropAt) {
                for (auto& s : s_) { s.m.OnDisconnected(); s.m.TakeActions(); CHECK(s.m.View().phase == Phase::Disconnected); }
                ++st_.disconnects;
                return;
            }
            for (int i = 0; i < 2; ++i) Step(i);
            if (s_[0].m.View().phase == Phase::Lobby) { // first start, or again after a failed load
                LevelRef l; l.seed = rng_();
                s_[0].m.HostStart(l); Drain(0, false);
            }
            const bool quiet = s_[0].inbox.empty() && s_[1].inbox.empty();
            if (quiet && Over(s_[0].m.View().phase) && s_[0].rematchAt < 0 && s_[1].rematchAt < 0) {
                Judge();
                if (++done == games) return;
                s_[0].rematchAt = now_ + R(1, 500); s_[1].rematchAt = now_ + R(1, 500);
            }
        }
        CHECK(!"game got stuck");
    }

private:
    int R(int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(rng_); }

    void Post(int from, const Message& m) {
        Side& to = s_[1 - from];
        to.lastDelivery = std::max(to.lastDelivery, now_ + R(1, maxDelay_));
        to.inbox.emplace_back(to.lastDelivery, m);
        // Replay an old attack later on; it must change nothing.
        if (m.type == MsgType::Attack) old_[from].push_back(m);
        if (!old_[from].empty() && m.type == MsgType::Board && R(0, 4) == 0) {
            to.inbox.emplace_back(to.lastDelivery, old_[from][R(0, static_cast<int>(old_[from].size()) - 1)]);
            ++st_.staleDelivered;
        }
    }

    void Drain(int i, bool afterShot) {
        Side& s = s_[i];
        MatchActions a = s.m.TakeActions();
        bool changed = false;
        if (a.convertBlue) {
            CHECK(afterShot); // never while a ball could be in play
            CHECK(a.convertBlue <= 4);
            int n = a.convertBlue;
            for (Peg& p : s.board.pegs)
                if (n && p.type == PegType::Blue && !p.cleared) { p.type = PegType::Orange; ++s.board.orangeLeft; --n; }
            CHECK(n == 0);
            CHECK(s.board.orangeLeft == s.m.View().mine.orangeLeft);
            if (R(0, 9) == 0) { // the game changed one peg fewer than asked
                for (Peg& p : s.board.pegs)
                    if (p.type == PegType::Orange && !p.cleared) { p.type = PegType::Blue; --s.board.orangeLeft; break; }
                ++st_.shortfalls;
            }
            changed = s.board.orangeLeft > 0;
            st_.landed += a.convertBlue; s.landed += a.convertBlue;
        }
        if (a.loadLevel) {
            CHECK(s.loadAt < 0);
            s.loadAt = now_ + R(1, 1500);
            s.shotAt = -1;
        }
        for (auto& m : a.send) { if (m.type == MsgType::Attack) st_.sent += m.count; Post(i, m); }
        const Phase p = s.m.View().phase;
        if (p == Phase::Lobby || Over(p)) s.loadAt = s.shotAt = -1; // the mod stops loading and playing
        if (changed) {
            s.m.OnBoardChanged(s.board);
            CHECK(s.m.View().phase != Phase::Playing || s.m.View().mine.orangeLeft == s.board.orangeLeft);
            Drain(i, false);
        }
    }

    void Step(int i) {
        Side& s = s_[i];
        while (!s.inbox.empty() && s.inbox.front().first <= now_) {
            Message m = s.inbox.front().second;
            s.inbox.pop_front();
            const Phase before = s.m.View().phase;
            s.m.OnMessage(m);
            if (Over(before) && Over(s.m.View().phase) && before != s.m.View().phase) ++st_.corrected;
            CHECK(s.m.View().incoming <= 8 && s.m.View().incoming >= 0);
            Drain(i, false);
        }
        const Phase p = s.m.View().phase;
        if ((p == Phase::Loading || p == Phase::Playing) && R(0, 60000) == 0) {
            // Restarting, or leaving for the menu. While loading it cancels the start.
            s.m.OnLevelAborted();
            Drain(i, false);
        }
        if (s.loadAt == now_ && R(0, 19) == 0) {
            s.loadAt = -1;
            ++st_.loadFailed;
            s.m.OnLoadFailed("");
            CHECK(s.m.View().phase == Phase::Lobby);
            Drain(i, false);
        }
        if (s.loadAt == now_) {
            s.loadAt = -1;
            s.board = MakeLevel(25, 70, 10);
            s.out = s.cleared = s.early = false; s.landed = 0;
            s.finishAt = -1;
            s.m.OnLevelLoaded(s.board);
            s.shotAt = now_ + R(200, 1200);
            Drain(i, false);
        }
        if (s.finishAt == now_) {
            s.finishAt = -1;
            const Phase before = s.m.View().phase;
            const int score = s.m.View().mine.score;
            s.m.OnShotFinished(s.late);
            if (R(0, 1)) s.m.OnBoardCleared(); // reported again
            CHECK(s.m.View().phase == before && s.m.View().mine.score == score);
            MatchActions a = s.m.TakeActions();
            CHECK(a.send.empty() && a.convertBlue == 0);
        }
        if (s.shotAt == now_ && !s.out && !s.cleared) TakeShot(i);
        if (s.rematchAt == now_) { s.rematchAt = -1; s.m.RequestRematch(); Drain(i, false); }
    }

    void TakeShot(int i) {
        Side& s = s_[i];
        const Phase before = s.m.View().phase;
        if (Over(before)) return;
        if (before == Phase::Loading) ++st_.earlyShots;
        ++st_.shots;
        int want = kRealGame[R(0, 10)][0]; // shot sizes from the recorded game
        if (R(0, 9) == 0) want = R(12, 34);
        std::vector<size_t> live;
        for (size_t k = 0; k < s.board.pegs.size(); ++k) if (!s.board.pegs[k].cleared) live.push_back(k);
        std::shuffle(live.begin(), live.end(), rng_);
        ShotResult r;
        const int scoreBefore = s.board.score;
        for (size_t k = 0; k < live.size() && r.pegsHit < want; ++k) {
            Peg& p = s.board.pegs[live[k]];
            p.cleared = true; ++r.pegsHit;
            if (p.type == PegType::Orange) { ++r.orangeHit; --s.board.orangeLeft; }
            if (p.type == PegType::Green) r.greenHit = true;
            s.board.score += R(1, 3); // small range so ties happen
        }
        if (!(r.pegsHit >= 15 || R(0, 5) == 0)) --s.board.ballsLeft; // free ball
        s.cleared = s.board.orangeLeft == 0;
        s.out = !s.cleared && s.board.ballsLeft == 0;
        r.after = s.board;
        if (r.greenHit) st_.blocked += s.m.View().incoming;

        // Peggle announces the clear as the last orange peg is hit, and ends the shot
        // seconds later with a bonus. The bot reports the shot first.
        const int order = s.cleared ? R(0, 4) : 9;
        if (order <= 1) {
            BoardState mid = s.board;
            mid.score = scoreBefore + R(0, 2); // points are banked at the end
            mid.orangeLeft = R(0, 1);          // the last peg may still be listed
            s.m.OnBoardChanged(mid); s.m.OnBoardCleared();
            s.early = true; ++st_.earlyClears;
            s.late = r; s.late.after.score += 50000;
            s.finishAt = now_ + R(1, 12000);
        }
        else if (order == 2) { s.m.OnBoardCleared(); s.m.OnShotFinished(r); }
        else { s.m.OnShotFinished(r); if (s.cleared) s.m.OnBoardCleared(); }
        Drain(i, true);
        if (s.out) { s.m.OnOutOfBalls(); Drain(i, false); }
        s.shotAt = now_ + R(200, 1200);
    }

    void Judge() {
        ++st_.games;
        const MatchView &a = s_[0].m.View(), &b = s_[1].m.View();
        CHECK(Opposite(a.phase, b.phase));
        CHECK(a.theirs.orangeLeft == b.mine.orangeLeft && b.theirs.orangeLeft == a.mine.orangeLeft);
        CHECK(a.theirs.score == b.mine.score && b.theirs.score == a.mine.score);
        const bool ca = a.mine.orangeLeft == 0, cb = b.mine.orangeLeft == 0;
        const bool fa = a.mine.ballsLeft < 0, fb = b.mine.ballsLeft < 0;
        CHECK((a.theirs.ballsLeft < 0) == fb && (b.theirs.ballsLeft < 0) == fa);
        if (fa || fb) {
            ++(fa && fb ? st_.bothForfeit : st_.forfeits);
            CHECK(a.phase == (fa && fb ? Phase::Draw : fb ? Phase::Won : Phase::Lost));
        }
        else if (ca && cb) {
            ++st_.crossed;
            if (s_[0].early && s_[1].early) ++st_.crossedEarly;
            else if (s_[0].early || s_[1].early) ++st_.crossedMixed;
            const int sa = a.mine.score, sb = b.mine.score;
            CHECK(a.phase == (sa > sb ? Phase::Won : sa < sb ? Phase::Lost : Phase::Draw));
        }
        else if (ca || cb) CHECK(a.phase == (ca ? Phase::Won : Phase::Lost));
        else {
            ++st_.bothOut;
            CHECK(s_[0].out && s_[1].out);
            if (s_[0].board.orangeLeft != s_[1].board.orangeLeft)
                CHECK(a.phase == (s_[0].board.orangeLeft < s_[1].board.orangeLeft ? Phase::Won : Phase::Lost));
        }
        if (a.phase == Phase::Draw) ++st_.draws;
        st_.maxLandedInGame = std::max({st_.maxLandedInGame, s_[0].landed, s_[1].landed});
    }

    std::mt19937 rng_;
    Stats& st_;
    Side s_[2];
    std::vector<Message> old_[2];
    long now_ = 0;
    int maxDelay_ = 1;
};

int main() {
    TestUnits();
    std::printf("unit tests: %d checks, %d failed\n", g_checks, g_failed);
    Stats st;
    for (uint32_t seed = 1; seed <= 3000; ++seed) Sim(seed, st).Run(3);
    std::printf("simulation: %ld games finished, %ld connections dropped mid-way, %ld shots\n", st.games, st.disconnects, st.shots);
    std::printf("  both cleared at once %ld, both out of balls %ld, draws %ld, results corrected %ld\n",
                st.crossed, st.bothOut, st.draws, st.corrected);
    std::printf("  attack pegs sent %ld, landed %ld (%.2f per player per game, worst game %d), waiting when green hit %ld\n",
                st.sent, st.landed, st.games ? st.landed / (2.0 * st.games) : 0.0, st.maxLandedInGame, st.blocked);
    std::printf("  replayed old attacks %ld, shots before opponent ready %ld\n", st.staleDelivered, st.earlyShots);
    std::printf("  forfeits %ld, both at once %ld, failed loads %ld, conversions that fell short %ld\n",
                st.forfeits, st.bothForfeit, st.loadFailed, st.shortfalls);
    std::printf("  clears reported mid-shot %ld; both cleared at once: both mid-shot %ld, one of each %ld\n",
                st.earlyClears, st.crossedEarly, st.crossedMixed);
    CHECK(st.earlyClears > 0 && st.crossedEarly > 0 && st.crossedMixed > 0);
    CHECK(st.forfeits > 0 && st.bothForfeit > 0 && st.loadFailed > 0 && st.shortfalls > 0);
    CHECK(st.crossed > 0 && st.bothOut > 0 && st.corrected > 0 && st.staleDelivered > 0 && st.disconnects > 0);
    std::printf("%s: %d checks, %d failed\n", g_failed ? "FAILED" : "PASSED", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
