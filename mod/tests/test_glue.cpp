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
    f.modeAtStart = f.mode;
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
    if (f.throwOnDraw) throw std::runtime_error("test");
}
Commands TakeCommands() { Commands c = g_cmd; g_cmd = Commands(); return c; }
}}

static Match g_peer;
static std::deque<Message> g_toUs;
static NetState g_state = NetState::Idle;
struct FakeNet : INet {
    bool Host(uint16_t) override { g_state = NetState::Connected; return true; }
    bool Join(const std::string&, uint16_t) override { g_state = NetState::Connected; return true; }
    void Send(const Message& m) override { g_peer.OnMessage(m); }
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
        f.ev.onDraw(nullptr);
        PeerSend();
    }
}
static Phase Us() { return g_app->match.View().phase; }
static Phase Them() { return g_peer.View().phase; }

static void Setup(bool host = true) {
    static bool started = false;
    if (!started) { Start(nullptr); started = true; }
    *g_app = App();
    g_app->uiReady = true;
    const game::Events ev = f.ev;
    f = FakeGame(); f.ev = ev;
    g_cmd = ui::Commands(); g_toUs.clear(); g_peerLoads = true; g_state = NetState::Idle;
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
static bool Normal() { return !f.mode && !f.locked; } // an ordinary game again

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
    CHECK(f.unsafe == 0);

    std::printf("%s: %d checks, %d failed\n", g_failed ? "FAILED" : "PASSED", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
