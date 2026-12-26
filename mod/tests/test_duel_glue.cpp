// Runs duel_main.cpp frame by frame with stand-ins for the connection, the match, the menu and
// the game. Every call that reaches one of them is written down, so the checks see that each
// command and event arrives at the right place, once, in order, and never after leaving.
#define NOMINMAX
#include "../src/duel_main.cpp"
#include "switch_fakes.h"
#include "../src/pool/pool_player.h"

#include <algorithm>
#include <cstring>
#include <deque>
#include <stdexcept>
#include <thread>

using Lines = std::vector<std::string>;

namespace pvp { namespace duel {

static int g_checks = 0, g_failed = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static Lines g_calls;
static void Note(const std::string& s) { g_calls.push_back(s); }
static Lines Take() { return std::exchange(g_calls, {}); }
static int Count(const Lines& l, const std::string& s) { return static_cast<int>(std::count(l.begin(), l.end(), s)); }
static bool Is(const Lines& want) {
    const Lines got = Take();
    if (got == want) return true;
    std::printf("  got:");
    for (const std::string& s : got) std::printf(" [%s]", s.c_str());
    std::printf("\n");
    return false;
}

// ------------------------------------------------------------- the game
struct FakeGame {
    GameEvents ev;
    game::Events frame;
    bool shared = true, duel = true, button = true;     // what can be installed
    bool coverageReady = false;
    bool installed = false, open = false, locked = false, inFrame = false, player = true, menuClick = false;
    bool startOk = true, loads = true, closes = true, throwOnSave = false;
    int unsafe = 0;             // opened or closed outside a frame
    int starts = 0, leaves = 0, restored = 0;
    bool reenterUnlock = false, reenterRestore = false;
    LevelRef level;
} f;

enum class CloseAt { None, Hooks, Rate, Surface };
static CloseAt g_closeAt = CloseAt::None;
static void CloseDuring(CloseAt point) {
    if (g_closeAt != point) return;
    g_closeAt = CloseAt::None;
    CHECK(!g_ready);
    // The installer may be paused inside a hook when the game thread
    // runs shutdown. It must not wait for the installer to finish.
    std::thread closing([] { f.ev.closing(); f.ev.closing(); });
    closing.join();
}

namespace {
struct TheGame : IGame {
    bool Start(const Setup& s, const std::array<std::string, kPlayers>& names) override {
        ++f.starts; f.unsafe += !f.inFrame;
        if (!f.startOk) return false;
        if (f.open) f.ev.aborted();     // the old board is closed
        Note("game start " + std::to_string(s.level.stage) + "-" + std::to_string(s.level.level) + " " + names[0] + "," + names[1]);
        f.open = true; f.level = s.level;
        if (f.loads) f.ev.loaded(true, "");
        return true;
    }
    void Leave() override {
        ++f.leaves; f.unsafe += !f.inFrame;
        Note("game leave");
        if (!f.closes) return;
        f.open = false;
        f.ev.aborted();                 // it should not, but this must do no harm
    }
    bool CanShoot() const override { return true; }
    bool Save(State&) override { if (f.throwOnSave) throw std::runtime_error("test"); Note("game save"); return true; }
    bool Load(const State&) override { Note("game load"); return true; }
    void LockInput(bool on) override {
        f.locked = on;
        if (!on && std::exchange(f.reenterUnlock, false)) f.frame.onFrame();
    }
    void ShowScores(const std::array<Score, kPlayers>& s) override { Note("game scores " + std::to_string(s[0].points) + ":" + std::to_string(s[1].points)); }
    void ShowAim(float) override { Note("game aim"); }
    bool Fire(const Shot& s) override { Note("game fire " + std::to_string(s.turn)); return true; }
    void RunTo(uint32_t t) override { Note("game run " + std::to_string(t)); }
    void Play(const Input&) override { Note("game play"); }
    void FireNow() override { Note("game fire now"); }
};
}
} namespace game {
bool Install(const Events& ev, std::string& error) { duel::f.frame = ev; duel::f.installed = duel::f.shared; if (!duel::f.shared) error = "test"; return duel::f.shared; }
void Uninstall() { duel::f.installed = false; duel::f.frame = Events(); }
bool InstallMenuButton(std::string& error) {
    // The real button can draw immediately, before the rest of startup.
    duel::f.coverageReady = widescreen::g_menuCovered && !widescreen::g_menuCovered();
    if (!duel::f.button) error = "test";
    return duel::f.button;
}
void UninstallMenuButton() {
    ++duel::f.restored;
    duel::f.unsafe += !duel::f.inFrame;
    if (std::exchange(duel::f.reenterRestore, false)) duel::f.frame.onFrame();
}
bool HasPlayer() { return duel::f.player; }
static bool g_mainMenu = true;
bool MainMenuFree() { return g_mainMenu; }
static bool g_level = false;
bool InLevel() { return g_level; }
bool TakeMenuClick() { return std::exchange(duel::f.menuClick, false); }
void OpenDuel() { duel::Note("own duel"); }
} namespace duel {
void SetEvents(const GameEvents& ev) { f.ev = ev; }
bool DuelOnScreen() { return f.open; }
} // the looks of Chaos Mode are not here
namespace chaos {
void Draw(void*) {}
void SetShift(bool (*)(void*, float&, float&)) {}
namespace wheel { bool Showing() { return false; } void Draw(void*) {} }
}
namespace duel {
bool Think(int) { return false; }
Thought Thinking(float&) { return Thought::None; }
std::unique_ptr<IGame> CreateGame(std::string& error) {
    CloseDuring(CloseAt::Hooks);
    if (f.duel) return std::make_unique<TheGame>();
    error = "test";
    return nullptr;
}

// ------------------------------------------------------------- the match
static View g_view;                     // what the match says now
static int g_decided = -1, g_decidedAtBye = -1;     // the winner of a game of pool whose balls still roll; what was known of it when the other one left
static IGame* g_table = nullptr;        // the game as the match sees it
static std::vector<Message> g_out;
static Lines g_say;
static std::function<void()> g_onLoaded, g_onFired, g_onSettled, g_onAborted;
static Setup g_chosen;
static uint32_t g_clock = 0xFFFFFF00;   // wraps around during the test
static void Do(const std::function<void()>& f1) { if (f1) f1(); }
static void Say(MsgType t) { Message m; m.type = t; g_out.push_back(m); }

namespace {
struct TheMatch : IMatch {
    explicit TheMatch(IGame& game) {
        g_table = &game; g_view = View(); g_out.clear();
    }
    void Begin(bool host, const std::string& name) override {
        Note((host ? "begin host " : "begin join ") + name);
        g_view.me = host ? 0 : 1; g_view.phase = Phase::Waiting;
    }
    void Connected() override {
        Note("connected"); g_view.phase = Phase::Lobby; Say(MsgType::Hello);
    }
    void Disconnected() override { Note("disconnected"); g_view.phase = Phase::Ended; g_view.end = End::Dropped; }
    void Receive(const Message& m) override {
        Note("receive " + std::to_string(static_cast<int>(m.type)));
        if (m.type == MsgType::Bye) { g_decidedAtBye = g_decided; g_view.phase = Phase::Ended; g_view.end = End::Left; }
    }
    std::vector<Message> TakeMessages() override { return std::exchange(g_out, {}); }
    Lines TakeNotices() override { return std::exchange(g_say, {}); }
    void Update(uint32_t now) override { CHECK(now == g_clock); }
    const View& Get() const override { return g_view; }
    void Choose(const Setup& s) override {
        g_chosen = s; Note("choose " + std::to_string(s.level.stage) + "-" + std::to_string(s.level.level));
    }
    void ChooseCharacter(uint8_t c) override { Note("character " + std::to_string(c)); }
    void Agree() override { Note("agree"); }
    void Leave() override { Note("leave"); g_view.phase = Phase::Offline; g_table->Leave(); if (g_sayBye) { Say(MsgType::Duel); Say(MsgType::Bye); } }
    void Loaded(bool ok, const std::string& why) override {
        Note(ok ? "loaded" : "not loaded: " + why);
        g_view.phase = ok ? Phase::MyTurn : Phase::Lobby;
        Do(g_onLoaded);
    }
    void Aimed(float a) override { Note("aimed " + std::to_string(static_cast<int>(a))); }
    void Ticked(uint32_t t) override { Note("ticked " + std::to_string(t)); }
    void Fired(const Shot& s) override { Note("fired " + std::to_string(static_cast<int>(s.angle))); Say(MsgType::Duel); Do(g_onFired); }
    void Pressed(const Input& i) override { Note("pressed " + std::to_string(i.tick)); }
    void Settled(const Result& r) override { Note("settled " + std::to_string(r.score[0].points)); Do(g_onSettled); }
    void Aborted() override { Note("aborted"); Do(g_onAborted); }
    void PoolWon(int winner, bool ended) override { if (!ended) { g_decided = winner; return; } Note("pool won " + std::to_string(winner)); g_view.phase = Phase::Over; g_view.winner = int8_t(winner); }
    void PoolBroken(End why, const std::string&) override { Note("pool broken"); g_view.phase = Phase::Ended; g_view.end = why; }
    static bool g_sayBye;
};
bool TheMatch::g_sayBye = true;
}
std::unique_ptr<IMatch> CreateMatch(IGame& game) { return std::make_unique<TheMatch>(game); }

// ------------------------------------------------------------- the menu and the connection
static ui::Commands g_cmd;
static std::string g_server;           // the lobby server that the menu was told
static Setup g_first;
static std::string g_shownCode, g_generated, g_notices;
static bool g_throwOnDraw = false;
static NetState g_drawnNet = NetState::Idle;
static std::string g_drawnError;
static options::Switch g_menu[options::Count];         // what the menu was told
static bool g_inPeggle = false;
static int g_everywhere = 0;
static int g_draws = 0, g_shutdowns = 0;
namespace ui {
void Init(void*) {}
void Shutdown() { ++g_shutdowns; }
void Open(bool open) { Note(open ? "menu" : "no menu"); }
void Notice(const std::string& n, bool, NoticeLife) { g_notices += n + "|"; }
void DrawEverywhere(void*) { ++g_everywhere; }
static int g_botLevel = -1;
void SetBotLevel(int level) { g_botLevel = level; }
void SetSwitches(const options::Switch (&now)[options::Count], bool inPeggle) { std::copy(std::begin(now), std::end(now), g_menu); g_inPeggle = inPeggle; }
void Draw(void*, const View&, NetState n, const std::string& e) { ++g_draws; g_drawnNet = n; g_drawnError = e; if (g_throwOnDraw) throw std::runtime_error("test"); }
void SetServer(const std::string& address) { g_server = address; }
static std::string g_defaultServer;
static LobbyList g_list;
void SetDefaultServer(const std::string& address) { g_defaultServer = address; }
void SetLobbies(const LobbyList& l) { g_list = l; }
Commands TakeCommands() { return std::exchange(g_cmd, Commands()); }
void SetCode(const std::string& code) { g_shownCode = code; }
void SetSetup(const Setup& s) { g_first = s; }
void SetFirst(bool (*)(void*, unsigned, uintptr_t, intptr_t)) {}
void Follow() {}
static int g_sees = 0;
void See(const View&, NetState) { ++g_sees; }
}
static bool g_pool = false, g_poolHidden = false;
static int g_poolDraws = 0, g_poolFrames = 0;
static std::shared_ptr<::pool::IPlay> g_play;     // of the online table
static ::pool::screen::Online g_seen;
static ::pool::screen::Wish g_wish = ::pool::screen::Wish::None;
} namespace trace {
static int g_installs = 0;
bool Install(const std::wstring& folder, std::string&) { ++g_installs; return folder.substr(folder.size() - 6) == L"\\trace"; }
void Frame(bool alone) { if (alone && duel::g_app->connected) ++duel::g_failed; }   // no echo while someone is there
} namespace smooth {
bool ShiftOf(void*, float&, float&) { return false; }
static int g_rate = 0;
bool ParseRate(const std::string& text, int& rate) { rate = text == "screen" ? kScreenRate : std::atoi(text.c_str()); return rate >= 0 || rate == kScreenRate; }
static int g_show = 0;
bool ParseShow(const std::string& text, int& way) { way = text == "copy" ? 2 : 0; return text.empty() || way; }
static bool g_installs = true, g_on = false;
static int g_uninstalls = 0;
static const char* g_problem = "";
bool Install(int rate, int show, std::string& error) {
    if (!g_installs) { error = "Test."; return false; }
    g_rate = rate; g_show = show; g_on = true;
    duel::CloseDuring(duel::CloseAt::Rate);
    return true;
}
void Uninstall() { g_uninstalls += g_on; g_on = false; }
static int g_screen = 240, g_looks = 0;
int ScreenRate() { return g_screen; }
void Follow() {}
void LookAgain() { ++g_looks; }
int Rate() { return g_on ? (g_rate == kScreenRate ? 240 : g_rate) : 0; }
static int g_ticks = 0;
static bool g_throwOnTick = false;
void Tick() { ++g_ticks; if (g_throwOnTick) throw std::runtime_error("test"); }
const char* Problem() { return g_problem; }
std::string Report() { return {}; }
void Restart() {}
bool TakeRefused() { return false; }
static bool (*g_table)() = nullptr;
void SetTable(bool (*showing)()) { g_table = showing; }
bool BetweenTicks() { return g_on && g_table && g_table(); }
static void* (*g_surface)(void*) = nullptr;
void SetDrawSurface(void* (*of)(void*)) { g_surface = of; }
} namespace bigsurface {
static Size g_size;
static int g_installs = 0;
static std::string g_news;
bool Parse(const std::string& text, Size& size) {
    size = {};
    if (text == "screen") size.w = size.h = kAsShown;
    else if (text == "1440x1080") size = {1440, 1080};
    return text.empty() || size.w;
}
static std::wstring g_folder;
bool Install(Size wanted, const std::wstring& pictures, std::string&) {
    g_folder = pictures; g_size = wanted; ++g_installs;
    duel::CloseDuring(duel::CloseAt::Surface);
    return true;
}
void* DrawSurface(void* display) { return display; }
bool Active() { return false; }
std::string News() { return std::exchange(g_news, std::string()); }
} } namespace pool {
namespace art { static bool (*g_larger)() = nullptr; void SetLarger(bool (*larger)()) { g_larger = larger; } }
namespace screen {
using namespace pvp::duel;
static bool g_between = false;
void Open(uint32_t) { g_pool = true; Note("pool"); }
void Close() { g_play.reset(); if (std::exchange(g_pool, false)) Note("no pool"); }
void OpenOnline(std::shared_ptr<IPlay> play, uint32_t, const Online& now) { g_play = std::move(play); g_seen = now; g_pool = true; Note("table"); }
void SetOnline(const Online& now) { g_seen = now; }
Wish TakeWish() { return std::exchange(g_wish, Wish::None); }
Tuning LastTuning() { return {2000, 1500, 1400}; }
bool IsOpen() { return g_pool; }
bool Showing() { return g_pool && !g_poolHidden; }
bool OnInput(void*, unsigned, uintptr_t, intptr_t) { return false; }
void Frame() { ++g_poolFrames; }
void Draw(void*, bool between) { ++g_poolDraws; g_between = between; }
static bool g_failedScreen = false;
bool TakeReport(Report& r) { r.failed = std::exchange(g_failedScreen, false); return r.failed; }
}
namespace art { bool Install(std::string&) { return true; } void SetStep(void (*)(const char*)) {} }
} namespace pvp { std::string GenerateJoinCode() { return duel::g_generated; }
static bool g_keep = false;             // the lobby waits for the next guest
static uint32_t g_guests = 1;
static uint32_t g_accepted = 0;
static bool g_replaceInPoll = false;
static std::string g_netError = "test error";
static LobbyList g_answer;              // of the lobby server
static std::vector<std::string> g_asked;
struct TheBrowser : ILobbyBrowser {
    ~TheBrowser() override { g_asked.push_back("gone"); }
    void Ask(const std::string& server, uint16_t port) override { g_asked.push_back(server + ":" + std::to_string(port)); }
    LobbyList Get() const override { return g_answer; }
};
std::unique_ptr<ILobbyBrowser> CreateLobbyBrowser() { return std::make_unique<TheBrowser>(); }
namespace duel {

static std::deque<Message> g_toUs;
static std::vector<Message> g_poolSent;
static NetState g_state = NetState::Idle;
static std::string g_code;
static bool g_local = false, g_openOk = true;
static uint16_t g_port = 0;
namespace {
struct TheNet : INet {
    ~TheNet() override { Note("net gone"); }
    bool SetJoinCode(const std::string& code) override { g_code = code; return code != "bad"; }
    void SetLocalOnly(bool on) override { g_local = on; }
    bool Host(uint16_t port) override { Note("host"); g_port = port; g_state = NetState::Listening; return g_openOk; }
    bool Join(const std::string& to, uint16_t port) override { Note("join " + to); g_port = port; g_state = NetState::Connecting; return g_openOk; }
    void Send(const Message& m) override {
        if (g_accepted && g_accepted != g_guests) return;
        if (m.type == MsgType::Pool) { CHECK(g_out.empty()); g_poolSent.push_back(m); return; } /* the match always first */
        Note("send " + std::to_string(static_cast<int>(m.type)));
    }
    bool Poll(Message& out) override {
        if (std::exchange(g_replaceInPoll, false)) {
            ++g_guests;
            g_toUs.clear();
            g_toUs.emplace_back().type = MsgType::Hello;
        }
        if (g_accepted && g_accepted != g_guests) return false;
        if (g_toUs.empty()) return false;
        out = g_toUs.front(); g_toUs.pop_front();
        return true;
    }
    bool Lobby(bool create, const LobbyPlace& p) override {
        Note(std::string(create ? "create " : "enter ") + p.server + " " + p.name + " " + p.password);
        g_port = p.port; g_state = NetState::Connecting; return g_openOk;
    }
    NetState State() const override { return g_state; }
    std::string Error() const override { return g_netError; }
    void Close() override { Note("close"); g_state = NetState::Closed; }
    void SetLobbyGame(LobbyGame game) override { g_game_ = game; }
    void KeepLobby(bool on) override { g_keep = on; }
    void SendAway(uint32_t guest, bool forGood) override { if (g_state != NetState::Connected || guest != g_guests) return; Note(forGood ? "send away for good" : "send away"); g_state = NetState::Listening; }
    uint32_t Guests() const override { return g_guests; }
    uint32_t AcceptGuest() override { return g_accepted = g_guests; }
    LobbyGame g_game_ = LobbyGame::Later;
};
}
} std::unique_ptr<INet> CreateNet() { return std::make_unique<duel::TheNet>(); }
namespace duel {

// ------------------------------------------------------------- driving it
static void Frames(int n = 1, bool draw = true) {
    for (int i = 0; i < n; ++i) {
        f.inFrame = true; f.frame.onFrame(); f.inFrame = false;
        CHECK(f.unsafe == 0);
        if (draw && f.frame.onDraw) f.frame.onDraw(nullptr);
        g_clock += 10;
    }
}
static std::string LogText() {
    std::string text;
    if (std::FILE* file = _wfsopen(NextToUs(L"PegglePvP.log").c_str(), L"r", _SH_DENYNO)) {
        char line[300];
        while (std::fgets(line, sizeof line, file)) text += line;
        std::fclose(file);
    }
    return text;
}
static void Fresh() {
    g_closing = false; g_ready = true;         // a new running game after a shutdown
    delete g_app;
    g_app = new App;
    NewMatch();
    pool::screen::Close(); g_wish = pool::screen::Wish::None; g_poolSent.clear();
    g_app->uiReady = true;
    const GameEvents ev = f.ev;
    const game::Events frame = f.frame;
    f = FakeGame(); f.ev = ev; f.frame = frame; f.installed = true;
    g_onLoaded = g_onFired = g_onSettled = g_onAborted = nullptr;
    TheMatch::g_sayBye = g_openOk = true;
    g_throwOnDraw = false;
    g_accepted = 0; g_replaceInPoll = false;
    g_cmd = ui::Commands(); g_toUs.clear(); g_say.clear(); g_state = NetState::Idle;
    g_generated = "K7PM4"; g_notices.clear();
    g_keep = false; g_guests = 1; g_netError = "test error"; g_answer = LobbyList(); g_asked.clear(); ui::g_list = LobbyList();
    Take();
}
static void Lobby(bool host = true) {
    Fresh();
    (host ? g_cmd.host : g_cmd.join) = true;
    g_cmd.code = "ACDEF";
    Frames(); g_state = NetState::Connected; Frames(2);
    CHECK(g_view.phase == Phase::Lobby && !f.locked && !f.open);
    Take();
}
static void StartGame(int level = 3) {  // what the match does once both have agreed
    Setup s; s.level.level = level;
    g_view.setup = s; g_view.phase = Phase::Loading;
    CHECK(g_table->Start(s, {"A", "B"}));
}
static void Playing(bool host = true) {
    Lobby(host);
    g_onLoaded = [] { g_table->LockInput(false); };
    StartGame(); Frames(2);
    CHECK(Is({"game start 0-3 A,B", "no menu", "loaded"}) && f.open && !f.locked && g_app->board == Board::Open);
}
static bool Normal() { return !f.open && !f.locked && g_app->board == Board::None; }    // an ordinary game again
static void Bye() { Message m; m.type = MsgType::Bye; g_toUs.push_back(m); }
static void Shoot(int angle) { Shot s; s.angle = static_cast<float>(angle); f.ev.fired(s); }
static void Settle(int points) { Result r; r.score[0].points = points; f.ev.settled(r); }
static void Quiet() {                   // nothing on the board reaches the match any more
    Take();
    f.ev.aimed(1); Shoot(2); f.ev.ticked(1); f.ev.input({}); Settle(3); f.ev.aborted();
    Frames();
    CHECK(Is({}));
}

// ------------------------------------------------------------- tests
static void TestInstall() {
    std::printf("installing: all of it or nothing, and nothing runs before it is done\n");
    const auto start = [] {
        g_ready = false; g_app = nullptr; f.installed = false; g_game.reset();
        widescreen::g_menuCovered = nullptr;
        if (g_log) std::fclose(g_log);
        Start(nullptr);
        return g_ready.load();
    };
    f.shared = false; CHECK(!start() && !f.installed);
    f.shared = true; f.duel = false; CHECK(!start() && !f.installed && !f.frame.onFrame && !g_game);
    g_morePictures = true;      // the installer can have enabled this before publishing g_ready
    AfterTick(); OnDraw(nullptr); CHECK(g_draws == 0 && smooth::g_ticks == 0);
    g_morePictures = false;
    f.duel = true; f.button = false; CHECK(start() && f.installed && f.coverageReady); // F8 still works
    f.button = true; CHECK(start() && f.installed && f.coverageReady);
    CHECK(LogText().find("hooks installed") != std::string::npos && LogText().find("no recordings") == std::string::npos && trace::g_installs);
    const std::wstring ini = NextToUs(L"PegglePvP.ini");
    std::printf("closing during install: no callbacks or false crash warnings on the next start\n");
    const std::wstring prefix = L"Local\\PegglePvP-" + std::to_wstring(GetCurrentProcessId());
    HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, (prefix + L"-ready").c_str());
    HANDLE failed = CreateEventW(nullptr, FALSE, FALSE, (prefix + L"-failed").c_str());
    CHECK(ready && failed);
    for (auto point : {CloseAt::Hooks, CloseAt::Rate, CloseAt::Surface}) {
        WritePrivateProfileStringW(L"Picture", L"PerSecond", L"screen", ini.c_str());
        WritePrivateProfileStringW(L"Picture", L"Surface", L"screen", ini.c_str());
        g_closeAt = point;
        CHECK(!start() && g_closeAt == CloseAt::None);
        CHECK(WaitForSingleObject(ready, 0) == WAIT_TIMEOUT && WaitForSingleObject(failed, 0) == WAIT_TIMEOUT);
        Prove();   // even the last line of a picture install in flight must not re-arm the marker
        CHECK(PictureSetting(L"Running").empty() && PictureSetting(L"Starting").empty());
        const int ticks = smooth::g_ticks;
        AfterTick(); OnDraw(nullptr);
        CHECK(!g_ready && smooth::g_ticks == ticks && !g_morePictures && !g_proving);
        CHECK(start() && g_morePictures && g_sharp && !g_pictureStopped && !g_picturesStopped);
        CHECK(WaitForSingleObject(ready, 0) == WAIT_OBJECT_0);
        CHECK(PictureSetting(L"Running") == "1" && PictureSetting(L"Starting") == "1");
        f.ev.closing();
        AfterTick(); OnDraw(nullptr);
        CHECK(!g_ready && smooth::g_ticks == ticks && PictureSetting(L"Running").empty() && PictureSetting(L"Starting").empty());
        DeleteFileW(ini.c_str());
    }
    f.shared = false;
    CHECK(!start() && WaitForSingleObject(failed, 0) == WAIT_OBJECT_0);
    f.shared = true;
    CloseHandle(failed); CloseHandle(ready);
    // A clean close before reading the file cannot clear the last run's
    // genuine crash markers. The next full startup should act on them.
    for (const auto* key : {L"Running", L"Starting"})
        WritePrivateProfileStringW(L"Picture", key, L"1", ini.c_str());
    for (const auto* key : {L"PerSecond", L"Surface"})
        WritePrivateProfileStringW(L"Picture", key, L"screen", ini.c_str());
    g_closeAt = CloseAt::Hooks;
    CHECK(!start() && PictureSetting(L"Running") == "1" && PictureSetting(L"Starting") == "1");
    CHECK(start() && g_pictureStopped && g_picturesStopped && !g_morePictures && !g_sharp);
    DeleteFileW(ini.c_str());
    // More pictures only with a setting that makes sense
    const auto rate = [&](const wchar_t* text) {
        WritePrivateProfileStringW(L"Picture", L"PerSecond", text, ini.c_str());
        WritePrivateProfileStringW(L"Picture", L"Running", nullptr, ini.c_str());    // Peggle ended as it should
        smooth::g_rate = 0;
        CHECK(start());
        return smooth::g_rate;
    };
    CHECK(rate(nullptr) == smooth::kScreenRate && smooth::g_show == 2 && rate(L"0") == 0 && rate(L"240") == 240);      // on until the player says something else
    CHECK(rate(L"-5") == 0 && LogText().find("the setting must be") != std::string::npos);
    CHECK(rate(L"a line that is much longer than any sensible value") == 0);
    WritePrivateProfileStringW(L"Picture", L"Show", L"copy", ini.c_str());
    CHECK(rate(L"240") == 240 && smooth::g_show == 2 && g_morePictures);
    WritePrivateProfileStringW(L"Picture", L"Show", L"fast", ini.c_str());
    CHECK(rate(L"240") == 240 && smooth::g_show == 0 && LogText().find("Show must be") != std::string::npos);
    DeleteFileW(ini.c_str());
    g_morePictures = false;
    CHECK(start() && g_morePictures);
    // A larger drawing surface unless the settings say otherwise
    const auto surface = [&](const wchar_t* text) {
        WritePrivateProfileStringW(L"Picture", L"Surface", text, ini.c_str());
        WritePrivateProfileStringW(L"Picture", L"Starting", nullptr, ini.c_str());
        bigsurface::g_size = {}; bigsurface::g_installs = 0; g_largeSurface = false; smooth::g_surface = nullptr;
        CHECK(start());
        return bigsurface::g_size;
    };
    CHECK(surface(L"off").w == 0 && !bigsurface::g_installs && !g_largeSurface && !smooth::g_surface);
    for (const wchar_t* none : {static_cast<const wchar_t*>(nullptr), L""}) CHECK(surface(none).w == bigsurface::kAsShown && bigsurface::g_installs == 1 && g_largeSurface);
    CHECK(surface(L"screen").w == bigsurface::kAsShown && bigsurface::g_installs == 1 && g_largeSurface && smooth::g_surface && pool::art::g_larger == &bigsurface::Active);
    CHECK(bigsurface::g_folder == NextToUs(L"sharp"));
    CHECK(surface(L"1440x1080").h == 1080 && g_largeSurface);
    CHECK(surface(L"huge").w == 0 && !bigsurface::g_installs && !g_largeSurface && LogText().find("the setting must be off, screen") != std::string::npos);
    bigsurface::g_news = "larger drawing surface: a first line\nand a second\n";
    CHECK(surface(L"screen").w && LogText().find("a first line") == std::string::npos);
    AfterTick();
    CHECK(LogText().find("larger drawing surface: a first line") != std::string::npos && LogText().find("and a second") != std::string::npos);
    DeleteFileW(ini.c_str());
    g_largeSurface = false;
    CHECK(start() && g_largeSurface);
    g_now = [] { return g_clock; };
    Take();

    std::printf("more pictures: switched in the menu, kept for the next start, and off after a Peggle that did not end as it should\n");
    const auto line = [&](const wchar_t* name) { wchar_t text[32]; GetPrivateProfileStringW(L"Picture", name, L"-", text, 32, ini.c_str()); return std::wstring(text); };
    const auto restart = [&] { smooth::g_on = false; smooth::g_rate = 0; smooth::g_show = 0; g_notices.clear(); const bool ok = start(); g_app->uiReady = true; Greet(); Frames(4); return ok; };   // without a window to find
    StopPictures(false); DeleteFileW(ini.c_str()); smooth::g_on = false; smooth::g_uninstalls = 0;
    WritePrivateProfileStringW(L"Picture", L"PerSecond", L"0", ini.c_str());
    CHECK(restart() && !g_morePictures && !g_menu[options::Uncap].on && line(L"PerSecond") == L"0" && line(L"Running") == L"-");
    CHECK(g_notices.find("Uncap") == std::string::npos);
    g_cmd.want[options::Uncap] = 0; Frames(2); CHECK(!smooth::g_on && smooth::g_uninstalls == 0 && line(L"PerSecond") == L"0" && g_notices.find("Uncap") == std::string::npos);  // it is off already
    g_cmd.want[options::Uncap] = 1; Frames(2);
    CHECK(g_morePictures && smooth::g_on && smooth::g_rate == smooth::kScreenRate && smooth::g_show == 2 && g_menu[options::Uncap].on);
    CHECK(line(L"PerSecond") == L"screen" && line(L"Show") == L"copy" && line(L"Running") == L"1" && g_notices.find("Uncap Framerate: on|") != std::string::npos);
    CHECK(LogText().find("turned on by the player") != std::string::npos);
    g_cmd.want[options::Uncap] = 1; Frames(2); CHECK(smooth::g_uninstalls == 0 && g_notices.find("on|") == g_notices.rfind("on|"));      // once
    smooth::g_problem = "the display sets the pace of the game"; Frames(2); CHECK(g_menu[options::Uncap].on);
    smooth::g_problem = "";
    for (int hz : {0, 59, 60, 100, 101, 144}) { smooth::g_screen = hz; Frames(1); CHECK(g_menu[options::Uncap].note.empty() == (!hz || hz > 100)); }
    smooth::g_screen = 240;
    g_cmd.want[options::Uncap] = 0; Frames(2);
    CHECK(!g_morePictures && !smooth::g_on && smooth::g_uninstalls == 1 && !g_menu[options::Uncap].on && line(L"PerSecond") == L"0" && line(L"Running") == L"-");
    CHECK(line(L"Show") == L"copy" && g_notices.find("Uncap Framerate: off|") != std::string::npos && LogText().find("turned off by the player") != std::string::npos);
    CHECK(restart() && !g_morePictures && !smooth::g_on && line(L"PerSecond") == L"0");                 // off stays off
    g_cmd.want[options::Uncap] = 1; Frames(2); CHECK(g_morePictures && line(L"Running") == L"1");
    f.ev.closing(); CHECK(line(L"Running") == L"-" && line(L"PerSecond") == L"screen" && smooth::g_uninstalls == 1);      // Peggle ends as it should
    CHECK(restart() && g_morePictures && smooth::g_on && smooth::g_rate == smooth::kScreenRate && smooth::g_show == 2 && line(L"Running") == L"1" && g_menu[options::Uncap].on);
    CHECK(g_notices.find("Uncap") == std::string::npos);
    // Peggle is ended from outside, or crashes: the line is still there at the next start, which goes without them and says so.
    CHECK(restart() && !g_morePictures && !smooth::g_on && line(L"PerSecond") == L"0" && line(L"Running") == L"-" && line(L"Show") == L"copy");
    CHECK(!g_menu[options::Uncap].on && g_notices.find("Uncap Framerate is off: Peggle did not close normally") != std::string::npos);
    CHECK(LogText().find("off from now on, because Peggle did not end normally") != std::string::npos);
    CHECK(restart() && !g_morePictures && g_notices.find("Uncap") == std::string::npos);     // said once
    g_cmd.want[options::Uncap] = 1; Frames(2); CHECK(g_morePictures && line(L"PerSecond") == L"screen");          // and the player may try again
    g_cmd.want[options::Uncap] = 0; Frames(2);
    // A line by hand counts too, and so does the way to show them that it names.
    WritePrivateProfileStringW(L"Picture", L"PerSecond", L"300", ini.c_str()); WritePrivateProfileStringW(L"Picture", L"Show", nullptr, ini.c_str());
    CHECK(restart() && smooth::g_rate == 300 && smooth::g_show == 0 && line(L"Running") == L"1" && line(L"Show") == L"-");
    CHECK(restart() && !g_morePictures && line(L"PerSecond") == L"0");
    // A Peggle whose code is not the known one: it stays off, the settings stay as they are, and the page says why.
    smooth::g_installs = false;
    g_cmd.want[options::Uncap] = 1; Frames(2);
    CHECK(!g_morePictures && !g_menu[options::Uncap].on && g_notices.find("Uncap Framerate doesn't work here") != std::string::npos && line(L"PerSecond") == L"0" && line(L"Running") == L"-");
    WritePrivateProfileStringW(L"Picture", L"PerSecond", L"screen", ini.c_str());
    CHECK(restart() && !g_morePictures && line(L"PerSecond") == L"screen" && line(L"Running") == L"-");
    smooth::g_installs = true;
    DeleteFileW(ini.c_str());
    CHECK(restart() && g_morePictures);
    StopPictures(false); smooth::g_on = false;

    std::printf("the player's switches: Peggle's window or our page, saved, and the way back\n");
    using namespace options;
    const auto on = [&](Which w) { return g_menu[w].on && g_shown[w].on; };
    const auto off = [&](Which w) { return !g_menu[w].on && !g_shown[w].on; };
    // The starting values, in a normal window
    borderless::g_full = false; bigsurface::g_installs = 0; bigsurface::g_larger = -1; g_largeSurface = false;
    DeleteFileW(ini.c_str());
    CHECK(restart() && g_inPeggle && on(Borderless) && on(Sharper) && on(Uncap) && on(Signal) && off(Widescreen) && off(ClassicFrame));
    CHECK(bigsurface::g_installs == 1 && !borderless::g_wanted && !options::g_fullTicked && line(L"Surface") == L"-" && line(L"PerSecond") == L"-" && line(L"Borderless") == L"-");
    g_cmd.want[Uncap] = 0; g_cmd.want[Sharper] = 0; Frames(2); CHECK(line(L"PerSecond") == L"0" && line(L"Surface") == L"off");
    game::g_mainMenu = true; Frames(kProvenTicks + 5); CHECK(line(L"Starting") == L"-");
    options::Uninstall(); bigsurface::g_installs = 0; bigsurface::g_larger = -1; g_notices.clear();
    CHECK(restart() && on(Borderless) && off(Sharper) && off(Uncap));                                       // what the player chose stays
    CHECK(!bigsurface::g_installs && line(L"Starting") == L"-");
    CHECK(g_menu[Borderless].why.empty() && g_menu[Sharper].why.empty() && g_menu[Sharper].note == "Not in a normal window.");
    // Sharp Pictures: on and off at once, with a word on the screen
    g_clicked[Sharper] = 1; Frames(2);
    CHECK(on(Sharper) && bigsurface::g_installs == 1 && bigsurface::g_larger == 1 && line(L"Surface") == L"screen" && line(L"Starting") == L"1" && bigsurface::g_window == &borderless::Picture);
    CHECK(g_notices.find("Sharp Pictures: on|") != std::string::npos);
    g_cmd.want[Sharper] = 0; Frames(2); CHECK(off(Sharper) && bigsurface::g_larger == 0 && line(L"Surface") == L"off" && g_notices.find("Sharp Pictures: off|") != std::string::npos);
    g_cmd.want[Sharper] = 1; Frames(2); CHECK(on(Sharper) && bigsurface::g_larger == 1 && bigsurface::g_installs == 1);
    // Widescreen: with Sharp Pictures, and without them on the same large surface
    g_cmd.want[Widescreen] = 1; Frames(2); CHECK(on(Widescreen) && widescreen::g_on && bigsurface::g_installs == 1 && bigsurface::g_larger == 1 && line(L"Widescreen") == L"1");
    CHECK(widescreen::g_folder == NextToUs(L"wide") && g_notices.find("Widescreen: on|") != std::string::npos);
    g_clicked[Widescreen] = 0; Frames(2); CHECK(off(Widescreen) && !widescreen::g_on && line(L"Widescreen") == L"0" && on(Sharper));
    // The extra checkbox is in the existing third row. It can start wide by itself.
    g_clicked[ClassicFrame] = 1; Frames(2);
    CHECK(on(Widescreen) && on(ClassicFrame) && widescreen::Classic() && line(L"ClassicFrame") == L"1" && line(L"Widescreen") == L"1");
    g_clicked[Widescreen] = 0; Frames(2);
    CHECK(off(Widescreen) && off(ClassicFrame) && !widescreen::g_on && line(L"ClassicFrame") == L"1");
    g_cmd.want[Widescreen] = 1; Frames(2);
    CHECK(on(Widescreen) && on(ClassicFrame) && widescreen::g_on && widescreen::Classic());
    WritePrivateProfileStringW(L"Picture", L"Widescreen", L"1", ini.c_str()); WritePrivateProfileStringW(L"Picture", L"Surface", L"off", ini.c_str());
    WritePrivateProfileStringW(L"Picture", L"Starting", nullptr, ini.c_str());
    bigsurface::g_installs = 0; bigsurface::g_larger = -1;
    options::Uninstall();
    CHECK(restart() && on(Widescreen) && widescreen::g_on && off(Sharper) && bigsurface::g_installs == 1 && bigsurface::g_larger == 0 && line(L"Starting") == L"1");
    CHECK(widescreen::g_optionsReady && g_inPeggle && on(ClassicFrame) && widescreen::Classic());
    g_cmd.want[ClassicFrame] = 0; Frames(2);
    CHECK(on(Widescreen) && off(ClassicFrame) && !widescreen::Classic() && line(L"ClassicFrame") == L"0" && line(L"Widescreen") == L"1");
    CHECK(restart() && off(Widescreen) && !widescreen::g_on && line(L"Widescreen") == L"0" && g_notices.find("Peggle's own picture again") != std::string::npos);   // that start did not get to the menu
    g_cmd.want[Sharper] = 1; Frames(2); CHECK(on(Sharper) && bigsurface::g_larger == 1);
    // Peggle's own full screen becomes the borderless one, and Alt+Enter leads back. F11 does both
    const auto fills = [&](bool way) { return options::g_fullTicked && borderless::g_wanted == way && borderless::g_full == !way && line(L"Borderless") == (way ? L"1" : L"0"); };
    const auto window = [&] { return !options::g_fullTicked && !borderless::g_wanted && !borderless::g_full && line(L"Borderless") == L"0"; };
    borderless::g_full = true; Frames(3); CHECK(on(Borderless) && fills(true) && borderless::g_toWindow == 1 && g_menu[Sharper].note.empty());
    borderless::g_full = true; Frames(3); CHECK(on(Borderless) && window() && !g_menu[Sharper].note.empty());
    g_cmd.fullscreen = true; Frames(3); CHECK(fills(true)); g_cmd.fullscreen = true; Frames(3); CHECK(window());
    // The switch Borderless only says which way
    g_cmd.want[Borderless] = 0; Frames(3); CHECK(off(Borderless) && window() && line(L"OwnFullscreen") == L"1");
    g_cmd.fullscreen = true; Frames(3); CHECK(fills(false));
    g_cmd.want[Borderless] = 1; Frames(3); CHECK(on(Borderless) && fills(true) && line(L"OwnFullscreen") == L"0");
    g_cmd.want[Borderless] = 0; Frames(3); CHECK(off(Borderless) && fills(false));
    // Both at once, as Peggle's window asks for them
    options::g_clickedFull = 0; g_clicked[Borderless] = 1; Frames(3); CHECK(on(Borderless) && window());
    options::g_clickedFull = 1; g_clicked[Borderless] = 1; Frames(3); CHECK(on(Borderless) && fills(true));
    // The start is proven at the menu, not before; a start that was not goes with the usual picture, once
    game::g_mainMenu = false; Frames(kProvenTicks + 5); CHECK(line(L"Starting") == L"1");
    game::g_mainMenu = true; Frames(kProvenTicks - 5); CHECK(line(L"Starting") == L"1"); Frames(10); CHECK(line(L"Starting") == L"-");
    bigsurface::g_installs = 0; borderless::g_wanted = false; game::g_mainMenu = false;
    CHECK(restart() && on(Sharper) && on(Borderless) && borderless::g_wanted && options::g_fullTicked && bigsurface::g_installs == 1 && line(L"Starting") == L"1");
    bigsurface::g_installs = 0; borderless::g_wanted = false;
    CHECK(restart() && off(Sharper) && off(Borderless) && !bigsurface::g_installs && !borderless::g_wanted);
    CHECK(line(L"Starting") == L"-" && line(L"Surface") == L"off" && line(L"Borderless") == L"0" && line(L"OwnFullscreen") == L"1" && g_notices.find("Peggle's own picture again") != std::string::npos);
    CHECK(restart() && g_notices.find("own picture") == std::string::npos);
    g_cmd.want[Borderless] = 1; g_cmd.fullscreen = true; Frames(2); CHECK(line(L"Starting") == L"1"); f.ev.closing(); CHECK(line(L"Starting") == L"-" && line(L"Borderless") == L"1");       // closed as it should
    // Refused on this screen: off again, and said
    borderless::g_refuse = "No."; CHECK(restart()); Frames(3);
    CHECK(off(Borderless) && fills(false) && line(L"OwnFullscreen") == L"0" && g_notices.find("Borderless doesn't work here") != std::string::npos);       // Peggle's own instead
    borderless::g_refuse.clear(); g_cmd.want[Borderless] = 1; Frames(3); CHECK(on(Borderless) && fills(true));               // on another one it may
    g_cmd.fullscreen = true; Frames(3); CHECK(window());
    borderless::g_small = true; Frames(2); CHECK(!g_menu[Borderless].why.empty()); borderless::g_small = false;
    // Without the files, and with a Peggle that is not the known one
    WritePrivateProfileStringW(L"Picture", L"Surface", L"screen", ini.c_str()); WritePrivateProfileStringW(L"Picture", L"Starting", nullptr, ini.c_str());
    bigpictures::g_files = false; bigsurface::g_installs = 0; borderless::g_known = false; options::g_known = false;
    CHECK(restart()); Frames(200);
    CHECK(!g_inPeggle && off(Sharper) && g_menu[Sharper].why == "The picture files are not there." && !bigsurface::g_installs && !g_menu[Borderless].why.empty());
    CHECK(LogText().find("on the page Settings: Another window.") != std::string::npos);
    g_cmd.want[ClassicFrame] = 1; Frames(2);
    CHECK(!g_inPeggle && on(Widescreen) && on(ClassicFrame) && off(Sharper) && bigsurface::g_installs == 1);
    bigpictures::g_files = borderless::g_known = options::g_known = true;
    g_cmd.display = true; Frames(2); CHECK(smooth::g_looks == 1);
    DeleteFileW(ini.c_str());
    CHECK(restart() && g_inPeggle);
    game::g_mainMenu = true;
    Take();
}

static void TestCommands() {
    std::printf("commands: each reaches its place once\n");
    Fresh();
    g_cmd.host = true; g_cmd.name = "Ann"; g_cmd.code = "ACDEF"; g_cmd.port = 29520; Frames(3);
    CHECK(Is({"begin host Ann", "host"}) && g_code == "ACDEF" && g_local && g_port == 29520);
    g_state = NetState::Connected; Frames(3);
    CHECK(Is({"connected", "choose 0-0", "send 1"}) && g_chosen.level.seed);
    g_cmd.chose = true; g_cmd.setup.level = {4, 2, 0}; g_cmd.setup.inOrder = true; g_cmd.agree = true; Frames(3);
    CHECK(Is({"choose 4-2", "agree"}) && g_chosen.inOrder);     // agrees to the new one
    g_cmd.agree = true; Frames(3); CHECK(Is({"agree"}));
    f.menuClick = true; Frames(3); CHECK(Is({"menu"}));
    g_cmd.ownDuel = true; Frames(3); CHECK(Is({"own duel"}));
    g_cmd.leave = true; Frames(3);
    CHECK(Is({"leave", "send 16", "send 9", "close", "net gone"}) && g_view.phase == Phase::Offline && !g_app->net);
    g_cmd.leave = true; g_cmd.agree = true; Frames(3); CHECK(Is({}));
    const auto covered = [] { return widescreen::g_menuCovered && widescreen::g_menuCovered(); };
    CHECK(!covered());
    {   // the pool table: drawn instead of the menu, and closed by anything that needs the game
        g_cmd.pool = true; Frames(); CHECK(Is({"pool"}));
        CHECK(covered());
        g_app->uiReady = false; CHECK(!covered()); g_app->uiReady = true;
        g_app->broken = true; CHECK(!covered()); g_app->broken = false;
        const int draws = g_draws, pool = g_poolDraws, frames = g_poolFrames;
        Frames(3); CHECK(g_draws == draws && g_poolDraws == pool + 3 && g_poolFrames == frames + 3);
        for (const bool more : {false, true}) { const bool was = std::exchange(smooth::g_on, more); Frames(1); CHECK(pool::screen::g_between == more && smooth::g_table); smooth::g_on = was; }
        const int pool2 = g_poolDraws;
        g_poolHidden = true; Frames(2); CHECK(!covered() && g_draws == draws + 2 && g_poolDraws == pool2); g_poolHidden = false;
        CHECK(covered());
        g_cmd.ownDuel = true; Frames(); CHECK(Is({"no pool", "own duel"}));
        g_cmd.pool = true; Frames(); Take();
        g_cmd.join = true; Frames(); CHECK(Take()[0] == "no pool" && !g_pool);
        Fresh(); g_cmd.pool = true; Frames(); Take();
        g_throwOnDraw = true; g_poolHidden = true; Frames(2); CHECK(g_app->broken && !g_pool); g_poolHidden = false;
        Fresh();
    }

    std::printf("commands: a match that leaves without a word still says goodbye, once\n");
    Lobby(); TheMatch::g_sayBye = false; g_cmd.leave = true; Frames(3); CHECK(Is({"leave", "send 9", "close", "net gone"}));

    std::printf("commands: a choice made too early waits, and the joiner only sends a character\n");
    Fresh(); g_cmd.join = true; g_cmd.address = "there"; g_cmd.chose = true; g_cmd.setup.character = {7, 5}; Frames(3);
    CHECK(Is({"begin join Player", "join there"}) && !g_local);
    g_state = NetState::Connected; Frames(3); CHECK(Is({"connected", "character 5", "send 1"}));
    Playing(); g_cmd.chose = true; g_cmd.setup.level = {1, 1, 0}; Frames(5); CHECK(Is({}));
    g_view.phase = Phase::Over; Frames(5); CHECK(Is({"choose 1-1"}));

    std::printf("commands: hosting anew ends the old match first\n");
    Lobby(); g_cmd.host = true; g_cmd.name = std::string(40, 'x'); g_cmd.code = "ACDEF"; Frames(2);
    CHECK(Is({"leave", "send 16", "send 9", "close", "net gone", "begin host " + std::string(24, 'x'), "host"}));

    std::printf("guest Ready follows only the game and rules that were shown\n");
    Lobby(false);
    const auto ready = [] { g_cmd.agree = true; g_cmd.setup = g_view.setup; ++g_view.setup.id; };
    ready(); g_view.setup.rules[BestOf] = 1; Frames(); CHECK(Is({}));
    ready(); g_view.setup.character[0] = 1; Frames(); CHECK(Is({}));
    ready(); g_view.setup.character[1] = 1; Frames(); CHECK(Is({"agree"}));
    ready(); g_view.setup.rules[RandomLevel] = 1; Frames(); CHECK(Is({}));
    ready(); ++g_view.setup.level.stage; Frames(); CHECK(Is({"agree"}));
    ready(); Frames(); CHECK(Is({"agree"}));

    std::printf("join codes: a bad one opens nothing, and hosting always has one\n");
    for (bool host : {true, false}) {
        Fresh(); (host ? g_cmd.host : g_cmd.join) = true; g_cmd.code = "bad"; Frames(3);
        const Lines l = Take(); CHECK(!Count(l, "host") && !Count(l, "join ") && !g_app->net && g_view.phase == Phase::Offline);
    }
    Fresh(); g_cmd.host = true; Frames(2); CHECK(g_code == "K7PM4" && g_shownCode == "K7PM4" && g_local && Count(Take(), "host") == 1);
    Fresh(); g_generated.clear(); g_cmd.host = true; Frames(2); CHECK(Is({}) && !g_app->net && !g_notices.empty());
    Fresh(); g_cmd.host = true; g_cmd.localOnly = false; Frames(2); CHECK(g_code == "K7PM4" && g_shownCode == "K7PM4" && !g_local && Count(Take(), "host") == 1);
    Fresh(); g_generated.clear(); g_cmd.host = true; g_cmd.localOnly = false; Frames(2); CHECK(Is({}) && !g_app->net && !g_notices.empty());
    Fresh(); g_cmd.join = true; Frames(2); CHECK(g_code.empty() && !g_local && Count(Take(), "join ") == 1);     // the host decides

    std::printf("a lobby: no code, and only the server's address is kept\n");
    for (const bool create : {true, false}) {
        Fresh();
        (create ? g_cmd.host : g_cmd.join) = g_cmd.lobby = g_cmd.localOnly = true;
        g_cmd.code = "bad"; g_cmd.place.server = "lobby.example"; g_cmd.place.port = 27601; g_cmd.place.name = "zebra"; g_cmd.place.password = "quokka-77";
        g_cmd.server = create ? "lobby.example:27601" : "other.example";
        g_openOk = !create;                 // the first one can't even start: nothing is kept
        Frames(3);
        const Lines l = Take();
        CHECK(Count(l, create ? "create lobby.example zebra quokka-77" : "enter lobby.example zebra quokka-77") == 1 && !g_local && g_port == 27601);
        CHECK(Count(l, "host") == 0 && Count(l, "join ") == 0);
        g_openOk = true;
        wchar_t kept[64];
        GetPrivateProfileStringW(L"Lobby", L"Server", L"", kept, 64, NextToUs(L"PegglePvP.ini").c_str());
        CHECK(std::wstring(kept) == (create ? L"" : L"other.example"));
    }
    for (const char* secret : {"zebra", "quokka", "example", "27601"}) CHECK(LogText().find(secret) == std::string::npos);
    CHECK(LogText().find("a lobby: started") != std::string::npos);
    WritePrivateProfileStringW(L"Lobby", nullptr, nullptr, NextToUs(L"PegglePvP.ini").c_str());
    Fresh(); g_shownCode.clear(); g_cmd.newCode = true; Frames(2); CHECK(g_shownCode == "K7PM4" && Is({}));

    std::printf("a connection that cannot be opened\n");
    Fresh(); g_openOk = false; g_cmd.host = true; Frames(3);
    CHECK(g_notices == "test error|" && !g_app->net && g_view.phase == Phase::Offline && Count(Take(), "close") == 1);
    Fresh(); g_cmd.join = true; Frames(2); g_state = NetState::Failed; Frames(3);
    CHECK(g_notices == "test error|" && g_view.phase == Phase::Offline && !Count(Take(), "disconnected"));
    Fresh(); f.ev.closing(); CHECK(Is({}));                         // Peggle closes: nothing to do, no harm
}

static void TestEvents() {
    std::printf("events: once each, in order, in the next frame\n");
    Playing();
    f.ev.aimed(1); f.ev.aimed(2); f.ev.aimed(3); CHECK(Is({})); Frames(3); CHECK(Is({"aimed 3"}));
    f.ev.aimed(4); Shoot(5); Input i; i.tick = 7; f.ev.ticked(7); f.ev.input(i); f.ev.ticked(10);
    CHECK(!f.locked); Settle(100); CHECK(Is({}) && f.locked);   // no second shot before the match knows of the end
    Frames(3);
    CHECK(Is({"fired 5", "ticked 7", "pressed 7", "ticked 10", "settled 100", "send 16"}) && f.locked);

    std::printf("events: their shot is shown on our board, and ends there too\n");
    Playing(false);
    Shot s; s.turn = 2; g_table->ShowAim(1); CHECK(g_table->Fire(s) && g_table->CanShoot());
    g_table->RunTo(9); g_table->Play({}); State b; g_table->Load(b); Settle(8); g_table->ShowScores({Score{5, 1}, Score{6, 2}}); Frames(2);
    CHECK(Is({"game aim", "game fire 2", "game run 9", "game play", "game load", "game scores 5:6", "settled 8"}));
    g_table->FireNow(); CHECK(Is({"game fire now"}));
    g_table->Leave(); g_table->ShowScores({}); g_table->FireNow(); CHECK(Is({}));     // no board: nothing to show them on

    std::printf("events: the link is ready between our look and the first message: the match hears of it first\n");
    Fresh(); g_cmd.host = true; Frames(2); Take(); g_toUs.emplace_back(); Frames(2); CHECK(Is({}));
    g_state = NetState::Connected; Frames(2); CHECK(Is({"connected", "receive 10", "choose 0-0", "send 1"}));

    std::printf("events: messages arrive in order, all of them, also with a lost connection\n");
    Playing(); Settle(5);
    for (int k = 0; k < 150; ++k) { Message m; m.type = MsgType::Duel; g_toUs.push_back(m); }
    g_state = NetState::Closed; Frames(3);
    const Lines l = Take();
    CHECK(l.size() == 152 && l.front() == "settled 5" && l.back() == "disconnected" && Count(l, "receive 16") == 150);
    g_say = {"hello"}; Frames(2); CHECK(g_notices == "hello|");
}

static void TestLeaving() {
    std::printf("leaving: the match hears nothing more, and the player gets an ordinary game back\n");
    for (int how = 0; how < 3; ++how) {
        Playing();
        f.ev.aimed(1); Settle(2);       // still waiting when we leave
        g_onSettled = [how] { if (how == 1) g_table->Leave(); };
        if (how == 2) { Frames(); Take(); }
        if (how != 1) g_cmd.leave = true;
        Frames(4);
        const Lines got = Take();
        CHECK(Count(got, "game leave") == 1 && !Count(got, "aborted") && Count(got, "settled 2") <= 1);
        CHECK(Count(got, "aimed 1") == (how == 0 ? 1 : 0));
        CHECK(Normal());
        Quiet();
    }
    std::printf("leaving: events of an old game never reach the next one\n");
    Playing();
    g_onSettled = [] { StartGame(4); };
    Settle(1); Settle(2); Shoot(3); f.ev.aimed(4); Frames(3);
    CHECK(Is({"settled 1", "game start 0-4 A,B", "no menu", "loaded"}) && f.leaves == 0 && !f.locked);

    std::printf("leaving: a slow game is asked again, and stays locked until it is gone\n");
    Playing(); f.closes = false; g_cmd.leave = true; Frames(250);
    CHECK(f.leaves == 3 && f.locked && f.open); Quiet(); f.open = false; Frames(); CHECK(Normal());

    std::printf("leaving while the level is loading: see it through first\n");
    Lobby(); f.loads = false; StartGame(); Frames(5); g_cmd.leave = true; Frames(100); CHECK(f.leaves == 0 && f.locked);
    f.ev.loaded(true, ""); Take(); Frames(3); CHECK(Is({"game leave"}) && Normal());
    Lobby(); f.loads = false; StartGame(); Frames(5); g_cmd.leave = true; Frames(2100); CHECK(f.leaves == 1 && Normal());
    Lobby(); f.startOk = false; StartGame(); Frames(5); g_cmd.leave = true; Frames(700); // not opened yet
    CHECK(Normal() && !Count(Take(), "not loaded: test") && f.leaves == 0 && f.starts < 10);

    std::printf("the other player is gone: said for a while on the board, then in the menu until it is read\n");
    for (bool said : {true, false}) {
        Playing(); if (said) Bye(); else g_state = NetState::Closed;
        Frames(100); CHECK(g_view.phase == Phase::Ended && f.open && f.leaves == 0 && !g_app->connected);
        const Lines l = Take(); CHECK(Count(l, "disconnected") == (said ? 0 : 1) && Count(l, "receive 9") == (said ? 1 : 0) && Count(l, "close") == (said ? 1 : 0));
        Frames(3000); CHECK(Is({"game leave", "menu"}) && Normal() && g_view.phase == Phase::Ended && !g_app->connected);    // opened once
        g_cmd.leave = true; Frames(500); const Lines after = Take();
        CHECK(Count(after, "leave") == 1 && !Count(after, "menu") && Normal() && !g_app->net && g_view.phase == Phase::Offline);
    }
    std::printf("after goodbye nothing more is read\n");
    Lobby(); Bye(); Bye(); Frames(3); CHECK(Is({"receive 9", "close", "net gone"}));

    std::printf("a message that needs an answer stays until then\n");
    for (End why : {End::Refused, End::OutOfStep}) {
        Playing(); Take(); g_view.phase = Phase::Ended; g_view.end = why; Frames(3000);
        CHECK(Count(Take(), "menu") == 1);
        CHECK(g_view.end == why && !g_app->net && Normal());
        g_cmd.leave = true; Frames(3); CHECK(g_view.end == End::None);
    }
    std::printf("the result stays, with or without the other player\n");
    for (End why : {End::None, End::Left}) {
        Playing(); g_view.phase = Phase::Over; g_view.end = why; g_table->LockInput(true); Frames(3000);
        CHECK(f.open && f.locked && f.leaves == 0 && g_view.phase == Phase::Over && (why == End::None) == (g_app->net != nullptr));
        g_cmd.leave = true; Frames(3); CHECK(Normal());
    }
}

static void TestBoard() {
    std::printf("the board: locked until the match says so\n");
    Lobby(); f.loads = false; g_table->LockInput(false); StartGame(); CHECK(f.starts == 0); Frames(5);
    CHECK(f.starts == 1 && f.locked); g_table->LockInput(false); CHECK(f.locked);
    State s; CHECK(!g_table->CanShoot() && !g_table->Save(s) && !g_table->Load(s) && !g_table->Fire({}));
    f.ev.loaded(true, ""); Frames(); CHECK(!f.locked && g_table->CanShoot()); g_table->LockInput(true); CHECK(f.locked);

    std::printf("the board: the player closes or restarts it\n");
    Playing(); f.open = false; f.ev.aborted(); f.ev.aborted(); Frames(5); CHECK(Is({"aborted"}) && Normal());
    Playing(); f.open = false; Frames(5); CHECK(Is({"aborted"}) && Normal());   // even without the event
    Playing(); f.ev.loaded(true, ""); Frames(5); CHECK(Is({"aborted"}) && f.locked && f.open); Quiet();
    g_cmd.leave = true; Frames(3); CHECK(Normal());
    Playing(); g_onAborted = [] { g_view.phase = Phase::Over; }; f.ev.aborted(); Frames(5); CHECK(Is({"aborted"}));
    StartGame(); Frames(3); CHECK(Is({"game start 0-3 A,B", "no menu", "loaded"}) && !f.locked);    // and again

    std::printf("the board: it does not open, or is never ready\n");
    Lobby(); f.startOk = false; StartGame(); Frames(300); CHECK(Is({}) && f.starts > 200); f.startOk = true; Frames(2);
    CHECK(Count(Take(), "loaded") == 1);        // Peggle was only busy
    Lobby(); f.startOk = false; StartGame(); Frames(1000);
    CHECK(Is({"not loaded: Peggle could not open that level. Try another one."}) && f.starts == 600 && Normal());
    Lobby(); f.startOk = f.player = false; StartGame(); Frames(1000);
    CHECK(Is({"not loaded: Create a player name in Peggle first, then try again."}) && Normal());
    Lobby(); f.loads = false; StartGame(); Frames(2100);
    CHECK(Is({"game start 0-3 A,B", "no menu", "not loaded: The level took too long to load.", "game leave"}) && Normal());
    Lobby(); f.loads = false; StartGame(); Frames(5); f.ev.loaded(false, "Bad."); Take(); Frames(3);
    CHECK(Is({"not loaded: Bad.", "game leave"}) && Normal());
    Lobby(); f.loads = false; StartGame(); Frames(5); f.open = false; Take(); Frames(3);
    CHECK(Is({"not loaded: The level was closed before it was ready."}) && Normal());
    Lobby(); f.startOk = false; StartGame(); Frames(5); g_view.phase = Phase::Lobby; Frames(1000);  // called off
    CHECK(Is({}) && Normal() && f.starts < 10);

    std::printf("ordinary single player is left alone\n");
    Fresh(); f.ev.loaded(true, ""); Quiet(); Frames(500); CHECK(Is({}) && f.starts == 0 && f.leaves == 0 && !f.locked);
}

// The lobby server: the list, the default server, and guests who come and go.
static void OwnLobby(bool open = false) {
    Fresh();
    g_cmd.host = g_cmd.lobby = true; g_cmd.place.open = open; g_cmd.place.server = "lobby.example"; g_cmd.place.name = "zebra"; g_cmd.server = "lobby.example";
    Frames(); g_state = NetState::Listening; Frames(2);
    CHECK(g_keep && g_app->lobbyHost && g_view.phase == Phase::Waiting);
}
static void GuestComes() { ++g_guests; g_state = NetState::Connected; Frames(3); CHECK(g_view.phase == Phase::Lobby); Take(); g_notices.clear(); }
static void TestReplacement() {
    std::printf("a click for the old guest cannot kick, ready up or pick a game with the new guest\n");
    // The worker changes guests just after the frame checked Guests().
    // Its new hello stays unread and our old setup never reaches it.
    OwnLobby(); GuestComes();
    CHECK(g_accepted == g_guests);
    Say(MsgType::Duel); g_replaceInPoll = true; g_cmd.agree = true; Frames();
    CHECK(g_toUs.size() == 1 && g_accepted != g_guests && Is({}));
    Frames(2);
    const Lines next = Take();
    CHECK(g_accepted == g_guests && g_toUs.empty() && Count(next, "receive 1") == 1);
    CHECK(Count(next, "connected") == 1 && Count(next, "send 1") == 1 && !Count(next, "send 16"));
    {
        OwnLobby(true); GuestComes();
        // No empty seat was drawn. A click was just released, or is released
        // a few ticks later with the old picture still on screen.
        ++g_guests; g_cmd.agree = true; Frames(3, false);
        CHECK(!Count(Take(), "agree"));
        g_cmd.sendAway = true; Frames();
        CHECK(!Count(Take(), "send away for good") && g_app->connected);
        // Only actions after the first new picture count.
        g_cmd.agree = true; Frames(); CHECK(Count(Take(), "agree") == 1);
        g_cmd.sendAway = true; Frames(); CHECK(Count(Take(), "send away for good") == 1 && g_keep);

        OwnLobby(); GuestComes();
        ++g_guests; g_cmd.sendAway = true; Frames();
        CHECK(!Count(Take(), "send away for good") && g_app->connected);
        CHECK(g_view.phase == Phase::Lobby && g_app->guest == g_guests);
    }
}
static void TestLobbies() {
    const std::wstring ini = NextToUs(L"PegglePvP.ini"), file = NextToUs(L"lobby-server.txt");
    const auto kept = [&] { wchar_t t[128]; GetPrivateProfileStringW(L"Lobby", L"Server", L"-", t, 128, ini.c_str()); return std::wstring(t); };
    WritePrivateProfileStringW(L"Lobby", nullptr, nullptr, ini.c_str());

    std::printf("the list: asked for while the menu shows it, and a server that answers is kept\n");
    Fresh();
    const auto ask = [](const char* typed) { g_cmd.browsing = g_cmd.list = true; g_cmd.server = typed; g_cmd.place.server = *typed ? typed : "default.example"; g_cmd.place.port = 27601; Frames(); };
    const auto show = [](int n) { for (int i = 0; i < n; ++i) { g_cmd.browsing = true; Frames(); } };
    g_answer.asking = true; ask("typed.example"); show(3);
    CHECK(g_asked == std::vector<std::string>{"typed.example:27601"} && ui::g_list.asking && kept() == L"-");
    g_answer.asking = false; g_answer.error = "no answer"; show(2); CHECK(ui::g_list.error == "no answer" && kept() == L"-");
    g_answer.error.clear(); g_answer.known = true; g_answer.lobbies = {{"open house"}}; ask("typed.example"); show(2);
    CHECK(ui::g_list.known && ui::g_list.lobbies.size() == 1 && g_asked.size() == 2 && kept() == L"typed.example" && g_notices.empty());
    Frames(); CHECK(g_asked.back() == "gone" && !g_app->browser);                  // the list is closed, and so is the connection
    ask(""); show(1); CHECK(kept() == L"" && g_asked.back() == "default.example:27601");   // the default is not written down as the player's own
    SaveServer("typed.example"); g_cmd.forgetServer = true; Frames(); CHECK(kept() == L"");
    CHECK(Is({}) && !g_app->net);

    std::printf("the default server's file: good, missing, damaged\n");
    const auto file_is = [&](const char* text) {
        DeleteFileW(file.c_str());
        if (text) { FILE* out = nullptr; CHECK(!_wfopen_s(&out, file.c_str(), L"wb")); std::fputs(text, out); std::fclose(out); }
        ui::g_defaultServer = "old"; LoadChoice(); return std::string(ui::g_defaultServer);
    };
    CHECK(file_is("# the lobby server\r\nquagga.example:27650\r\n") == "quagga.example:27650" && file_is("192.0.2.77") == "192.0.2.77");
    CHECK(file_is(nullptr).empty() && file_is("").empty() && file_is("# nothing yet\r\n").empty() && file_is("quagga.example\nquagga.example").empty() && file_is("quagga example").empty());
    CHECK(file_is(("quagga.example\n#" + std::string(5000, 'x')).c_str()).empty());
    DeleteFileW(file.c_str());
    for (const char* no : {"quagga", "192.0.2", "typed.", "default.", "open house"}) CHECK(LogText().find(no) == std::string::npos);
    CHECK(LogText().find("names a server") != std::string::npos && LogText().find("names no server") != std::string::npos);

    std::printf("guests come and go: the lobby stays until a game begins\n");
    OwnLobby(); GuestComes();
    g_state = NetState::Listening; Frames(2);                                       // the server says that he is gone
    CHECK(g_app->net && !g_app->connected && g_view.phase == Phase::Waiting && g_notices.find("Your lobby is still open.") != std::string::npos && Count(Take(), "close") == 0);
    GuestComes(); ++g_guests; Frames(3);                                            // another one so fast that we never saw it empty
    CHECK(g_app->connected && g_app->guest == g_guests && g_view.phase == Phase::Lobby && !Count(Take(), "send away"));   // and he is not sent away for it
    g_notices.clear(); g_cmd.sendAway = true; Frames(2);
    CHECK(Count(Take(), "send away for good") == 1 && g_view.phase == Phase::Waiting && g_notices.find("can't come back into this lobby. Your lobby is still open.") != std::string::npos);
    g_cmd.sendAway = true; Frames(2); CHECK(!Count(Take(), "send away for good"));  // nobody there
    GuestComes(); g_view.phase = Phase::Ended; g_view.end = End::Refused; g_view.endText = "Too old"; Frames(3);
    CHECK(g_app->net && !g_app->connected && g_view.phase == Phase::Waiting && g_notices == "Too old. Your lobby is still open.|");
    OwnLobby(); GuestComes(); g_view.phase = Phase::MyTurn; Frames(3); CHECK(!g_keep && !g_app->nextGuest);      // now the end of the connection is the end
    g_netError = "The other player disconnected."; g_state = NetState::Closed; Frames(3); CHECK(g_app->notHosting.empty());
    Fresh(); g_cmd.join = g_cmd.lobby = true; Frames(); g_state = NetState::Connected; Frames(3); Take();
    g_cmd.sendAway = true; Frames(2); CHECK(!Count(Take(), "send away for good"));  // a guest can't
    g_netError = "The host kicked you from this lobby."; g_state = NetState::Closed; Frames(3);
    CHECK(g_app->notHosting == "The host kicked you from this lobby.");
    WritePrivateProfileStringW(L"Lobby", nullptr, nullptr, ini.c_str());
}

static void TestErrors() {
    std::printf("an error in the mod lets the player go, and closes the level in the next frame\n");
    for (int where = 0; where < 4; ++where) {
        Playing(); g_table->LockInput(true);
        const int before = g_shutdowns;
        g_app->browser = CreateLobbyBrowser();
        if (where == 0) { g_onFired = [] { State s; g_table->Save(s); }; f.throwOnSave = true; Shoot(1); f.frame.onFrame(); }
        if (where == 1) { f.reenterUnlock = g_throwOnDraw = true; f.frame.onDraw(nullptr); }
        if (where == 2) { g_onSettled = [] { throw 1; }; Settle(1); f.frame.onFrame(); }
        if (where == 3) { g_morePictures = smooth::g_throwOnTick = true; f.frame.onFrame(); }
        CHECK(g_app->broken && !f.locked && f.open && f.leaves == 0 && g_state == NetState::Closed);
        CHECK(f.restored == 0 && !f.reenterUnlock && f.unsafe == 0); // no unhook inside drawing
        f.reenterRestore = true;
        const int ticks = smooth::g_ticks;
        g_cmd.agree = true; Frames(50); CHECK(f.leaves == 1 && !f.open && !f.locked); Quiet();
        CHECK(g_shutdowns == before + 1 && !g_app->browser && smooth::g_ticks == ticks);
        CHECK(f.restored == 1 && !f.reenterRestore && f.unsafe == 0);
        g_morePictures = smooth::g_throwOnTick = false;
    }
}

static void StartPool(uint32_t id, int breaker, uint32_t seed = 77) {       // what the match does once both have agreed
    g_view.setup.id = id; g_view.setup.pool = true; g_view.setup.level.seed = seed; g_view.shooter = breaker; g_view.phase = Phase::Pool; g_view.winner = -1; g_view.names = {"Ann", "Bob|\x01"};
    Say(MsgType::Duel);
}
static bool PoolMine() { return g_play && g_seen.mine; }
static void TestPool() {
    using pool::screen::Wish;
    std::printf("online pool: whole games against another PC, with the other player's messages through the real glue\n");
    const std::wstring folder = NextToUs(L"trace");
    CreateDirectoryW(folder.c_str(), nullptr);
    for (int me = 0; me < 2; ++me) {
        Lobby(me == 0); StartPool(5, me);
        pool::Session them(5, 77, 1 - me, me, {2000, 1500, 1400}); if (me) them.SetClock(30, true);
        pool::Player mine(3), his(4); std::vector<pool::Record> records;
        const int draws = g_draws, sees = ui::g_sees;
        Frames(); CHECK(Is({"no menu", "table", "send 16"}) && g_play && g_seen.me == me && g_seen.names[0] == "Ann" && g_seen.names[1] == "Bob/?" && !f.locked);
        CHECK(g_draws == draws && ui::g_sees == sees + 1);
        int n = 0;
        for (; n < 200000 && g_view.phase == Phase::Pool; ++n) {
            const bool hidden = n / 500 % 4 == 3;               // Peggle is minimized: no drawing
            if (hidden) { f.inFrame = true; f.frame.onFrame(); f.inFrame = false; g_clock += 10; } else Frames();
            if (PoolMine()) mine.Step(*g_play);
            them.Update(10);
            if (them.Mine()) his.Step(them);
            for (const Message& m : std::exchange(g_poolSent, {})) them.Receive(m.data.data(), m.data.size());
            for (pool::Bytes& b : them.TakeOutgoing()) { Message m; m.type = MsgType::Pool; m.data = std::move(b); g_toUs.push_back(m); }
            for (const pool::Record& r : them.TakeRecords()) records.push_back(r);
        }
        CHECK(them.Broken() == pool::Trouble::None && them.Winner() == g_view.winner && g_view.winner >= 0 && !them.Differences() && !g_seen.differences);
        CHECK(Is({"pool won " + std::to_string(g_view.winner)}));
        Frames(5); CHECK(g_play && g_seen.over && g_seen.winner == g_view.winner && Is({}));       // the result stays on the table
        size_t files = 0;
        for (const pool::Record& r : records) {
            const std::string name = pool::trace::FileName(r); const std::wstring path = folder + L"\\" + std::wstring(name.begin(), name.end());
            std::string text;
            if (std::FILE* file = _wfsopen(path.c_str(), L"r", _SH_DENYNO)) { ++files; char line[200]; while (std::fgets(line, sizeof line, file)) text += line; std::fclose(file); }
            const std::string his1 = pool::trace::Text(r); CHECK(!text.empty() && text.substr(0, text.find("here")) == his1.substr(0, his1.find("here")));
            CHECK(text.find("Ann") == std::string::npos && text.find("Bob") == std::string::npos);
            DeleteFileW(path.c_str());
        }
        CHECK(files == records.size() && files > 1);
        std::printf("  a game of %zu shots in %d frames\n", files, n);
        // Again, and then something else
        g_wish = Wish::Again; Frames(); CHECK(Is({"agree"}));
        StartPool(6, 1 - me); Frames(2); CHECK(Is({"no menu", "table", "send 16"}) && g_play->Now().game.turn == 1 - me);
        g_view.phase = Phase::Over; Frames(2); g_wish = Wish::Change; Frames(2); CHECK(Is({"no pool", "menu"}) && !g_play && g_app->net);
        Frames(20); CHECK(Is({}));
    }
    RemoveDirectoryW(folder.c_str());

    std::printf("online pool: leaving, a stop, and what a friend can't do\n");
    Lobby(); { Message m; m.type = MsgType::Pool; m.data = {1, 2, 3}; g_toUs.push_back(m); Frames(2); CHECK(Is({}) && g_app->connected); }      // no game: nobody listens
    StartPool(7, 0); Frames(2); Take(); g_wish = Wish::Leave; Frames(2); CHECK(Is({"leave", "send 16", "send 9", "close", "net gone", "no pool"}) && !g_play && Normal());
    Lobby(); StartPool(7, 0); Frames(2); Take(); g_view.setup.pool = false; g_view.phase = Phase::Over; Frames(2); CHECK(Is({"no pool"}));      // the host wants a Duel next
    Lobby(); StartPool(7, 0); Frames(2); Take(); { Message m; m.type = MsgType::Pool; m.data = {1, 2, 3}; g_toUs.push_back(m); }
    Frames(3); { const Lines l = Take(); CHECK(Count(l, "pool broken") == 1 && Count(l, "no pool") == 1 && Count(l, "close") == 1 && g_view.end == End::Refused && !g_play); }
    Lobby(); StartPool(7, 0); Frames(2); Take(); g_state = NetState::Closed; Frames(3); { const Lines l = Take(); CHECK(Count(l, "disconnected") == 1 && Count(l, "no pool") == 1 && !g_play); }
    Lobby(); StartPool(7, 0); Frames(2); g_say = {"Bob is slow"}; const std::string said = g_notices; Frames(2); CHECK(g_notices == said);     // the table says it itself
    // A failed drawing closes the screen. Stop a game in progress, keep a result, leave a replacement alone.
    pool::screen::Close(); pool::screen::g_failedScreen = true; Frames(2);
    CHECK(!g_app->pool->On() && !g_app->net && g_view.end == End::OutOfStep && Count(Take(), "pool broken") == 1);
    Lobby(); StartPool(7, 0); Frames(2); Take(); g_view.phase = Phase::Over;
    pool::screen::Close(); pool::screen::g_failedScreen = true; Frames(2);
    CHECK(!g_app->pool->On() && g_app->net && g_view.phase == Phase::Over && Count(Take(), "pool broken") == 0);
    StartPool(8, 1); pool::screen::g_failedScreen = true; Frames(2);
    CHECK(g_app->pool->On() && g_play && g_app->net && g_view.phase == Phase::Pool);
    // The first shot arrives in the same frame as the start of the game
    Lobby(); { StartPool(8, 1); pool::Session them(8, 77, 1, 1, {}); pool::Player his(9); for (int n = 0; n < 200 && them.Mine(); ++n) his.Step(them);
      { Message start; start.type = MsgType::Duel; g_toUs.push_back(start); }        // the one that started it
      for (pool::Bytes& b : them.TakeOutgoing()) { Message m; m.type = MsgType::Pool; m.data = std::move(b); g_toUs.push_back(m); }
      Frames(3); CHECK(g_play && g_play->Now().phase == pool::Phase::Rolling && g_view.phase == Phase::Pool); }
    // It arrives before the table is there: our own click started the game, and then our picture stood still for a while
    Lobby(); { StartPool(9, 1); pool::Session them(9, 77, 1, 1, {}); pool::Player his(9); for (int n = 0; n < 200 && them.Mine(); ++n) his.Step(them);
      for (pool::Bytes& b : them.TakeOutgoing()) { Message m; m.type = MsgType::Pool; m.data = std::move(b); g_toUs.push_back(m); }
      Frames(3); CHECK(g_play && g_play->Now().phase == pool::Phase::Rolling && g_view.phase == Phase::Pool); }
    // The shot that decides the game and the word that he left come in one frame: the match hears who won before it hears that he left
    bool decided = false;
    for (uint32_t seed = 1; seed < 40 && !decided; ++seed) {
        Lobby(); StartPool(10, 0, seed); pool::Session them(10, seed, 1, 0, {}); pool::Player mine(seed), his(seed + 50); Frames();
        for (int n = 0; n < 200000 && g_view.phase == Phase::Pool && g_play && !decided; ++n) {
            Frames(); if (PoolMine()) mine.Step(*g_play);
            them.Update(10); if (them.Mine()) his.Step(them);
            for (const Message& m : std::exchange(g_poolSent, {})) them.Receive(m.data.data(), m.data.size());
            if (them.Winner() >= 0 && std::static_pointer_cast<pool::Session>(g_play)->Winner() >= 0) break;     // by our shot: another game
            decided = them.Winner() >= 0;
            for (pool::Bytes& b : them.TakeOutgoing()) { Message m; m.type = MsgType::Pool; m.data = std::move(b); g_toUs.push_back(m); }
            if (!decided) continue;
            g_decided = -1; g_decidedAtBye = -2; Bye(); Frames();
            CHECK(g_decidedAtBye == them.Winner());
        }
    }
    CHECK(decided);
    Fresh();
}

// The turn signal, with stand-ins for all that it asks of Windows.
enum class Peggle { Front, Behind, Minimized, Nowhere };    // Nowhere: Windows is just changing from one window to another
static Peggle g_where = Peggle::Front;
static HWND g_window = reinterpret_cast<HWND>(0x1234);
static int g_rings = 0, g_flashes = 0, g_stops = 0;
static bool g_flashing = false;
static signal::Calls Pretend() {
    signal::Calls c{[] { return g_window; }};
    c.foreground = []() -> HWND { return g_where == Peggle::Nowhere ? nullptr : g_where == Peggle::Behind ? reinterpret_cast<HWND>(0x9999) : g_window; };
    c.owner = [](HWND w, LPDWORD process) -> DWORD { *process = GetCurrentProcessId() + (w == g_window ? 0 : 4); return 1; };
    c.minimized = [](HWND w) -> BOOL { return w == g_window && g_where == Peggle::Minimized; };
    c.flash = [](PFLASHWINFO i) -> BOOL {
        CHECK(i->cbSize == sizeof *i && i->hwnd == reinterpret_cast<HWND>(0x1234) && !i->dwTimeout);
        if (i->dwFlags == FLASHW_STOP) { ++g_stops; g_flashing = false; return TRUE; }
        CHECK(i->dwFlags == FLASHW_TRAY && i->uCount == signal::kFlashes);      // only the taskbar, never the window, and not for ever
        ++g_flashes; g_flashing = true;
        return TRUE;
    };
    c.sound = [](UINT type) -> BOOL { CHECK(type == MB_ICONASTERISK); ++g_rings; return TRUE; };
    return c;
}
// Since the last time: how often it called, always with both, and whether the button is still lit.
static bool Called(int times, bool lit) {
    const bool ok = g_rings == times && g_flashes == times && g_flashing == lit;
    if (!ok) std::printf("  sounds %d, flashes %d, stops %d, lit %d\n", g_rings, g_flashes, g_stops, g_flashing);
    g_rings = g_flashes = g_stops = 0;
    return ok;
}
static void Forget() { g_where = Peggle::Front; Frames(2); g_rings = g_flashes = g_stops = 0; g_flashing = false; }
static void Drop() { g_state = NetState::Closed; Frames(2); CHECK(g_view.phase == Phase::Ended); }
// What can happen, as the match shows it, right before and at the moment itself.
struct Moment { const char* name; bool host, joiner; std::function<void()> before, now, passed; };
static std::vector<Moment> Moments() {
    const auto phase = [](Phase p) { return [p] { g_view.phase = p; }; };
    return {
        {"my turn in Duel", true, true, phase(Phase::TheirTurn), phase(Phase::MyTurn), [] { g_view.shooting = true; }},
        {"the first turn is mine", true, true, phase(Phase::Loading), phase(Phase::MyTurn), phase(Phase::TheirTurn)},
        {"the bucket gave me another turn", true, true, [] { g_view.phase = Phase::MyTurn; g_view.shooting = true; }, [] { g_view.shooting = false; ++g_view.turn; }, phase(Phase::Settling)},
        {"my break in pool", true, true, [] {}, [] { StartPool(21, g_view.me); }, [] { g_view.phase = Phase::Over; }},
        {"another game of Duel", true, true, phase(Phase::Over), [] { g_view.theyAgreed = true; }, [] { g_view.iAgreed = true; }},
        {"another game of pool", true, true, [] { StartPool(22, 1 - g_view.me); Frames(2); g_view.phase = Phase::Over; }, [] { g_view.theyAgreed = true; }, phase(Phase::Lobby)},
    };
}
static void TestSignal() {
    std::printf("the turn signal: each moment, both players, Peggle in front, behind another window and minimized\n");
    for (const Moment& m : Moments()) for (const bool host : {true, false})
    for (const Peggle where : {Peggle::Front, Peggle::Behind, Peggle::Minimized, Peggle::Nowhere}) {
        const int failed = g_failed, times = where != Peggle::Front;
        const auto begin = [&] { Lobby(host); m.before(); Forget(); Frames(3); CHECK(Called(0, false)); g_where = where; Frames(3); CHECK(Called(0, false)); m.now(); };
        begin(); Frames(); CHECK(Called(times, times)); Frames(300); CHECK(Called(0, times));      // once, however long it takes
        g_where = Peggle::Front; Frames(); CHECK(g_stops == times && Called(0, false));             // the player is back
        g_where = where; Frames(300); CHECK(Called(0, false));                                      // and has gone again: they know
        begin(); Frames(2); m.passed(); Frames(); CHECK(g_stops == times && Called(times, false)); Frames(50); CHECK(Called(0, false));
        begin(); Frames(2); Drop(); CHECK(g_stops == times && Called(times, false)); Frames(500); CHECK(Called(0, false));      // the connection is lost while it flashes
        begin(); Frames(2); Bye(); Frames(3); CHECK(g_stops == times && Called(times, false));      // the friend leaves
        begin(); Frames(2); g_cmd.leave = true; Frames(2); CHECK(Called(times, false));
        g_cmd.want[options::Signal] = 0; Frames(); begin(); Frames(300); CHECK(g_stops == 0 && Called(0, false));  // turned off
        g_cmd.want[options::Signal] = 1; Frames(300); CHECK(Called(0, false));                                     // on again: only for what comes next
        begin(); Frames(2); g_cmd.want[options::Signal] = 0; Frames(); CHECK(g_stops == times && Called(times, false)); g_cmd.want[options::Signal] = 1; Frames();
        g_window = nullptr; begin(); Frames(5); CHECK(Called(0, false)); g_window = reinterpret_cast<HWND>(0x1234);     // no window found
        if (g_failed != failed) std::printf("  that was: %s, %s, place %d\n", m.name, host ? "host" : "joiner", int(where));
    }

    std::printf("the turn signal: a friend joins the host's lobby\n");
    for (const bool host : {true, false}) for (const Peggle where : {Peggle::Front, Peggle::Behind, Peggle::Minimized}) {
        const int times = host && where != Peggle::Front;
        const auto wait = [&] { Fresh(); (host ? g_cmd.host : g_cmd.join) = true; g_cmd.code = "ACDEF"; Forget(); g_where = where; Frames(200); CHECK(g_view.phase == Phase::Waiting && Called(0, false)); };
        wait(); g_state = NetState::Connected; Frames(200); CHECK(g_view.phase == Phase::Lobby && Called(times, times));
        g_view.theyAgreed = true; Frames(5); CHECK(Called(0, times));       // ready for the first game: that is no second reason
        g_where = Peggle::Front; Frames(); CHECK(Called(0, false));
        g_where = where; g_view.phase = Phase::Loading; Frames(5); g_view.phase = Phase::Lobby; Frames(5); CHECK(Called(0, false));     // the level did not open. Nobody joined
        wait(); g_state = NetState::Connected; Frames(2); Drop(); CHECK(Called(times, false));
        wait(); g_state = NetState::Failed; Frames(5); CHECK(Called(0, false));
    }

    std::printf("the turn signal: nothing that annoys\n");
    Lobby(); g_view.phase = Phase::Over; Forget(); g_where = Peggle::Behind;
    for (int i = 0; i < 5; ++i) { g_view.theyAgreed = i % 2 == 0; Frames(5); }     // the host changes the level, and they agree again
    CHECK(Called(1, true));
    g_view = View(); g_view.phase = Phase::Loading; Frames(5); g_view.phase = Phase::TheirTurn; Frames(5); CHECK(Called(0, false));
    g_view.phase = Phase::Over; Frames(5); g_view.theyAgreed = true; Frames(5); CHECK(Called(1, true));      // the next game has its own
    Lobby(); g_view.phase = Phase::TheirTurn; Forget(); g_view.phase = Phase::MyTurn; Frames(5); g_where = Peggle::Minimized; Frames(300); CHECK(Called(0, false));      // away in the middle of the turn
    Lobby(); g_view.phase = Phase::TheirTurn; Forget(); g_where = Peggle::Behind;
    for (int i = 0; i < 4; ++i) { g_view.phase = Phase::MyTurn; Frames(5); CHECK(Called(1, true)); g_view.phase = Phase::TheirTurn; Frames(5); CHECK(Called(0, false)); }
    g_view.phase = Phase::MyTurn; Frames(2); g_throwOnDraw = true; Frames(2); CHECK(g_app->broken && Called(1, false));      // an error in the mod

    std::printf("the turn signal: whole games of pool with the window behind, one call for each time that it is up to us\n");
    for (int me = 0; me < 2; ++me) {
        Lobby(me == 0); Forget(); g_where = Peggle::Behind; StartPool(23, me);
        pool::Session them(23, 77, 1 - me, me, {2000, 1500, 1400}); if (me) them.SetClock(30, true);
        pool::Player mine(3), his(4); bool was = false; int turns = 0;
        for (int n = 0; n < 200000 && g_view.phase == Phase::Pool; ++n) {
            Frames(); const bool now = g_view.phase == Phase::Pool && PoolMine();
            turns += now && !was; was = now; CHECK(g_flashing == now);
            if (now) mine.Step(*g_play);
            them.Update(10); if (them.Mine()) his.Step(them);
            for (const Message& m : std::exchange(g_poolSent, {})) them.Receive(m.data.data(), m.data.size());
            for (pool::Bytes& b : them.TakeOutgoing()) { Message m; m.type = MsgType::Pool; m.data = std::move(b); g_toUs.push_back(m); }
        }
        CHECK(turns > 2 && g_view.phase == Phase::Over && Called(turns, false));
        std::printf("  %d times\n", turns);
    }

    std::printf("the turn signal: on at first, and the choice is kept\n");
    const std::wstring ini = NextToUs(L"PegglePvP.ini");
    const auto line = [&] { wchar_t text[8]; GetPrivateProfileStringW(L"Signal", L"Turn", L"-", text, 8, ini.c_str()); return std::wstring(text); };
    DeleteFileW(ini.c_str()); Fresh();
    LoadSignal(); Frames(); CHECK(g_signalOn && g_menu[options::Signal].on && line() == L"-");
    g_cmd.want[options::Signal] = 1; Frames(); CHECK(g_menu[options::Signal].on && line() == L"-");
    g_cmd.want[options::Signal] = 0; Frames(2); CHECK(!g_menu[options::Signal].on && line() == L"0"); g_signalOn = true; LoadSignal(); CHECK(!g_signalOn);
    g_cmd.want[options::Signal] = 1; Frames(2); CHECK(g_menu[options::Signal].on && line() == L"1"); g_signalOn = false; LoadSignal(); CHECK(g_signalOn);
    CHECK(LogText().find("turn signal: your turn") != std::string::npos && LogText().find("turned off by the player") != std::string::npos);
    DeleteFileW(ini.c_str()); Forget(); Fresh();
}

static int Ini(const wchar_t* key) { return static_cast<int>(GetPrivateProfileIntW(L"Host", key, -1, NextToUs(L"PegglePvP.ini").c_str())); }
static void WriteIni(const wchar_t* key, const wchar_t* value) { WritePrivateProfileStringW(L"Host", key, value, NextToUs(L"PegglePvP.ini").c_str()); }
static void TestFiles() {
    std::printf("the host's last level is kept, once it is played\n");
    const std::wstring ini = NextToUs(L"PegglePvP.ini");
    DeleteFileW(ini.c_str());
    Lobby(); g_view.setup.level = {2, 3, 0}; g_view.setup.inOrder = true; Frames(3); CHECK(Ini(L"Stage") == -1);
    g_view.phase = Phase::MyTurn; Frames(); CHECK(Ini(L"Stage") == 3 && Ini(L"Level") == 4 && Ini(L"InOrder") == 1);
    Lobby(false); g_view.setup.level = {5, 0, 0}; g_view.phase = Phase::MyTurn; Frames(); CHECK(Ini(L"Stage") == 3);
    LoadChoice(); CHECK(g_first.level.stage == 2 && g_first.level.level == 3 && g_first.inOrder && g_app->choice.level.stage == 2);
    WriteIni(L"Stage", L"12"); WriteIni(L"Level", L"-3"); WriteIni(L"InOrder", L"9");
    LoadChoice(); CHECK(g_first.level.stage == 0 && g_first.level.level == 0 && !g_first.inOrder);
    DeleteFileW(ini.c_str()); LoadChoice(); CHECK(g_first.level.stage == 0);

    std::printf("the host's pool choice is kept from the break, even after an early exit\n");
    Lobby(false); StartPool(23, 1); Frames(); CHECK(Ini(L"Pool") == -1);
    Lobby(); StartPool(24, 0); Frames(); CHECK(Ini(L"Pool") == 1);
    g_wish = pool::screen::Wish::Leave; Frames(2); LoadChoice(); CHECK(g_first.pool);
    Lobby(); g_view.phase = Phase::Loading; Frames(); CHECK(Ini(L"Pool") == 0);
    DeleteFileW(ini.c_str()); LoadChoice(); CHECK(!g_first.pool && ui::g_botLevel == 1);
    for (const wchar_t* bad : {L"-2147483648", L"0", L"4"}) {
        WritePrivateProfileStringW(L"Bot", L"Level", bad, ini.c_str());
        LoadChoice(); CHECK(ui::g_botLevel == (bad[0] == L'4' ? 2 : 0));
    }
    DeleteFileW(ini.c_str()); LoadChoice();

    std::printf("so are the settings, all of them or none\n");
    const auto stored = [&] { wchar_t t[64]; GetPrivateProfileStringW(L"Host", L"Rules", L"-", t, 64, ini.c_str()); return std::wstring(t); };
    const Rules mine = {0, 12, 4, 1, 3, 2, 2, 0, 8, 1, 4, 3, 1};
    Lobby(); CHECK(g_first.rules == NormalRules()); g_view.setup.rules = mine; Frames(3); CHECK(stored() == L"-");
    g_view.phase = Phase::MyTurn; Frames(); CHECK(stored() == L"0 12 4 1 3 2 2 0 8 1 4 3 1");
    Lobby(false); g_view.setup.rules = NormalRules(); g_view.phase = Phase::MyTurn; Frames(); CHECK(stored() == L"0 12 4 1 3 2 2 0 8 1 4 3 1");    // not the friend's
    LoadChoice(); CHECK(g_first.rules == mine && g_app->choice.rules == mine);
    Lobby(); LoadChoice(); g_view.setup.rules = mine; g_view.setup.rules[RandomLevel] = 1; g_view.setup.level = {7, 1, 0};
    g_view.phase = Phase::MyTurn; Frames(); CHECK(stored() == L"0 12 4 1 3 2 2 1 8 1 4 3 1" && Ini(L"Stage") != 8);   // a level that was drawn is no choice
    for (const wchar_t* bad : {L"", L"1", L"0 12 4 1 3 2 2 0", L"0 13 4 1 3 2 2 0 8", L"0 12 4 1 3 2 2 0 9", L"0 12 4 1 3 2 2 0 8 2", L"0 12 4 1 3 2 2 0 8 1 5", L"0 12 4 1 3 2 2 0 8 1 4 3 1 0", L"0 -1 4 1 3 2 2 0 8", L"a b c"}) {
        WriteIni(L"Rules", bad); LoadChoice(); CHECK(g_first.rules == NormalRules());
    }
    WriteIni(L"Rules", L"0 12 4 1 3 2 2 0 8"); LoadChoice(); CHECK(g_first.rules == (Rules{0, 12, 4, 1, 3, 2, 2, 0, 8, 0, 0, 0, 0}));   // from before Chaos Mode
    WriteIni(L"Rules", L"0 12 4 1 3 2 2 0 8 1"); LoadChoice(); CHECK(g_first.rules == (Rules{0, 12, 4, 1, 3, 2, 2, 0, 8, 1, 0, 0, 0}));   // and before its settings
    DeleteFileW(ini.c_str()); LoadChoice(); CHECK(g_first.rules == NormalRules());

    std::printf("the log says nothing about the players, and the last one is kept\n");
    Fresh(); g_cmd.join = true; g_cmd.name = "SecretName"; g_cmd.address = "secret.example"; g_cmd.code = "XYZ23"; Frames(2);
    g_state = NetState::Failed; Frames(2);
    Lobby(); g_view.names = {"SecretName", "SecretName"}; g_say = {"SecretName left"}; Setup s;
    s.rules[Balls] = 7; g_view.phase = Phase::Loading; g_table->Start(s, g_view.names); Frames(3); Bye(); Frames(600);
    std::string text = LogText();
    CHECK(text.find("loading level 1-1") != std::string::npos && text.find("rules 1 7 2 0 0 0 0 0 0 0 0 0 0, match 0:0") != std::string::npos && text.find("network state") != std::string::npos);
    for (const char* no : {"ecret", "XYZ23", "ACDEF", "K7PM4", "test error"}) CHECK(text.find(no) == std::string::npos);
    std::fputs("last words\n", g_log); std::fclose(g_log); g_log = nullptr;
    OpenLog(); CHECK(g_log && LogText().empty()); std::fclose(g_log); g_log = nullptr;
    const std::wstring log = NextToUs(L"PegglePvP.log"), old = NextToUs(L"PegglePvP.old.log");
    CHECK(MoveFileExW(old.c_str(), log.c_str(), MOVEFILE_REPLACE_EXISTING) && LogText().find("last words") != std::string::npos);
    DeleteFileW(log.c_str());
}

static int Run() {
    g_windows = Pretend();              // never a sound or a flash on the PC that runs the tests
    TestInstall();
    TestCommands();
    TestEvents();
    TestLeaving();
    TestBoard();
    TestLobbies();
    TestReplacement();
    TestErrors();
    TestPool();
    TestSignal();
    TestFiles();
    CHECK(f.unsafe == 0);
    std::printf("%s: %d checks, %d failed\n", g_failed ? "FAILED" : "PASSED", g_checks, g_failed);
    return g_failed ? 1 : 0;
}

}} // namespace pvp::duel

int main() { return pvp::duel::Run(); }
