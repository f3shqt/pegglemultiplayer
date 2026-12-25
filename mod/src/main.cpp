// Entry point: connects the network, match rules, game hooks and overlay.
#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <exception>
#include <memory>
#include <random>
#include <share.h>
#include <string>
#include <utility>
#include <vector>

#include "pvp.h"

namespace {

using namespace pvp;

constexpr int kLoadRetryFrames = 600;   // how long to keep trying to open a level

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

uint32_t RandomSeed() {
    std::random_device rd;
    return rd();
}

struct GameEvent {
    enum Kind { LevelLoaded, ShotFinished, BoardCleared, OutOfBalls } kind;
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
    unsigned frame = 0;

    std::vector<GameEvent> events;
    bool wantLevel = false;     // StartLevel has not succeeded yet
    bool awaitLoad = false;     // StartLevel succeeded, waiting for the pegs
    int loadTries = 0;
    LevelRef level;
    int pendingConvert = 0;     // attack pegs waiting for a safe moment
};
App* g_app = nullptr;

void Notice(const std::string& text) { ui::Notice(text); }

void ResetRound() {
    App& a = *g_app;
    a.wantLevel = a.awaitLoad = false;
    a.loadTries = 0;
    a.pendingConvert = 0;
}

void SendBoard(const BoardState& b) {
    App& a = *g_app;
    if (!a.net || !a.connected) return;
    Message m;
    m.type = MsgType::Board;
    m.board = b;
    a.net->Send(m);
}

// Carries out what Match asked for. Match itself sends our board after the
// level loads and after each shot.
void Apply() {
    App& a = *g_app;
    MatchActions act = a.match.TakeActions();
    if (act.loadLevel) {
        ResetRound();
        a.level = act.level;
        a.wantLevel = true;
        Log("loading level %d-%d", act.level.stage + 1, act.level.level + 1);
    }
    for (const Message& m : act.send)
        if (a.net && a.connected) a.net->Send(m);
    if (act.convertBlue > 0) a.pendingConvert += act.convertBlue;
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

void StartMatch() {
    App& a = *g_app;
    if (!a.connected) { Notice("Connect to another player first."); return; }
    if (!a.match.View().isHost) { Notice("Only the host can start the match."); return; }
    LevelRef level;
    if (!game::InLevel() || !game::CurrentLevel(level)) {
        level = LevelRef();
        Notice("Starting level 1-1. Open another level first to play that one.");
    }
    level.seed = RandomSeed();
    a.match.HostStart(level);
    Apply();
}

void HandleCommands() {
    const ui::Commands c = ui::TakeCommands();
    if (c.leave) { Leave(); Log("left"); }
    if (c.host) Open(true, c);
    else if (c.join) Open(false, c);
    if (c.start) StartMatch();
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
        a.match.OnMessage(m);
        Apply();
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
    if (now == a.netState) return;
    a.netState = now;
    Log("network state %d", static_cast<int>(now));
    if (now != NetState::Failed && now != NetState::Closed) return;
    if (a.connected) {
        a.connected = false;
        a.match.OnDisconnected();
        ResetRound();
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
    if (!a.awaitLoad) {
        if (a.match.View().phase == Phase::Playing && game::ReadBoard(board)) {
            Log("level reloaded during a match");
            SendBoard(board);
        }
        return;
    }
    LevelRef now;
    if (game::CurrentLevel(now) && (now.stage != a.level.stage || now.level != a.level.level)) {
        Log("ignored a different level");
        return;
    }
    if (!game::ReadBoard(board)) {
        Log("could not read the board after loading");
        Leave();
        Notice("The mod could not read this level, so the match was cancelled.");
        return;
    }
    a.awaitLoad = false;
    Log("level ready: %d pegs, %d orange", static_cast<int>(board.pegs.size()), board.orangeLeft);
    a.match.OnLevelLoaded(board);
    Apply();
}

void HandleGameEvent(const GameEvent& e) {
    App& a = *g_app;
    if (!a.net) return;                 // normal single player: stay out of the way
    if (e.kind == GameEvent::LevelLoaded) { HandleLevelLoaded(); return; }
    if (a.wantLevel || a.awaitLoad) return; // left over from the previous level
    // Match ignores anything that does not belong to the current game.
    switch (e.kind) {
    case GameEvent::ShotFinished: a.match.OnShotFinished(e.shot); break;
    case GameEvent::BoardCleared: a.match.OnBoardCleared(); break;
    case GameEvent::OutOfBalls: a.match.OnOutOfBalls(); break;
    default: break;
    }
    Apply();
}

void HandleLevelStart() {
    App& a = *g_app;
    if (!a.wantLevel) return;
    a.awaitLoad = true;                 // StartLevel may report the load at once
    if (game::StartLevel(a.level)) {
        a.wantLevel = false;
        return;
    }
    a.awaitLoad = false;
    if (++a.loadTries < kLoadRetryFrames) return;
    Log("could not open the level");
    Leave();
    Notice("Peggle could not open that level, so the match was cancelled.");
}

void HandleAttacks() {
    App& a = *g_app;
    if (a.pendingConvert <= 0) return;
    if (a.match.View().phase != Phase::Playing) { a.pendingConvert = 0; return; }
    if (!game::CanModifyBoard()) return;
    const int wanted = std::exchange(a.pendingConvert, 0);
    const int changed = game::ConvertBlueToOrange(wanted, RandomSeed());
    Log("attack: %d of %d pegs changed", changed, wanted);
    BoardState board;                   // show the opponent the new colors
    if (changed > 0 && game::ReadBoard(board)) SendBoard(board);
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

// An error in the mod must never take the game down with it.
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
        try { if (g_app->net) g_app->net->Close(); } catch (...) {}
    }
}

void OnFrame() {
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
        HandleNetwork();
        HandleCommands();
        // Game events are queued because they can fire inside StartLevel.
        std::vector<GameEvent> events;
        events.swap(a.events);
        for (const GameEvent& e : events) HandleGameEvent(e);
        HandleLevelStart();
        HandleAttacks();
    });
}

void Queue(GameEvent::Kind kind, const ShotResult* shot = nullptr) {
    Guard("event", [&] {
        if (!g_app->net) return;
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
        ev.onShotFinished = [](const ShotResult& r) { Queue(GameEvent::ShotFinished, &r); };
        ev.onBoardCleared = [] { Queue(GameEvent::BoardCleared); };
        ev.onOutOfBalls = [] { Queue(GameEvent::OutOfBalls); };
        ev.onDraw = OnDraw;
        std::string error;
        ok = game::Install(ev, error);
        if (ok) Log("hooks installed");
        else Log("not started: %s", error.c_str());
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
