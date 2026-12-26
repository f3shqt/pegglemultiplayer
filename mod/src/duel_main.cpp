// Entry point of the Duel-only mod: connects the network, the match, the game and the overlay.
#include "pool/pool_screen.h"    // before windows.h, which takes the words near and far
#include "bot.h"
#define NOMINMAX
#include <windows.h>
#undef DrawText
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <functional>
#include <io.h>
#include <memory>
#include <mutex>
#include <random>
#include <share.h>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "duel_game.h"
#include "chaos/engine.h"
#include "chaos/wheel.h"
#include "lobby.h"
#include "duel_trace.h"
#include "meter.h"
#include "duel_solo.h"
#include "duel_pool.h"
#include "turn_signal.h"
#include "pool/pool_art.h"
#include "smooth.h"
#include "bigsurface.h"
#include "widescreen.h"
#include "bigpictures.h"
#include "borderless.h"
#include "options.h"
#include "loading.h"
#include "crash_log.h"

namespace pvp {
namespace duel {
namespace {

// Counted in frames, at 100 per second.
constexpr int kStartTries = 600;        // how long to keep trying to open a Duel
constexpr int kLoadFrames = 2000;       // how long an opened one may take to be ready
constexpr int kGoodbyeFrames = 400;     // how long the board stays up after the end of the match
constexpr int kLeaveRetryFrames = 100;
constexpr int kMessagesPerFrame = 64;

HMODULE g_self = nullptr;
FILE* g_log = nullptr;
FILE* g_sent = nullptr;                 // the same in the folder of recordings, which players send to compare

// Never log names, addresses, codes or network error text: they can identify players.
void Log(const char* format, ...) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    for (FILE* file : {g_log, g_sent}) {
        if (!file) continue;
        fprintf(file, "%02u:%02u:%02u ", t.wHour, t.wMinute, t.wSecond);
        va_list args;
        va_start(args, format);
        vfprintf(file, format, args);
        va_end(args);
        fputc('\n', file);
        fflush(file);
    }
}

// All the way to the disk, so that the last line before a crash is there.
void LogNow(const char* text) {
    Log("%s", text);
    if (g_log) _commit(_fileno(g_log));
}
void WatchForCrash() {
    if (g_log) crash::Watch(g_self, reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(g_log))));
}

std::wstring NextToUs(const wchar_t* file) {
    std::vector<wchar_t> buf(32768);
    const DWORD n = GetModuleFileNameW(g_self, buf.data(), static_cast<DWORD>(buf.size()));
    const std::wstring path(buf.data(), n);
    return path.substr(0, path.find_last_of(L"\\/") + 1) + file;
}

void OpenLog() {
    const std::wstring log = NextToUs(L"PegglePvP.log");
    MoveFileExW(log.c_str(), NextToUs(L"PegglePvP.old.log").c_str(), MOVEFILE_REPLACE_EXISTING); // may tell of a crash
    g_log = _wfsopen(log.c_str(), L"w", _SH_DENYNO);
    g_sent = _wfsopen(NextToUs(L"trace\\log.txt").c_str(), L"a", _SH_DENYNO);     // none without that folder
}

uint32_t Now() {
    using namespace std::chrono;
    return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}
uint32_t (*g_now)() = Now;              // replaced by the test

uint32_t RandomSeed() {
    std::random_device rd;
    return rd();
}

// Stands between Match and the game. Match may ask for a board at any time, but the game can
// only open or close one between frames, sometimes not at once, and may still be busy with an
// earlier one. So Start and Leave are noted here and done by Opening and Closing.
class Table : public IGame {
public:
    bool Start(const Setup& s, const std::array<std::string, kPlayers>& names) override;
    void Leave() override;
    bool CanShoot() const override;
    bool Save(State& out) override;
    bool Load(const State& s) override;
    void ShowScores(const std::array<Score, kPlayers>& s) override;
    void LockInput(bool locked) override;
    void ShowAim(float angle) override;
    bool Fire(const Shot& s) override;
    void RunTo(uint32_t tick) override;
    void FireNow() override;
    void Play(const Input& i) override;
};

enum class Board {
    None,
    Wanted,     // Start has not succeeded yet
    Opening,    // it has, but the board is not ready
    Open,       // in use. Only now does Match hear of what happens on it
    Unused,     // restarted by the player, or never ready: nothing on it counts
    Closing,
};

// Main thread only. Leaked on purpose: destroying it while the process exits
// would touch threads that Windows has already ended.
struct App {
    std::unique_ptr<INet> net;
    NetState netState = NetState::Idle;
    std::string notHosting;             // why the lobby server ended it, until the next try
    bool connected = false;
    std::string name;                   // ours, as the last connection was opened with it
    bool lobby = false;                 // it goes through a lobby server
    bool lobbyHost = false, openLobby = false;  // the lobby is ours, and has no password
    bool nextGuest = false;             // and if this guest goes now, it waits for another one
    uint32_t guest = 0;                 // which one it is, see INet::Guests
    bool guestDrawn = false;            // the host has seen this guest in the lobby
    std::unique_ptr<ILobbyBrowser> browser;     // while the menu shows the list
    std::string asked;                  // the server it was asked for, as typed
    bool asking = false;                // and it has not answered yet
    std::string savedServer;            // what the ini file says now
    bool uiReady = false;
    bool broken = false, brokenLeave = false;
    unsigned frame = 0;

    Board board = Board::None;
    Setup setup;                // of the wanted board
    std::array<std::string, kPlayers> names;
    bool ready = false;         // the board on screen has finished loading
    bool locked = false;        // what Match wants while the board is open
    int startTries = 0, loadWait = 0, leaveWait = 0, goodbye = 0;
    bool toldEnd = false;               // the menu has opened to say why the match ended

    // Things that happened on the board, for the next frame. Each belongs to one `run`,
    // so none can reach a later game or arrive after leaving.
    struct Event { uint32_t run; std::function<void()> tell; };
    uint32_t run = 0;
    std::vector<Event> events;
    bool haveAim = false;       // only the latest one matters
    float aim = 0;

    Setup choice;               // the menu's
    bool toldChoice = false;
    int savedLevel = -1;        // what the ini file says now, see SaveChoice
    Rules savedRules = NormalRules();
    Phase loggedPhase = Phase::Offline;

    Table table;
    std::unique_ptr<IMatch> match = CreateMatch(table);
    std::unique_ptr<poolgame::Host> pool;       // for as long as this match, see NewMatch
};
App* g_app = nullptr;
std::unique_ptr<IGame> g_game;
std::atomic<bool> g_ready{false};       // the hooks run before Start is done with the rest
// Peggle can close on its own thread while our installer is still running.
// Only serialize publication and changes to the two crash markers. Never
// hold this lock over a hook install, drawing, or waiting for a worker.
std::atomic<bool> g_closing{false};
std::mutex g_startLock;

const View& Seen() { return g_app->match->Get(); }

// ------------------------------------------------------------- the board
void ApplyLock() {
    const App& a = *g_app;
    g_game->LockInput(a.board == Board::Open ? a.locked : a.board != Board::None);
}

void SetBoard(Board b) {
    g_app->board = b;
    ApplyLock();
}

void NewRun() {
    ++g_app->run;
    g_app->haveAim = false;
}

bool Table::Start(const Setup& s, const std::array<std::string, kPlayers>& names) {
    App& a = *g_app;
    NewRun();
    a.setup = s;
    a.names = names;
    a.startTries = 0;
    a.locked = true;
    SetBoard(Board::Wanted);
    Log("loading level %d-%d, characters %d and %d, game %08x", s.level.stage + 1, s.level.level + 1,
        s.character[0], s.character[1], static_cast<unsigned>(s.level.seed));
    Log("rules %s, match %d:%d", RuleDigits(s.rules).c_str(), s.series[0], s.series[1]);
    return true;                        // if it doesn't work out, Match hears so through Loaded
}
void Table::Leave() {
    App& a = *g_app;
    if (a.board == Board::None || a.board == Board::Closing) return;
    NewRun();
    a.leaveWait = 0;
    SetBoard(DuelOnScreen() ? Board::Closing : Board::None);
}
void Table::LockInput(bool locked) {
    g_app->locked = locked;
    ApplyLock();
}
bool Table::CanShoot() const { return g_app->board == Board::Open && g_game->CanShoot(); }
bool Table::Save(State& out) { return g_app->board == Board::Open && g_game->Save(out); }
bool Table::Load(const State& s) { return g_app->board == Board::Open && g_game->Load(s); }
void Table::FireNow() {
    if (g_app->board != Board::Open) return;
    Log("the time is up");
    g_game->FireNow();
}
void Table::ShowScores(const std::array<Score, kPlayers>& s) {
    if (g_app->board != Board::Open) return;
    Log("the last shot went differently here, so the board gets the shooter's score");
    g_game->ShowScores(s);
}
bool Table::Fire(const Shot& s) { return g_app->board == Board::Open && g_game->Fire(s); }
void Table::ShowAim(float angle) { if (g_app->board == Board::Open) g_game->ShowAim(angle); }
void Table::RunTo(uint32_t tick) { if (g_app->board == Board::Open) g_game->RunTo(tick); }
void Table::Play(const Input& i) { if (g_app->board == Board::Open) g_game->Play(i); }

void LoadFailed(const char* why) {
    App& a = *g_app;
    Log("no level: %s", why);
    NewRun();
    a.ready = true;                     // no longer worth waiting for
    SetBoard(DuelOnScreen() ? Board::Unused : Board::None);
    a.match->Loaded(false, why);
}

void Aborted() {
    App& a = *g_app;
    Log("the player left or restarted the level");
    NewRun();
    SetBoard(DuelOnScreen() ? Board::Unused : Board::None);
    a.match->Aborted();
}

void Opening() {
    App& a = *g_app;
    if (a.board == Board::Opening) {
        if (!DuelOnScreen()) LoadFailed("The level was closed before it was ready.");
        else if (++a.loadWait > kLoadFrames) LoadFailed("The level took too long to load.");
    }
    if (a.board != Board::Wanted) return;
    a.ready = false;                    // Start may report the load at once
    a.loadWait = 0;
    SetBoard(Board::Opening);
    if (g_game->Start(a.setup, a.names)) {
        ApplyLock();
        ui::Open(false);
        return;
    }
    NewRun();
    SetBoard(Board::Wanted);
    if (++a.startTries < kStartTries) return;
    LoadFailed(game::HasPlayer() ? "Peggle could not open that level. Try another one."
                                 : "Create a player name in Peggle first, then try again.");
}

// Makes sure that the player always gets back to a normal game.
void Closing() {
    App& a = *g_app;
    if (a.board != Board::Closing) return;
    if (!DuelOnScreen()) { SetBoard(Board::None); return; }
    if (!a.ready && ++a.loadWait <= kLoadFrames) return;    // see it through first
    if (a.leaveWait++ % kLeaveRetryFrames) return;
    Log("closing the level");
    g_game->Leave();
}

// ------------------------------------------------------------- what happens on it
// How the shot went on this PC, before any repair. tools/duel_trace_diff.cpp reads it.
void LogShot(const Result& r) {
    char board[24] = "game over";
    if (!r.over) std::snprintf(board, sizeof board, "board %08x", static_cast<unsigned>(r.after.hash));
    Log("shot %u: points %d:%d, balls %d:%d, %s", Seen().turn, r.score[0].points, r.score[1].points, r.score[0].balls, r.score[1].balls, board);
    if (r.again) Log("in the bucket: player %d goes again", r.next + 1);
}
void Later(std::function<void()> tell) { g_app->events.push_back({g_app->run, std::move(tell)}); }
void WhileOpen(std::function<void()> tell) { if (g_app->board == Board::Open) Later(std::move(tell)); }

void Loaded(bool ok, const std::string& why) {
    App& a = *g_app;
    if (a.board == Board::Open) { Aborted(); return; }      // again without us asking: a restart
    if (a.board != Board::Opening) return;
    if (!ok) { LoadFailed(why.c_str()); return; }
    Log("level ready");
    SetBoard(Board::Open);
    a.match->Loaded(true, std::string());
}

void Events() {
    App& a = *g_app;
    std::vector<App::Event> events;
    events.swap(a.events);
    for (const App::Event& e : events) if (e.run == a.run) e.tell();
    if (std::exchange(a.haveAim, false)) a.match->Aimed(a.aim);
}

// Peggle's window, chosen by title because the process has others.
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

// ------------------------------------------------------------- the host's last level and settings
// lobby-server.txt next to the mod names the lobby server that is used unless the player types another.
// Its address is not written into the log.
std::string ReadDefaultServer() {
    FILE* f = _wfsopen(NextToUs(L"lobby-server.txt").c_str(), L"rb", _SH_DENYNO);
    if (!f) return {};
    std::string text(4097, '\0');
    text.resize(fread(&text[0], 1, text.size(), f));
    fclose(f);
    const std::string server = text.size() > 4096 ? std::string() : lobby::FileServer(text);
    Log("lobby-server.txt: %s", server.empty() ? "names no server" : "names a server");
    return server;
}

void LoadChoice() {
    const std::wstring ini = NextToUs(L"PegglePvP.ini");
    const auto read = [&](const wchar_t* key, int most) {
        const int n = static_cast<int>(GetPrivateProfileIntW(L"Host", key, 1, ini.c_str()));
        return n >= 1 && n <= most ? n - 1 : 0;
    };
    Setup& s = g_app->choice;
    s.level.stage = read(L"Stage", kStages);
    s.level.level = read(L"Level", kStageLevels);
    s.inOrder = GetPrivateProfileIntW(L"Host", L"InOrder", 0, ini.c_str()) == 1;
    s.pool = GetPrivateProfileIntW(L"Host", L"Pool", 0, ini.c_str()) == 1;
    wchar_t text[64] = L"";             // "1 3 2 0 ...", as RuleDigits writes it. An older version knew fewer: the rest stays normal
    GetPrivateProfileStringW(L"Host", L"Rules", L"", text, 64, ini.c_str());
    Rules rules = NormalRules();
    const wchar_t* at = text;
    bool good = *at != 0;
    for (int i = 0; i < RuleCount && good && (*at || i < Chaos); ++i) {
        wchar_t* end = nullptr;
        const unsigned long n = wcstoul(at, &end, 10);
        good = end != at && n < kRules[i].count;
        rules[static_cast<size_t>(i)] = static_cast<uint8_t>(good ? n : 0);
        at = end;
    }
    s.rules = good && !*at ? rules : NormalRules();
    g_app->savedRules = s.rules;
    ui::SetSetup(s);
    const int bot = static_cast<int>(GetPrivateProfileIntW(L"Bot", L"Level", 2, ini.c_str()));
    ui::SetBotLevel(std::clamp(bot, 1, 3) - 1);
    wchar_t server[128] = L"";
    GetPrivateProfileStringW(L"Lobby", L"Server", L"", server, 128, ini.c_str());
    std::string address;
    for (const wchar_t* c = server; *c; ++c) if (*c < 127) address += static_cast<char>(*c);
    g_app->savedServer = address;
    ui::SetServer(address);
    ui::SetDefaultServer(ReadDefaultServer());
}

// The address of the players' lobby server. The password and the lobby's name are never written down.
void SaveServer(const std::string& address) {
    if (address == g_app->savedServer) return;
    g_app->savedServer = address;
    WritePrivateProfileStringW(L"Lobby", L"Server", std::wstring(address.begin(), address.end()).c_str(), NextToUs(L"PegglePvP.ini").c_str());
}

void SaveChoice() {
    const View& v = Seen();
    // Pool is a separate phase after Ended. Keep that choice at the break too, even when
    // somebody leaves before the result page.
    const bool duel = v.phase >= Phase::Loading && v.phase <= Phase::Over;
    if (v.me != 0 || (!duel && v.phase != Phase::Pool)) return;
    const std::wstring ini = NextToUs(L"PegglePvP.ini");
    if (v.setup.rules != g_app->savedRules) {
        g_app->savedRules = v.setup.rules;
        const std::string digits = RuleDigits(v.setup.rules);
        WritePrivateProfileStringW(L"Host", L"Rules", std::wstring(digits.begin(), digits.end()).c_str(), ini.c_str());
    }
    const bool drawn = ValueOf(v.setup.rules, RandomLevel) != 0;    // then the level is not the host's choice
    const LevelRef& level = v.setup.level;
    const int now = drawn ? -2 - v.setup.pool : (level.stage * kStageLevels + level.level) * 4 + v.setup.inOrder * 2 + v.setup.pool;
    if (now == g_app->savedLevel) return;
    g_app->savedLevel = now;            // once, even if the folder cannot be written to
    const auto write = [&](const wchar_t* key, int n) {
        WritePrivateProfileStringW(L"Host", key, std::to_wstring(n).c_str(), ini.c_str());
    };
    write(L"Pool", v.setup.pool);
    if (drawn) return;
    write(L"Stage", level.stage + 1);
    write(L"Level", level.level + 1);
    write(L"InOrder", v.setup.inOrder);
}

// ------------------------------------------------------------- the connection
// A record of one shot, if the player has made a folder for them.
void Record(const std::string& file, const std::string& text) {
    const std::wstring folder = NextToUs(L"trace");
    const DWORD is = GetFileAttributesW(folder.c_str());
    if (is == INVALID_FILE_ATTRIBUTES || !(is & FILE_ATTRIBUTE_DIRECTORY)) return;
    FILE* f = _wfsopen((folder + L"\\" + std::wstring(file.begin(), file.end())).c_str(), L"w", _SH_DENYWR);
    if (!f) return;
    fputs(text.c_str(), f);
    fclose(f);
}

// Sends what Match has to say. Returns whether it said goodbye.
bool SendMatch() {
    App& a = *g_app;
    bool bye = false;
    for (const Message& m : a.match->TakeMessages()) {
        if (!a.net || !a.connected) continue;
        a.net->Send(m);
        bye |= m.type == MsgType::Bye;
    }
    return bye;
}

// The match, and the pool table that goes with it.
void NewMatch() {
    App& a = *g_app;
    a.guestDrawn = false;
    if (a.pool) a.pool->Close();
    a.pool.reset();
    a.match = CreateMatch(a.table);
    a.pool = std::make_unique<poolgame::Host>(*a.match, poolgame::Hooks{
        [](const Message& m) {
            SendMatch();                // first: it may be the start of this game, and without that the other PC ignores ours
            if (g_app->net && g_app->connected) g_app->net->Send(m);
        },
        Record, [](const std::string& s) { Log("%s", s.c_str()); }, [] { WatchForCrash(); LogNow("pool: opening the online table"); }});
}

// Carries out what Match wants. Returns whether it said goodbye.
bool Flush() {
    App& a = *g_app;
    const bool bye = SendMatch();
    const View& v = Seen();
    for (const std::string& n : a.match->TakeNotices()) {
        if (a.pool && a.pool->On()) continue; // the table has its own messages
        using Life = ui::NoticeLife;
        const Life life = v.phase != Phase::Lobby ? Life::Timed :
                          v.iAgreed ? Life::IAgreed : v.theyAgreed ? Life::TheyAgreed : Life::Lobby;
        ui::Notice(n, false, life);
    }
    SaveChoice();
    if (v.phase != a.loggedPhase) {
        a.loggedPhase = v.phase;
        Log("phase %d, turn %u, repairs %d", static_cast<int>(v.phase), v.turn, v.repairs);
    }
    return bye;
}

void HangUp() {
    App& a = *g_app;
    if (a.net) a.net->Close();
    a.net.reset();
    a.connected = false;
    a.netState = NetState::Idle;
}

void Leave() {
    App& a = *g_app;
    if (a.pool) a.pool->Send();                             // a shot of just now
    if (Seen().phase != Phase::Offline) a.match->Leave();
    if (!Flush() && a.connected) {
        Message bye;
        bye.type = MsgType::Bye;
        a.net->Send(bye);
    }
    HangUp();
    a.table.Leave();
    NewMatch();
}

// The bot is on the other side of it, in this process: no socket, and gone with HangUp.
std::unique_ptr<INet> BotNet(int level) {
    WritePrivateProfileStringW(L"Bot", L"Level", std::to_wstring(level + 1).c_str(), NextToUs(L"PegglePvP.ini").c_str());
    Log("against the bot, level %d of 3", level + 1);
    bot::Options o;
    o.level = static_cast<bot::Level>(level);
    o.speed = 3;
    o.seed = RandomSeed();
    o.clock = g_now;
    o.think = [](int difficulty) { return g_app->board == Board::Open && Think(difficulty); };
    o.thinking = [](float& angle) { return g_app->board == Board::Open ? Thinking(angle) : Thought::None; };
    o.note = [](const char* s) { Log("%s", s); };
    return bot::CreateBotNet(o);
}

void Open(bool host, const ui::Commands& c) {
    App& a = *g_app;
    Leave();
    a.notHosting.clear();
    a.net = c.bot ? BotNet(std::clamp(c.botLevel, 0, 2)) : CreateNet();
    a.lobby = c.lobby;
    a.lobbyHost = c.lobby && host;
    a.openLobby = a.lobbyHost && c.place.open;
    a.nextGuest = false;
    if (a.net && !c.bot) {
        a.net->SetLobbyGame(c.lobbyGame);
        a.net->SetLocalOnly(host && !c.lobby && c.localOnly);
        // Never go on without the code: that would open the match to anyone.
        if (!c.lobby && !a.net->SetJoinCode(c.code)) {
            ui::Notice("That join code isn't complete.");
            HangUp();
            return;
        }
    }
    std::string name = c.name.empty() ? std::string("Player") : c.name;
    if (name.size() > 24) name.resize(24);
    a.name = name;
    a.toldChoice = false;
    a.match->Begin(host, name);
    const bool ok = a.net && (c.lobby ? a.net->Lobby(host, c.place) : host ? a.net->Host(c.port) : a.net->Join(c.address, c.port));
    Log("%s%s: %s", host ? "host" : "join", c.lobby ? " a lobby" : "", ok ? "started" : "failed");
    if (!ok) {
        const std::string why = a.net ? a.net->Error() : std::string();
        ui::Notice(why.empty() ? "Could not open a connection." : why);
        HangUp();
        NewMatch();
        return;
    }
    if (c.lobby) SaveServer(c.server);
    if (a.lobbyHost) a.net->KeepLobby(true);
    Flush();
}

// The guest of our own lobby has gone before a game began, or is sent away: it waits for the next one.
void NextGuest(bool sendAway) {
    App& a = *g_app;
    const View& v = Seen();
    const std::string who = v.names[1].empty() ? "The other player" : v.names[1];
    const std::string why = sendAway ? who + " can't come back into this lobby" : v.phase == Phase::Ended && v.end != End::Left && !v.endText.empty() ? v.endText : who + " left";
    Log("the guest %s, reason %d: the lobby waits for the next", sendAway ? "was kicked" : "is gone", static_cast<int>(v.end));
    a.net->SendAway(a.guest, sendAway);
    a.connected = a.nextGuest = false;
    a.netState = NetState::Listening;
    a.toldChoice = false;
    a.table.Leave();
    NewMatch();
    a.match->Begin(true, a.name);
    a.net->KeepLobby(true);
    // Show the transition to the controls even when another guest arrives
    // in this same frame. Entering the new lobby cancels a held button.
    ui::See(Seen(), NetState::Listening);
    ui::Notice(why + (why.back() == '.' ? " Your lobby is still open." : ". Your lobby is still open."));
}

// The list of lobbies, while the menu shows it.
void Browse(const ui::Commands& c) {
    App& a = *g_app;
    if (c.forgetServer) SaveServer("");
    if (!c.browsing) { a.browser.reset(); return; }
    if (c.list) {
        if (!a.browser) a.browser = CreateLobbyBrowser();
        a.browser->Ask(c.place.server, c.place.port);
        a.asked = c.server;
        a.asking = true;
    }
    if (!a.browser) return;
    const LobbyList l = a.browser->Get();
    if (a.asking && !l.asking) {
        a.asking = false;
        if (l.known) SaveServer(a.asked);       // it is one
    }
    ui::SetLobbies(l);
}

// The other player sees what the menu says: once they are there, and after every change.
void TellChoice() {
    App& a = *g_app;
    const Phase phase = Seen().phase;
    if (!a.connected || a.toldChoice || (phase != Phase::Lobby && phase != Phase::Over)) return;
    a.toldChoice = true;
    if (Seen().me == 0) {
        Setup s = a.choice;
        s.level.seed = RandomSeed();
        a.match->Choose(s);
    } else {
        a.match->ChooseCharacter(a.choice.character[1]);
    }
}

// 8-ball pool. For two players on this PC it has nothing to do with the match.
void PoolTable(const ui::Commands& c) {
    App& a = *g_app;
    if (a.pool->On()) {
        const pool::screen::Wish wish = pool::screen::TakeWish();
        if (wish == pool::screen::Wish::Leave) { Leave(); Log("left"); }
        if (wish == pool::screen::Wish::Again && a.connected) a.match->Agree();
        if (wish == pool::screen::Wish::Change) { a.pool->Close(); ui::Open(true); }
    }
    else if (c.host || c.join || c.ownDuel) pool::screen::Close();
    else if (c.pool) { WatchForCrash(); LogNow("pool: opening"); pool::screen::Open(RandomSeed()); Log("pool: opened"); }
    pool::screen::Frame();
    pool::screen::Report r;
    if (!pool::screen::TakeReport(r)) return;
    if (r.failed) {
        Log("pool: closed after an error");
        // A failed drawing closes only the screen. Don't let the bot or a friend keep playing an
        // invisible game. A replacement table opened since the error has its own session.
        if (a.pool->On() && !pool::screen::IsOpen()) {
            a.pool->Close();
            if (Seen().phase == Phase::Pool) a.match->PoolBroken(End::OutOfStep, "Could not show the pool table.");
        }
    } else Log("pool: friction %d, power %d, pockets %d, clock %s, games %d", r.tuning.rollPerMille, r.tuning.powerPerMille, r.tuning.pocketPerMille, r.clock ? "on" : "off", r.games);
}

// ------------------------------------------------------------- more pictures a second
// More than the game's 100: see smooth.h. On until the player turns it off, with "Uncap Framerate" in
// Peggle's options, with Ctrl+F8 or with the lines in the settings, and then nothing of it runs. Only in a level and at the pool
// table: the menus keep the game's pictures.
//
// The way back, if it does not work on a PC: off in the same places, at once and with every hook taken out again.
// And for a Peggle that can no longer be used, the line "Running" in the settings. It is there while Peggle runs
// with more pictures and goes when Peggle ends as it should. A start that finds it comes after a crash, a freeze or
// a picture nobody could read, and leaves them off.
bool g_morePictures = false;
bool g_picturesStopped = false;         // they are off now, although the player had them on

std::string PictureSetting(const wchar_t* name) {
    wchar_t wide[32];
    GetPrivateProfileStringW(L"Picture", name, L"", wide, 32, NextToUs(L"PegglePvP.ini").c_str());
    std::string text;
    for (int i = 0; i < 31 && wide[i]; ++i) text += wide[i] < 127 ? static_cast<char>(wide[i]) : '?';
    return text;
}
void SavePicture(const wchar_t* name, const wchar_t* value) {       // nullptr: no such line
    WritePrivateProfileStringW(L"Picture", name, value, NextToUs(L"PegglePvP.ini").c_str());
}

bool StartPictures(int rate, int show, std::string& error) {
    if (!smooth::Install(rate, show, error)) return false;
    smooth::SetTable(&pool::screen::Showing);
    chaos::SetShift(&smooth::ShiftOf);
    std::lock_guard<std::mutex> lock(g_startLock);
    if (g_closing) return false;
    g_morePictures = true;
    SavePicture(L"Running", L"1");
    return true;
}
void StopPictures(bool unhook) {
    if (!std::exchange(g_morePictures, false)) return;
    if (unhook) smooth::Uninstall();
    SavePicture(L"Running", nullptr);
}

// At the start, as the settings say.
void InstallSmooth() {
    int rate = 0, show = 0;
    std::string error;
    g_picturesStopped = false;
    std::string wanted = PictureSetting(L"PerSecond"), way = PictureSetting(L"Show");
    if (wanted.empty()) {                           // the player has not said anything yet
        wanted = "screen";
        if (way.empty()) way = "copy";
    }
    if (!smooth::ParseRate(wanted, rate)) {
        Log("pictures per second: the setting must be 0, timer, screen, max, or %d to %d", smooth::kOnlyMeasure, smooth::kMaxRate);
        return;
    }
    if (!rate) return;
    if (PictureSetting(L"Running") == "1") {
        SavePicture(L"PerSecond", L"0");
        SavePicture(L"Running", nullptr);
        g_picturesStopped = true;
        Log("pictures per second: off from now on, because Peggle did not end normally the last time they were on");
        return;
    }
    if (!smooth::ParseShow(way, show)) Log("pictures per second: Show must be game, nolock, copy or auto");
    if (!StartPictures(rate, show, error)) {
        if (!g_closing) Log("pictures per second: only the game's 100. %s", error.c_str());
        return;
    }
    if (rate == smooth::kOnlyMeasure) Log("pictures per second: the game's own, only measured");
    else if (rate == smooth::kOnlyTimer) Log("pictures per second: the game's own, with an exact timer");
    else Log("pictures per second: more than the game's 100 is on%s", rate == smooth::kUncapped ? ", as many as possible" : "");
}

// By the player, while Peggle runs. On: as many as the display shows, and in full screen copied straight to it,
// unless the settings name another way.
void SwitchPictures(bool on) {
    if (on == g_morePictures) return;
    if (!on) {
        StopPictures(true);
        SavePicture(L"PerSecond", L"0");
        Log("pictures per second: turned off by the player, the game's 100 again");
        ui::Notice("Uncap Framerate: off", true);
        return;
    }
    int show = 0;
    const std::string way = PictureSetting(L"Show");
    const bool own = !way.empty() && smooth::ParseShow(way, show);
    if (!own) smooth::ParseShow("copy", show);
    std::string error;
    if (!StartPictures(smooth::kScreenRate, show, error)) {
        Log("pictures per second: could not be turned on. %s", error.c_str());
        ui::Notice("Uncap Framerate doesn't work here", true);
        return;
    }
    SavePicture(L"PerSecond", L"screen");
    if (!own) SavePicture(L"Show", L"copy");
    Log("pictures per second: turned on by the player, as many as the display shows");
    ui::Notice("Uncap Framerate: on", true);
}

// ------------------------------------------------------------- the picture itself
// Sharp Pictures: Peggle draws as large as the picture is shown (bigsurface.h), with larger pictures (bigpictures.h)
// from the folder "sharp" beside the mod. Borderless: borderless.h. Widescreen: widescreen.h, on the same large surface,
// with pictures from the folder "wide". Sharp Pictures are on until the player
// turns them off, the others off until they are turned on, and then nothing of them runs.
//
// The way back: the line "Starting" is in the settings from the moment one of them is in use until Peggle has been
// at its menu or in a level with it for a moment. A start that finds it goes with the usual picture.
constexpr int kProvenTicks = 200;
bool g_largeSurface = false;            // its hooks are in the game
bool g_sharp = false, g_borderless = false, g_wide = false;     // what the player wants. Borderless: it fills the screen now
bool g_ownScreen = false;               // Fullscreen is to be Peggle's own
bool g_pictureStopped = false;          // they are off now, because the last start did not get to the menu
std::string g_noBorderless;             // it can not work here
int g_proving = 0;

std::wstring SharpFolder() {
    wchar_t name[64];
    GetPrivateProfileStringW(L"Picture", L"Pictures", L"sharp", name, 64, NextToUs(L"PegglePvP.ini").c_str());
    return NextToUs(name);
}
void Prove() {
    std::lock_guard<std::mutex> lock(g_startLock);
    if (g_closing) return;
    if (!std::exchange(g_proving, kProvenTicks)) SavePicture(L"Starting", L"1");
}
void Proved() {
    if (std::exchange(g_proving, 0)) SavePicture(L"Starting", nullptr);
}

bool LargeSurface(bigsurface::Size size) {
    std::string error;
    if (!bigsurface::Install(size, SharpFolder(), error)) { Log("larger drawing surface: left off. %s", error.c_str()); return false; }
    if (g_closing) return false;
    if (std::exchange(g_largeSurface, true)) return true;
    smooth::SetDrawSurface(&bigsurface::DrawSurface);
    pool::art::SetLarger(&bigsurface::Active);
    bigsurface::SetWindowPicture(&borderless::Picture);
    borderless::SetBeside(&bigsurface::BesidePicture);
    Log("larger drawing surface: on, for full screen and borderless with 3D");
    return true;
}
// At once, also in the middle of a shot. Off: Peggle's own pictures on the larger surface, so that the two can be
// compared; the next start is then all Peggle's own.
void SwitchSharp(bool on) {
    if (on == g_sharp) return;
    if (on && !g_largeSurface && !LargeSurface({bigsurface::kAsShown, bigsurface::kAsShown})) { ui::Notice("Sharp Pictures don't work here", true); return; }
    g_sharp = on;
    bigsurface::ShowLarger(on);
    SavePicture(L"Surface", on ? L"screen" : L"off");
    if (on) Prove();
    Log("sharp pictures: turned %s by the player", on ? "on" : "off");
    ui::Notice(on ? "Sharp Pictures: on" : "Sharp Pictures: off", true);
}

bool Widen() {
    static bool in = false;
    std::string error;
    wchar_t name[64];
    GetPrivateProfileStringW(L"Picture", L"WidePictures", L"wide", name, 64, NextToUs(L"PegglePvP.ini").c_str());
    if (!in && !widescreen::Install(NextToUs(name), error)) { Log("widescreen: left off. %s", error.c_str()); return false; }
    in = true;
    if (!g_largeSurface) {
        if (!LargeSurface({bigsurface::kAsShown, bigsurface::kAsShown})) return false;
        bigsurface::ShowLarger(false);          // only as large as with Sharp Pictures, with Peggle's own ones
    }
    widescreen::Want(true, widescreen::Classic());
    return true;
}
void SwitchWide(bool on) {
    if (on == g_wide) return;
    if (on && !Widen()) { ui::Notice("Widescreen can't be turned on here", true); return; }
    g_wide = on;
    widescreen::Want(on, widescreen::Classic());
    SavePicture(L"Widescreen", on ? L"1" : L"0");
    if (on) Prove();
    Log("widescreen: turned %s by the player", on ? "on" : "off");
    ui::Notice(on ? "Widescreen: on" : "Widescreen: off", true);
}

// Classic Frame is a choice of 16:9 style. One click can also turn on
// Widescreen. Turning Widescreen off and on remembers the last style.
void SwitchFrame(bool classic) {
    const bool was = widescreen::Classic();
    if (classic == was && (g_wide || !classic)) return;
    widescreen::Want(g_wide, classic);
    if (classic && !g_wide) {
        SwitchWide(true);
        if (!g_wide) { widescreen::Want(false, was); return; }
    }
    SavePicture(L"ClassicFrame", classic ? L"1" : L"0");
    if (g_wide) Prove();
    Log("widescreen: %s selected", classic ? "classic frame" : "extended paintings");
}

// Fullscreen fills the screen in one of two ways: with a window without a border, or Peggle's own, which also
// changes the display's mode. The switch Borderless picks the way, and is on until the player turns it off.
bool Fills() { return g_borderless || borderless::Fullscreen(); }
bool CanBorderless() { return g_noBorderless.empty() && !borderless::OnlyFullscreen(); }
void SetScreen(bool full) {
    const bool on = full && !g_ownScreen && CanBorderless();
    if (on != g_borderless) {
        g_borderless = on;
        SavePicture(L"Borderless", on ? L"1" : L"0");
        Log("borderless: %s", on ? "on" : "off");
    }
    if (on) Prove();
    if (!on && borderless::On()) borderless::Leave();
    borderless::Want(on);
    if (borderless::Fullscreen() != (full && !on)) borderless::SetFullscreen(full && !on);
}
void SwitchScreen(int full, int way) {          // -1: as it is
    if (way >= 0 && g_ownScreen != !way) {
        g_ownScreen = !way;
        SavePicture(L"OwnFullscreen", way ? L"0" : L"1");
        Log("full screen: %s from now on", way ? "borderless" : "Peggle's own");
    }
    SetScreen(full >= 0 ? full != 0 : Fills());
}
// Peggle has gone to its own full screen, at its start or with Alt+Enter.
void FollowScreen() {
    static bool filled = false;                 // borderless, a tick ago
    if (borderless::Fullscreen() && !g_ownScreen && CanBorderless()) {
        const bool leave = filled && g_borderless;      // Alt+Enter from borderless is the way back to the window
        if (!borderless::SetFullscreen(false)) return;  // not now
        if (borderless::Fullscreen()) {                 // Peggle can't, so it is not asked again
            g_ownScreen = true;
            Log("borderless: Peggle stays in its own full screen");
            return;
        }
        SetScreen(!leave);
    }
    filled = borderless::On();
}

void InstallPicture() {
    g_sharp = g_borderless = g_wide = g_largeSurface = g_pictureStopped = false;
    widescreen::Want(false, PictureSetting(L"ClassicFrame") == "1");
    g_noBorderless.clear();
    std::string error;
    if (!borderless::Known(error)) g_noBorderless = "It doesn't know this Peggle version.";
    else if (GetModuleHandleW(L"PeggleDisplay.dll")) g_noBorderless = "The old borderless mod is running.";
    if (!g_noBorderless.empty()) Log("borderless: not possible. %s %s", g_noBorderless.c_str(), error.c_str());
    g_ownScreen = PictureSetting(L"OwnFullscreen") == "1";
    const bool window = PictureSetting(L"Borderless") == "1", wide = PictureSetting(L"Widescreen") == "1";
    std::string surface = PictureSetting(L"Surface");
    if (surface.empty()) surface = "screen";        // the player has not said anything yet
    bigsurface::Size size;
    if (!bigsurface::Parse(surface, size))
        Log("larger drawing surface: the setting must be off, screen, or a size from %dx%d to %dx%d", bigsurface::kLeastWidth,
            bigsurface::kLeastHeight, bigsurface::kMostWidth, bigsurface::kMostHeight);
    if (PictureSetting(L"Starting") == "1") {
        SavePicture(L"Starting", nullptr);
        if (window) { SavePicture(L"Borderless", L"0"); SavePicture(L"OwnFullscreen", L"1"); g_ownScreen = true; }
        if (wide) SavePicture(L"Widescreen", L"0");
        if (size.w) SavePicture(L"Surface", L"off");
        g_pictureStopped = window || wide || size.w;
        if (g_pictureStopped) Log("picture: Peggle's own from now on, because the last start with another one did not get to the menu");
        return;
    }
    // Without files there is nothing sharper. A size in the settings is for tests, and does without them.
    if (size.w && (size.w != bigsurface::kAsShown || bigpictures::HaveFiles(SharpFolder()))) g_sharp = LargeSurface(size);
    if (g_closing) return;
    if (g_sharp) bigsurface::ShowLarger(true);
    if (wide) g_wide = Widen();
    if (window && g_noBorderless.empty()) { g_borderless = true; borderless::Want(true); }
    if (g_sharp || g_borderless || g_wide) Prove();
}

void PictureTick() {
    FollowScreen();
    borderless::Tick();
    if (g_borderless && !borderless::Why().empty()) {       // refused on this screen: Peggle's own way until the player tries again
        g_ownScreen = true;
        SetScreen(true);
        ui::Notice("Borderless doesn't work here", true);
    }
    std::istringstream lines(borderless::News() + (g_largeSurface ? bigsurface::News() + widescreen::News() : ""));
    for (std::string line; std::getline(lines, line);) Log("%s", line.c_str());
    if (g_proving && (game::MainMenuFree() || game::InLevel()) && g_proving-- == 1) { g_proving = 1; Proved(); }
}

// ------------------------------------------------------------- the turn signal
// On unless the player turned it off, or with the line Turn=0 under [Signal].
signal::Calls g_windows{FindGameWindow};
signal::Signal g_signal;
bool g_signalOn = true;

void LoadSignal() {
    g_signalOn = GetPrivateProfileIntW(L"Signal", L"Turn", 1, NextToUs(L"PegglePvP.ini").c_str()) != 0;
}
void SwitchSignal(bool on) {
    if (on == g_signalOn) return;
    g_signalOn = on;
    WritePrivateProfileStringW(L"Signal", L"Turn", on ? L"1" : L"0", NextToUs(L"PegglePvP.ini").c_str());
    Log("turn signal: turned %s by the player", on ? "on" : "off");
}
void CallPlayer() {
    static const char* const why[signal::Reasons] = {"your turn", "the friend has joined", "the friend wants another game"};
    const signal::Reason r = g_signal.Step(g_windows, g_signalOn, Seen(), g_app->pool->MyTurn());
    if (r != signal::None) Log("turn signal: %s", why[r]);
}

// ------------------------------------------------------------- the player's switches
// In Peggle's own Options window. If that is not the one we know, on the page "Settings" of the mod's menu.
void Switches(const ui::Commands& c) {
    int want[options::Count];
    for (int i = 0; i < options::Count; ++i) {
        const int clicked = options::Take(static_cast<options::Which>(i));
        want[i] = c.want[i] >= 0 ? c.want[i] : clicked;
    }
    const int full = options::TakeFullscreen(), fill = c.fullscreen ? !Fills() : full;
    if (fill >= 0 || want[options::Borderless] >= 0) SwitchScreen(fill, want[options::Borderless]);
    if (want[options::Sharper] >= 0) SwitchSharp(want[options::Sharper] != 0);
    if (want[options::Widescreen] >= 0) SwitchWide(want[options::Widescreen] != 0);
    if (want[options::ClassicFrame] >= 0) SwitchFrame(want[options::ClassicFrame] != 0);
    if (want[options::Uncap] >= 0) SwitchPictures(want[options::Uncap] != 0);
    if (want[options::Signal] >= 0) SwitchSignal(want[options::Signal] != 0);

    static unsigned ticks = 0;
    static bool files = false;
    if (ticks++ % 200 == 0) files = bigpictures::HaveFiles(SharpFolder());
    if (c.display) smooth::LookAgain();
    if (!g_morePictures) smooth::Follow();
    options::Switch now[options::Count];
    now[options::Borderless].on = !g_ownScreen && CanBorderless();
    now[options::Borderless].why = !g_noBorderless.empty() ? g_noBorderless : borderless::OnlyFullscreen() ? "This screen is too small for it." : "";
    now[options::Sharper].on = g_sharp;
    if (!files) now[options::Sharper].why = "The picture files are not there.";
    if (!borderless::Fullscreen() && !borderless::On()) now[options::Sharper].note = "Not in a normal window.";
    now[options::Widescreen].on = g_wide;
    now[options::ClassicFrame].on = g_wide && widescreen::Classic();
    now[options::Widescreen].note = now[options::Sharper].note;
    now[options::Uncap].on = g_morePictures;
    if (smooth::ScreenRate() && smooth::ScreenRate() <= 100) now[options::Uncap].note = "It makes no difference on this one.";
    now[options::Signal].on = g_signalOn;
    options::Set(now, Fills());
    ui::SetSwitches(now, options::Installed());
}

void Commands() {
    App& a = *g_app;
    if (game::TakeMenuClick()) ui::Open(true);
    ui::Commands c = ui::TakeCommands();
    // Network runs before Commands. A complete click can belong to the
    // previous guest, including when several ticks pass without a picture.
    if (a.lobbyHost && (!a.guestDrawn || !a.connected || a.net->Guests() != a.guest))
        c.sendAway = c.agree = false;
    Switches(c);
    PoolTable(c);
    if (c.ownDuel) game::OpenDuel();
    const bool needsCode = c.host && !c.lobby && !c.bot && c.code.empty();    // others could reach it
    if (c.newCode || needsCode) {       // never logged
        const std::string code = GenerateJoinCode();
        if (code.empty()) { ui::Notice("Could not make a join code. Try again."); c.host &= !needsCode; }
        else { ui::SetCode(code); c.code = code; }
    }
    if (c.chose) { a.choice = c.setup; a.toldChoice = false; }
    Browse(c);
    if (a.net && a.lobbyHost) a.net->SetLobbyGame(c.lobbyGame);
    if (c.leave) { a.notHosting.clear(); Leave(); Log("left"); }
    if (c.sendAway && a.connected && a.lobbyHost) NextGuest(true);
    if (c.host) Open(true, c);
    else if (c.join) Open(false, c);
    TellChoice();
    // A different game or different rules may have arrived in Network
    // after the guest clicked Ready on the previous picture.
    if (c.agree && a.connected && (Seen().me == 0 || SameHostChoice(c.setup, Seen().setup)))
        a.match->Agree();
}

void Network() {
    App& a = *g_app;
    if (!a.net) return;
    if (a.connected && a.lobbyHost && (a.net->State() == NetState::Listening || a.net->Guests() != a.guest)) NextGuest(false);
    const NetState now = a.net->State();
    if (now == NetState::Connected && !a.connected) {
        a.connected = true;
        a.guest = a.lobbyHost ? a.net->AcceptGuest() : a.net->Guests();
        a.match->Connected();
    }
    // Read everything that arrived, even if the connection has just closed. If it became ready
    // only after we looked, wait a frame: Match has to hear of the connection first.
    const bool early = !a.connected && now != NetState::Closed && now != NetState::Failed;
    a.pool->Follow(g_now());                                // our own click may have started a game: its table must be there for what comes
    Message m;
    for (int i = 0; !early && Seen().phase != Phase::Ended && a.net->Poll(m); m = Message()) {
        if (m.type == MsgType::Pool) a.pool->Receive(m);
        else a.match->Receive(m);
        a.pool->Follow(g_now());                            // the next message may already be about a new game
        if (++i == kMessagesPerFrame) return;               // the rest, and the end, next time
    }
    if (now == a.netState) return;
    a.netState = now;
    Log("network state %d", static_cast<int>(now));
    if (now != NetState::Failed && now != NetState::Closed) return;
    if (std::exchange(a.connected, false)) {
        // The server may have more to say than that the other player is gone
        const std::string why = a.net->Error();
        if (a.lobby && why != "The other player disconnected.") a.notHosting = why;
        a.match->Disconnected();
    } else {
        const std::string why = a.net->Error();
        ui::Notice(why.empty() ? "Could not connect." : why);
        NewMatch();
    }
}

// Keeps the board in step with the match.
void Round() {
    App& a = *g_app;
    if ((a.board == Board::Open || a.board == Board::Unused) && !DuelOnScreen()) {
        if (a.board == Board::Open) Aborted();              // gone without a word
        SetBoard(Board::None);
    }
    const View& v = Seen();
    // The other player left or can't play with us: hang up, but keep what Match has to say.
    if (a.connected && (v.phase == Phase::Ended || v.end != End::None)) {
        if (a.nextGuest) { NextGuest(false); return; }
        Flush();
        Log("the match has ended, reason %d", static_cast<int>(v.end));
        HangUp();
    }
    // Nobody who only came in may close our lobby by leaving. Once a game has begun, its end is the lobby's.
    a.nextGuest = a.connected && a.lobbyHost && (v.phase == Phase::Lobby || (a.openLobby && v.phase == Phase::Waiting));
    if (a.net && a.lobbyHost) a.net->KeepLobby(v.phase == Phase::Lobby || v.phase == Phase::Waiting);
    a.goodbye = v.phase == Phase::Ended ? a.goodbye + 1 : 0;
    const bool stay = (v.phase >= Phase::Loading && v.phase <= Phase::Over) ||
                      (v.phase == Phase::Ended && a.goodbye <= kGoodbyeFrames);
    if (!stay) a.table.Leave();
    // The player did not end it. So the menu says why, until they close it or start anew.
    if (v.phase != Phase::Ended) a.toldEnd = false;
    else if (a.goodbye > kGoodbyeFrames && a.board == Board::None && !std::exchange(a.toldEnd, true)) ui::Open(true);
}

// ------------------------------------------------------------- called by the game
// An error in the mod must never take the game down with it. This can run inside
// drawing or inside the board's own code, so it only unlocks shooting. OnFrame
// closes the level: nowhere else is it safe to remove the board.
unsigned g_callbackDepth = 0; // main thread only. Unlocking or closing can re-enter the game.
template <class F> void Guard(const char* where, F&& f) {
    if (!g_ready || g_app->broken) return;
    ++g_callbackDepth;
    try {
        f();
    } catch (...) {
        g_app->broken = true;
        Log("error in %s: the mod is off until Peggle restarts", where);
        try { g_game->LockInput(false); } catch (...) {}
        try { if (g_app->net) g_app->net->Close(); } catch (...) {}
    }
    --g_callbackDepth;
}

bool g_solo = false;    // no match, only the test in duel_solo.h

void Greet() {
    ui::Notice("Multiplayer mod loaded. Press F8 for the menu.");
    if (g_picturesStopped) ui::Notice("Uncap Framerate is off: Peggle did not close normally with it");
    if (g_pictureStopped) ui::Notice("Peggle's own picture again: the last start did not get to the menu");
}

void OnFrame() {
    if (!g_ready) return;
    if (g_app->broken) {
        if (g_callbackDepth || std::exchange(g_app->brokenLeave, true)) return;
        g_signal.Stop(g_windows);
        pool::screen::Close();          // it would keep the mouse and keys and show nothing
        try { ui::Shutdown(); } catch (...) {} // an invisible menu must not keep taking input either
        game::UninstallMenuButton();    // our menu no longer opens. Let Duel work normally.
        g_app->browser.reset();
        try { g_game->LockInput(false); } catch (...) {}        // the frame that failed may have locked it again
        try { if (DuelOnScreen()) g_game->Leave(); } catch (...) {} // once: do not trap the player
        return;
    }
    Guard("frame", [] {
        trace::Frame(!g_app->net);
        if (g_solo) { solo::Frame(*g_game); return; }
        App& a = *g_app;
        if (!a.uiReady && a.frame++ % 30 == 0) {
            if (HWND w = FindGameWindow()) {
                ui::Init(w);
                ui::SetFirst([](void* hwnd, unsigned msg, uintptr_t w, intptr_t l) {
                    return pool::screen::OnInput(hwnd, msg, w, l);
                });
                a.uiReady = true;
                LoadChoice();
                Greet();
            }
        }
        if (!a.uiReady) return;
        Events();                       // first, so that messages are answered with what is true now
        Network();
        a.pool->Step(g_now());
        Commands();
        a.match->Update(g_now());
        Round();
        Opening();
        Closing();
        Flush();
        CallPlayer();                   // last: the match is now as the player will find it
    });
}

void SmoothTick() {
    if (!g_morePictures) return;
    const bool playing = game::InLevel() || pool::screen::Showing();
    const std::string smoothness = meter::g_meter.Report(playing);
    if (!smoothness.empty()) {
        Log("%s", smoothness.c_str());
        std::istringstream lines(smooth::Report());
        for (std::string line; std::getline(lines, line);) Log("%s", line.c_str());
    } else if (!playing) {
        smooth::Restart();
    }
    if (smooth::TakeRefused()) Log("pictures per second: the display refused this way to show them, from now on the game's way");
    smooth::Tick();
    static const char* problem = "";
    const char* now = smooth::Problem();
    if (now != problem && *now) Log("pictures per second: only the game's 100 for now, %s", now);
    problem = now;
}

void AfterTick() {
    OnFrame();
    Guard("picture", PictureTick);
    Guard("framerate", SmoothTick); // wait for the installer and stop on an error, just like the drawing code
}

void OnDraw(void* graphics) {
    Guard("draw", [&] {
        App& a = *g_app;
        if (!a.uiReady) return;
        if (pool::screen::Showing()) {
            if (a.pool->On()) ui::See(Seen(), a.net ? a.net->State() : NetState::Idle);
            else ui::Follow();
            pool::screen::Draw(graphics, smooth::BetweenTicks());
            ui::DrawEverywhere(graphics);
            return;
        }
        if (DuelOnScreen()) {
            chaos::Draw(graphics);
            if (chaos::wheel::Showing()) chaos::wheel::Draw(graphics);
        }
        const NetState none = a.notHosting.empty() ? NetState::Idle : NetState::Failed;
        const NetState state = a.net ? a.net->State() : none;
        ui::Draw(graphics, Seen(), state, a.net ? a.net->Error() : a.notHosting);
        if (a.lobbyHost && a.connected && state == NetState::Connected && Seen().phase == Phase::Lobby)
            a.guestDrawn = true;
    });
}

// Peggle ends as it should. Also after an error of ours.
void OnClosing() {
    try {
        std::lock_guard<std::mutex> lock(g_startLock);
        g_closing = true;
        g_ready = false;
        StopPictures(false);    // keep the hooks, clear only markers armed by this run
        Proved();
    } catch (...) {}
}

GameEvents BoardEvents() {
    GameEvents ev;
    ev.loaded = [](bool ok, const std::string& why) {
        Guard("load", [&] {
            if (g_app->board == Board::None || g_app->board == Board::Wanted) return;
            g_app->ready = true;
            Later([ok, why] { Loaded(ok, why); });
        });
    };
    ev.note = [](const std::string& what) { Log("note: %s", what.c_str()); };
    ev.aimed = [](float angle) {
        Guard("aim", [&] {
            if (g_app->board != Board::Open) return;
            g_app->haveAim = true;
            g_app->aim = angle;
        });
    };
    ev.fired = [](const Shot& s) {
        Guard("shot", [&] {
            g_app->haveAim = false;     // the shot says it better
            WhileOpen([s] { g_app->match->Fired(s); });
        });
    };
    ev.ticked = [](uint32_t t) { Guard("tick", [&] { WhileOpen([t] { g_app->match->Ticked(t); }); }); };
    ev.input = [](const Input& i) { Guard("input", [&] { WhileOpen([i] { g_app->match->Pressed(i); }); }); };
    ev.settled = [](const Result& r) {
        Guard("result", [&] {
            // At once, not when Match hears of it: a player with two turns in a row could otherwise
            // shoot before that, and the other PC would never see this shot.
            if (g_app->board == Board::Open) { g_app->locked = true; ApplyLock(); LogShot(r); }
            WhileOpen([r] { g_app->match->Settled(r); });
        });
    };
    ev.aborted = [] { Guard("abort", [] { WhileOpen(Aborted); }); };
    ev.closing = OnClosing;
    ev.turn = [] { return g_ready ? Seen().turn : 0u; };
    return ev;
}

// ------------------------------------------------------------- start
void Report(bool ok) {
    const std::wstring name = L"Local\\PegglePvP-" + std::to_wstring(GetCurrentProcessId()) +
                              (ok ? L"-ready" : L"-failed");
    if (HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, name.c_str())) {
        SetEvent(e);
        CloseHandle(e);
    }
}

bool Install() {
    game::Events ev;
    ev.onFrame = AfterTick;
    ev.onDraw = OnDraw;
    std::string error;
    if (!game::Install(ev, error)) { Log("not started: %s", error.c_str()); return false; }
    const DWORD folder = GetFileAttributesW(NextToUs(L"solo").c_str());
    g_solo = folder != INVALID_FILE_ATTRIBUTES && (folder & FILE_ATTRIBUTE_DIRECTORY);
    GameEvents events = g_solo ? solo::Events([](const std::string& s) { Log("%s", s.c_str()); }) : BoardEvents();
    events.closing = OnClosing;
    SetEvents(events);
    g_game = CreateGame(error);
    if (g_closing) return false;
    if (!g_game) {
        game::Uninstall();
        Log("not started, no Duel: %s", error.c_str());
        return false;
    }
    Log("hooks installed");
    if (!error.empty()) Log("note: %s", error.c_str());
    error.clear();
    // The button may draw as soon as its hook is installed, before the
    // picture hooks. Publish the shared coverage check before either.
    widescreen::g_menuCovered = [] {
        return g_ready && g_app && g_app->uiReady && !g_app->broken &&
               pool::screen::Showing();
    };
    if (!game::InstallMenuButton(error)) Log("no main menu button: %s", error.c_str());
    error.clear();
    if (!trace::Install(NextToUs(L"trace"), error)) Log("no recordings: %s", error.c_str());
    error.clear();
    pool::art::SetStep(LogNow);
    if (!pool::art::Install(error)) Log("pool without pictures and sounds: %s", error.c_str());
    if (g_closing) return false;
    // Options checks the original text routine. Widescreen hooks that very routine
    // when enabled at startup, so install the switches before the picture hooks.
    error.clear();
    if (!options::Install(error)) Log("the switches are in the mod's menu, on the page Settings: %s", error.c_str());
    if (g_closing) return false;
    InstallSmooth();
    if (g_closing) return false;
    InstallPicture();
    if (g_closing) return false;
    LoadSignal();
    return true;
}

// As early as possible: Peggle is still showing its loading screen.
void InstallLoading() {
    const bool fast = GetPrivateProfileIntW(L"Loading", L"Fast", 1, NextToUs(L"PegglePvP.ini").c_str()) != 0;
    std::string error;
    if (!loading::Install(fast, [](const char* text) { Log("%s", text); }, error))
        Log("loading screen left alone: %s", error.c_str());
}

DWORD WINAPI Start(void*) {
    bool ok = false;
    try {
        // Before installing the closing callback. A previous run's markers
        // on disk still belong to that run until we have checked them.
        g_closing = false;
        g_morePictures = false;
        g_proving = 0;
        OpenLog();
        WatchForCrash();
        Log("Peggle Duel mod, version %u, protocol %u", kModVersion, static_cast<unsigned>(kProtocolVersion));
        // Stay loaded for good: the hooks point into this DLL.
        HMODULE pinned = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                           reinterpret_cast<LPCWSTR>(&Start), &pinned);
        InstallLoading();
        g_app = new App;
        NewMatch();
        ok = Install();
        std::lock_guard<std::mutex> lock(g_startLock);
        if (g_closing) ok = false;
        g_ready = ok;
    } catch (...) {
        ok = false;
        try { game::Uninstall(); } catch (...) {}
        Log("not started: unexpected error");
    }
    // The launcher also waits on the game itself. Let it report a close
    // during startup instead of announcing a failed install.
    if (g_closing) Log("Peggle closed while the mod was starting");
    else Report(ok);
    return 0;
}

} // namespace
} // namespace duel
} // namespace pvp

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        pvp::duel::g_self = self;
        HANDLE t = CreateThread(nullptr, 0, pvp::duel::Start, nullptr, 0, nullptr);
        if (!t) return FALSE;
        CloseHandle(t);
    }
    return TRUE;
}
