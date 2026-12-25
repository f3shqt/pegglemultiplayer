// Entry point: connects the network, match rules, game hooks and overlay.
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <exception>
#include <memory>
#include <random>
#include <share.h>
#include <string>
#include <utility>
#include <vector>

#include "partner_ball.h"
#include "pvp.h"

namespace {

using namespace pvp;

// Counted in frames, at 100 per second.
constexpr int kLoadRetryFrames = 600;   // how long to keep trying to open a level
constexpr int kLoadWaitFrames = 2000;   // how long an opened level may take to be ready
constexpr int kGoodbyeFrames = 400;     // how long "opponent disconnected" stays up
constexpr int kLeaveRetryFrames = 100;
// Co-op: how often a ball position is noted, and how many go into one message.
constexpr uint32_t kFlightStepMs = 16;
constexpr size_t kFlightStepsPerMessage = 3;

HMODULE g_self = nullptr;
FILE* g_log = nullptr;

// Never log names, addresses or network error text: they can identify players.
void Log(const char* format, ...) {
    if (!g_log) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(g_log, "%02u:%02u:%02u ", t.wHour, t.wMinute, t.wSecond);
    va_list args;
    va_start(args, format);
    vfprintf(g_log, format, args);
    va_end(args);
    fputc('\n', g_log);
    fflush(g_log);
}

void OpenLog() {
    std::vector<wchar_t> buf(32768);
    const DWORD n = GetModuleFileNameW(g_self, buf.data(), static_cast<DWORD>(buf.size()));
    std::wstring path(buf.data(), n);
    path = path.substr(0, path.find_last_of(L"\\/") + 1) + L"PegglePvP.log";
    g_log = _wfsopen(path.c_str(), L"w", _SH_DENYNO);
}

uint32_t Now() {                        // milliseconds, finer than GetTickCount
    using namespace std::chrono;
    return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}
uint32_t (*g_now)() = Now;              // replaced by the test

uint32_t RandomSeed() {
    std::random_device rd;
    return rd();
}

struct GameEvent {
    enum Kind { LevelLoaded, LevelAborted, ShotStarted, ShotFinished, BoardCleared, OutOfBalls } kind;
    ShotResult shot;
};

// Main thread only. Leaked on purpose: destroying it while the process exits
// would touch threads that Windows has already ended.
struct App {
    std::unique_ptr<INet> net;
    Match match;
    NetState netState = NetState::Idle;
    bool connected = false;
    bool uiReady = false;
    bool broken = false;
    bool brokenLeave = false;   // the match level was closed after an error
    unsigned frame = 0;

    std::vector<GameEvent> events;
    bool wantLevel = false;     // StartLevel has not succeeded yet
    bool awaitLoad = false;     // StartLevel succeeded, waiting for the pegs
    int loadTries = 0;
    int loadWait = 0;
    LevelRef level;
    bool coopReady = false;     // the game side of co-op could be installed

    // Match mode protects the player's save, so it stays on for as long as a
    // match level is open, whatever happens to the connection.
    bool matchMode = false;
    bool matchLevel = false;    // a level opened by us is (or is about to be) on screen
    bool inOwnCall = false;     // inside StartLevel/LeaveLevel: not the player leaving
    bool shotInPlay = false;
    bool leaving = false;
    int leaveWait = 0;
    int goodbye = 0;
    int pendingConvert = 0;     // attack pegs waiting for a safe moment
    std::vector<uint16_t> pendingClear; // co-op: the partner's pegs, waiting for the same

    // Co-op, only for drawing: our moving balls on their way out, and the partner's.
    Flight flight;
    uint32_t shotAt = 0, lastStep = 0;
    bool ballsOut = false;              // the partner has been shown a ball in this shot
    PartnerBall partner;
};
App* g_app = nullptr;

bool Coop() { return g_app->match.View().rules.mode == Mode::Coop; }

void Notice(const std::string& text) { ui::Notice(text); }

// awaitLoad is kept: a level that is still opening must be seen through, so that
// HandleRound can close it again.
void ResetRound() {
    App& a = *g_app;
    a.wantLevel = false;
    a.loadTries = 0;
    a.pendingConvert = 0;
    a.pendingClear.clear();
    a.flight = Flight();
    a.ballsOut = false;
    a.partner.Clear();
}

void SetMatchMode(bool on) {
    App& a = *g_app;
    if (a.matchMode == on) return;
    a.matchMode = on;
    game::SetMatchMode(on);
    if (!on) game::SetCoop(false);
    Log("match mode %s", on ? "on" : "off");
}

// Carries out what Match asked for. Match itself sends our board after the
// level loads, after each shot and after an attack lands.
void Apply() {
    App& a = *g_app;
    MatchActions act = a.match.TakeActions();
    if (act.loadLevel) {
        ResetRound();
        a.awaitLoad = a.leaving = a.shotInPlay = false;
        a.level = act.level;
        a.wantLevel = true;
        Log("loading level %d-%d, %s", act.level.stage + 1, act.level.level + 1,
            act.rules.mode == Mode::Coop ? "co-op" : "1v1");
    }
    for (const Message& m : act.send)
        if (a.net && a.connected) a.net->Send(m);
    if (act.convertBlue > 0) a.pendingConvert += act.convertBlue;
    a.pendingClear.insert(a.pendingClear.end(), act.clearPegs.begin(), act.clearPegs.end());
    for (const std::string& n : act.notices) Notice(n);
}

void Leave() {
    App& a = *g_app;
    if (a.net) {
        if (a.connected) {
            Message bye;
            bye.type = MsgType::Bye;
            a.net->Send(bye);
        }
        a.net->Close();
        a.net.reset();
    }
    a.connected = false;
    a.netState = NetState::Idle;
    a.match = Match();
    ResetRound();
}

void Open(bool host, const ui::Commands& c) {
    App& a = *g_app;
    Leave();
    a.net = CreateNet();
    if (a.net) {
        a.net->SetLocalOnly(host && c.localOnly);
        // Never go on without the code: that would open the match to anyone.
        if (!a.net->SetJoinCode(c.code)) {
            Notice("That join code isn't complete.");
            Leave();
            return;
        }
    }
    std::string name = c.name.empty() ? std::string("Player") : c.name;
    if (name.size() > 24) name.resize(24);
    a.match.Begin(host, name);
    const bool ok = a.net && (host ? a.net->Host(c.port) : a.net->Join(c.address, c.port));
    Log("%s: %s", host ? "host" : "join", ok ? "started" : "failed");
    if (!ok) {
        const std::string why = a.net ? a.net->Error() : std::string();
        Notice(why.empty() ? "Could not open a connection." : why);
        Leave();
        return;
    }
    Apply();
}

void StartMatch(const Rules& rules) {
    App& a = *g_app;
    if (!a.connected) { Notice("Connect to another player first."); return; }
    if (!a.match.View().isHost) { Notice("Only the host can start the match."); return; }
    LevelRef level;
    if (!game::InLevel() || !game::CurrentLevel(level)) {
        level = LevelRef();
        Notice("Starting level 1-1. Open another level first to play that one.");
    }
    level.seed = RandomSeed();
    a.match.HostStart(level, rules);
    Apply();
}

void HandleCommands() {
    const ui::Commands c = ui::TakeCommands();
    if (c.newCode) {                    // never logged
        const std::string code = GenerateJoinCode();
        if (code.empty()) Notice("Could not make a join code. Try again.");
        else ui::SetCode(code);
    }
    if (c.leave) { Leave(); Log("left"); }
    if (c.host) Open(true, c);
    else if (c.join) Open(false, c);
    if (c.start) StartMatch(c.haveRules ? c.rules : Rules());
    if (c.rematch && g_app->connected) {
        g_app->match.RequestRematch();
        Apply();
    }
}

void HandleNetwork() {
    App& a = *g_app;
    if (!a.net) return;
    const NetState now = a.net->State();
    if (now == NetState::Connected && !a.connected) {
        a.connected = true;
        a.match.OnConnected();
        Apply();
    }
    // Read everything that arrived, even if the connection has just closed.
    Message m;
    for (int i = 0; i < 64 && a.net->Poll(m); ++i) {
        if (m.type == MsgType::Flight) {
            if (Coop() && a.match.View().phase == Phase::Playing) a.partner.Add(m.flight, g_now());
        } else {
            a.match.OnMessage(m);
            Apply();
        }
        m = Message();
    }
    // The other player left, or has another version: hang up, but keep the
    // match so the overlay can still show what happened.
    if (a.connected && a.match.View().phase == Phase::Disconnected) {
        Log("match ended by a message");
        a.net->Close();
        a.net.reset();
        a.connected = false;
        a.netState = NetState::Idle;
        ResetRound();
        return;
    }
    // The same in co-op, but there the player finishes the level alone.
    if (a.connected && a.match.View().linkLost) {
        Log("the partner left, playing on alone");
        a.net->Close();
        a.net.reset();
        a.connected = false;
        a.netState = NetState::Idle;
        return;
    }
    if (now == a.netState) return;
    a.netState = now;
    Log("network state %d", static_cast<int>(now));
    if (now != NetState::Failed && now != NetState::Closed) return;
    if (a.connected) {
        a.connected = false;
        a.match.OnDisconnected();
        if (a.match.View().linkLost) Log("connection lost, playing on alone");
        else ResetRound();
        Apply();
    } else {
        const std::string why = a.net->Error();
        Notice(why.empty() ? "Could not connect." : why);
        a.match = Match();
    }
}

void HandleLevelLoaded() {
    App& a = *g_app;
    BoardState board;
    a.shotInPlay = false;
    if (a.wantLevel) return;            // left over from a cancelled start
    if (!a.awaitLoad) {
        // A second load without us asking is a restart. Match ignores it
        // unless a match is being played.
        Log("level loaded again by the player");
        a.match.OnLevelAborted();
        Apply();
        return;
    }
    LevelRef now;
    if (game::CurrentLevel(now) && (now.stage != a.level.stage || now.level != a.level.level)) {
        Log("ignored a different level");
        return;
    }
    if (!game::ReadBoard(board)) {
        Log("could not read the board after loading");
        a.awaitLoad = false;
        a.match.OnLoadFailed("The mod could not read this level. Try another one.");
        Apply();
        return;
    }
    a.awaitLoad = false;
    Log("level ready: %d pegs, %d orange", static_cast<int>(board.pegs.size()), board.orangeLeft);
    a.match.OnLevelLoaded(board);
    Apply();
}

void HandleGameEvent(const GameEvent& e) {
    App& a = *g_app;
    if (e.kind == GameEvent::LevelLoaded) { HandleLevelLoaded(); return; }
    if (a.wantLevel || a.awaitLoad) return; // left over from the previous level
    // Match ignores anything that does not belong to the current game.
    switch (e.kind) {
    case GameEvent::LevelAborted:
        Log("the player left or restarted the level");
        a.match.OnLevelAborted();
        break;
    case GameEvent::ShotStarted:
        a.shotInPlay = true;
        a.match.OnShotStarted();
        a.flight = Flight();
        a.flight.shot = static_cast<uint32_t>(a.match.View().myShots);
        a.shotAt = g_now();
        a.lastStep = 0;
        a.ballsOut = false;
        break;
    case GameEvent::ShotFinished: a.shotInPlay = false; a.match.OnShotFinished(e.shot); break;
    case GameEvent::BoardCleared: {     // last orange peg hit; the shot is still running
        BoardState now;                 // its score breaks the tie if both clear at once
        if (game::ReadBoard(now)) a.match.OnBoardChanged(now);
        a.match.OnBoardCleared();
        break;
    }
    case GameEvent::OutOfBalls: a.match.OnOutOfBalls(); break;
    default: break;
    }
    Apply();
}

void HandleGameEvents() {
    App& a = *g_app;
    // Queued, because they can fire inside StartLevel.
    std::vector<GameEvent> events;
    events.swap(a.events);
    // Free balls first: a shot must not count as finished before its free balls do.
    if (const int free = game::TakeFreeBalls()) {
        a.match.OnFreeBalls(free);
        Apply();
    }
    for (const GameEvent& e : events) HandleGameEvent(e);
}

void HandleLevelStart() {
    App& a = *g_app;
    if (a.awaitLoad && ++a.loadWait > kLoadWaitFrames) {
        Log("the level never became ready");
        a.awaitLoad = false;
        a.match.OnLoadFailed("The level took too long to load.");
        Apply();
    }
    if (a.match.View().phase != Phase::Loading) a.wantLevel = false; // cancelled by the other side
    if (!a.wantLevel) return;
    if (Coop() && !a.coopReady) {
        a.wantLevel = false;
        a.match.OnLoadFailed("Co-op does not work with this copy of Peggle.");
        Apply();
        return;
    }
    SetMatchMode(true);
    game::SetCoop(Coop());
    a.awaitLoad = true;                 // StartLevel may report the load at once
    a.loadWait = 0;
    a.inOwnCall = true;
    const bool opened = game::StartLevel(a.level);
    a.inOwnCall = false;
    if (opened) {
        a.wantLevel = false;
        a.matchLevel = true;
        return;
    }
    a.awaitLoad = false;
    if (++a.loadTries < kLoadRetryFrames) return;
    Log("could not open the level");
    a.wantLevel = false;
    a.match.OnLoadFailed("Peggle could not open that level. Try another one.");
    Apply();
}

// Keeps match mode, the shooting lock and the match level in step with the
// match, and makes sure the player always gets back to a normal game.
void HandleRound() {
    App& a = *g_app;
    const Phase phase = a.match.View().phase;

    const bool noBalls = Coop() && a.match.View().pool <= 0;

    a.goodbye = phase == Phase::Disconnected ? a.goodbye + 1 : 0;
    const bool goodbyeOver = a.goodbye > kGoodbyeFrames;

    if (a.matchMode) {
        // Shooting only while the match runs: not before both are ready, not after the end.
        // In co-op also not while the team has no balls; the partner may still earn one.
        game::SetInputLocked(phase != Phase::Playing || noBalls);

        if (!a.wantLevel && !a.awaitLoad) {
            const bool over = phase == Phase::Won || phase == Phase::Lost || phase == Phase::Draw;
            const bool stay = phase == Phase::Playing || phase == Phase::Loading || over ||
                              (phase == Phase::Disconnected && !goodbyeOver);
            if (!a.matchLevel || !game::InLevel()) { // gone, or it never opened
                if (a.matchLevel) {     // counts as leaving if a match is still on
                    a.match.OnLevelAborted();
                    Apply();
                }
                a.matchLevel = a.leaving = a.shotInPlay = false;
                game::SetInputLocked(false);
                SetMatchMode(false);
            } else if (!stay && (!a.leaving || ++a.leaveWait > kLeaveRetryFrames)) {
                Log("closing the match level");
                a.leaving = true;
                a.leaveWait = 0;
                a.inOwnCall = true;
                game::LeaveLevel();
                a.inOwnCall = false;
            }
        }
    }
    if (goodbyeOver && !a.matchMode) a.match = Match(); // take the banner down
}

void HandleAttacks() {
    App& a = *g_app;
    if (a.pendingConvert <= 0) return;
    if (a.match.View().phase != Phase::Playing) { a.pendingConvert = 0; return; }
    if (a.shotInPlay || !game::CanModifyBoard()) return;
    const int wanted = std::exchange(a.pendingConvert, 0);
    const int changed = game::ConvertBlueToOrange(wanted, RandomSeed());
    Log("attack: %d of %d pegs changed", changed, wanted);
    BoardState board;                   // the real result, also shown to the opponent
    if (game::ReadBoard(board)) {
        a.match.OnBoardChanged(board);
        Apply();
    }
}

// Co-op: takes the partner's pegs off our board and shows the shared balls.
void HandleCoop() {
    App& a = *g_app;
    if (!Coop() || !a.matchLevel || a.wantLevel || a.awaitLoad || !game::InLevel()) return;
    if (!a.pendingClear.empty() && !a.shotInPlay && game::CanModifyBoard()) {
        const std::vector<uint16_t> ids = std::exchange(a.pendingClear, {});
        const int cleared = game::ClearPegs(ids);
        Log("partner cleared %d pegs, %d of them new here", static_cast<int>(ids.size()), cleared);
        BoardState board;
        if (game::ReadBoard(board)) {
            a.match.OnBoardChanged(board);
            Apply();
        }
    }
    if (a.match.View().phase == Phase::Playing) game::SetSharedBalls(a.match.View().pool);
}

// Co-op: shows the partner our moving balls. The last message of a shot has no balls,
// so that they disappear at once on the other side.
void SendBalls() {
    App& a = *g_app;
    if (!Coop() || !a.net || !a.connected) return;
    const bool flying = a.shotInPlay && a.matchLevel && a.match.View().phase == Phase::Playing;
    if (!flying && !a.ballsOut) return;
    FlightStep step;
    step.ms = std::max(g_now() - a.shotAt, a.lastStep + 1);
    if (flying && step.ms - a.lastStep < kFlightStepMs) return;
    if (flying) game::ReadBalls(step.balls);
    if (step.balls.empty() && !a.ballsOut) return;      // not fired yet, or already told
    a.ballsOut = !step.balls.empty();
    a.lastStep = step.ms;
    a.flight.steps.push_back(std::move(step));
    if (a.ballsOut && a.flight.steps.size() < kFlightStepsPerMessage) return;
    Message m;
    m.type = MsgType::Flight;
    m.flight = a.flight;
    a.flight.steps.clear();
    a.net->Send(m);
}

// The partner's balls, in their color, with a soft edge and a short trail.
void DrawPartnerBalls(void* graphics) {
    App& a = *g_app;
    const MatchView& v = a.match.View();
    if (!Coop() || v.phase != Phase::Playing || !a.matchLevel || !game::BoardShowing()) return;
    const uint32_t color = (v.isHost ? kPlayer2Color : kPlayer1Color) & 0xFFFFFF;
    const auto dot = [&](PartnerBall::Point p, int size, uint32_t alpha) {
        if (!(p.x >= 0 && p.x <= kBoardWidth && p.y >= 0 && p.y <= kBoardHeight)) return;
        const int x = kBoardLeft + static_cast<int>(p.x + 0.5f) - size / 2;
        const int y = kBoardTop + static_cast<int>(p.y + 0.5f) - size / 2;
        if (game::DrawArt(graphics, game::Art::Ball, 0, x, y, size, size, alpha << 24 | color)) return;
        const int cut = size / 4;               // no picture: a rough circle
        game::FillRect(graphics, x + cut, y, size - 2 * cut, size, alpha << 24 | color);
        game::FillRect(graphics, x, y + cut, cut, size - 2 * cut, alpha << 24 | color);
        game::FillRect(graphics, x + size - cut, y + cut, cut, size - 2 * cut, alpha << 24 | color);
    };
    for (const PartnerBall::Ball& b : a.partner.At(g_now())) {
        for (size_t i = b.trail.size(); i-- > 1;)
            dot(b.trail[i], 13 - static_cast<int>(i), static_cast<uint32_t>(0x70 - 0x10 * i));
        dot(b.trail[0], 22, 0x50);
        dot(b.trail[0], 14, 0xFF);
    }
}

HWND FindGameWindow() {
    HWND found = nullptr;
    EnumWindows([](HWND w, LPARAM out) -> BOOL {
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        wchar_t title[64] = L"";
        if (pid != GetCurrentProcessId() || !IsWindowVisible(w)) return TRUE;
        GetWindowTextW(w, title, 64);
        if (wcsncmp(title, L"Peggle", 6) != 0) return TRUE;
        *reinterpret_cast<HWND*>(out) = w;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&found));
    return found;
}

// An error in the mod must never take the game down with it. This can run inside
// drawing or inside the board's own code, so it only unlocks shooting. OnFrame
// closes the level: nowhere else is it safe to remove the board.
template <class F> void Guard(const char* where, F&& f) {
    if (!g_app || g_app->broken) return;
    try {
        f();
    } catch (const std::exception&) {
        g_app->broken = true;
    } catch (...) {
        g_app->broken = true;
    }
    if (g_app->broken) {
        Log("error in %s: the mod is off until Peggle restarts", where);
        try { if (g_app->matchMode) game::SetInputLocked(false); } catch (...) {}
        try { if (g_app->net) g_app->net->Close(); } catch (...) {}
    }
}

void OnFrame() {
    if (g_app && g_app->broken) {
        App& a = *g_app;
        if (!a.matchMode) return;
        try {
            game::SetInputLocked(false); // the frame that failed may have locked it again
            if (!a.brokenLeave) {        // once: do not trap the player in a held level
                a.brokenLeave = true;
                if ((a.matchLevel || a.awaitLoad) && game::InLevel()) game::LeaveLevel();
            }
            // Saving stays off until the match level is closed, then goes back on.
            if (!game::InLevel()) SetMatchMode(false);
        } catch (...) {}
        return;
    }
    Guard("frame", [] {
        App& a = *g_app;
        if (!a.uiReady && a.frame++ % 30 == 0) {
            if (HWND w = FindGameWindow()) {
                ui::Init(w);
                a.uiReady = true;
                Notice("1v1 mod loaded. Press F8 for the menu.");
            }
        }
        if (!a.uiReady) return;
        // Co-op: tell the partner about a new shot before answering their messages.
        // Otherwise the answer could say that no ball is in play here when one is.
        if (Coop()) HandleGameEvents();
        HandleNetwork();
        HandleCommands();
        HandleGameEvents();
        HandleLevelStart();
        HandleAttacks();
        HandleCoop();
        SendBalls();
        HandleRound();
    });
}

void Queue(GameEvent::Kind kind, const ShotResult* shot = nullptr) {
    Guard("event", [&] {
        // Normal single player: stay out of the way.
        if (!g_app->net && !g_app->matchMode) return;
        // Opening a level closes the previous one; that is not the player leaving.
        if (kind == GameEvent::LevelAborted && g_app->inOwnCall) return;
        GameEvent e{kind, {}};
        if (shot) e.shot = *shot;
        g_app->events.push_back(std::move(e));
    });
}

void OnDraw(void* graphics) {
    Guard("draw", [&] {
        App& a = *g_app;
        if (!a.uiReady) return;
        const NetState state = a.net ? a.net->State() : NetState::Idle;
        DrawPartnerBalls(graphics);     // first, so that menus and panels cover it
        ui::Draw(graphics, a.match.View(), state, a.net ? a.net->Error() : std::string());
    });
}

void Report(bool ok) {
    const std::wstring name = L"Local\\PegglePvP-" + std::to_wstring(GetCurrentProcessId()) +
                              (ok ? L"-ready" : L"-failed");
    if (HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, name.c_str())) {
        SetEvent(e);
        CloseHandle(e);
    }
}

DWORD WINAPI Start(void*) {
    bool ok = false;
    try {
        OpenLog();
        Log("Peggle 1v1 mod, protocol %u", static_cast<unsigned>(kProtocolVersion));
        // Stay loaded for good: the hooks point into this DLL.
        HMODULE pinned = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                           reinterpret_cast<LPCWSTR>(&Start), &pinned);
        g_app = new App;

        game::Events ev;
        ev.onFrame = OnFrame;
        ev.onLevelLoaded = [] { Queue(GameEvent::LevelLoaded); };
        ev.onLevelAborted = [] { Queue(GameEvent::LevelAborted); };
        ev.onShotStarted = [] { Queue(GameEvent::ShotStarted); };
        ev.onShotFinished = [](const ShotResult& r) { Queue(GameEvent::ShotFinished, &r); };
        ev.onBoardCleared = [] { Queue(GameEvent::BoardCleared); };
        ev.onOutOfBalls = [] { Queue(GameEvent::OutOfBalls); };
        ev.onDraw = OnDraw;
        std::string error;
        ok = game::Install(ev, error);
        if (ok) Log("hooks installed");
        else Log("not started: %s", error.c_str());
        if (ok) {
            g_app->coopReady = game::InstallCoop(error);
            if (!g_app->coopReady) Log("no co-op: %s", error.c_str());
            if (!game::InstallMenuButton(error)) Log("no main menu button: %s", error.c_str());
        }
    } catch (...) {
        ok = false;
        Log("not started: unexpected error");
    }
    Report(ok);
    return 0;
}

} // namespace

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = self;
        HANDLE t = CreateThread(nullptr, 0, Start, nullptr, 0, nullptr);
        if (!t) return FALSE;
        CloseHandle(t);
    }
    return TRUE;
}
