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
        CHECK(h.View().end == End::Refused && h.View().endText.find("Your multiplayer mod is older (version 5, not 6)") == 0);
        h.OnMessage(Msg(MsgType::Bye)); h.OnDisconnected(); CHECK(h.View().end == End::Refused);  // theirs, and the end of the link
        h.OnConnected(); m.version = kProtocolVersion - 1; m.name = "Bob"; h.OnMessage(m); h.TakeActions();
        CHECK(h.View().endText.find("Bob has an older multiplayer mod (version 4, not 5)") == 0);
        h.OnConnected(); h.OnMessage(Msg(MsgType::Hello)); // a new peer can still connect
        CHECK(h.View().phase == Phase::Lobby && h.View().theirName == "Opponent");
    }
    for (bool said : {true, false}) { // the other player leaves, or the connection drops
        Match h, c; ToLobby(h, c);
        if (said) h.OnMessage(Msg(MsgType::Bye)); else h.OnDisconnected();
        CHECK(h.View().phase == Phase::Disconnected && h.View().end == (said ? End::Left : End::Dropped));
        CHECK(h.View().endText == (said ? "Bob left" : ""));
        MatchActions a = h.TakeActions();
        CHECK(a.notices.size() == 1 && a.notices[0] == (said ? "Bob left" : "Connection lost") && a.send.empty());
    }
    for (bool said : {true, false}) for (int who = 0; who < 3; ++who) { // after the result it stands, with its score
        Match h, c; ToPlaying(h, c, lvl);
        if (who < 2) (who ? h : c).OnBoardCleared(); else { h.OnLevelAborted(); c.OnLevelAborted(); }
        Pump(h, c); const Phase before = h.View().phase; const int wins = h.View().run.myWins;
        CHECK(before == (who == 0 ? Phase::Lost : who == 1 ? Phase::Won : Phase::Draw));
        h.RequestRematch();                                 // not sent yet
        if (said) h.OnMessage(Msg(MsgType::Bye)); else h.OnDisconnected();
        CHECK(h.View().phase == before && h.View().linkLost && h.View().run.myWins == wins);
        MatchActions a = h.TakeActions(); CHECK(a.send.empty() && !a.loadLevel);
        CHECK(!a.notices.empty() && a.notices.back() == (said ? "Bob left" : "Connection lost"));
        h.OnDisconnected(); h.RequestRematch(); h.HostStart(LevelRef()); h.OnMessage(Msg(MsgType::Rematch)); h.OnBoardChanged(lvl);
        h.OnLevelAborted(); h.OnShotFinished(Shot(lvl, 9, 1)); a = h.TakeActions();
        CHECK(h.View().phase == before && a.send.empty() && !a.loadLevel && CountType(a.send, MsgType::Start) == 0);
        ToLobby(h, c); CHECK(!h.View().linkLost);           // and a new connection is a fresh one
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
            for (int t = 0; t <= 16; ++t) {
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
                const Phase after = c.View().phase;
                c.OnDisconnected();
                CHECK(c.View().phase == (phase == 0 ? Phase::Offline : Over(after) ? after : Phase::Disconnected));
                c.TakeActions();
                c.OnShotFinished(Shot(lvl, 40, 9)); c.OnBoardCleared(); c.OnOutOfBalls(); c.RequestRematch();
                MatchActions a = c.TakeActions();
                CHECK(a.send.empty() && a.convertBlue == 0 && !a.loadLevel);
            }
    }
}

static Rules CoopRules(int balls = 3) {
    Rules r; r.mode = Mode::Coop; r.balls = static_cast<uint8_t>(balls);
    return r;
}
static void ToCoop(Match& h, Match& c, const BoardState& lvl, int balls = 3) {
    ToLobby(h, c);
    h.HostStart(LevelRef(), CoopRules(balls)); Pump(h, c);
    h.OnLevelLoaded(lvl); c.OnLevelLoaded(lvl); Pump(h, c);
    CHECK(h.View().phase == Phase::Playing && c.View().phase == Phase::Playing);
    CHECK(h.View().pool == balls && c.View().pool == balls && c.View().rules.mode == Mode::Coop);
}
static BoardState Without(BoardState b, std::initializer_list<int> gone) {
    for (int i : gone) b.pegs[i].cleared = true;
    return b;
}
static bool Both(const Match& a, const Match& b, Phase p) { return a.View().phase == p && b.View().phase == p; }

// ------------------------------------------------------------- which level comes next
static int Spot(const LevelRef& l) { return l.stage * kStageLevels + l.level; }
static LevelRef At(int spot, uint32_t seed = 5) { LevelRef l; l.stage = spot / kStageLevels; l.level = spot % kStageLevels; l.seed = seed; return l; }
static Rules InOrder(Mode mode = Mode::Versus) { Rules r = mode == Mode::Coop ? CoopRules(3) : Rules(); r.inOrder = true; return r; }
static bool SameNext(const Match& h, const Match& c) {
    const Deal &a = h.View().run.next, &b = c.View().run.next;
    return a.id == b.id && a.fresh == b.fresh && Spot(a.level) == Spot(b.level) && a.rules.mode == b.rules.mode &&
           a.rules.inOrder == b.rules.inOrder && a.rules.attacks == b.rules.attacks && a.rules.balls == b.rules.balls;
}
static bool Score(const Match& h, const Match& c, int host, int client) {
    return h.View().run.myWins == host && h.View().run.theirWins == client && c.View().run.myWins == client && c.View().run.theirWins == host;
}
static void Load(Match& h, Match& c, const BoardState& lvl) {
    Pump(h, c); CHECK(Both(h, c, Phase::Loading));
    CHECK(Spot(h.View().run.level) == Spot(c.View().run.level) && h.View().rules.inOrder == c.View().rules.inOrder);
    h.OnLevelLoaded(lvl); c.OnLevelLoaded(lvl); Pump(h, c); CHECK(Both(h, c, Phase::Playing));
}
static void Agree(Match& h, Match& c, bool hostFirst) {
    (hostFirst ? h : c).RequestRematch(); Pump(h, c); CHECK(Over(h.View().phase) && Over(c.View().phase));
    CHECK((hostFirst ? c : h).View().run.theyAgreed);
    (hostFirst ? c : h).RequestRematch();
}

static void TestLevels() {
    const BoardState lvl = MakeLevel();
    { // 1v1 in order, from 1-1 to 11-5: every game moves on, a draw counts for neither
        Match h, c; ToLobby(h, c);
        CHECK(!c.View().run.planned);
        h.HostPick(At(0), InOrder()); Pump(h, c);
        CHECK(c.View().phase == Phase::Lobby && c.View().run.planned && SameNext(h, c)); // the joiner sees it before the start
        h.HostStart(At(0), InOrder());
        int host = 0, client = 0;
        for (int n = 0; n < 55; ++n) {
            Load(h, c, lvl);
            CHECK(Spot(h.View().run.level) == n && Score(h, c, host, client));
            if (n % 3 == 0) { h.OnBoardCleared(); ++host; }
            else if (n % 3 == 1) { c.OnBoardCleared(); ++client; }
            else { h.OnLevelAborted(); c.OnLevelAborted(); }
            Pump(h, c);
            CHECK(Over(h.View().phase) && Opposite(h.View().phase, c.View().phase) && Score(h, c, host, client) && SameNext(h, c));
            CHECK(h.View().run.over == (n == 54) && c.View().run.over == (n == 54));
            CHECK(Spot(h.View().run.next.level) == (n + 1) % 55 && h.View().run.next.fresh == (n == 54));
            Agree(h, c, n % 2 == 0);
        }
        Load(h, c, lvl); CHECK(Spot(c.View().run.level) == 0 && Score(h, c, 0, 0) && !c.View().run.over);  // from the start again
    }
    { // co-op in order: on after a win, again after a loss, and the end
        Match h, c; ToLobby(h, c);
        h.HostStart(At(52), InOrder(Mode::Coop));
        for (int n = 52; n < 55; ++n) for (bool win : {false, true}) {
            Load(h, c, lvl); CHECK(Spot(h.View().run.level) == n);
            if (win) { h.OnBoardCleared(); }
            else for (int k = 0; k < 3; ++k) { h.OnShotStarted(); h.OnShotFinished(Shot(lvl, 0, 0)); Pump(h, c); }
            Pump(h, c); CHECK(Both(h, c, win ? Phase::Won : Phase::Lost) && SameNext(h, c) && Score(h, c, 0, 0));
            CHECK(Spot(c.View().run.next.level) == (win ? n == 54 ? 52 : n + 1 : n) && c.View().run.over == (win && n == 54));
            Agree(h, c, win);
        }
        Load(h, c, lvl); CHECK(Spot(c.View().run.level) == 52);
    }
    { // co-op: one player leaves, the other clears it alone: the team moves on, though the host had thought otherwise
        for (int who = 0; who < 2; ++who) {
            Match h, c; ToLobby(h, c); h.HostStart(At(7), InOrder(Mode::Coop)); Load(h, c, lvl);
            Match &gone = who ? c : h, &stays = who ? h : c;
            gone.OnLevelAborted(); Pump(h, c);
            CHECK(gone.View().phase == Phase::Lost && stays.View().phase == Phase::Playing && Spot(gone.View().run.next.level) == 7);
            gone.RequestRematch(); Pump(h, c);
            stays.OnBoardCleared(); Pump(h, c);
            CHECK(stays.View().phase == Phase::Won && SameNext(h, c) && Spot(h.View().run.next.level) == 8);
            for (int k = 0; k < 2 && Over(h.View().phase); ++k) { h.RequestRematch(); c.RequestRematch(); Pump(h, c); }
            CHECK(Both(h, c, Phase::Loading) && Spot(h.View().run.level) == 8 && Spot(c.View().run.level) == 8);
        }
    }
    { // one level: again the same; the host can choose another, also after the partner agreed
        Match h, c; ToLobby(h, c); h.HostStart(At(9)); Load(h, c, lvl);
        h.OnBoardCleared(); Pump(h, c); CHECK(SameNext(h, c) && Spot(c.View().run.next.level) == 9 && Score(h, c, 1, 0));
        c.RequestRematch(); Pump(h, c); CHECK(h.View().run.theyAgreed);
        h.HostPick(At(30), InOrder());
        c.RequestRematch();                     // crosses with the change: already agreed, so nothing is sent
        CHECK(!h.View().run.theyAgreed); Pump(h, c);
        CHECK(SameNext(h, c) && !c.View().run.iAgreed && c.View().run.next.fresh);
        h.RequestRematch(); Pump(h, c); CHECK(h.View().phase == Phase::Won);    // not before the partner agrees again
        c.RequestRematch(); Load(h, c, lvl); CHECK(Spot(c.View().run.level) == 30 && Score(h, c, 0, 0) && c.View().rules.inOrder);
        h.HostPick(At(1), Rules()); CHECK(h.TakeActions().send.empty());    // not during a game
        c.HostPick(At(1), Rules()); CHECK(c.TakeActions().send.empty());    // and never by the client
    }
    { // late, repeated and odd messages change nothing
        Match h, c; ToLobby(h, c); h.HostStart(At(3), InOrder()); Load(h, c, lvl);
        h.OnBoardCleared(); Pump(h, c); c.RequestRematch();
        const std::vector<Message> old = c.TakeActions().send; CHECK(old.size() == 1 && old[0].type == MsgType::Rematch);
        for (int k = 0; k < 3; ++k) h.OnMessage(old[0]);
        h.RequestRematch(); Load(h, c, lvl); CHECK(Spot(h.View().run.level) == 4);
        h.OnMessage(old[0]);                    // during the next game
        c.OnBoardCleared(); Pump(h, c); CHECK(SameNext(h, c) && Score(h, c, 1, 1));
        h.OnMessage(old[0]); CHECK(!h.View().run.theyAgreed);
        h.RequestRematch(); Pump(h, c); CHECK(h.View().phase == Phase::Lost && c.View().phase == Phase::Won);
        const Deal d = c.View().run.next;
        for (int k = 0; k < 8; ++k) {           // a host that makes no sense
            Message m = Msg(MsgType::Next);
            m.deal = d.id + 1; m.level = At(20);
            if (k == 0) m.level.stage = 11;
            if (k == 1) m.level.level = 5;
            if (k == 2) m.level.stage = -1;
            if (k == 3) m.rules.balls = 0;
            if (k == 4) m.rules.bestOf = 3;
            if (k == 5) m.deal = d.id - 1;
            if (k == 6) m.deal = d.id + 2;
            if (k == 7) m.rules.mode = static_cast<Mode>(7);
            c.OnMessage(m); CHECK(SameNext(h, c));
            m.type = MsgType::Start; ++m.deal; c.OnMessage(m); CHECK(c.View().phase == Phase::Won);  // we had not agreed
        }
        c.TakeActions(); c.RequestRematch(); c.TakeActions();
        Message m = Msg(MsgType::Start); m.deal = d.id + 1; m.level = At(20); m.fresh = false; m.rules = d.rules;
        c.OnMessage(m);                         // not what both agreed to: better to stop than to play different levels
        const MatchActions a = c.TakeActions();
        CHECK(c.View().phase == Phase::Disconnected && !a.loadLevel && CountType(a.send, MsgType::Bye) == 1);
    }
    { // a start that failed keeps the level and the score, and so does the next try
        Match h, c; ToLobby(h, c); h.HostStart(At(3), InOrder()); Load(h, c, lvl);
        c.OnBoardCleared(); Pump(h, c); Agree(h, c, true); Pump(h, c); CHECK(Both(h, c, Phase::Loading));
        c.OnLoadFailed(""); Pump(h, c); CHECK(Both(h, c, Phase::Lobby) && SameNext(h, c) && Spot(h.View().run.next.level) == 4);
        h.HostStart(At(4), InOrder()); Load(h, c, lvl); CHECK(Score(h, c, 0, 1) && Spot(c.View().run.level) == 4);
        h.OnBoardCleared(); Pump(h, c); Agree(h, c, false); Pump(h, c); h.OnLoadFailed(""); Pump(h, c);
        h.HostStart(At(40), InOrder()); Load(h, c, lvl); CHECK(Score(h, c, 0, 0) && Spot(c.View().run.level) == 40); // another one: a new run
    }
    for (int who = 0; who < 2; ++who) { // one leaves while the other still loads, and then that load fails: no game, no score
        Match h, c; ToLobby(h, c); h.HostStart(At(3), InOrder()); Load(h, c, lvl);
        h.OnBoardCleared(); Pump(h, c); Agree(h, c, true); Pump(h, c);
        Match &gone = who ? c : h, &slow = who ? h : c;
        gone.OnLevelLoaded(lvl); Pump(h, c); gone.OnLevelAborted();
        slow.OnLoadFailed(""); Pump(h, c);
        CHECK(Both(h, c, Phase::Lobby) && Score(h, c, 1, 0) && SameNext(h, c) && Spot(c.View().run.next.level) == 4);
        h.HostStart(At(4), InOrder()); Load(h, c, lvl); CHECK(Score(h, c, 1, 0) && Spot(c.View().run.level) == 4);
    }
    { // the connection drops at the result: nothing more is agreed; the next connection starts at 0
        Match h, c; ToLobby(h, c); h.HostStart(At(3), InOrder()); Load(h, c, lvl); h.OnBoardCleared(); Pump(h, c);
        h.RequestRematch(); h.TakeActions(); h.OnDisconnected(); c.OnDisconnected();
        h.HostPick(At(9), Rules()); h.RequestRematch(); c.RequestRematch();
        CHECK(h.TakeActions().send.empty() && c.TakeActions().send.empty());
        ToLobby(h, c); CHECK(Score(h, c, 0, 0) && h.View().run.next.id == 0 && !c.View().run.planned);
    }
}

static void TestCoop() {
    const BoardState lvl = MakeLevel(2, 6);     // pegs 0 and 1 are orange
    { // one pool: any shot takes a ball at once, a free ball goes back in
        Match h, c; ToCoop(h, c, lvl);
        h.OnShotStarted(); CHECK(h.View().pool == 2);
        Pump(h, c); CHECK(c.View().pool == 2 && c.View().theirShots == 1 && c.View().theyShooting);
        c.OnShotStarted(); Pump(h, c);          // both balls in play
        CHECK(h.View().pool == 1 && c.View().pool == 1 && h.View().theyShooting);
        c.OnFreeBalls(1); Pump(h, c); CHECK(h.View().pool == 2 && c.View().pool == 2);
        MatchActions kc;
        h.OnShotFinished(Shot(Without(lvl, {0, 4}), 2, 1));
        for (auto& m : h.TakeActions().send) c.OnMessage(m);
        kc = c.TakeActions();
        CHECK((kc.clearPegs == std::vector<uint16_t>{0, 4}) && !c.View().theyShooting && c.View().theirLastShot == 2);
        CHECK(c.View().mine.orangeLeft == 1 && c.View().theirs.orangeLeft == 1);
        c.OnBoardChanged(Without(lvl, {0, 4})); // after removing them
        Pump(h, c); h.TakeActions(); CHECK(c.TakeActions().clearPegs.empty());
        // The partner's ball also hits a peg we took meanwhile, and the last orange.
        c.OnShotFinished(Shot(Without(lvl, {0, 1, 4}), 1, 1));
        CHECK(c.View().phase == Phase::Won);
        Pump(h, c); CHECK(Both(h, c, Phase::Won) && h.View().theirLastShot == 1);
        CHECK(h.View().myShots == 1 && h.View().theirShots == 1 && c.View().myShots == 1);
    }
    { // both shoot the last ball: both count, it shows 0, and only then is it over
        Match h, c; ToCoop(h, c, lvl, 1);
        h.OnShotStarted(); c.OnShotStarted(); Pump(h, c);
        CHECK(h.View().pool == 0 && c.View().pool == 0 && Both(h, c, Phase::Playing));
        h.OnShotFinished(Shot(lvl, 0, 0)); Pump(h, c); CHECK(Both(h, c, Phase::Playing));
        c.OnFreeBalls(1); Pump(h, c); CHECK(h.View().pool == 0 && c.View().pool == 0); // pays for the extra shot
        c.OnFreeBalls(1); Pump(h, c); CHECK(h.View().pool == 1 && c.View().pool == 1);
        c.OnShotFinished(Shot(lvl, 0, 0)); Pump(h, c); CHECK(Both(h, c, Phase::Playing));
        h.OnShotStarted(); h.OnShotFinished(Shot(lvl, 0, 0)); Pump(h, c);
        CHECK(Both(h, c, Phase::Lost));
    }
    { // the final shot earns a ball just before it ends
        Match h, c; ToCoop(h, c, lvl, 1);
        h.OnShotStarted(); h.OnFreeBalls(1); h.OnShotFinished(Shot(lvl, 0, 0));
        CHECK(h.View().phase == Phase::Playing && h.View().pool == 1);
        Pump(h, c); CHECK(Both(h, c, Phase::Playing) && c.View().pool == 1);
    }
    { // never lost before the partner has counted our shots: their ball may be in the air
        Match h, c; ToCoop(h, c, lvl, 1);
        h.OnShotStarted(); h.OnShotFinished(Shot(lvl, 0, 0));
        CHECK(h.View().phase == Phase::Playing);
        const MatchActions a = h.TakeActions();
        c.OnShotStarted();                      // has not heard of our shot yet
        for (auto& m : a.send) c.OnMessage(m);
        Pump(h, c); CHECK(Both(h, c, Phase::Playing) && h.View().theyShooting);
        c.OnShotFinished(Shot(Without(lvl, {0, 1}), 2, 2)); Pump(h, c);
        CHECK(Both(h, c, Phase::Won));
    }
    { // old and repeated totals change nothing
        Match h, c; ToCoop(h, c, lvl);
        h.OnShotStarted(); const MatchActions first = h.TakeActions();
        h.OnFreeBalls(2); h.OnShotFinished(Shot(lvl, 0, 0)); const MatchActions second = h.TakeActions();
        for (auto* a : {&first, &second, &first, &second, &first})
            for (auto& m : a->send) if (m.type == MsgType::Tally) c.OnMessage(m);
        CHECK(c.View().pool == 4 && c.View().theirShots == 1 && !c.View().theyShooting);
    }
    { // the partner leaves mid-shot: their ball goes back and we play on, then a rematch works
        Match h, c; ToCoop(h, c, lvl);
        c.OnShotStarted(); Pump(h, c); CHECK(h.View().pool == 2);
        c.OnLevelAborted(); Pump(h, c);
        CHECK(c.View().phase == Phase::Lost && h.View().phase == Phase::Playing);
        CHECK(h.View().pool == 3 && h.View().partnerLeft && !h.View().linkLost && !h.View().theyShooting);
        c.RequestRematch(); Pump(h, c); CHECK(h.View().phase == Phase::Playing);
        h.OnBoardCleared(); Pump(h, c); CHECK(h.View().phase == Phase::Won);
        MatchActions kh, kc; h.RequestRematch(); Pump(h, c, &kh, &kc);
        CHECK(kh.loadLevel && kc.loadLevel && Both(h, c, Phase::Loading) && c.View().rules.balls == 3);
        CHECK(!h.View().partnerLeft && h.View().pool == 3 && c.View().rules.mode == Mode::Coop);
    }
    { // the connection drops: both keep playing, each with every ball
        Match h, c; ToCoop(h, c, lvl, 1);
        h.OnShotStarted(); Pump(h, c);
        c.OnDisconnected(); h.OnMessage(Msg(MsgType::Bye));
        CHECK(Both(h, c, Phase::Playing) && h.View().linkLost && c.View().linkLost && c.View().pool == 1);
        h.OnShotFinished(Shot(lvl, 0, 0)); CHECK(h.View().phase == Phase::Lost && h.TakeActions().send.empty());
        h.RequestRematch(); h.HostStart(LevelRef()); CHECK(h.View().phase == Phase::Lost && h.TakeActions().send.empty());
        c.OnShotStarted(); c.OnShotFinished(Shot(Without(lvl, {0, 1}), 2, 2)); CHECK(c.View().phase == Phase::Won);
        Match x, y; ToCoop(x, y, lvl); x.OnDisconnected(); x.OnLevelAborted(); CHECK(x.View().phase == Phase::Disconnected);
    }
    { // not the same level on both PCs
        Match h, c; ToLobby(h, c); h.HostStart(LevelRef(), CoopRules()); Pump(h, c);
        BoardState other = lvl; std::swap(other.pegs[0].type, other.pegs[5].type);
        h.OnLevelLoaded(lvl); c.OnLevelLoaded(other); Pump(h, c);
        CHECK(Both(h, c, Phase::Lobby));
        h.HostStart(LevelRef(), CoopRules()); Pump(h, c); h.OnLevelLoaded(lvl); c.OnLevelLoaded(lvl); Pump(h, c);
        CHECK(Both(h, c, Phase::Playing));
    }
    { // the partner leaves while we are still loading, and then our level fails
        Match h, c; ToLobby(h, c); h.HostStart(LevelRef(), CoopRules()); Pump(h, c);
        c.OnLevelLoaded(lvl); c.OnLevelAborted(); Pump(h, c);
        h.OnLoadFailed("no"); Pump(h, c); CHECK(Both(h, c, Phase::Lobby));
        h.HostStart(LevelRef(), CoopRules()); CHECK(h.View().phase == Phase::Loading);
    }
    { // 1v1 messages mean nothing in co-op, and strange ones do no harm
        for (int t = 0; t <= 16; ++t) {
            Match h, c; ToCoop(h, c, lvl);
            Message m = Msg(static_cast<MsgType>(t)); m.seq = 1; m.count = 3; m.board = MakeLevel(1, 1);
            m.tally = {90000, 90000, 100000, 7};
            c.OnMessage(m); c.OnMessage(m); c.TakeActions();
            CHECK(c.View().phase == Phase::Playing && c.View().incoming == 0);
            CHECK(c.View().mine.pegs.size() == lvl.pegs.size() && c.View().theirs.pegs.size() == lvl.pegs.size());
            c.OnShotStarted(); c.OnShotFinished(Shot(Without(lvl, {0, 1}), 2, 2)); CHECK(c.View().phase == Phase::Won);
        }
    }
    { // 1v1 with attacks off
        Match h, c; ToLobby(h, c); Rules r; r.attacks = false; h.HostStart(LevelRef(), r); Pump(h, c);
        h.OnLevelLoaded(lvl); c.OnLevelLoaded(lvl); Pump(h, c);
        h.OnShotFinished(Shot(lvl, 30, 6)); CHECK(h.View().sentTotal == 0);
        c.OnMessage(Atk(1, 3)); CHECK(c.View().incoming == 0);
        h.OnShotStarted(); h.OnFreeBalls(1); CHECK(CountType(h.TakeActions().send, MsgType::Tally) == 0);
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
                for (auto& s : s_) { const Phase was = s.m.View().phase; s.m.OnDisconnected(); s.m.TakeActions(); CHECK(s.m.View().phase == (Over(was) ? was : Phase::Disconnected)); }
                ++st_.disconnects;
                return;
            }
            for (int i = 0; i < 2; ++i) Step(i);
            if (s_[0].m.View().phase == Phase::Lobby) { // first start, or again after a failed load
                const auto& run = s_[0].m.View().run;
                s_[0].m.HostStart(At(run.planned ? Spot(run.next.level) : R(0, 54), rng_()), InOrder()); Drain(0, false);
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
        if ((m.type == MsgType::Rematch || m.type == MsgType::Next) && R(0, 1)) to.inbox.emplace_back(to.lastDelivery, m); // twice
        if (m.type == MsgType::Rematch) agreed_[from].push_back(m);
        else if (!agreed_[from].empty() && R(0, 9) == 0) to.inbox.emplace_back(to.lastDelivery, agreed_[from][0]);          // or late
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
        CHECK(SameNext(s_[0].m, s_[1].m) && Spot(a.run.level) == Spot(b.run.level));
        if (Spot(a.run.level) == Spot(a.run.first) && a.run.myWins + a.run.theirWins <= 1) wins_[0] = wins_[1] = 0;
        wins_[0] += a.phase == Phase::Won; wins_[1] += b.phase == Phase::Won;
        CHECK(Score(s_[0].m, s_[1].m, wins_[0], wins_[1]));
        CHECK(Spot(a.run.next.level) == (a.run.over ? Spot(a.run.first) : Spot(a.run.level) + 1));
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
    std::vector<Message> old_[2], agreed_[2];
    int wins_[2] = {};
    long now_ = 0;
    int maxDelay_ = 1;
};

// ------------------------------------------------------------- co-op simulation
struct CoopStats {
    long games = 0, won = 0, lost = 0, shots = 0, freeBalls = 0, lastBallTies = 0, freeOnFinal = 0;
    long left = 0, dropped = 0, loadFailed = 0, together = 0, fever = 0;
    int deepest = 0;
};

// Two games, each with its own board and at most one ball in play. A step is a
// frame: the mod reports what the game did, reads the network and changes the
// board; then the player may click.
class CoopSim {
public:
    CoopSim(uint32_t seed, CoopStats& s) : rng_(seed), st_(s) {
        maxDelay_ = R(0, 3) == 0 ? R(100, 900) : R(1, 25);
        skill_ = R(4, 30);
    }

    void Run(int games) {
        s_[0].m.Begin(true, "H"); s_[1].m.Begin(false, "C");
        for (auto& s : s_) s.m.OnConnected();
        Drain(0); Drain(1);
        const long dropAt = R(0, 5) == 0 ? R(0, 8000) : -1;
        for (now_ = 0; now_ < 400000; ++now_) {
            if (now_ == dropAt) Drop();
            for (int i = 0; i < 2; ++i) Step(i);
            if (linked_ && s_[0].m.View().phase == Phase::Lobby) {
                Rules r = CoopRules(R(1, 12)); r.inOrder = true;
                const auto& run = s_[0].m.View().run;
                s_[0].m.HostStart(At(run.planned ? Spot(run.next.level) : R(0, 54)), r); Drain(0);
            }
            const bool quiet = s_[0].inbox.empty() && s_[1].inbox.empty() && !s_[0].flying && !s_[1].flying;
            if (!quiet) continue;
            Agree();
            const Phase a = s_[0].m.View().phase, b = s_[1].m.View().phase;
            if (!linked_) {
                if ((Over(a) || a == Phase::Disconnected) && (Over(b) || b == Phase::Disconnected)) return;
            } else if (Over(a) && Over(b) && s_[0].rematchAt < 0 && s_[1].rematchAt < 0) {
                Judge();
                if (--games == 0) return;
                for (auto& s : s_) if (!s.m.View().run.iAgreed) s.rematchAt = now_ + R(1, 100);
            }
        }
        CHECK(!"co-op game got stuck");
    }

private:
    struct Player {
        Match m;
        BoardState board;
        std::deque<std::pair<long, Message>> inbox;
        std::vector<Message> old;       // totals sent to this player in this game
        std::vector<uint16_t> pendingClear;
        long lastDelivery = 0, loadAt = -1, rematchAt = -1, clickAt = -1;
        bool flying = false, startUnreported = false, feverReported = false, left = false, asked = false;
        long landAt = 0, freeAt = -1, feverAt = -1;
        ShotResult shot;
        int shots = 0, free = 0;        // what really happened
    };

    int R(int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(rng_); }

    void Drop() {
        linked_ = false;
        for (auto& s : s_) {
            const bool playing = s.m.View().phase == Phase::Playing;
            s.inbox.clear();
            s.m.OnDisconnected(); s.m.TakeActions();
            CHECK(s.m.View().phase == (playing ? Phase::Playing : Phase::Disconnected) || Over(s.m.View().phase));
            if (playing) { ++st_.dropped; CHECK(s.m.View().linkLost); }
            else { s.loadAt = -1; s.rematchAt = -1; }
        }
    }

    void Drain(int i) {
        Player& s = s_[i];
        Player& to = s_[1 - i];
        MatchActions a = s.m.TakeActions();
        CHECK(a.convertBlue == 0);
        if (a.loadLevel) {
            CHECK(s.loadAt < 0);
            s.loadAt = now_ + R(1, 300);
            s.flying = s.startUnreported = s.left = s.asked = false;
            s.pendingClear.clear(); s.old.clear();
            s.shots = s.free = 0;
        }
        for (uint16_t id : a.clearPegs) {       // each peg is asked for once
            CHECK(std::find(s.pendingClear.begin(), s.pendingClear.end(), id) == s.pendingClear.end());
            s.pendingClear.push_back(id);
        }
        for (auto& m : a.send) {
            if (!linked_) { CHECK(!"sent after the connection was lost"); continue; }
            to.lastDelivery = std::max(to.lastDelivery, now_ + R(1, maxDelay_));
            to.inbox.emplace_back(to.lastDelivery, m);
        }
        if (s.m.View().phase == Phase::Lobby) s.loadAt = -1;
    }

    void Step(int i) {
        Player& s = s_[i];
        // 1. what the game did since the last frame
        if (s.startUnreported) { s.startUnreported = false; s.m.OnShotStarted(); Drain(i); }
        if (s.flying) {
            if (now_ == s.freeAt) { ++s.free; ++st_.freeBalls; s.m.OnFreeBalls(1); Drain(i); }
            if (now_ == s.feverAt) { ++st_.fever; s.m.OnBoardChanged(s.m.View().mine); s.m.OnBoardCleared(); Drain(i); }
            if (now_ >= s.landAt) {
                s.flying = false;
                s.board = s.shot.after;
                s.m.OnShotFinished(s.shot);
                Drain(i);
            }
        }
        // 2. the network
        while (!s.inbox.empty() && s.inbox.front().first <= now_) {
            const Message m = s.inbox.front().second;
            s.inbox.pop_front();
            const Phase before = s.m.View().phase;
            s.m.OnMessage(m);
            // A result stands until the next start. If we left early, the partner's level may still fail to load.
            const Phase after = s.m.View().phase;
            if (Over(before)) CHECK(after == before || after == Phase::Loading || (s.left && after == Phase::Lobby));
            if (m.type == MsgType::Tally) s.old.push_back(m);
            if (!s.old.empty() && R(0, 3) == 0) s.m.OnMessage(s.old[R(0, static_cast<int>(s.old.size()) - 1)]);
            Drain(i);
        }
        // 3. loading, leaving, rematch
        const Phase p = s.m.View().phase;
        if ((p == Phase::Playing || p == Phase::Loading) && R(0, 40000) == 0) {
            const bool ready = s.loadAt < 0;
            s.m.OnLevelAborted(); Drain(i);
            s.loadAt = -1; s.flying = s.startUnreported = false;
            if (ready) { s.left = true; ++st_.left; }
            if (ready && linked_ && R(0, 1)) { s.asked = true; s.rematchAt = now_ + R(1, 50); }
        }
        if (s.loadAt == now_) {
            s.loadAt = -1;
            if (R(0, 19) == 0) { ++st_.loadFailed; s.m.OnLoadFailed(""); Drain(i); }
            else { s.board = MakeLevel(25, 60); s.m.OnLevelLoaded(s.board); Drain(i); s.clickAt = now_ + R(1, 100); }
        }
        if (s.rematchAt == now_) { s.rematchAt = -1; s.m.RequestRematch(); Drain(i); }
        // 4. the partner's pegs, between shots only
        if (!s.flying && !s.pendingClear.empty() && s.loadAt < 0) {
            for (uint16_t id : s.pendingClear) s.board.pegs[id].cleared = true;
            s.pendingClear.clear();
            s.m.OnBoardChanged(s.board); Drain(i);
        }
        const MatchView& v = s.m.View();
        CHECK(v.pool >= 0);
        // 5. the game: the player clicks, if shooting is not locked
        if (!s.flying && s.loadAt < 0 && v.phase == Phase::Playing && v.pool > 0 && now_ >= s.clickAt) Shoot(s);
    }

    void Shoot(Player& s) {
        s.flying = s.startUnreported = true;
        s.feverAt = s.freeAt = -1;
        ++s.shots; ++st_.shots;
        if (s_[0].flying && s_[1].flying) ++st_.together;
        const int total = s.m.View().rules.balls - s_[0].shots - s_[1].shots + s_[0].free + s_[1].free;
        if (linked_ && !s_[0].left && !s_[1].left && total < 0) {
            ++st_.lastBallTies;
            st_.deepest = std::min(st_.deepest, total);
            // One ball too many at most, unless messages take longer than a whole shot.
            CHECK(total >= -1 || maxDelay_ >= 100);
        }
        const int length = R(100, 700);
        s.landAt = now_ + length;
        s.shot = ShotResult();
        s.shot.after = s.board;
        std::vector<Peg*> live;
        for (Peg& p : s.shot.after.pegs) if (!p.cleared) live.push_back(&p);
        std::shuffle(live.begin(), live.end(), rng_);
        for (int k = 0, n = R(0, skill_); k < n && k < static_cast<int>(live.size()); ++k) {
            live[k]->cleared = true;
            ++s.shot.pegsHit;
            s.shot.after.score += 10;
        }
        const bool cleared = std::none_of(s.shot.after.pegs.begin(), s.shot.after.pegs.end(),
                                          [](const Peg& p) { return p.type == PegType::Orange && !p.cleared; });
        if (cleared && R(0, 3)) s.feverAt = now_ + R(1, length); // told at once, the shot ends later
        if (R(0, 4) == 0) {
            s.freeAt = R(0, 1) ? s.landAt : now_ + R(1, length); // often in the last frame
            if (total <= 0) ++st_.freeOnFinal;
        }
        s.clickAt = s.landAt + R(1, 400);
    }

    // With nothing on the way and no ball in play, both know the same.
    void Agree() {
        if (!linked_ || s_[0].left || s_[1].left) return;
        const MatchView &a = s_[0].m.View(), &b = s_[1].m.View();
        const auto in = [](Phase p) { return p == Phase::Playing || Over(p); };
        if (!in(a.phase) || !in(b.phase) || s_[0].asked || s_[1].asked) return;
        CHECK(a.phase == b.phase);
        CHECK(a.pool == b.pool && a.myShots == b.theirShots && b.myShots == a.theirShots);
        CHECK(a.mine.orangeLeft == b.mine.orangeLeft && a.mine.score == b.theirs.score && b.mine.score == a.theirs.score);
        if (Over(a.phase)) return;              // a ball that lands after the win is not counted
        const int total = a.rules.balls - s_[0].shots - s_[1].shots + s_[0].free + s_[1].free;
        CHECK(a.pool == std::max(0, total));    // no ball lost, none made up
        CHECK(a.myShots == s_[0].shots && b.myShots == s_[1].shots);
    }

    void Judge() {
        ++st_.games;
        const MatchView &a = s_[0].m.View(), &b = s_[1].m.View();
        CHECK(SameNext(s_[0].m, s_[1].m) && Spot(a.run.level) == Spot(b.run.level));
        const bool on = a.phase == Phase::Won || b.phase == Phase::Won;     // the one who stayed may have cleared it
        CHECK(Spot(a.run.next.level) == (!on ? Spot(a.run.level) : a.run.over ? Spot(a.run.first) : Spot(a.run.level) + 1));
        if (s_[0].left || s_[1].left) {
            CHECK((!s_[0].left || a.phase == Phase::Lost) && (!s_[1].left || b.phase == Phase::Lost));
            return;
        }
        CHECK(a.phase == b.phase);
        int orange = 0;
        for (size_t k = 0; k < a.mine.pegs.size(); ++k) {
            const bool gone = s_[0].board.pegs[k].cleared;
            CHECK(gone == s_[1].board.pegs[k].cleared);             // the same board in both games
            CHECK((a.mine.pegs[k].cleared || a.theirs.pegs[k].cleared) == gone);
            CHECK((b.mine.pegs[k].cleared || b.theirs.pegs[k].cleared) == gone);
            if (a.mine.pegs[k].type == PegType::Orange && !gone) ++orange;
        }
        CHECK(a.mine.orangeLeft == orange && b.mine.orangeLeft == orange);
        CHECK(a.phase == (orange == 0 ? Phase::Won : Phase::Lost));
        if (a.phase == Phase::Won) ++st_.won;
        else {
            ++st_.lost;
            CHECK(a.rules.balls - s_[0].shots - s_[1].shots + s_[0].free + s_[1].free <= 0 && a.pool == 0);
        }
    }

    std::mt19937 rng_;
    CoopStats& st_;
    Player s_[2];
    long now_ = 0;
    int maxDelay_ = 1, skill_ = 8;
    bool linked_ = true;
};

int main() {
    TestUnits();
    TestLevels();
    TestCoop();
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
    CoopStats co;
    for (uint32_t seed = 1; seed <= 3000; ++seed) CoopSim(seed, co).Run(3);
    std::printf("co-op: %ld games finished together, %ld won, %ld lost, %ld shots, %ld with both balls in play\n",
                co.games, co.won, co.lost, co.shots, co.together);
    std::printf("  free balls %ld, %ld of them on a final shot, last ball shot by both %ld (deepest debt %d)\n",
                co.freeBalls, co.freeOnFinal, co.lastBallTies, -co.deepest);
    std::printf("  left mid-game %ld, played on after a lost connection %ld, failed loads %ld, clears told mid-shot %ld\n",
                co.left, co.dropped, co.loadFailed, co.fever);
    CHECK(co.won > 0 && co.lost > 0 && co.together > 0 && co.freeOnFinal > 0 && co.lastBallTies > 0);
    CHECK(co.left > 0 && co.dropped > 0 && co.loadFailed > 0 && co.fever > 0);
    std::printf("%s: %d checks, %d failed\n", g_failed ? "FAILED" : "PASSED", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
