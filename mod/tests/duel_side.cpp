// See duel_side.h. Everything here is the real mod except pvp::game and duel_game.cpp.
#define NOMINMAX
#include "../src/duel_main.cpp"
#include "switch_fakes.h"

#include "duel_fake.h"
#include "duel_side.h"
#include "../src/pool/pool_player.h"

namespace pvp {
namespace {
struct Drawn { int x, y, w; std::string text; };
std::vector<Drawn> g_drawn;
game::Events g_hooks;
bool g_menuClick = false;
uint32_t g_clock = 0;
constexpr int kLetter = 5;      // narrow enough that no label is cut
} // namespace

#ifdef PVP_PRACTICE_OFFLINE
ULONGLONG PracticeMilliseconds() { return 1000ULL + g_clock; }
#endif

namespace game {
bool Install(const Events& ev, std::string&) { g_hooks = ev; return true; }
void Uninstall() { g_hooks = Events(); }
bool InstallMenuButton(std::string&) { return true; }
void UninstallMenuButton() { g_menuClick = false; }
bool TakeMenuClick() { return std::exchange(g_menuClick, false); }
bool HasPlayer() { return true; }
bool InLevel() { return false; }
bool CanOpenDuel() { return false; }
bool MainMenuFree() { return false; }
void OpenDuel() {}
bool FeverShowing() { return false; }
void PlayClick() {}
std::string LevelName(int, int) { return "Test"; }
bool MouseToScreen(int cx, int cy, int& x, int& y) { x = cx; y = cy; return true; }
int TextWidth(const std::string& s, TextSize) { return static_cast<int>(s.size()) * kLetter; }
void FillRect(void*, int, int, int, int, uint32_t) {}
bool DrawArt(void*, Art, int, int, int, int, int, uint32_t) { return true; }
void DrawText(void*, int x, int y, const std::string& s, uint32_t, TextSize size) {
    g_drawn.push_back({x, y, TextWidth(s, size), s});
}
} // namespace game
namespace trace {
bool Install(const std::wstring&, std::string&) { return true; }
void Frame(bool) {}
} // namespace trace
namespace smooth {
bool ShiftOf(void*, float&, float&) { return false; }
bool ParseRate(const std::string&, int& rate) { rate = 0; return true; }
bool ParseShow(const std::string&, int& way) { way = 0; return true; }
bool Install(int, int, std::string&) { return true; }
void Uninstall() {}
int Rate() { return 0; }
int ScreenRate() { return 0; }
void Follow() {}
void LookAgain() {}
void Tick() {}
const char* Problem() { return ""; }
std::string Report() { return {}; }
void Restart() {}
bool TakeRefused() { return false; }
void SetTable(bool (*)()) {}
bool BetweenTicks() { return false; }
void SetDrawSurface(void* (*)(void*)) {}
} // namespace smooth
namespace bigsurface {
bool Parse(const std::string&, Size& size) { size = {}; return true; }
bool Install(Size, const std::wstring&, std::string&) { return true; }
void* DrawSurface(void* display) { return display; }
bool Active() { return false; }
std::string News() { return {}; }
} // namespace bigsurface
} // namespace pvp

namespace pool {        // no drawing, but the player plays here with the mouse. For two players on one PC it is never opened
namespace screen {
std::shared_ptr<IPlay> g_play;
Online g_seen;
Wish g_wish = Wish::None;
Tuning g_last;
int g_breaker = -1;
void Open(uint32_t) {}
void Close() { g_play.reset(); g_wish = Wish::None; }
void OpenOnline(std::shared_ptr<IPlay> play, uint32_t, const Online& now) { g_play = std::move(play); g_seen = now; g_wish = Wish::None; g_breaker = g_play->Now().game.turn; }
void SetOnline(const Online& now) { g_seen = now; }
Wish TakeWish() { return std::exchange(g_wish, Wish::None); }
Tuning LastTuning() { return g_last; }
bool IsOpen() { return g_play != nullptr; }
bool Showing() { return g_play != nullptr; }
bool OnInput(void*, unsigned, uintptr_t, intptr_t) { return false; }
void Frame() {}
void Draw(void*, bool) {}
bool TakeReport(Report&) { return false; }
} // namespace screen
namespace art { bool Install(std::string&) { return true; } void SetStep(void (*)(const char*)) {} void SetLarger(bool (*)()) {} }
} // namespace pool

namespace pvp {
namespace duel {
namespace table = ::pool::screen;
namespace {
GameEvents g_ev;

// What the simulated game reports goes the way it does in Peggle: through GameEvents.
struct Reporter final : IMatch {
    View view;
    const View& Get() const override {      // the fake only asks for the turn
        const_cast<View&>(view).turn = g_ev.turn();
        return view;
    }
    void Loaded(bool ok, const std::string& why) override { g_ev.loaded(ok, why); }
    void Aimed(float a) override { g_ev.aimed(a); }
    void Fired(const Shot& s) override { Shot sent = s; sent.turn = 0; g_ev.fired(sent); }
    void Ticked(uint32_t t) override { g_ev.ticked(t); }
    void Pressed(const Input& i) override { g_ev.input(i); }
    void Settled(const Result& r) override { g_ev.settled(r); }
    void Aborted() override { g_ev.aborted(); }
    void Begin(bool, const std::string&) override {}
    void Connected() override {}
    void Disconnected() override {}
    void Receive(const Message&) override {}
    std::vector<Message> TakeMessages() override { return {}; }
    std::vector<std::string> TakeNotices() override { return {}; }
    void Update(uint32_t) override {}
    void Choose(const Setup&) override {}
    void ChooseCharacter(uint8_t) override {}
    void Agree() override {}
    void Leave() override {}
} g_reporter;

class SideGame final : public FakeGame {
public:
    SideRules player;
    bool onScreen = false;
    SideBoard shotFrom{};
    int thinks = 0, thoughts = 0, difficulty = 99;
    float fired = 0;            // the angle of the other one's latest shot

    SideBoard Now() const {
        SideBoard b{int(Seen().turn), Shooter(), {}, {}, HashNoBucket()};
        for (int p = 0; p < 2; ++p) { b.points[p] = ScoreOf(p).points; b.balls[p] = ScoreOf(p).balls; }
        return b;
    }
    bool Fire(const Shot& s) override {
        const SideBoard b = Now();
        const bool ok = FakeGame::Fire(s);
        if (ok) { shotFrom = b; fired = s.angle; }
        return ok;
    }
    bool Start(const Setup& s, const std::array<std::string, kPlayers>& n) override {
        me = Seen().me;
        rules.level = player.board;
        rules.extraTurns = player.extraTurns;
        rules.bucket = player.bucket;
        faults.drift = player.drift;
        faults.spoil = player.spoil;
        rules.noEndBoard = player.noEndBoard;
        faults.startDiffers = player.startDiffers;
        faults.loadTicks = player.loadTicks;
        dice.seed(player.seed);
        rng.seed(player.seed + 77);
        think = -1;
        shotFrom = {};
        return onScreen = !player.cannotOpen && FakeGame::Start(s, n);
    }
    void Leave() override { FakeGame::Leave(); onScreen = false; }
    void LockInput(bool on) override {
        FakeGame::LockInput(on);
        allowed = on ? -1 : Shooter();      // as in Peggle: one player's input is on, not everyone's
    }
    void PlayerQuits() { onScreen = false; Quit(); }

    void Act() {                            // the player, before the mod has its turn
        if (Flying()) {
            if (player.presses && Below(player.presses) == 0) Press(int(Below(801)) - 400);
            return;
        }
        if (locked || Shooter() != allowed || !CanShoot()) { think = -1; return; }
        if (think < 0) {
            think = player.hasty ? 0 : 1 + int(Below(player.think));
            angle = kDown + float(int(Below(2601)) - 1300) / 1000.0f;
        }
        cannon = angle;
        if (player.sleeps) return;
        if (think-- > 0) { if (think % 3 == 0) match->Aimed(angle + float(think) / 100); return; }
        shotFrom = Now();
        Click(angle);
    }

private:
    uint32_t Below(int n) { return dice() % uint32_t(n); }
    std::mt19937 dice;                      // what the player does
    int think = -1, allowed = -1;
    float angle = 0;
};
SideGame* g_side = nullptr;

class Side final : public ISide {
public:
    bool Ready() override {
        for (int i = 0; i < 500 && !g_ready; ++i) Sleep(10);
        if (!g_ready) return false;
        g_now = [] { return g_clock; };
        g_signalOn = false;                // test windows never flash or beep
        WNDCLASSA c{};
        c.lpfnWndProc = DefWindowProcA;
        c.hInstance = g_self;
        c.lpszClassName = "DuelSide";
        RegisterClassA(&c);
        window_ = CreateWindowA("DuelSide", "side", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, nullptr, nullptr, g_self, nullptr); // never shown
        if (!window_) return false;
        ui::Init(window_);                  // as OnFrame does when Peggle's window is there
        g_app->uiReady = true;
#ifdef PVP_PRACTICE_OFFLINE
        ui::SetSetup(g_app->choice);        // also start on Duel after an interrupted pool test
#else
        LoadChoice();
#endif
        return true;
    }
    void Play(const SideRules& r) override { g_side->player = r; player_ = ::pool::Player(r.seed); table::g_last = {2000, 1500, 1400}; }   // short games of pool
    void Wish(int wish) override { table::g_wish = table::Wish(wish); }
    void Frame() override {
        g_clock += 10;
        g_side->Tick();
        g_side->Act();
        if (table::g_play && table::g_seen.mine && !table::g_seen.over) player_.Step(*table::g_play);
        if (table::g_play) table::g_play->TakeHappened();
        g_hooks.onFrame();
        g_drawn.clear();
        g_hooks.onDraw(&g_drawn);          // opaque marker, no graphics device
    }
    void Get(SideState& o) override {
        const View& v = Seen();
        const FakeGame& f = *g_side;
        o = SideState();
        o.phase = int(v.phase); o.me = v.me; o.turn = int(v.turn); o.shooter = v.shooter; o.winner = v.winner;
        o.again = v.again;
        o.end = int(v.end); o.repairs = v.repairs; o.net = int(g_app->net ? g_app->net->State() : NetState::Idle);
        o.iAgreed = v.iAgreed; o.theyAgreed = v.theyAgreed; o.slow = v.slow; o.off = g_app->broken;
        o.id = v.setup.id; o.stage = v.setup.level.stage; o.level = v.setup.level.level;
        for (int i = 0; i < RuleCount; ++i) { o.rules[i] = v.setup.rules[i]; o.startedRules[i] = f.setup.rules[i]; }
        o.toWin = v.toWin; o.timeLeft = v.timeLeft; o.timeUps = f.timeUps;
        o.first = v.setup.first; o.inOrder = v.setup.inOrder;
        o.onScreen = g_side->onScreen; o.locked = f.locked; o.flying = f.Flying(); o.over = f.IsOver();
        o.starts = f.starts; o.shots = f.fired; o.boardShooter = f.Shooter();
        o.startedStage = f.setup.level.stage; o.startedLevel = f.setup.level.level;
        o.seed = f.setup.level.seed; o.hash = f.HashNoBucket(); o.late = f.lateInputs;
        o.shotFrom = g_side->shotFrom;
        for (int p = 0; p < 2; ++p) {
            o.points[p] = v.score[p].points; o.balls[p] = v.score[p].balls; o.wins[p] = v.wins[p]; o.series[p] = v.series[p];
            o.character[p] = v.setup.character[p]; o.startedCharacter[p] = f.setup.character[p];
            o.boardPoints[p] = f.ScoreOf(p).points; o.boardBalls[p] = f.ScoreOf(p).balls;
            strncpy_s(o.names[p], v.names[p].c_str(), _TRUNCATE);
        }
        o.pool = v.setup.pool; o.table = table::g_play != nullptr;
        if (o.table) {
            const ::pool::View& t = table::g_play->Now();
            o.turns = t.turnNumber; o.differences = table::g_seen.differences; o.breaker = table::g_breaker; o.tableWinner = table::g_seen.winner;
            o.mine = table::g_seen.mine; o.rolling = t.phase == ::pool::Phase::Rolling; o.tableOver = table::g_seen.over;
            o.tableHash = 2166136261u;
            for (const ::pool::BallView& b : t.balls) for (const double d : {b.in ? b.at.x : 0, b.in ? b.at.y : 0}) o.tableHash = (o.tableHash ^ uint32_t(std::llround(d * 65536))) * 16777619u;
            strncpy_s(o.ended, table::g_seen.ended.c_str(), _TRUNCATE);
        }
        o.thoughts = g_side->thoughts; o.difficulty = g_side->difficulty; o.fired = g_side->fired;
        strncpy_s(o.misuse, f.misuse.c_str(), _TRUNCATE);
        strncpy_s(o.endText, v.endText.c_str(), _TRUNCATE);
    }
    void Quit() override { g_side->PlayerQuits(); }
    void MenuButton() override { g_menuClick = true; }
    bool Find(const char* text, int& x, int& y) override {
        bool found = false;                 // the last one: buttons come after titles
        for (const Drawn& d : g_drawn)
            if (d.text == text) { x = d.x + d.w / 2; y = d.y + 7; found = true; }
        return found;
    }
    bool Shows(const char* part) override {
        for (const Drawn& d : g_drawn) if (d.text.find(part) != std::string::npos) return true;
        return false;
    }
    int Text(int i, char* out, int size) override {
        if (i < 0 || i >= int(g_drawn.size())) return 0;
        strncpy_s(out, size_t(size), g_drawn[size_t(i)].text.c_str(), _TRUNCATE);
        return 1;
    }
    void Click(int x, int y) override {
        SendMessageA(window_, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
        SendMessageA(window_, WM_LBUTTONUP, 0, MAKELPARAM(x, y));
    }
    void Key(int vk) override {
        SendMessageA(window_, WM_KEYDOWN, WPARAM(vk), 1);
        SendMessageA(window_, WM_KEYUP, WPARAM(vk), LPARAM(0xC0000001));
    }
    void Type(const char* text) override {
        for (; *text; ++text) SendMessageA(window_, WM_CHAR, WPARAM(*text), 1);
    }
private:
    HWND window_ = nullptr;
    ::pool::Player player_{1};
};
Side g_theSide;
} // namespace

void SetEvents(const GameEvents& ev) { g_ev = ev; }
bool DuelOnScreen() { return g_side && g_side->onScreen; }
} // the looks of Chaos Mode are not here
namespace chaos {
void Draw(void*) {}
void SetShift(bool (*)(void*, float&, float&)) {}
uint32_t Active() { return 0; }
namespace wheel { bool Showing() { return false; } void Draw(void*) {} }
}
namespace duel {
// Peggle's computer player, only for the bot: takes its time and always finds the same shot.
bool Think(int difficulty) {
    if (!g_side->CanShoot() || g_side->thinks) return false;
    g_side->difficulty = difficulty;
    g_side->thinks = 150;
    return true;
}
Thought Thinking(float& angle) {
    if (!g_side->thinks) return Thought::None;
    if (--g_side->thinks) return Thought::Busy;
    ++g_side->thoughts;
    angle = kDown + .25f;
    return Thought::Done;
}
std::unique_ptr<IGame> CreateGame(std::string&) {
    auto game = std::make_unique<SideGame>();
    game->match = &g_reporter;
    g_side = game.get();
    return game;
}

} // namespace duel
} // namespace pvp

extern "C" __declspec(dllexport) ISide* __cdecl DuelSide() { return &pvp::duel::g_theSide; }
