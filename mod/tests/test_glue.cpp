// Runs main.cpp frame by frame against a fake game, a fake connection and a real
// Match as the opponent. Checks above all that the player is never trapped:
// shooting is unlocked and match mode is off once a match level is gone.
#define NOMINMAX
#include "../src/main.cpp"

#include <algorithm>
#include <deque>
#include <stdexcept>

static int g_checks = 0, g_failed = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

// ------------------------------------------------------------- fake game
struct FakeGame {
    game::Events ev;
    bool inLevel = false, mode = false, locked = false, canModify = true;
    bool startOk = true, loads = true, lateAbort = false, throwOnRead = false;
    int startCalls = 0, leaveCalls = 0, leaveDelay = 0, leaving = 0, converted = 0, shortBy = 0;
    bool inFrame = false, throwOnDraw = false;
    int unsafe = 0; // board opened, closed or changed outside onFrame
    bool modeAtStart = false, modeAtLeave = false;
    bool coop = false, coopAtStart = false, coopWorks = true;
    int freeBalls = 0;
    std::vector<BallAt> balls;  // in play now
    bool paused = false, artLoaded = true;
    int rects = 0;
    struct Dot { int x, y; uint32_t tint; };
    std::vector<Dot> dots;      // what onDraw drew of the partner's ball
    size_t dotsBeforeUi = 0;
    LevelRef level;
    BoardState board;
} f;

static BoardState Board(int orange = 25, int balls = 10) {
    BoardState b;
    for (int i = 0; i < 90; ++i) {
        Peg p; p.id = static_cast<uint16_t>(i); p.type = i < orange ? PegType::Orange : PegType::Blue;
        b.pegs.push_back(p);
    }
    b.orangeLeft = orange; b.ballsLeft = balls;
    return b;
}

namespace pvp { namespace game {
bool Install(const Events& ev, std::string&) { f.ev = ev; return true; }
void Uninstall() {}
bool InLevel() { return f.inLevel; }
bool CanModifyBoard() { return f.canModify; }
bool ReadBoard(BoardState& out) {
    if (f.throwOnRead) throw std::runtime_error("test");
    out = f.board;
    return f.inLevel;
}
int ConvertBlueToOrange(int n, uint32_t) {
    f.unsafe += !f.inFrame;
    n = std::max(0, n - f.shortBy);
    f.converted += n; f.board.orangeLeft += n;
    return n;
}
bool StartLevel(const LevelRef& l) {
    ++f.startCalls; f.unsafe += !f.inFrame;
    f.modeAtStart = f.mode; f.coopAtStart = f.coop;
    if (!f.startOk) return false;
    if (f.inLevel) f.ev.onLevelAborted(); // the old board is closed
    f.level = l; f.inLevel = true; f.canModify = true; f.board = Board();
    if (f.loads) f.ev.onLevelLoaded();
    if (f.lateAbort) f.ev.onLevelAborted(); // or the old board is closed only now
    return true;
}
bool CurrentLevel(LevelRef& out) { out = f.level; return f.inLevel; }
void SetMatchMode(bool on) { f.mode = on; }
void SetInputLocked(bool on) { f.locked = on; }
bool InstallCoop(std::string&) { return f.coopWorks; }
bool InstallMenuButton(std::string&) { return true; }
void SetCoop(bool on) { f.coop = on; f.freeBalls = 0; }
int ClearPegs(const std::vector<uint16_t>& ids) {
    f.unsafe += !f.inFrame || !f.canModify || !f.coop;
    int n = 0;
    for (uint16_t id : ids) {
        Peg& p = f.board.pegs.at(id);
        if (p.cleared) continue;
        p.cleared = true; ++n;
        if (p.type == PegType::Orange) --f.board.orangeLeft;
    }
    return n;
}
bool SetSharedBalls(int balls) {
    f.unsafe += !f.inFrame || !f.coop;
    f.board.ballsLeft = balls;
    return true;
}
int TakeFreeBalls() { return std::exchange(f.freeBalls, 0); }
bool ReadBalls(std::vector<BallAt>& out) {
    f.unsafe += !f.inFrame || !f.coop;
    out = f.balls;
    return true;
}
bool BoardShowing() { return f.inLevel && f.coop && !f.paused; }
void FillRect(void*, int, int, int, int, uint32_t) { ++f.rects; }
bool DrawArt(void*, Art art, int, int x, int y, int w, int h, uint32_t tint) {
    CHECK(art == Art::Ball && w == h);
    f.dots.push_back({x + w / 2, y + h / 2, tint});
    return f.artLoaded;
}
void LeaveLevel() {
    f.unsafe += !f.inFrame;
    ++f.leaveCalls; f.modeAtLeave = f.mode;
    f.ev.onLevelAborted();
    if (!f.leaveDelay) f.inLevel = false;
    else if (!f.leaving) f.leaving = f.leaveDelay;
}
}}

// ------------------------------------------------- fake overlay and connection
static ui::Commands g_cmd;
namespace pvp { namespace ui {
void Init(void*) {}
void Shutdown() {}
void Notice(const std::string&) {}
void Draw(void*, const MatchView&, NetState, const std::string&) {
    f.dotsBeforeUi = f.dots.size();
    if (f.throwOnDraw) throw std::runtime_error("test");
}
Commands TakeCommands() { Commands c = g_cmd; g_cmd = Commands(); return c; }
static std::string g_shownCode;
void SetCode(const std::string& code) { g_shownCode = code; }
}}
static std::string g_generated;
std::string pvp::GenerateJoinCode() { return g_generated; }

static Match g_peer;
static std::deque<Message> g_toUs;
static NetState g_state = NetState::Idle;
static std::string g_netCode;
static bool g_netLocal = false;
static int g_opened = 0;
static std::vector<Flight> g_flights;   // sent by us
struct FakeNet : INet {
    bool SetJoinCode(const std::string& code) override { g_netCode = code; return code != "bad"; }
    void SetLocalOnly(bool on) override { g_netLocal = on; }
    bool Host(uint16_t) override { ++g_opened; g_state = NetState::Connected; return true; }
    bool Join(const std::string&, uint16_t) override { ++g_opened; g_state = NetState::Connected; return true; }
    void Send(const Message& m) override {
        if (m.type == MsgType::Flight) g_flights.push_back(m.flight);
        g_peer.OnMessage(m);
    }
    bool Poll(Message& out) override {
        if (g_toUs.empty()) return false;
        out = g_toUs.front(); g_toUs.pop_front();
        return true;
    }
    NetState State() const override { return g_state; }
    std::string Error() const override { return "test error"; }
    void Close() override { g_state = NetState::Closed; }
};
std::unique_ptr<INet> pvp::CreateNet() { return std::make_unique<FakeNet>(); }

// ------------------------------------------------------------- driving it
static uint32_t g_clock = 0xFFFFF000;   // wraps around during the test
static bool g_peerLoads = true;
static void PeerSend() {
    MatchActions a = g_peer.TakeActions();
    for (auto& m : a.send) g_toUs.push_back(m);
    if (a.loadLevel && g_peerLoads) { g_peer.OnLevelLoaded(Board()); PeerSend(); }
}
static void Frames(int n) {
    for (int i = 0; i < n; ++i) {
        if (f.leaving && --f.leaving == 0) f.inLevel = false;
        f.inFrame = true; f.ev.onFrame(); f.inFrame = false;
        CHECK(f.unsafe == 0);
        f.dots.clear();
        f.ev.onDraw(nullptr);
        CHECK(f.dots.size() == f.dotsBeforeUi || g_app->broken);
        PeerSend();
        g_clock += 10;
    }
}
static Phase Us() { return g_app->match.View().phase; }
static Phase Them() { return g_peer.View().phase; }

static void Setup(bool host = true) {
    static bool started = false;
    if (!started) { Start(nullptr); started = true; g_now = [] { return g_clock; }; }
    *g_app = App();
    g_app->uiReady = g_app->coopReady = true;
    const game::Events ev = f.ev;
    f = FakeGame(); f.ev = ev;
    g_cmd = ui::Commands(); g_toUs.clear(); g_flights.clear(); g_peerLoads = true; g_state = NetState::Idle;
    g_peer = Match();
    g_peer.Begin(!host, "Peer"); g_peer.OnConnected();
    PeerSend();
    if (host) g_cmd.host = true; else g_cmd.join = true;
    Frames(3);
    CHECK(Us() == Phase::Lobby && Them() == Phase::Lobby);
    CHECK(!f.mode && !f.locked);
}
static void Go() {
    g_cmd.start = true;
    Frames(4);
    CHECK(Us() == Phase::Playing && Them() == Phase::Playing);
    CHECK(f.modeAtStart && f.mode && !f.locked && f.leaveCalls == 0);
}
static void Shot(int pegs, int orange) {
    f.ev.onShotStarted();
    f.canModify = false;
    Frames(5);
    ShotResult r; r.pegsHit = pegs; r.orangeHit = orange;
    f.board.orangeLeft -= orange; --f.board.ballsLeft;
    if (f.board.orangeLeft == 0) { f.ev.onBoardCleared(); Frames(1200); } // Extreme Fever
    f.board.score += 1000;                                               // banked at the end
    r.after = f.board;
    f.canModify = f.board.orangeLeft > 0 && f.board.ballsLeft > 0;
    f.ev.onShotFinished(r);
    if (f.board.orangeLeft > 0 && f.board.ballsLeft == 0) f.ev.onOutOfBalls();
    Frames(3);
}
static void PeerShot(int pegs) {
    ShotResult r; r.pegsHit = pegs; r.after = g_peer.View().mine;
    g_peer.OnShotFinished(r); PeerSend(); Frames(1);
}
static bool Normal() { return !f.mode && !f.locked && !f.coop; } // an ordinary game again

// ------------------------------------------------------------- co-op
static const MatchView& View() { return g_app->match.View(); }
static void GoCoop(int balls = kCoopBalls) {
    g_cmd.start = g_cmd.haveRules = true;
    g_cmd.rules.mode = Mode::Coop; g_cmd.rules.balls = static_cast<uint8_t>(balls);
    Frames(4);
    CHECK(Us() == Phase::Playing && Them() == Phase::Playing && f.coopAtStart && f.mode && !f.locked);
    CHECK(f.board.ballsLeft == balls && g_peer.View().pool == balls);
}
static void Launch() { f.ev.onShotStarted(); f.canModify = false; }
static void Land(std::initializer_list<int> pegs) {
    ShotResult r;
    for (int i : pegs) {
        ++r.pegsHit;
        f.board.pegs[i].cleared = true;
        if (f.board.pegs[i].type == PegType::Orange) { ++r.orangeHit; --f.board.orangeLeft; }
    }
    r.after = f.board;
    f.canModify = true;
    f.ev.onShotFinished(r);
}
static void PeerLand(std::initializer_list<int> pegs) {
    ShotResult r; r.after = g_peer.View().mine;
    for (int i : pegs) r.after.pegs[i].cleared = true;
    r.pegsHit = static_cast<int>(pegs.size());
    g_peer.OnShotFinished(r); PeerSend();
}
static std::string Rulebook() {         // everything the rules decided, on both sides
    std::string s;
    for (const MatchView* v : {&View(), &g_peer.View()}) {
        for (int n : {int(v->phase), v->pool, v->myShots, v->theirShots, v->theirLastShot, int(v->theyShooting),
                      v->mine.orangeLeft, v->theirs.orangeLeft, v->mine.score, v->theirs.score})
            s += std::to_string(n) + ' ';
        for (const BoardState* b : {&v->mine, &v->theirs}) for (const Peg& p : b->pegs) s += p.cleared ? 'x' : '.';
    }
    for (const Peg& p : f.board.pegs) s += p.cleared ? 'x' : '.';
    return s + std::to_string(f.board.ballsLeft) + (f.locked ? 'L' : 'u');
}
static Message Fly(uint32_t shot, uint32_t ms, float x, float y) {
    Message m; m.type = MsgType::Flight;
    m.flight = {shot, {{ms, {{1, x, y}}}}};
    return m;
}
static void TestFlight() {
    std::printf("co-op: our balls are sent while they move, and only then\n");
    Setup(); GoCoop(); Frames(50); CHECK(g_flights.empty());
    f.balls = {{9, 1, 2}}; Frames(50); CHECK(g_flights.empty());        // no shot of ours
    f.balls.clear(); Launch(); Frames(10); CHECK(g_flights.empty());    // not out of the cannon yet
    for (int i = 0; i < 100; ++i) {
        f.balls = {{9, 100.f + i, 50.f + i}};
        if (i >= 50) f.balls.push_back({10, 300, 100});                 // multiball
        Frames(1);
    }
    CHECK(g_flights.size() >= 14 && g_flights.size() <= 21);            // in one second
    uint32_t last = 0; bool good = true;
    for (const Flight& t : g_flights) for (const FlightStep& s : t.steps) {
        good &= t.shot == 1 && t.steps.size() <= kMaxFlightSteps && s.ms > last && !s.balls.empty();
        last = s.ms;
    }
    CHECK(good && g_flights.back().steps.back().balls.size() == 2);
    const size_t before = g_flights.size();
    f.balls.clear(); Land({50}); Frames(200);
    CHECK(g_flights.size() == before + 1 && g_flights.back().steps.back().balls.empty());   // "gone", once
    Launch(); f.balls = {{11, 5, 5}}; Frames(20);
    CHECK(g_flights.back().shot == 2);
    f.balls.clear(); Land({}); Frames(3); g_flights.clear();
    Setup(); Go(); f.ev.onShotStarted(); f.balls = {{9, 1, 2}}; Frames(100); CHECK(g_flights.empty());  // 1v1

    std::printf("co-op: the partner's ball is drawn in their color, below the panels, then disappears\n");
    for (int host = 0; host < 2; ++host) {
        Setup(host != 0);
        if (host) GoCoop();
        else { Rules r; r.mode = Mode::Coop; r.balls = 12; g_peer.HostStart(LevelRef(), r); PeerSend(); Frames(5); }
        CHECK(Us() == Phase::Playing && f.dots.empty());
        g_peer.OnShotStarted(); PeerSend();
        for (int i = 0; i < 20; ++i) { g_toUs.push_back(Fly(1, 100 + i * 50, 100.f + i * 10, 200)); Frames(5); }
        CHECK(!f.dots.empty());
        const auto at = f.dots.back();
        CHECK((at.tint & 0xFFFFFF) == ((host ? kPlayer2Color : kPlayer1Color) & 0xFFFFFF) && at.tint >> 24 == 0xFF);
        CHECK(at.y == 240 && at.x > 75 + 240 && at.x < 75 + 290);       // a little behind the newest, at 290
        f.artLoaded = false; f.rects = 0; Frames(1); CHECK(f.rects > 0); f.artLoaded = true;
        f.paused = true; Frames(1); CHECK(f.dots.empty()); f.paused = false;
        Frames(50); CHECK(f.dots.empty());                              // no more news
        g_toUs.push_back(Fly(2, 10, 5, 5)); Frames(20); CHECK(!f.dots.empty());
        g_peer.OnBoardCleared(); PeerSend(); Frames(2);
        CHECK(Us() == Phase::Won && f.dots.empty());                    // the level is over
    }
    Setup(); Go(); g_toUs.push_back(Fly(1, 10, 5, 5)); Frames(20); CHECK(f.dots.empty());   // 1v1

    std::printf("co-op: positions, even wild ones, change nothing in the game\n");
    std::vector<std::string> seen[2];
    for (int noisy = 0; noisy < 2; ++noisy) {
        std::mt19937 rng(5);
        const auto noise = [&] {
            if (!noisy) return;
            for (int i = 0; i < 5; ++i) g_toUs.push_back(Fly(rng() % 9, rng() % 9999, float(rng() % 700), float(rng() % 600)));
            f.balls.assign(rng() % 13, {uint16_t(rng()), float(rng() % 700), float(rng() % 600)});
        };
        const auto step = [&](int n) { while (n-- > 0) { noise(); Frames(1); seen[noisy].push_back(Rulebook()); } };
        Setup(); noise(); GoCoop(4); step(5);
        Launch(); step(3); g_peer.OnShotStarted(); PeerSend(); step(5); PeerLand({0, 1, 40}); step(5);
        f.freeBalls = 1; Land({2, 50}); step(5); Launch(); step(4); Land({3}); step(5);
        g_peer.OnShotStarted(); PeerSend(); step(3); PeerLand({4}); step(5); Launch(); step(2); Land({}); step(9);
        CHECK(Us() == Phase::Lost && Them() == Phase::Lost);
    }
    CHECK(seen[0] == seen[1] && seen[0].size() > 50);
}
static void TestCoop() {
    std::printf("co-op: the counter follows the pool, partner's pegs wait for our ball\n");
    Setup(); GoCoop();
    Launch(); g_peer.OnShotStarted(); PeerSend(); Frames(2);
    CHECK(f.board.ballsLeft == 10 && g_peer.View().pool == 10 && View().myShots == 1 && View().theirShots == 1);
    PeerLand({0, 30}); Frames(3);
    CHECK(!f.board.pegs[0].cleared && View().mine.orangeLeft == 24);    // our ball is still moving
    f.freeBalls = 1; Land({1, 31}); Frames(3);
    CHECK(f.board.pegs[0].cleared && f.board.pegs[30].cleared && f.board.orangeLeft == 23);
    CHECK(f.board.ballsLeft == 11 && g_peer.View().pool == 11 && View().pool == 11);
    CHECK(g_peer.View().theirs.pegs[0].cleared && g_peer.View().theirs.pegs[1].cleared && !f.locked);

    std::printf("co-op: with no ball left shooting is locked, until the partner earns one\n");
    Setup(); GoCoop(2);
    g_peer.OnShotStarted(); PeerSend(); Launch(); Frames(1); Land({}); Frames(5);
    CHECK(f.board.ballsLeft == 0 && f.locked && Us() == Phase::Playing && Them() == Phase::Playing);
    g_peer.OnFreeBalls(1); PeerSend(); Frames(2);
    CHECK(f.board.ballsLeft == 1 && !f.locked);
    PeerLand({}); Launch(); Frames(1); CHECK(f.board.ballsLeft == 0 && Us() == Phase::Playing);
    f.freeBalls = 1; Land({}); Frames(3);       // a free ball with the final shot
    CHECK(f.board.ballsLeft == 1 && !f.locked && Us() == Phase::Playing);
    Launch(); Frames(1); Land({}); Frames(3);
    CHECK(Us() == Phase::Lost && Them() == Phase::Lost && f.locked && f.inLevel && f.leaveCalls == 0);

    std::printf("co-op: a shot fired just before their last message counts\n");
    Setup(); GoCoop(2);
    g_peer.OnShotStarted(); PeerSend(); PeerLand({}); Launch(); Frames(4);
    CHECK(Us() == Phase::Playing && Them() == Phase::Playing && g_peer.View().theyShooting);

    std::printf("co-op: the partner clears the last orange peg while our ball is moving\n");
    Setup(); GoCoop();
    for (int i = 1; i < 25; ++i) { f.board.pegs[i].cleared = true; --f.board.orangeLeft; }
    Launch(); Frames(1); Land({}); Frames(2); g_peer.TakeActions(); Launch(); Frames(1);
    g_peer.OnShotStarted(); PeerSend(); g_peer.OnBoardCleared(); PeerSend(); Frames(3);
    CHECK(Us() == Phase::Won && Them() == Phase::Won && f.locked && !f.board.pegs[0].cleared);
    Land({40}); Frames(500);
    CHECK(Us() == Phase::Won && f.board.orangeLeft == 0 && f.inLevel && f.mode && f.locked && f.leaveCalls == 0);
    g_peer.RequestRematch(); PeerSend(); g_cmd.rematch = true; Frames(6);
    CHECK(Us() == Phase::Playing && f.coopAtStart && View().pool == kCoopBalls && !f.locked);

    std::printf("co-op: the partner is gone, by message or not: finish alone\n");
    for (int how = 0; how < 3; ++how) {
        Setup(); GoCoop(2);
        g_peer.OnShotStarted(); PeerSend(); Frames(2); CHECK(f.board.ballsLeft == 1);
        if (how == 0) { Message bye; bye.type = MsgType::Bye; g_toUs.push_back(bye); }
        if (how == 1) g_state = NetState::Closed;
        if (how == 2) { g_peer.OnLevelAborted(); PeerSend(); }
        Frames(600);
        CHECK(Us() == Phase::Playing && f.inLevel && !f.locked && f.board.ballsLeft == 2 && View().partnerLeft);
        CHECK(View().linkLost == (how != 2));
        Launch(); Frames(2); Land({3}); Frames(2); CHECK(f.board.ballsLeft == 1 && !f.locked);
        Launch(); Frames(2); Land({4}); Frames(2); CHECK(Us() == Phase::Lost && f.locked && f.inLevel);
        g_cmd.leave = true; Frames(5); CHECK(!f.inLevel && Normal() && Us() == Phase::Offline);
    }
    std::printf("co-op: leaving the level\n");
    Setup(); GoCoop(); f.inLevel = false; f.ev.onLevelAborted(); Frames(3);
    CHECK(Us() == Phase::Lost && Them() == Phase::Playing && g_peer.View().partnerLeft && Normal());
    Setup(); GoCoop(); g_state = NetState::Closed; Frames(5); f.inLevel = false; f.ev.onLevelAborted(); Frames(500);
    CHECK(Us() == Phase::Offline && Normal());

    std::printf("co-op does not work in this game: back to the lobby, 1v1 still works\n");
    Setup(); g_app->coopReady = false; g_cmd.start = g_cmd.haveRules = true; g_cmd.rules.mode = Mode::Coop; Frames(6);
    CHECK(Us() == Phase::Lobby && Them() == Phase::Lobby && Normal() && f.startCalls == 0);
    Go(); CHECK(!f.coopAtStart);
}

int main() {
    std::printf("shooting is locked until both are ready\n");
    Setup(); g_peerLoads = false;
    g_cmd.start = true; Frames(50);
    CHECK(Us() == Phase::Loading && f.inLevel && f.mode && f.locked);
    g_peer.OnLevelLoaded(Board()); PeerSend(); Frames(2);
    CHECK(Us() == Phase::Playing && !f.locked);

    std::printf("attacks land between shots, and the real board is reported\n");
    PeerShot(20); CHECK(g_app->match.View().incoming == 3 && f.converted == 0);
    f.shortBy = 1; Shot(3, 1);
    CHECK(f.converted == 2 && f.board.orangeLeft == 26);
    CHECK(g_app->match.View().mine.orangeLeft == 26 && g_peer.View().theirs.orangeLeft == 26);
    f.shortBy = 0;

    std::printf("the round ends as the last orange peg is hit, not when the shot ends\n");
    f.ev.onShotStarted(); f.canModify = false; f.board.orangeLeft = 0; f.board.score = 5000;
    f.ev.onBoardCleared(); Frames(3);
    CHECK(Us() == Phase::Won && Them() == Phase::Lost && g_peer.View().theirs.score == 5000);
    ShotResult late; late.pegsHit = 40; late.after = f.board; late.after.score = 99000;
    f.ev.onShotFinished(late);

    std::printf("the level is held, locked, and a rematch works from there\n");
    Frames(3000);
    CHECK(Us() == Phase::Won && Them() == Phase::Lost && f.inLevel && f.mode && f.locked && f.leaveCalls == 0);
    CHECK(g_peer.View().theirs.score == 5000);
    g_peerLoads = f.lateAbort = true;
    g_peer.RequestRematch(); PeerSend(); g_cmd.rematch = true; Frames(6);
    CHECK(Us() == Phase::Playing && Them() == Phase::Playing && f.startCalls == 2 && f.mode && !f.locked);

    std::printf("Leave closes the level, then match mode\n");
    g_cmd.leave = true; f.leaveDelay = 250; Frames(150);
    CHECK(f.leaveCalls == 2 && f.modeAtLeave && f.mode); // slow: asked again, still protected
    Frames(400);
    CHECK(!f.inLevel && Normal() && Us() == Phase::Offline && Them() == Phase::Disconnected);

    std::printf("Leave on the result screen\n");
    Setup(); Go(); Shot(25, 25); CHECK(Us() == Phase::Won);
    g_cmd.leave = true; Frames(5); CHECK(!f.inLevel && Normal());

    std::printf("connection lost: message first, then back to the menu\n");
    Setup(); Go(); g_state = NetState::Closed; Frames(100);
    CHECK(Us() == Phase::Disconnected && f.inLevel && f.locked);
    Frames(400); CHECK(!f.inLevel && Normal() && Us() == Phase::Offline);

    std::printf("connection lost in the lobby and while loading\n");
    Setup(); g_state = NetState::Closed; Frames(500); CHECK(Normal() && Us() == Phase::Offline && f.leaveCalls == 0);
    Setup(); f.loads = false; g_cmd.start = true; Frames(5); g_state = NetState::Closed; Frames(2600);
    CHECK(!f.inLevel && Normal());

    std::printf("the player leaves for the menu: forfeit\n");
    Setup(); Go(); f.inLevel = false; f.ev.onLevelAborted(); Frames(3);
    CHECK(Us() == Phase::Lost && Them() == Phase::Won && Normal() && f.leaveCalls == 0);
    Setup(); Go(); f.inLevel = false; Frames(3); // even without the event
    CHECK(Us() == Phase::Lost && Them() == Phase::Won && Normal());

    std::printf("the player restarts the level: forfeit\n");
    Setup(); Go(); f.board = Board(); f.ev.onLevelLoaded(); Frames(3);
    CHECK(Us() == Phase::Lost && Them() == Phase::Won && f.mode && f.locked);
    g_cmd.leave = true; Frames(5); CHECK(!f.inLevel && Normal());

    std::printf("leaving after the last ball is not a forfeit\n");
    Setup(); Go(); f.board.ballsLeft = 1; Shot(2, 1); f.inLevel = false; f.ev.onLevelAborted(); Frames(3);
    CHECK(Us() == Phase::Playing && Normal());
    g_peer.OnBoardCleared(); PeerSend(); Frames(3); CHECK(Us() == Phase::Lost);

    std::printf("our level does not open, or never gets ready\n");
    Setup(); f.startOk = false; g_cmd.start = true; Frames(700);
    CHECK(Us() == Phase::Lobby && Them() == Phase::Lobby && Normal() && f.leaveCalls == 0);
    f.startOk = true; Go();
    Setup(); f.inLevel = true; f.startOk = false; g_cmd.start = true; Frames(700); // the player's own level is open
    CHECK(f.inLevel && Normal() && f.leaveCalls == 0);
    Setup(); f.loads = false; g_cmd.start = true; Frames(2100);
    CHECK(Us() == Phase::Lobby && Them() == Phase::Lobby && !f.inLevel && Normal());

    std::printf("the opponent's level does not open\n");
    Setup(false); g_peerLoads = false;
    g_peer.HostStart(LevelRef()); PeerSend(); Frames(5); CHECK(f.inLevel && f.locked);
    g_peer.OnLoadFailed(""); PeerSend(); Frames(5);
    CHECK(Us() == Phase::Lobby && Them() == Phase::Lobby && !f.inLevel && Normal());

    std::printf("ordinary single player is left alone\n");
    Setup(); g_cmd.leave = true; Frames(3); f.inLevel = true;
    f.ev.onLevelLoaded(); f.ev.onShotStarted(); f.ev.onLevelAborted(); Frames(500);
    CHECK(f.inLevel && Normal() && f.leaveCalls == 0 && f.startCalls == 0);

    std::printf("an error in the mod releases the player\n");
    Setup(); Go(); f.leaveDelay = 20; f.throwOnRead = true; PeerShot(20); Shot(3, 1);
    CHECK(g_app->broken && !f.locked && f.leaveCalls == 1 && f.mode);
    Frames(30); CHECK(!f.inLevel && Normal() && f.leaveCalls == 1);

    std::printf("an error while drawing or in a game event: the level closes in the next frame\n");
    for (int where = 0; where < 3; ++where) {
        Setup(); Go(); f.leaveDelay = 300;
        if (where == 2) { Shot(25, 25); CHECK(f.locked); } // held on the result screen
        if (where == 1) Guard("event", [] { throw std::runtime_error("test"); });
        else { f.throwOnDraw = true; f.ev.onDraw(nullptr); }
        CHECK(g_app->broken && f.leaveCalls == 0 && f.inLevel && f.mode && !f.locked);
        Frames(1); CHECK(f.leaveCalls == 1 && f.modeAtLeave && f.mode && !f.locked);
        Frames(400); CHECK(f.leaveCalls == 1 && !f.inLevel && Normal());
    }
    std::printf("join codes reach the connection, and a bad one never opens a match\n");
    for (int join = 0; join < 2; ++join) {
        Setup(); g_cmd.leave = true; Frames(2);
        g_opened = 0;
        (join ? g_cmd.join : g_cmd.host) = true; g_cmd.localOnly = true; g_cmd.code = "K7PM4"; Frames(1);
        CHECK(g_opened == 1 && g_netCode == "K7PM4" && g_netLocal == !join);
        g_cmd.leave = true; Frames(2);
        (join ? g_cmd.join : g_cmd.host) = true; g_cmd.code = "bad"; Frames(3);
        CHECK(g_opened == 1 && !g_app->net && !g_app->connected && Us() == Phase::Offline);
        (join ? g_cmd.join : g_cmd.host) = true; Frames(1);
        CHECK(g_opened == 2 && g_netCode.empty() && !g_netLocal);
    }
    g_generated = "ACDEF"; g_cmd.newCode = true; Frames(1); CHECK(ui::g_shownCode == g_generated);
    g_generated.clear(); g_cmd.newCode = true; Frames(1); CHECK(ui::g_shownCode == "ACDEF");

    TestCoop();
    TestFlight();
    CHECK(f.unsafe == 0);

    std::printf("%s: %d checks, %d failed\n", g_failed ? "FAILED" : "PASSED", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
