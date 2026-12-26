// The screens of online Duel: connecting, the lobby, whose turn it is, and the result.
//
// Input comes from subclassing the game's window; output goes only through the drawing
// helpers of pvp::game. Coordinates are Peggle's logical 800x600. Everything drawn with one
// of Peggle's own pictures also has a plain version. docs/UI_STYLE.md explains the look.
//
// Peggle's Duel already shows both names, scores and balls, so nothing here repeats them
// during a game.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef DrawText // windows.h renames it to DrawTextA, which would break game::DrawText
#include "duel.h"
#include "lobby.h"
#include "widescreen.h"
#include "window_input.h"
#include "chaos/engine.h"
#include "chaos/wheel.h"

#include <algorithm>
#include <bitset>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace pvp {
namespace duel {
namespace ui {
namespace {

using game::Art;
using game::TextSize;

// ---------------------------------------------------------------- characters
// Order, names and powers as in Peggle's characters/characters.cfg, the same order as
// CharacterMgr in the running game. Power names as the game writes them.
struct Character { const char *name, *power; };
constexpr Character kCast[] = {
    {"Bjorn", "Super Guide"},      {"Jimmy Lightning", "Multiball"}, {"Kat Tut", "Pyramid"},
    {"Splork", "Space Blast"},     {"Claude", "Flippers"},           {"Renfield", "Spooky Ball"},
    {"Tula", "Flower Power"},      {"Warren", "Lucky Spin"},         {"Lord Cinderbottom", "Fireball"},
    {"Master Hu", "Zen Ball"},
};
static_assert(sizeof kCast / sizeof kCast[0] == kCharacters, "one entry per character");

// ---------------------------------------------------------------- layout
constexpr int kScreenW = 800, kScreenH = 600;
constexpr int kMenuW = 560, kMenuX = (kScreenW - kMenuW) / 2, kMenuMid = kScreenH / 2; // its height depends on what it shows
constexpr int kResultW = 520, kResultX = (kScreenW - kResultW) / 2;
constexpr int kAskW = 440, kAskH = 188, kAskX = (kScreenW - kAskW) / 2, kAskY = (kScreenH - kAskH) / 2;
constexpr int kPad = 35;    // from a dialog's edge to its contents, as in the game
constexpr int kLineH = 18, kSmallLineH = 15;
constexpr int kButtonH = 34, kToggleH = 27, kFieldH = 24; // both button heights are fixed by the art
constexpr int kRowH = kToggleH + 6, kRowLabelW = 132;
constexpr int kSideH = 166, kCardH = 94, kStatusH = 52, kLobbyWaitH = 146, kChaosH = 50;

// The turn sits on the ornament in the top corner beside that player's score: no level has
// a peg there, and Peggle shows nothing there.
constexpr int kTurnW = 77, kTurnH = 50, kTurnY = 1;
constexpr int kTurnX[kPlayers] = {1, kScreenW - 1 - kTurnW};

// "Go again" stands under the game's own "<name>'s Turn" and is gone before anyone has aimed.
constexpr int kAgainY = 232;
constexpr ULONGLONG kAgainMs = 2400;

constexpr int kNoticeW = 230, kNoticeH = 24, kNoticeTallH = 38, kNoticeX = 98, kNoticeY = 54;
constexpr int kTableNoticeX = 88, kTableNoticeY = 111, kTableNoticeW = 244;   // over the pool table: between the clock and the wood, left of the round window
constexpr int kNoticeWide = 600, kNoticeLow = 588; // outside a game: centered, the bottom edge

constexpr size_t kShownNotices = 2, kMaxNotices = 6;
constexpr ULONGLONG kNoticeMs = 3000, kNoticeBusyMs = 1500, kFadeInMs = 120, kFadeOutMs = 250;
constexpr ULONGLONG kPressMs = 120;
constexpr ULONGLONG kSettleMs = 700, kOpenMs = 400; // a click meant for a shot must not press a new button
constexpr ULONGLONG kMaxFeverMs = 40000;

constexpr size_t kMaxName = 24, kMaxAddress = 70, kMaxPort = 5, kMaxCode = 20;
constexpr size_t kMaxLobbyName = lobby::kMaxName, kMaxPassword = lobby::kMaxPassword;

constexpr uint32_t kWhite = 0xFFFFFFFF, kDim = 0xFFB4C8F0;
constexpr uint32_t kValue = 0xFF74E2FF, kTitle = 0xFF63F7FF;
constexpr uint32_t kGold = 0xFFFFE36C;
constexpr uint32_t kRed = 0xFFFF9A8A, kGreen = 0xFF7CF08A, kWin = 0xFFB8FF6C;
constexpr uint32_t kDark = 0xFF1C1410, kTeal = 0xFF2E8C96, kBronze = 0xFFBE8E58;
constexpr uint32_t kBody = 0xF024137B, kEnamel = 0xFF14229A, kScreen = 0xC0050C38;
constexpr uint32_t kColor[kPlayers] = {kPlayer1Color, kPlayer2Color};

// ---------------------------------------------------------------- state
enum Item { // Tab follows this order, which is the order on the screen
    Name, LobbyCreateBtn, LobbyJoinBtn, Code, NewCodeBtn, CopyBtn, Port, TunnelBtn, HostBtn, Address, JoinBtn, BotBtn, OwnDuelBtn, PoolBtn, SettingsBtn,
    Server, ServerBtn, DefaultBtn, ListRows, ListPrev = ListRows + 6, ListNext, RefreshBtn,
    LobbyName, SayLaterBtn, SayDuelBtn, SayPoolBtn, ListedBtn, LockedBtn, Password, ShowPassBtn, NewPassBtn, LobbyGoBtn, LobbyBackBtn,
    BotLevels, BotGoBtn = BotLevels + 3, BotBackBtn,
    DuelGameBtn, PoolGameBtn, CharPrev, CharNext, StagePrev, StageNext, LevelPrev, LevelNext, HostFirst, JoinerFirst, OneBtn, OrderBtn,
    ChaosRulesBtn, ChaosOffBtn, ChaosOnBtn, RulesBtn, RuleBtns, NormalBtn = RuleBtns + 2 * kListedRules, // for each setting: the option before, the next one
    SwitchBtns, BackBtn = SwitchBtns + 2 * options::Count,      // off and on for each
    AgreeBtn, ChangeBtn, LeaveBtn, SendAwayBtn, KeepBtn, QuitBtn, ItemCount, None = -1 };
constexpr int kListRows = ListPrev - ListRows;
constexpr ULONGLONG kListMs = 5000;     // the list is asked for again so long after the last answer
enum class Screen { Nothing, Connect, Place, Bot, Settings, Wait, Lobby, Rules, Ask, Result, Ended };

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    bool Has(int px, int py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};
struct TimedNotice { std::string text; ULONGLONG shown; bool everywhere; NoticeLife life; }; // shown = 0 while it waits its turn
struct Hooked { HWND hwnd; WNDPROC next; };

struct State {
    bool active = false;
    bool open = false;
    bool openedSince = false;   // by Open, since the last Draw
    bool rules = false;         // the lobby shows its page with Duel's rules
    bool chaosPage = false;     // that page has the rules of Chaos Mode
    bool settings = false;      // the connecting screen shows its page with the player's switches
    bool bot = false;
    int botLevel = 1;           // as Commands::botLevel
    options::Switch switches[options::Count];   // as the mod last said
    bool inPeggle = false;      // they are in Peggle's own Options window, so there is no such page
    int helped = 0;             // the switch that the line of help is about
    bool display = false;       // a display has changed
    int focus = LobbyCreateBtn;
    std::string name = "Player";
    std::string code;           // as typed; FormatJoinCode tells if it is complete. Never log it
    std::string port = std::to_string(kDefaultPort); // only for hosting
    bool tunnel = true;         // host for a tunnel program on this PC
    std::string address;        // only for joining, with the host's port in it
    // A lobby on a server
    enum Place { NoPlace, Create, JoinIt } place = NoPlace;     // the page for it is open instead of the first one
    Place lastPlace = NoPlace;
    bool viaLobby = false;      // the current or last connection
    std::string lobbyName;
    std::string server;         // as the player typed it. Empty: defaultServer, if there is one
    std::string defaultServer;  // came with the mod. Never shown
    bool serverOpen = false;    // with a default the field for another one shows only on request
    std::string password;       // never log, say or save it
    bool showPassword = false;
    bool listed = true, locked = true;  // the lobby to create: in the public list, with a password
    bool gameSaid = false;              // the host has chosen a game, so the list may tell it
    LobbyList list;                     // from a server that anyone may run: only to look at
    std::string listServer;             // which one it was asked for
    ULONGLONG askedAt = 0;              // 0: ask at once
    int listPage = 0;
    Setup setup;                // the host's choice, and always our own character
    bool told = false;          // the match knows what we had chosen before connecting
    Commands cmd;
    std::vector<TimedNotice> notices;

    // Last values given to Draw, used to decide which buttons work.
    View view;
    NetState net = NetState::Idle;
    LevelRef played;            // the level of the current or last game
    uint32_t playedId = 0;      // and its setup
    bool hasPlayed = false;     // since we connected
    bool playedPool = false;    // and the last game was pool
    ULONGLONG phaseSince = 0, resultSince = 0;
    uint32_t turn = 0;
    ULONGLONG againSince = 0;   // a turn that the bucket gave; 0: no
    ULONGLONG quietUntil = 0;   // the second half of a double click must not press anything

    // Mouse. The rectangles are the ones last drawn, so a click always means
    // what the player saw.
    Rect rects[ItemCount], panel;
    int mouseX = -1, mouseY = -1;
    LPARAM overlayUp = 0;       // last release taken by a screen in front of this menu
    ULONGLONG overlayUntil = 0;
    int pressed = None;         // mouse button went down on it and is still down
    int flash = None;           // chosen with the keyboard: looks pressed for a moment
    ULONGLONG flashUntil = 0;
    std::bitset<3> heldMouse;   // left, right, middle: their release is ours too
    bool click = false;         // play the sound at the next chance

    // Keys whose press we swallowed: swallow the matching repeat/release too.
    std::bitset<256> held;
    bool eatChar = false;

    HWND hwnd = nullptr;
    std::string windowClass; // to find the new window if the game recreates it
};
State g;
std::vector<Hooked> g_hooks; // outlives Shutdown if someone subclassed after us
bool (*g_first)(void*, unsigned, uintptr_t, intptr_t) = nullptr; // see SetFirst

// ---------------------------------------------------------------- text
uint32_t Fade(uint32_t argb, int alpha) { // alpha 0 to 255 scales the color's own
    return (argb & 0xFFFFFF) | ((argb >> 24) * static_cast<uint32_t>(alpha) / 255) << 24;
}

uint32_t Shade(uint32_t argb) { // a dark version, for behind text in the color itself
    uint32_t dark = 0xFF000000;
    for (int s = 0; s < 24; s += 8) dark |= ((argb >> s & 255) * 2 / 5) << s;
    return dark;
}

// Only what the game's fonts can show.
std::string Printable(const std::string& s, size_t most) {
    std::string out;
    for (unsigned char c : s.substr(0, most)) out += c < 32 || c > 126 ? '?' : c == '\\' || c == '|' ? '/' : static_cast<char>(c);
    return out;
}

// Makes text printable and cuts it to maxW pixels.
std::string Clean(const std::string& s, int maxW, TextSize size = TextSize::Medium) {
    std::string out = Printable(s, 128);
    if (game::TextWidth(out, size) <= maxW) return out;
    while (!out.empty() && game::TextWidth(out + "..", size) > maxW) out.pop_back();
    return out.empty() ? out : out + "..";
}

// A text with a player's name in it. Only the name gets shorter if it is too long.
std::string Named(const std::string& before, const std::string& name, const std::string& after, int maxW,
                  TextSize size = TextSize::Medium) {
    return before + Clean(name, maxW - game::TextWidth(before + after, size), size) + after;
}

void Text(void* gr, int x, int y, int maxW, const std::string& s, uint32_t color, TextSize size = TextSize::Medium) {
    const std::string t = Clean(s, maxW, size);
    if (!t.empty()) game::DrawText(gr, x, y, t, color, size);
}

void Centered(void* gr, int x, int y, int w, const std::string& s, uint32_t color, TextSize size = TextSize::Medium) {
    const std::string t = Clean(s, w, size);
    if (!t.empty()) game::DrawText(gr, x + (w - game::TextWidth(t, size)) / 2, y, t, color, size);
}

// Splits text at spaces into lines of at most w pixels. The last one gets all the rest.
std::vector<std::string> Wrap(const std::string& text, int w, size_t most, TextSize size = TextSize::Medium) {
    std::string s;
    for (unsigned char c : text.substr(0, 512)) s += (c >= 32 && c < 127) ? static_cast<char>(c) : '?';
    std::vector<std::string> lines;
    while (!s.empty()) {
        size_t cut = lines.size() + 1 < most ? s.size() : 0;
        if (!cut) { lines.push_back(s); break; }
        while (cut > 1 && game::TextWidth(s.substr(0, cut), size) > w) {
            const size_t space = s.rfind(' ', cut - 1);
            cut = space != std::string::npos && space > 0 ? space : cut - 1;
        }
        lines.push_back(s.substr(0, cut));
        s.erase(0, cut + (cut < s.size() && s[cut] == ' '));
    }
    return lines;
}

void DrawLines(void* gr, int x, int y, int w, size_t most, const std::string& s, uint32_t color, TextSize size) {
    for (const std::string& line : Wrap(s, w, most, size)) {
        Text(gr, x, y, w, line, color, size);
        y += size == TextSize::Small ? kSmallLineH : kLineH;
    }
}

// ---------------------------------------------------------------- what we know
bool Online() {
    return g.net == NetState::Listening || g.net == NetState::Connecting || g.net == NetState::Connected;
}

bool InGame(Phase p) {
    return p == Phase::Loading || p == Phase::MyTurn || p == Phase::TheirTurn || p == Phase::Settling || p == Phase::Pool;
}

int Me() { return g.view.me == 1 ? 1 : 0; }
int Them() { return 1 - Me(); }

std::string NameOf(int player) {
    const std::string& n = g.view.names[static_cast<size_t>(player)];
    return !n.empty() ? n : player == Me() ? "You" : "Your friend";
}

const Character& Played(int player) { return kCast[g.setup.character[static_cast<size_t>(player)] % kCharacters]; }

// The next one that can play online.
uint8_t OtherCharacter(uint8_t c, int step) {
    int n = c;
    do n = (n + step + kCharacters) % kCharacters; while (!Playable(n));
    return static_cast<uint8_t>(n);
}

bool SameLevel(const LevelRef& a, const LevelRef& b) { return a.stage == b.stage && a.level == b.level; }

// Goes through all levels, and from the last to the first.
LevelRef Stepped(LevelRef l, int step) {
    const int all = kStages * kStageLevels;
    const int n = ((l.stage * kStageLevels + l.level + step) % all + all) % all;
    l.stage = n / kStageLevels;
    l.level = n % kStageLevels;
    return l;
}

// The level that agreeing starts. In order, that is the next one, unless the match has
// already moved on or the host has chosen something else since the last game.
LevelRef NextLevel(const View& v) {
    const bool after = v.phase == Phase::Over && !g.playedPool && v.setup.inOrder && v.setup.id == g.playedId;
    return after && SameLevel(v.setup.level, g.played) ? Stepped(g.played, 1) : v.setup.level;
}

std::string LevelText(const LevelRef& l) {
    const std::string name = game::LevelName(l.stage, l.level);
    return std::to_string(l.stage + 1) + "-" + std::to_string(l.level + 1) + (name.empty() ? "" : "  " + name);
}

// Normal, but for Chaos Mode, which the page with the rules does not touch.
Rules NormalBut(const Rules& r) { Rules n = NormalRules(); std::copy(r.begin() + Chaos, r.end(), n.begin() + Chaos); return n; }
// The page that is open: its rules, and what its button for the normal ones makes of them.
int FirstRow() { return g.chaosPage ? static_cast<int>(ChaosEvery) : 0; }
int RowsShown() { return g.chaosPage ? kChaosRules : kListedRules; }
Rules PageNormal() {
    if (!g.chaosPage) return NormalBut(g.setup.rules);
    Rules n = g.setup.rules;
    for (int i = ChaosEvery; i < RuleCount; ++i) n[static_cast<size_t>(i)] = kRules[i].normal;
    return n;
}
bool RandomLevels(const Setup& s) { return ValueOf(s.rules, RandomLevel) != 0; }
bool MatchGoesOn(const View& v) { return v.toWin > 1 && v.series[0] < v.toWin && v.series[1] < v.toWin; }

// The option of a setting as words. A head start needs the name of whom it is for.
std::string OptionText(const Rules& r, Rule rule, int w, TextSize size, bool brief) {
    const Option& o = Chosen(r, rule);
    if (rule != HeadStart || !o.value) return brief ? o.brief : o.label;
    return Named("", NameOf(o.value < 0 ? 1 : 0), std::string(" ") + o.brief, w, size);
}

// Every setting that is not the normal one, in as many lines as there may be.
std::vector<std::string> ChangedRules(const Rules& r, int w, size_t most) {
    std::vector<std::string> parts, lines(1);
    for (int i = 0; i < kListedRules; ++i)      // Chaos Mode has its own switch right above
        if (r[static_cast<size_t>(i)] != kRules[i].normal) parts.push_back(OptionText(r, static_cast<Rule>(i), w / 2, TextSize::Small, true));
    if (parts.empty()) return {"Normal rules"};
    for (size_t i = 0; i < parts.size(); ++i) {
        const auto more = [&](size_t left) { return left ? " and " + std::to_string(left) + " more" : std::string(); };
        const std::string text = parts[i] + (i + 1 < parts.size() ? "," : "");
        const std::string longer = lines.back().empty() ? text : lines.back() + " " + text;
        const bool last = lines.size() == most;     // then what is left must fit too, at least as a number
        if (game::TextWidth(longer + (last ? more(parts.size() - i - 1) : ""), TextSize::Small) <= w) lines.back() = longer;
        else if (!last) lines.push_back(text);
        else {
            if (!lines.back().empty() && lines.back().back() == ',') lines.back().pop_back();
            lines.back() += more(parts.size() - i);
            break;
        }
    }
    return lines;
}

bool CanGoOn() { return g.net == NetState::Connected && g.view.end == End::None; }

// What is in front of the player now. Everything else follows from it.
Screen Where() {
    const Phase p = g.view.phase;
    if (!g.open) return p == Phase::Over ? Screen::Result : p == Phase::Ended ? Screen::Ended : Screen::Nothing;
    if (InGame(p)) return Screen::Ask;
    if (p == Phase::Ended || !Online()) {
        if (g.settings && !g.inPeggle) return Screen::Settings;
        return g.bot ? Screen::Bot : g.place ? Screen::Place : Screen::Connect;
    }
    if ((p != Phase::Lobby && p != Phase::Over) || g.net != NetState::Connected) return Screen::Wait;
    return g.rules && !g.setup.pool ? Screen::Rules : Screen::Lobby;
}

const std::string& ServerInUse() { return g.server.empty() ? g.defaultServer : g.server; }
bool ServerField() { return g.serverOpen || g.defaultServer.empty(); }

// The lobby in the list that has the typed name, or nothing.
const ListedLobby* Picked() {
    const std::string name = lobby::CleanName(g.lobbyName);
    for (const ListedLobby& l : g.list.lobbies) if (l.name == name) return &l;
    return nullptr;
}
int ListPages() { return std::max(1, (static_cast<int>(g.list.lobbies.size()) + kListRows - 1) / kListRows); }

// To join: one that is known to have none gets no field for it. But what was typed always counts, so
// that no server can take the password away by saying that there is none.
bool AsksPassword() {
    if (g.place == State::Create) return g.locked;
    const ListedLobby* l = Picked();
    return !l || l->password || !g.password.empty();
}

bool EnabledPlace(int item) {
    const bool create = g.place == State::Create;
    if (item == Server) return ServerField();
    if (item == ServerBtn) return !ServerField();
    if (item == DefaultBtn) return ServerField() && !g.defaultServer.empty();
    if (item == Password || item == ShowPassBtn) return AsksPassword();
    if (item == NewPassBtn) return create && g.locked;
    if (item >= SayLaterBtn && item <= LockedBtn) return create;
    if (item == RefreshBtn) return !create && !ServerInUse().empty();
    if (item >= ListRows && item < ListPrev) return !create && static_cast<size_t>(g.listPage * kListRows + item - ListRows) < g.list.lobbies.size();
    if (item == ListPrev) return !create && g.listPage > 0;
    if (item == ListNext) return !create && g.listPage + 1 < ListPages();
    return item >= Server && item <= LobbyBackBtn;
}

bool Enabled(int item) {
    const bool host = Me() == 0;
    switch (Where()) {
    case Screen::Connect:
        if (item == CopyBtn) return !FormatJoinCode(g.code).empty();
        if (item == OwnDuelBtn) return game::CanOpenDuel();
        if (item == PoolBtn) return game::MainMenuFree();
        return (item >= Name && item <= BotBtn) || (item == SettingsBtn && !g.inPeggle);
    case Screen::Place:
        return EnabledPlace(item);
    case Screen::Bot:
        return item >= BotLevels && item <= BotBackBtn;
    case Screen::Settings:
        return item >= SwitchBtns && item <= BackBtn;
    case Screen::Wait:
        if (g.viaLobby) return item == LeaveBtn || (item == ShowPassBtn && g.net == NetState::Listening && g.locked);
        return item == LeaveBtn || (item == CopyBtn && g.net == NetState::Listening && !FormatJoinCode(g.code).empty());
    case Screen::Lobby:
        if (item == AgreeBtn) return CanGoOn() && !g.view.iAgreed;
        if (item == DuelGameBtn || item == PoolGameBtn) return host;
        if (item == SendAwayBtn) return host && g.viaLobby && CanGoOn();
        if (g.setup.pool) return item == LeaveBtn; // only Duel uses characters and levels
        if (item >= StagePrev && item <= OrderBtn && item != HostFirst && item != JoinerFirst && RandomLevels(g.setup)) return false;
        return item == LeaveBtn || item == CharPrev || item == CharNext || item == RulesBtn ||
               (host && ((item >= StagePrev && item <= OrderBtn) || item == ChaosOffBtn || item == ChaosOnBtn || (item == ChaosRulesBtn && g.setup.rules[Chaos])));
    case Screen::Rules:
        return item == BackBtn || (host && (item == NormalBtn || (item >= RuleBtns && item < RuleBtns + 2 * RowsShown())));
    case Screen::Ask:    return item == KeepBtn || item == QuitBtn;
    case Screen::Result: return item == LeaveBtn || (CanGoOn() && (item == ChangeBtn || (item == AgreeBtn && !g.view.iAgreed)));
    case Screen::Ended:  return item == LeaveBtn;
    case Screen::Nothing: break;
    }
    return false;
}

bool IsField(int item) {
    return item == Name || item == Code || item == Port || item == Address || item == LobbyName || item == Password || item == Server;
}

// Ends, because every screen has something that always works.
void MoveFocus(int step) {
    if (Where() == Screen::Nothing) return;
    do g.focus = (g.focus + step + ItemCount) % ItemCount; while (!Enabled(g.focus));
}

void FixFocus() {
    const Screen s = Where();
    if (s == Screen::Nothing || Enabled(g.focus)) return;
    // Stay on the button after agreeing: a second Enter must not reach "Leave".
    if (g.focus == AgreeBtn && CanGoOn() && (s == Screen::Lobby || s == Screen::Result)) return;
    if (s == Screen::Place && g.focus >= ListRows && g.focus <= ListNext) { g.focus = LobbyName; return; }  // that lobby is gone
    for (const int item : {LobbyCreateBtn, LobbyGoBtn, BotGoBtn, AgreeBtn, KeepBtn, LeaveBtn, BackBtn}) // the main button of each screen
        if (Enabled(item)) { g.focus = item; return; }
}

void OpenMenu(bool open) {
    g.open = open;
    g.rules = g.settings = g.bot = false;
    g.pressed = None;
    g.quietUntil = 0;
    g.panel = Rect();           // unknown until it is drawn
    g.showPassword = false;
    if (open) FixFocus();
}

// The page with the rules and the lobby are two sides of one dialog.
void TurnRules(bool rules, bool chaosPage = false) {
    const bool was = std::exchange(g.chaosPage, chaosPage);
    g.rules = rules;
    g.pressed = None;
    g.panel = Rect();
    g.focus = static_cast<int>(rules ? BackBtn : was ? ChaosRulesBtn : RulesBtn);
}

// And so are the player's switches and the connecting screen.
void TurnSettings(bool settings) {
    g.settings = settings;
    g.pressed = None;
    g.panel = Rect();
    g.focus = settings ? static_cast<int>(BackBtn) : static_cast<int>(SettingsBtn);
}

// The page for playing against the bot.
void TurnBot(bool bot) {
    g.bot = bot;
    g.pressed = None;
    g.panel = Rect();
    g.focus = bot ? static_cast<int>(BotGoBtn) : static_cast<int>(BotBtn);
}

// The page for a lobby takes the place of the first one, and stays until the player goes back.
void TurnToPlace(State::Place place) {
    if (g.view.phase == Phase::Ended && !place) g.cmd.leave = true;     // why it ended has been read
    const bool creating = g.place == State::Create;
    if (place && place != g.lastPlace) {    // a friend's lobby is not the name of an own one, nor the other way round
        g.lastPlace = place;
        g.lobbyName.clear();
        g.password.clear();
    }
    if (place == State::Create && g.lobbyName.empty()) {    // not the player's name: anyone can read the list
        const std::string code = GenerateJoinCode();
        g.lobbyName = code.empty() ? "" : lobby::CleanName("lobby " + code);
    }
    g.askedAt = 0;
    g.listPage = 0;
    g.serverOpen = false;
    g.place = place;
    g.showPassword = false;
    g.pressed = None;
    g.panel = Rect();
    g.focus = !place ? creating ? LobbyCreateBtn : LobbyJoinBtn : ServerInUse().empty() ? Server : place == State::Create ? LobbyName : RefreshBtn;
}

// A key or our page. One that can not be turned on says why.
void Switch(int which, bool on) {
    const options::Switch& s = g.switches[which];
    g.helped = which;
    if (s.on == on) return;
    if (on && !s.why.empty()) { if (Where() != Screen::Settings) Notice(s.why, true); return; }
    g.cmd.want[which] = on;
}

// By the player. After a match has ended the menu says why, and that is then read.
void CloseMenu() {
    if (g.view.phase == Phase::Ended) g.cmd.leave = true;
    OpenMenu(false);
}

// ---------------------------------------------------------------- text fields
bool Allowed(int item, char c) {
    const bool digit = c >= '0' && c <= '9';
    if (item == Name) return c >= 32 && c < 127;
    if (item == LobbyName || item == Password) return c >= 32 && c < 127 && c != '\\' && c != '|';     // the font has no pictures for these two
    if (item == Port) return digit;
    if (digit || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-') return true;
    return item == Code ? c == ' ' : std::strchr("._:/[]%", c) != nullptr;
}

std::string* Field(int item) {
    return item == Name ? &g.name : item == Code ? &g.code : item == Address ? &g.address : item == Port ? &g.port
         : item == LobbyName ? &g.lobbyName : item == Password ? &g.password : item == Server ? &g.server : nullptr;
}

void TypeInto(int item, const std::string& text) {
    std::string* f = Field(item);
    if (!f) return;
    const size_t limit = item == Name ? kMaxName : item == Code ? kMaxCode : item == Address || item == Server ? kMaxAddress
                       : item == LobbyName ? kMaxLobbyName : item == Password ? kMaxPassword : kMaxPort;
    for (char c : text)
        if (c && f->size() < limit && Allowed(item, c)) *f += c;
}

int PortValue(const std::string& s) {
    if (s.empty() || s.size() > kMaxPort || s.find_first_not_of("0123456789") != std::string::npos) return 0;
    const int p = std::atoi(s.c_str());
    return p >= 1 && p <= 65535 ? p : 0;
}

// The parts of "host", "host:port", "[ipv6]:port" and a plain IPv6 address.
struct Target { std::string host; int port = 0; bool hasPort = false; }; // port 0 with hasPort: not a port
Target Split(const std::string& s) {
    Target t;
    size_t colon = s.find(':');
    if (!s.empty() && s[0] == '[') {
        const size_t end = s.find(']');
        t.host = s.substr(1, end == std::string::npos ? end : end - 1);
        colon = end != std::string::npos && end + 1 < s.size() && s[end + 1] == ':' ? end + 1 : std::string::npos;
    } else {
        if (colon != s.rfind(':')) colon = std::string::npos;
        t.host = s.substr(0, colon);
    }
    t.hasPort = colon != std::string::npos && colon + 1 < s.size();
    if (t.hasPort) t.port = PortValue(s.substr(colon + 1));
    return t;
}

std::vector<std::string> Words(const std::string& text) {
    std::vector<std::string> words;
    std::string w;
    for (char c : text + " ") {
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') { w += c; continue; }
        const size_t first = w.find_first_not_of("<>()\"'`,;=");
        if (first != std::string::npos) words.push_back(w.substr(first, w.find_last_not_of("<>()\"'`,;.:=") + 1 - first));
        if (!words.empty() && words.back().empty()) words.pop_back();
        w.clear();
    }
    return words;
}

// Finds the address in what someone was sent: "host:port", "tcp://host:port", "host port 123",
// or a whole line from ngrok's window. Empty if there is none.
std::string FindAddress(std::string s) {
    const size_t scheme = s.find("://");
    if (scheme != std::string::npos) s.erase(0, scheme + 3);
    const std::vector<std::string> words = Words(s);
    if (words.empty()) return "";
    size_t at = 0;
    if (scheme == std::string::npos)
        while (at < words.size() && words[at].find_first_of(".:") == std::string::npos) ++at;
    if (at == words.size()) return words.size() == 1 ? words[0].substr(0, words[0].find('/')) : "";
    std::string found = words[at].substr(0, words[at].find('/'));
    if (found.find(':') != std::string::npos) return found;
    size_t next = at + 1;
    if (next < words.size() && (words[next] == "port" || words[next] == "Port")) ++next;
    if (next < words.size() && PortValue(words[next])) found += ":" + words[next];
    return found;
}

void SetAddress(const std::string& s) {
    const std::string found = FindAddress(s);
    g.address.clear();
    TypeInto(Address, found);
}

// Says what is missing and goes there. True if we can connect.
bool ReadyTo(int item) {
    const auto stop = [](const char* why, int where) { Notice(why); g.focus = where; return false; };
    if (item == LobbyGoBtn) {
        const bool create = g.place == State::Create, typed = !g.server.empty();
        if (typed) {
            const std::string found = FindAddress(g.server);
            g.server.clear();
            TypeInto(Server, found);
        }
        const Target t = Split(typed ? g.server : g.defaultServer);
        const ListedLobby* l = create ? nullptr : Picked();
        if (t.host.empty() || (t.hasPort && !t.port)) {
            g.serverOpen = true;
            return stop(t.host.empty() ? "Type the address of a lobby server" : "The number after the address must be 1 to 65535", Server);
        }
        if (lobby::CleanName(g.lobbyName).empty()) return stop(create ? "Type a name for the lobby" : "Click a lobby in the list, or type its name", LobbyName);
        if (create && g.listed && lobby::ListName(g.lobbyName).empty())
            return stop("A name in the list can only have letters, digits, spaces and simple signs like - . ! ?", LobbyName);
        if (l && l->full) return stop("Two players are already in that lobby", LobbyName);
        if (g.password.empty() && (create ? g.locked : l && l->password)) return stop(create ? "Type a password, or click New" : "This lobby needs a password", Password);
        if (AsksPassword() && !g.password.empty() && lobby::CleanPassword(g.password).empty())
            return stop("A password has at least 6 characters: strangers can try to guess it", Password);
        return true;
    }
    if (item == HostBtn) { // whatever is in the address has nothing to do with hosting
        if (!PortValue(g.port)) return stop("Your port must be a number from 1 to 65535", Port);
    } else {
        SetAddress(g.address);
        const Target t = Split(g.address);
        const bool tunnel = t.host.find("ngrok") != std::string::npos;
        if (t.host.empty()) return stop("Enter the address your friend sent you", Address);
        if (t.hasPort && !t.port) return stop("The number after the address must be 1 to 65535", Address);
        if (tunnel && !t.hasPort) return stop("The address must end in a number, like :12345", Address);
        if (tunnel && g.code.find_first_not_of(" -") == std::string::npos) return stop("Enter the code your friend sent you", Code);
    }
    if (g.code.find_first_not_of(" -") != std::string::npos && FormatJoinCode(g.code).empty())
        return stop("A code has exactly 5 letters and digits", Code);
    return true;                // no code: hosting makes one
}

bool ReadClipboard(std::string& out) {
    if (!OpenClipboard(g.hwnd)) return false;
    if (HANDLE h = GetClipboardData(CF_TEXT)) {
        if (const char* p = static_cast<const char*>(GlobalLock(h))) {
            const size_t size = GlobalSize(h);
            for (size_t i = 0; i < size && i < 256 && p[i]; ++i) out += p[i];
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return !out.empty();
}

bool WriteClipboard(const std::string& s) {
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, s.size() + 1);
    char* p = h ? static_cast<char*>(GlobalLock(h)) : nullptr;
    if (p) {
        std::memcpy(p, s.c_str(), s.size() + 1);
        GlobalUnlock(h);
        if (OpenClipboard(g.hwnd)) {
            const bool ok = EmptyClipboard() && SetClipboardData(CF_TEXT, h); // the clipboard owns it now
            CloseClipboard();
            if (ok) return true;
        }
    }
    if (h) GlobalFree(h);
    return false;
}
#ifndef PVP_UI_READ_CLIPBOARD // the test replaces these to leave the real clipboard alone
#define PVP_UI_READ_CLIPBOARD ReadClipboard
#define PVP_UI_WRITE_CLIPBOARD WriteClipboard
#endif

// A pasted port, code or address replaces the old one, but only if it is one. Above all, an
// address pasted into the wrong place must not change the port we host on.
void Paste() {
    std::string s;
    if (!IsField(g.focus) || !PVP_UI_READ_CLIPBOARD(s)) return;
    const std::vector<std::string> words = Words(s);
    if (words.empty()) return;
    if (g.focus == Name) {
        TypeInto(Name, s.substr(s.find_first_not_of(" \t\r\n")));
    } else if (g.focus == LobbyName || g.focus == Password) {
        std::string* f = Field(g.focus);
        f->clear();
        const size_t first = s.find_first_not_of(" \t\r\n");
        TypeInto(g.focus, s.substr(first, s.find_first_of("\r\n", first) - first));
    } else if (g.focus == Port) {
        if (words.size() == 1 && PortValue(words[0])) g.port = words[0];
        else Notice(FindAddress(s).empty() ? "That isn't a port" : "That is an address. Only the friend who joins needs it.");
    } else if (g.focus == Code) {
        std::string code = FormatJoinCode(s);
        for (const std::string& w : words) if (code.empty()) code = FormatJoinCode(w);
        if (code.empty()) Notice("That isn't a code. It has 5 letters and digits.");
        else g.code = code;
    } else if (FindAddress(s).empty()) {
        Notice("That isn't an address");
    } else if (g.focus == Server) {
        g.server.clear();
        TypeInto(Server, FindAddress(s));
    } else {
        SetAddress(s);
    }
}

// ---------------------------------------------------------------- actions
void Activate(int item) {
    if (!Enabled(item)) return;
    g.focus = item;
    uint8_t& mine = g.setup.character[static_cast<size_t>(Me())];
    const auto chose = [] { g.cmd.chose = true; g.cmd.agree = false; };   // "Ready" was for the old one
    const auto says = [&](bool pool) {
        g.gameSaid = true;
        if (g.setup.pool != pool) { g.setup.pool = pool; chose(); }
    };
    if (item >= ListRows && item < ListPrev) {
        const ListedLobby& l = g.list.lobbies[static_cast<size_t>(g.listPage * kListRows + item - ListRows)];
        if (lobby::CleanName(g.lobbyName) != l.name || !l.password) g.password.clear();     // it was for another one
        g.lobbyName = l.name;
        g.focus = l.password ? Password : LobbyGoBtn;
        return;
    }
    if (item >= BotLevels && item < BotGoBtn) { g.botLevel = item - BotLevels; return; }
    if (item >= SwitchBtns && item < BackBtn) { Switch((item - SwitchBtns) / 2, (item - SwitchBtns) % 2 != 0); return; }
    if (item >= RuleBtns && item < NormalBtn) {
        const int rule = FirstRow() + (item - RuleBtns) / 2, all = kRules[rule].count;
        uint8_t& n = g.setup.rules[static_cast<size_t>(rule)];
        n = static_cast<uint8_t>((n + ((item - RuleBtns) % 2 ? 1 : all - 1)) % all);
        chose();
        return;
    }
    switch (item) {
    case Name:       g.focus = Code; break;     // Enter goes on to what is needed next
    case Code:       g.focus = Address; break;
    case Address:    g.focus = JoinBtn; break;
    case Port:       g.focus = HostBtn; break;
    case NewCodeBtn: g.cmd.newCode = true; break;
    case CopyBtn:    Notice(PVP_UI_WRITE_CLIPBOARD(FormatJoinCode(g.code)) ? "Code copied" : "Could not copy the code"); break;
    case TunnelBtn:  g.tunnel = !g.tunnel; break;
    case HostBtn: case JoinBtn:
        if (!ReadyTo(item)) return;
        // One connection request at a time; the last press wins.
        g.cmd.host = item == HostBtn;
        g.cmd.join = item == JoinBtn;
        g.cmd.lobby = g.cmd.bot = g.viaLobby = false;
        g.cmd.leave = false;
        break;
    case LobbyCreateBtn: TurnToPlace(State::Create); break;
    case LobbyJoinBtn:   TurnToPlace(State::JoinIt); break;
    case LobbyBackBtn:   TurnToPlace(State::NoPlace); break;
    case LobbyName:  g.focus = AsksPassword() ? Password : LobbyGoBtn; break;
    case Password:   g.focus = LobbyGoBtn; break;
    case Server:     g.focus = g.place == State::Create || ServerInUse().empty() ? LobbyName : RefreshBtn; g.askedAt = 0; break;
    case ServerBtn:  g.serverOpen = true; g.focus = Server; break;
    case DefaultBtn: g.server.clear(); g.serverOpen = false; g.cmd.forgetServer = true; g.focus = ServerBtn; break;
    case RefreshBtn: g.askedAt = 0; break;
    case ListPrev:   --g.listPage; break;
    case ListNext:   ++g.listPage; break;
    case SayLaterBtn: g.gameSaid = false; break;
    case SayDuelBtn: case SayPoolBtn: says(item == SayPoolBtn); break;
    case ListedBtn:  g.listed = !g.listed; break;
    case LockedBtn:  g.locked = !g.locked; break;
    case ShowPassBtn: g.showPassword = !g.showPassword; break;
    case NewPassBtn: {                          // good against guessing, and short enough to read out
        const std::string a = GenerateJoinCode(), b = GenerateJoinCode();
        if (a.empty() || b.empty()) { Notice("Could not make a password. Type one."); break; }
        g.password = a + "-" + b;
        g.showPassword = true;
        break;
    }
    case LobbyGoBtn:
        if (!ReadyTo(item)) return;
        g.cmd.host = g.place == State::Create;
        g.cmd.join = !g.cmd.host;
        g.cmd.lobby = g.viaLobby = true;
        g.cmd.bot = false;
        g.cmd.leave = false;
        g.showPassword = false;
        break;
    case BotBtn:     TurnBot(true); break;
    case BotBackBtn: TurnBot(false); break;
    case BotGoBtn:                              // the match sees a host whose friend is already there
        g.cmd.host = g.cmd.bot = true;
        g.cmd.join = g.cmd.lobby = g.viaLobby = g.cmd.leave = false;
        break;
    case OwnDuelBtn: g.cmd.ownDuel = true; OpenMenu(false); break;
    case PoolBtn:    g.cmd.pool = true; OpenMenu(false); break;
    case CharPrev:   mine = OtherCharacter(mine, -1); chose(); break;
    case CharNext:   mine = OtherCharacter(mine, 1); chose(); break;
    case StagePrev: case StageNext:
        g.setup.level = Stepped(g.setup.level, item == StagePrev ? -kStageLevels : kStageLevels); chose(); break;
    case LevelPrev: case LevelNext:
        g.setup.level = Stepped(g.setup.level, item == LevelPrev ? -1 : 1); chose(); break;
    case HostFirst: case JoinerFirst: // choosing the same again is not a change, which would undo "Ready"
        if (g.setup.first != (item == JoinerFirst)) { g.setup.first = item == JoinerFirst; chose(); }
        break;
    case OneBtn: case OrderBtn:
        if (g.setup.inOrder != (item == OrderBtn)) { g.setup.inOrder = item == OrderBtn; chose(); }
        break;
    case DuelGameBtn: case PoolGameBtn: says(item == PoolGameBtn); break;
    case SendAwayBtn: g.cmd = Commands{}; g.cmd.sendAway = true; break;
    case ChaosOffBtn: case ChaosOnBtn:
        if ((g.setup.rules[Chaos] != 0) != (item == ChaosOnBtn)) { g.setup.rules[Chaos] = item == ChaosOnBtn; chose(); }
        break;
    case RulesBtn:   TurnRules(true); break;
    case ChaosRulesBtn: TurnRules(true, true); break;
    case BackBtn:    if (Where() == Screen::Settings) TurnSettings(false); else TurnRules(false); break;
    case SettingsBtn: TurnSettings(true); break;
    case NormalBtn:  if (g.setup.rules != PageNormal()) { g.setup.rules = PageNormal(); chose(); } break;
    case AgreeBtn:   g.cmd.agree = true; break;
    case ChangeBtn:  OpenMenu(true); g.focus = g.setup.pool ? DuelGameBtn : Me() == 0 ? LevelNext : CharNext; FixFocus(); break;
    case KeepBtn:    OpenMenu(false); break;
    case LeaveBtn: case QuitBtn: {
        const Phase p = g.view.phase; // without a game, go back to where they can try again
        const bool again = item == LeaveBtn && p != Phase::Over && (p != Phase::Ended || !g.hasPlayed);
        g.cmd = Commands{};
        g.cmd.leave = true;
        OpenMenu(again);
        break;
    }
    }
}

bool MenuUses(WPARAM vk) {
    switch (vk) {
    case VK_TAB: case VK_RETURN: case VK_ESCAPE: case VK_BACK: case VK_DELETE:
    case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT:
        return true;
    }
    return g.open && MapVirtualKeyA(static_cast<UINT>(vk), MAPVK_VK_TO_CHAR) != 0; // types something
}

// The result has no menu to open first: its keys work while it shows.
bool ResultShows() { return !g.open && g.panel.w > 0; }
bool Settled() { return GetTickCount64() >= g.quietUntil && (g.open || GetTickCount64() - g.resultSince >= kSettleMs); }

void MenuKey(WPARAM vk, bool repeat) {
    switch (vk) {
    case VK_TAB: MoveFocus(GetKeyState(VK_SHIFT) < 0 ? -1 : 1); break;
    case VK_DOWN: case VK_RIGHT: MoveFocus(1); break;
    case VK_UP: case VK_LEFT: MoveFocus(-1); break;
    case VK_ESCAPE:
        if (Where() == Screen::Rules) TurnRules(false);
        else if (Where() == Screen::Settings) TurnSettings(false);
        else if (Where() == Screen::Bot) TurnBot(false);
        else if (Where() == Screen::Place) TurnToPlace(State::NoPlace);
        else if (g.open) CloseMenu();
        break;
    case VK_RETURN:
        if (repeat || !Settled()) break;
        if (!IsField(g.focus)) { g.flash = g.focus; g.flashUntil = GetTickCount64() + kPressMs; g.click = true; }
        Activate(g.focus);
        break;
    case VK_BACK: if (std::string* f = Field(g.focus)) { if (!f->empty()) f->pop_back(); } break;
    case VK_DELETE: if (std::string* f = Field(g.focus)) f->clear(); break;
    }
}

int ItemAt(int x, int y) {
    for (int i = 0; i < ItemCount; ++i) if (g.rects[i].Has(x, y)) return i;
    return None;
}

// Returns true when the game must not see the message. Only presses on our own
// panel are kept from the game, together with their release; anywhere else the
// mouse works as always.
bool OnMouse(UINT msg, WPARAM w, LPARAM l) {
    if (!g.open && !g.panel.w && g.heldMouse.none()) { g.mouseX = g.mouseY = -1; return false; }
    int x = -1, y = -1;
    const bool known = game::MouseToScreen(static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l)), x, y);
    g.mouseX = known ? x : -1;
    g.mouseY = known ? y : -1;
    size_t button = 0;
    switch (msg) {
    case WM_MOUSEMOVE:
        if (!(w & MK_LBUTTON)) { g.pressed = None; g.heldMouse[0] = false; } // released outside the window
        if (!(w & MK_RBUTTON)) g.heldMouse[1] = false;
        if (!(w & MK_MBUTTON)) g.heldMouse[2] = false;
        return false;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: break;
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: button = 1; break;
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: button = 2; break;
    case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_MBUTTONUP: {
        button = msg == WM_LBUTTONUP ? 0 : msg == WM_RBUTTONUP ? 1 : 2;
        const bool ours = g.heldMouse[button];
        g.heldMouse[button] = false;
        if (ours && button == 0) {
            const int item = std::exchange(g.pressed, static_cast<int>(None));
            if (item != None && g.mouseX >= 0 && ItemAt(x, y) == item) Activate(item);
        }
        return ours;
    }
    default: return false;
    }
    // A menu that was just opened, or a mouse we cannot place: better safe than a lost ball.
    const bool unsure = g.open && (!known || g.panel.w == 0);
    if (!unsure && !(known && g.panel.Has(x, y))) { g.heldMouse[button] = false; return false; }
    g.heldMouse[button] = true;
    if (button != 0 || unsure || !Settled()) return true;
    // A double click on a card must not reach Ready, Leave or Kick below it.
    // Some windows send two ordinary downs. Allow an immediate click elsewhere.
    if (GetTickCount64() < g.overlayUntil && (msg == WM_LBUTTONDBLCLK ||
        (std::abs(LOWORD(l) - LOWORD(g.overlayUp)) <= 4 && std::abs(HIWORD(l) - HIWORD(g.overlayUp)) <= 4))) return true;
    const int item = ItemAt(x, y);
    if (!Enabled(item)) return true;
    g.focus = item;
    if (!IsField(item)) { g.pressed = item; g.click = true; }
    return true;
}

void ForgetMouse() {
    g.heldMouse.reset();
    g.pressed = None;
    g.mouseX = g.mouseY = -1;
}

void ForgetHeld() {
    ForgetMouse();
    g.held.reset();
    g.eatChar = false;
    g.flash = None;
}

// Returns true when the game must not see the message.
bool OnInput(UINT msg, WPARAM w, LPARAM l) {
    if (input::Interrupted(msg, w)) { ForgetHeld(); return false; }
    if (msg == WM_CAPTURECHANGED) { ForgetMouse(); return false; }
    if (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) return OnMouse(msg, w, l);
    const size_t vk = static_cast<size_t>(w & 0xFF);
    const bool repeat = (l & (1L << 30)) != 0;
    switch (msg) {
    case WM_KEYDOWN:
        if (w == VK_F8 && GetKeyState(VK_CONTROL) < 0) {
            // More pictures a second on or off, whatever is on the screen: the way back if the picture went wrong.
            if (!repeat) Switch(options::Uncap, !g.switches[options::Uncap].on);
        } else if (w == VK_F9) {                    // Peggle has no use for this one, nor for the next
            if (!repeat) Switch(options::Sharper, !g.switches[options::Sharper].on);
        } else if (w == VK_F11) {
            if (!repeat) g.cmd.fullscreen = !g.cmd.fullscreen;
        } else if (w == VK_F8) {
            if (!repeat && g.open) CloseMenu();
            else if (!repeat) OpenMenu(true);
        } else if ((g.open || ResultShows()) && MenuUses(w)) {
            MenuKey(w, repeat);
        } else if (!(repeat && g.held[vk])) { // not a key still held from closing the menu
            g.held[vk] = false;
            g.eatChar = false;
            return false;
        }
        g.held[vk] = true;
        g.eatChar = true;
        return true;
    case WM_KEYUP: {
        const bool ours = g.held[vk];
        g.held[vk] = false;
        return ours;
    }
    case WM_CHAR:
        if (!g.open) return g.eatChar; // the character of the key that closed the menu
        if (w == 0x16) Paste();        // Ctrl+V
        else if (w >= 32 && w < 127) TypeInto(g.focus, std::string(1, static_cast<char>(w)));
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- window hook
// The A/W call must match the window, or Windows hands back a thunk, not our address.
LONG_PTR GetProc(HWND h) {
    return IsWindowUnicode(h) ? GetWindowLongPtrW(h, GWLP_WNDPROC) : GetWindowLongPtrA(h, GWLP_WNDPROC);
}
LONG_PTR SetProc(HWND h, LONG_PTR p) {
    return IsWindowUnicode(h) ? SetWindowLongPtrW(h, GWLP_WNDPROC, p) : SetWindowLongPtrA(h, GWLP_WNDPROC, p);
}

LRESULT CALLBACK HookProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    WNDPROC next = nullptr;
    for (const Hooked& k : g_hooks) if (k.hwnd == h) next = k.next;

    if (msg == WM_DISPLAYCHANGE) g.display = true;
    if (g.active && h == g.hwnd) {
        if (g_first && g_first(h, msg, w, l)) {
            if (g.open && msg == WM_LBUTTONUP) {
                g.pressed = None;
                g.panel = {};           // the picker can close before the next redraw
                g.overlayUp = l;
                g.overlayUntil = GetTickCount64() + kOpenMs;
            }
            return msg == WM_SETCURSOR ? TRUE : 0;
        }
        if (OnInput(msg, w, l)) return 0;
    }

    if (msg == WM_NCDESTROY) {
        if (GetProc(h) == reinterpret_cast<LONG_PTR>(HookProc) && next)
            SetProc(h, reinterpret_cast<LONG_PTR>(next));
        g_hooks.erase(std::remove_if(g_hooks.begin(), g_hooks.end(),
                                     [h](const Hooked& k) { return k.hwnd == h; }), g_hooks.end());
        if (h == g.hwnd) { g.hwnd = nullptr; ForgetHeld(); }
    }
    if (IsWindowUnicode(h))
        return next ? CallWindowProcW(next, h, msg, w, l) : DefWindowProcW(h, msg, w, l);
    return next ? CallWindowProcA(next, h, msg, w, l) : DefWindowProcA(h, msg, w, l);
}

void Hook(HWND h) {
    for (const Hooked& k : g_hooks) if (k.hwnd == h) return; // still in the chain
    const LONG_PTR old = GetProc(h);
    if (!old) return;
    g_hooks.push_back({h, reinterpret_cast<WNDPROC>(old)}); // before messages can arrive
    if (!SetProc(h, reinterpret_cast<LONG_PTR>(HookProc))) g_hooks.pop_back();
}

void Unhook(HWND h) {
    for (size_t i = 0; i < g_hooks.size(); ++i) {
        if (g_hooks[i].hwnd != h) continue;
        if (IsWindow(h) && GetProc(h) != reinterpret_cast<LONG_PTR>(HookProc)) {
            // Someone subclassed after us and will keep calling HookProc. Stay as a
            // pass-through, and pin this DLL so that the call can never hit freed code.
            HMODULE self;
            GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                               reinterpret_cast<LPCSTR>(&HookProc), &self);
            return;
        }
        if (IsWindow(h)) SetProc(h, reinterpret_cast<LONG_PTR>(g_hooks[i].next));
        g_hooks.erase(g_hooks.begin() + static_cast<ptrdiff_t>(i));
        return;
    }
}

// The game destroys and recreates its window when switching full screen.
BOOL CALLBACK FindGameWindow(HWND h, LPARAM out) {
    char cls[128] = "";
    GetClassNameA(h, cls, sizeof cls);
    if (g.windowClass != cls) return TRUE;
    *reinterpret_cast<HWND*>(out) = h;
    return FALSE;
}

void FollowWindow() {
    if (!g.active || g.hwnd) return;
    HWND found = nullptr;
    EnumThreadWindows(GetCurrentThreadId(), FindGameWindow, reinterpret_cast<LPARAM>(&found));
    if (found) { g.hwnd = found; Hook(found); }
}

// ---------------------------------------------------------------- drawing: parts
// A filled shape with round corners.
void Plate(void* gr, int x, int y, int w, int h, uint32_t color) {
    if (!game::DrawArt(gr, Art::Plate, 0, x, y, w, h, color)) game::FillRect(gr, x, y, w, h, color);
}

// One of Peggle's dialogs: bronze frame, blue title bar, dark body.
void DrawDialog(void* gr, int x, int y, int w, int h, const std::string& title, uint32_t color = kTitle) {
    g.panel = {x, y, w, h};
    if (!game::DrawArt(gr, Art::Dialog, 0, x, y, w, h)) {
        game::FillRect(gr, x, y, w, h, kDark);
        game::FillRect(gr, x + 1, y + 1, w - 2, h - 2, kBronze);
        game::FillRect(gr, x + 7, y + 7, w - 14, h - 14, kTeal);
        game::FillRect(gr, x + 9, y + 9, w - 18, h - 18, kBody);
        game::FillRect(gr, x + 9, y + 9, w - 18, 38, kEnamel);
    }
    // The game's title font mixes in blue, which only suits its own color.
    const TextSize big = color == kTitle ? TextSize::Title : TextSize::Huge;
    const bool fits = game::TextWidth(title, big) <= w - 100;
    Centered(gr, x + 44, y + (fits ? 14 : 18), w - 88, title, color, fits ? big : TextSize::Large);
}

void DrawButton(void* gr, int item, const std::string& label, int x, int y, int w) {
    g.rects[item] = {x, y, w, kButtonH};
    const bool on = Enabled(item), under = g.rects[item].Has(g.mouseX, g.mouseY);
    const bool flash = g.flash == item && GetTickCount64() < g.flashUntil;
    const bool down = flash || (on && g.pressed == item && under);
    const bool focus = on && g.focus == item;
    const int look = down ? 2 : on && (focus || (under && g.pressed == None)) ? 1 : 0;
    const int alpha = on || down ? 255 : 90;
    if (focus) Plate(gr, x + 7, y + 1, w - 14, kButtonH - 3, kWhite);
    if (!game::DrawArt(gr, Art::Button, look, x, y, w, kButtonH, Fade(kWhite, alpha))) {
        constexpr uint32_t face[] = {0xFFBE320A, 0xFFE07808, 0xFFC8A000};
        if (!focus) game::FillRect(gr, x + 7, y + 1, w - 14, kButtonH - 3, Fade(kTeal, alpha));
        game::FillRect(gr, x + 9, y + 3, w - 18, kButtonH - 7, Fade(face[look], alpha));
    }
    const TextSize style = look == 2 ? TextSize::ButtonDown : look == 1 ? TextSize::ButtonOver : TextSize::Button;
    Centered(gr, x + 12, y + 8, w - 24, label, Fade(kWhite, on || down ? 255 : 130), style);
}

// The smaller blue button of the game's option dialogs; green while it is on.
void DrawToggle(void* gr, int item, const std::string& label, int x, int y, int w, bool lit = false) {
    g.rects[item] = {x, y, w, kToggleH};
    const bool on = Enabled(item), under = g.rects[item].Has(g.mouseX, g.mouseY);
    const bool focus = on && g.focus == item;
    const int look = lit && on ? 2 : on && (focus || under) ? 1 : 0;
    const int alpha = on ? 255 : 90;
    if (focus) Plate(gr, x, y, w, kToggleH, kWhite);
    if (!game::DrawArt(gr, Art::Toggle, look, x, y, w, kToggleH, Fade(kWhite, alpha))) {
        constexpr uint32_t face[] = {0xFF0A14D2, 0xFF1478F0, 0xFF1E9A40};
        if (!focus) game::FillRect(gr, x, y, w, kToggleH, Fade(kTeal, alpha));
        game::FillRect(gr, x + 2, y + 2, w - 4, kToggleH - 4, Fade(face[look], alpha));
    }
    const TextSize style = look == 2 ? TextSize::ToggleOn : look == 1 ? TextSize::ToggleOver : TextSize::Toggle;
    Centered(gr, x + 8, y + 3, w - 16, label, Fade(kWhite, on ? 255 : 130), style);
}

void DrawField(void* gr, int item, const char* label, int x, int y, int labelW, int w, int h = kFieldH) {
    const bool focus = g.focus == item;
    if (labelW) Text(gr, x, y + (h - 16) / 2, labelW, label, focus ? kWhite : kDim);
    x += labelW;
    g.rects[item] = {x, y, w, h};
    if (focus) Plate(gr, x - 2, y - 2, w + 4, h + 4, 0x6074E2FF);
    // The game's own rounded text plate, with one pixel of outline.
    Plate(gr, x, y, w, h, focus ? kWhite : kTeal);
    Plate(gr, x + 1, y + 1, w - 2, h - 2, 0xFF050B34);
    if (item == Code) { // a complete code is shown large, in the form both players see
        const std::string code = FormatJoinCode(g.code);
        if (!code.empty() && game::TextWidth(code, TextSize::Large) <= w - 14) {
            Text(gr, x + 7, y + 4, w - 14, code, kWhite, TextSize::Large);
            return;
        }
    }
    // Show the end of long text, because that is where typing happens.
    std::string s = item == Password && !g.showPassword ? std::string(g.password.size(), '*') : Printable(*Field(item), 128);
    while (!s.empty() && game::TextWidth(s + "_") > w - 14) s.erase(0, 1);
    if (focus && GetTickCount64() / 500 % 2 == 0) s += '_';
    Text(gr, x + 7, y + (h - 16) / 2, w - 14, s, kWhite);
}

void DrawStatus(void* gr, int x, int y, int w, int h, const std::string& text, uint32_t color) {
    Plate(gr, x, y, w, h, kScreen);
    if (color == kRed) game::FillRect(gr, x + 6, y + 8, 4, h - 16, kRed); // not by color alone
    const size_t room = static_cast<size_t>((h - 10) / kLineH);
    auto lines = Wrap(text, w - 30, room + 1);
    const bool fits = lines.size() <= room;
    const TextSize size = fits ? TextSize::Medium : TextSize::Small;
    const int step = fits ? kLineH : kSmallLineH;
    if (!fits) lines = Wrap(text, w - 30, static_cast<size_t>((h - 6) / step), size);
    y += (h - static_cast<int>(lines.size()) * step) / 2;
    for (const auto& line : lines) {
        if (lines.size() == 1 && color != kRed) Centered(gr, x + 15, y, w - 30, line, color, size);
        else Text(gr, x + 16, y, w - 30, line, color, size);
        y += step;
    }
}

// ---------------------------------------------------------------- drawing: notices
int NoticeHeight(const std::string& text) {
    return game::TextWidth(text, TextSize::Small) <= kNoticeW - 21 ? kNoticeH : kNoticeTallH;
}

void DrawNotice(void* gr, int x, int y, int w, int h, const std::string& text, uint32_t color, int alpha) {
    Plate(gr, x, y, w, h, Fade(kTeal, alpha));
    Plate(gr, x + 1, y + 1, w - 2, h - 2, Fade(0xFF0C1660, alpha));
    game::FillRect(gr, x + 5, y + 4, 3, h - 8, Fade(color, alpha));
    const int room = w - 21;
    if (h == kNoticeH && game::TextWidth(text) <= room) Text(gr, x + 13, y + 4, room, text, Fade(color, alpha));
    else DrawLines(gr, x + 13, y + (h == kNoticeH ? 6 : 4), room, h == kNoticeH ? 1 : 2, text, Fade(color, alpha), TextSize::Small);
}

// During a game they go under player 1's score, else to the bottom of the screen.
// `last` stays as long as it is true, after the others. So do `effects`, the ones that Chaos Mode has on, before them.
constexpr size_t kNamedEffects = 2;     // more would cover the pegs
void DrawNotices(void* gr, bool playing, const std::string& last, const std::vector<std::string>& effects) {
    const ULONGLONG now = GetTickCount64();
    const ULONGLONG life = g.notices.size() > kShownNotices ? kNoticeBusyMs : kNoticeMs;
    g.notices.erase(std::remove_if(g.notices.begin(), g.notices.end(),
                                   [&](const TimedNotice& n) { return n.shown && now - n.shown >= life; }),
                    g.notices.end());
    int y = playing ? kNoticeY : kNoticeLow;
    const auto draw = [&](const std::string& text, uint32_t color, int alpha) {
        const int h = playing ? NoticeHeight(text) : kNoticeH;
        const int w = playing ? kNoticeW : std::min(game::TextWidth(text) + 23, kNoticeWide);
        if (!playing) y -= h;
        DrawNotice(gr, playing ? kNoticeX : (kScreenW - w) / 2, y, w, h, text, color, alpha);
        y += playing ? h + 2 : -2;
    };
    for (const std::string& e : effects) draw(e, kGold, 255);
    if (!playing && !last.empty()) draw(last, kDim, 255);
    const size_t count = std::min(g.notices.size(), kShownNotices);
    for (size_t i = 0; i < count; ++i) {
        TimedNotice& n = g.notices[playing ? i : count - 1 - i];
        if (!n.shown) n.shown = now;
        const ULONGLONG age = now - n.shown, left = life - age;
        draw(n.text, kWhite, age < kFadeInMs ? 60 + static_cast<int>(age * 195 / kFadeInMs)
                           : left < kFadeOutMs ? static_cast<int>(left * 255 / kFadeOutMs) : 255);
    }
    if (playing && !last.empty()) draw(last, kDim, 255);
}

} // namespace
void DrawEverywhere(void* gr) {
    const ULONGLONG now = GetTickCount64();
    for (size_t i = g.notices.size(); i--;) {
        TimedNotice& n = g.notices[i];
        if (!n.everywhere || (n.shown && now - n.shown >= kNoticeMs)) continue;
        if (!n.shown) n.shown = now;
        DrawNotice(gr, kTableNoticeX, kTableNoticeY, kTableNoticeW, kNoticeH, n.text, kWhite, 255);
        return;                         // the newest
    }
}
namespace {

// ---------------------------------------------------------------- drawing: during a game
void DrawTurn(void* gr, const View& v) {
    const int who = v.phase == Phase::MyTurn ? Me() : v.phase == Phase::TheirTurn ? Them() : v.shooter == 1 ? 1 : 0;
    const bool mine = who == Me();
    const int x = kTurnX[who], y = kTurnY, w = kTurnW, h = kTurnH;
    const widescreen::Along corner(x < kScreenW / 2 ? widescreen::WithLeft : widescreen::WithRight);
    const uint32_t color = kColor[who];
    game::FillRect(gr, x + 4, y + 4, w - 8, h - 8, mine ? Shade(color) : 0xF0101C70);
    game::FillRect(gr, x + 5, y + 24, w - 10, 1, color);
    if (!game::DrawArt(gr, Art::Frame, 0, x, y, w, h)) {
        game::FillRect(gr, x, y, w, 4, kTeal);
        game::FillRect(gr, x, y + h - 4, w, 4, kTeal);
        game::FillRect(gr, x, y + 4, 4, h - 8, kTeal);
        game::FillRect(gr, x + w - 4, y + 4, 4, h - 8, kTeal);
    }
    const int room = w - 14;
    if (mine) Centered(gr, x + 7, y + 7, room, "Your", color);
    else Centered(gr, x + 7, y + 8, room, Named("", NameOf(who), "'s", room, TextSize::Small), color, TextSize::Small);
    if (v.timeLeft < 0) { Centered(gr, x + 7, y + 27, room, "turn", mine ? kWhite : kDim); return; }
    const int left = (v.timeLeft + 999) / 1000;     // seconds to shoot
    Centered(gr, x + 7, y + 27, room, std::to_string(left / 60) + (left % 60 < 10 ? ":0" : ":") + std::to_string(left % 60),
             left <= 5 ? kRed : mine ? kWhite : kDim);
}

void DrawAgain(void* gr, const View& v, ULONGLONG age) {
    const int alpha = age < kFadeInMs ? 60 + static_cast<int>(age * 195 / kFadeInMs)
                    : age + kFadeOutMs > kAgainMs ? static_cast<int>((kAgainMs - age) * 255 / kFadeOutMs) : 255;
    const int who = v.shooter == 1 ? 1 : 0, w = kScreenW - 240;
    const std::string text = who == Me() ? "Bucket! Go again" : Named("Bucket! ", NameOf(who), " goes again", w, TextSize::Huge);
    Centered(gr, 120, kAgainY, w, text, Fade(kColor[who], alpha), TextSize::Huge);
}

// ---------------------------------------------------------------- drawing: connecting
// Hosting on the left, joining on the right. The host's port and the friend's address are
// never in the same half, and neither half reads the other's fields.
void DrawSides(void* gr, int x, int y, int half) {
    const int right = x + half + 8, in = 12, w = half - 2 * in;
    const auto side = [&](int left, const char* title, uint32_t color) {
        Plate(gr, left, y, half, kSideH, kScreen);
        Centered(gr, left + in, y + 4, w, title, color, TextSize::Plain);
        game::FillRect(gr, left + 8, y + 26, half - 16, 1, Fade(color, 160));
    };
    side(x, "You host", kPlayer1Color);
    Centered(gr, x + in, y + 33, w, "Start hosting, then share your", kDim, TextSize::Small);
    Centered(gr, x + in, y + 48, w, "address and code.", kDim, TextSize::Small);
    DrawField(gr, Port, "Your port", x + in, y + 68, w - 88, 88);
    DrawToggle(gr, TunnelBtn, g.tunnel ? "Use ngrok: on" : "Use ngrok: off", x + in, y + 97, w, g.tunnel);
    DrawButton(gr, HostBtn, "Host", x + 8, y + kSideH - kButtonH - 4, half - 16);
    side(right, "Your friend hosts", kPlayer2Color);
    Centered(gr, right + in, y + 33, w, "Enter their code above and", kDim, TextSize::Small);
    Centered(gr, right + in, y + 48, w, "paste their address below.", kDim, TextSize::Small);
    Text(gr, right + in, y + 72, w, "Friend's address", g.focus == Address ? kWhite : kDim);
    DrawField(gr, Address, "", right + in, y + 98, 0, w);
    DrawButton(gr, JoinBtn, "Join", right + 8, y + kSideH - kButtonH - 4, half - 16);
}

std::string EndText(const View& v) {
    if (!v.endText.empty()) return v.endText;
    const std::string them = NameOf(Them());
    switch (v.end) {
    case End::Dropped:   return "The connection to " + them + " was lost. Reconnect to play again.";
    case End::Left:      return them + " left the game.";
    case End::Refused:   return "Check that both players have the same version of the mod.";
    case End::OutOfStep: return "The two games went out of sync. Nobody loses. Start a new game to try again.";
    case End::None:      break;
    }
    return "The game has ended.";
}

void DrawHints(void* gr, int x, int y, int w) {
    Centered(gr, x, y, w, "Version " + std::to_string(kModVersion) + "   Tab: next   Enter: select   F8: close", kDim, TextSize::Small);
}

// Why there is no connection. Empty before the first try.
std::string ConnectStatus(const View& v, const std::string& netError) {
    // The lobby server may know more than that the line is gone
    if (v.phase == Phase::Ended) return v.end == End::Dropped && g.viaLobby && !netError.empty() && netError != "The other player disconnected." ? netError : EndText(v);
    if (g.net == NetState::Failed) return netError.empty() ? "Could not connect" : netError;
    if (g.net == NetState::Closed) return netError.empty() ? "The connection was closed" : netError;
    return "";
}
uint32_t StatusColor(const View& v) { return v.phase == Phase::Ended && v.end == End::Left ? kWhite : kRed; }

const char* GameText(LobbyGame game) { return game == LobbyGame::Duel ? "Duel" : game == LobbyGame::Pool ? "8-ball pool" : "Not chosen yet"; }

// Which server. With one that came with the mod nobody has to know an address, and none is shown.
void DrawServer(void* gr, int x, int y, int label, int w) {
    constexpr int knob = 84;
    if (g.defaultServer.empty()) { DrawField(gr, Server, "Server", x, y, label, w - label); return; }
    if (g.serverOpen) {
        DrawField(gr, Server, "Other server", x, y, label, w - label - knob - 6);
        DrawToggle(gr, DefaultBtn, "Default", x + w - knob, y - 1, knob);
        return;
    }
    Text(gr, x, y + 4, label, "Server", kDim);
    Text(gr, x + label, y + 4, w - label - knob - 6, g.server.empty() ? "Default" : "Custom server", kWhite);
    DrawToggle(gr, ServerBtn, "Change", x + w - knob, y - 1, knob);
}

// Why the list is empty.
std::string ListText() {
    if (ServerInUse().empty()) return "Type the address of a lobby server above. This PC remembers it.";
    if (!g.list.error.empty()) return g.list.error;
    if (g.list.known) return "No lobbies right now. Create one, or type the name of a hidden one below.";
    return g.focus == Server ? "Press Enter to see its lobbies." : "Asking the lobby server...";
}

constexpr int kListRowH = 24, kListH = 24 + kListRows * kListRowH + 4;
void DrawList(void* gr, int x, int y, int w) {
    // Keep the short columns lined up at the right. Give the name the rest.
    const int column[] = {x + 12, x + w - 264, x + w - 156, x + w - 76}, end = x + w - 8;
    Plate(gr, x, y, w, kListH, kScreen);
    const char* const head[] = {"Lobby", "Game", "Password", "Players"};
    for (int i = 0; i < 2; ++i) Text(gr, column[i], y + 5, column[i + 1] - column[i] - 6, head[i], kDim, TextSize::Small);
    Centered(gr, column[2], y + 5, column[3] - column[2], head[2], kDim, TextSize::Small);
    Centered(gr, column[3], y + 5, end - column[3], head[3], kDim, TextSize::Small);
    game::FillRect(gr, x + 8, y + 22, w - 16, 1, Fade(kTeal, 200));
    y += 24;
    if (g.list.lobbies.empty()) {
        const std::string text = ListText();
        const int lines = static_cast<int>(Wrap(text, w - 60, 4).size());
        DrawLines(gr, x + 30, y + (kListRows * kListRowH - lines * kLineH) / 2, w - 60, 4, text, g.list.error.empty() || ServerInUse().empty() ? kWhite : kRed, TextSize::Medium);
        return;
    }
    const ListedLobby* picked = Picked();
    for (int i = 0; i < kListRows; ++i, y += kListRowH) {
        const int item = ListRows + i;
        if (!Enabled(item)) break;
        const ListedLobby& l = g.list.lobbies[static_cast<size_t>(g.listPage * kListRows + i)];
        g.rects[item] = {x + 4, y, w - 8, kListRowH - 2};
        const bool under = g.rects[item].Has(g.mouseX, g.mouseY), chosen = picked && picked->name == l.name;
        if (g.focus == item) Plate(gr, x + 4, y, w - 8, kListRowH - 2, kWhite);
        if (chosen || under || g.focus == item) game::FillRect(gr, x + 7, y + 2, w - 14, kListRowH - 6, chosen ? 0xFF1E7A40 : 0xFF14229A);
        const uint32_t color = l.full ? kDim : kWhite;
        Text(gr, column[0], y + 3, column[1] - column[0] - 6, l.name, color);
        Text(gr, column[1], y + 5, column[2] - column[1] - 6, GameText(l.game), color, TextSize::Small);
        Centered(gr, column[2], y + 5, column[3] - column[2], l.password ? "Yes" : "No", color, TextSize::Small);
        Centered(gr, column[3], y + 5, end - column[3], l.full ? "2/2" : "1/2", color, TextSize::Small);
    }
}

// To join a lobby on a server: the public list, or the name of a hidden one.
void DrawJoinPlace(void* gr, const View& v, const std::string& netError) {
    const std::string status = ConnectStatus(v, netError);
    constexpr int label = 100, knob = 88, row = 34;
    const int h = 58 + 22 + row + kListH + 6 + row + 2 * row + 20 + (status.empty() ? 0 : kStatusH + 6) + kButtonH + 50;
    const int top = kMenuMid - h / 2, x = kMenuX + kPad, w = kMenuW - 2 * kPad, half = (w - 8) / 2;
    DrawDialog(gr, kMenuX, top, kMenuW, h, "Join lobby");
    int y = top + 58;
    Centered(gr, x, y, w, "Pick your friend's lobby from the list, then click Join lobby.", kDim, TextSize::Small);
    y += 22;
    DrawServer(gr, x, y, label, w); y += row;
    DrawList(gr, x, y, w); y += kListH + 6;
    const int all = static_cast<int>(g.list.lobbies.size()), first = g.listPage * kListRows;
    DrawToggle(gr, RefreshBtn, "Refresh", x + w - knob, y, knob);
    if (all) {
        const std::string many = all == 1 ? "1 lobby" : std::to_string(all) + " lobbies";
        const bool pages = ListPages() > 1;
        Text(gr, x + 12, y + 7, w - (pages ? 3 : 1) * (knob + 4) - 16, !g.list.error.empty() ? "No answer: an old list"
             : pages ? std::to_string(first + 1) + " to " + std::to_string(std::min(all, first + kListRows)) + " of " + many : many,
             g.list.error.empty() ? kDim : kRed, TextSize::Small);
        if (pages) {
            DrawToggle(gr, ListPrev, "Prev", x + w - 3 * knob - 8, y, knob);
            DrawToggle(gr, ListNext, "Next", x + w - 2 * knob - 4, y, knob);
        }
    }
    y += row;
    DrawField(gr, LobbyName, "Lobby name", x, y, label, w - label); y += row;
    const bool asks = AsksPassword();
    if (asks) {
        DrawField(gr, Password, "Password", x, y, label, w - label - knob - 4);
        DrawToggle(gr, ShowPassBtn, g.showPassword ? "Hide" : "Show", x + w - knob, y - 1, knob, g.showPassword);
    } else {
        Text(gr, x, y + 4, label, "Password", kDim);
        Text(gr, x + label, y + 4, w - label, "This lobby has none", kWhite);
    }
    y += row - 4;
    const ListedLobby* l = Picked();
    Text(gr, x + label, y, w - label, !asks ? "Anyone can join this lobby, including strangers." : l ? "Spaces count, capital letters don't."
         : "Hidden lobby? Type its name, and its password if it has one.", kDim, TextSize::Small);
    y += 24;
    if (!status.empty()) { DrawStatus(gr, x, y, w, kStatusH, status, StatusColor(v)); y += kStatusH + 6; }
    DrawButton(gr, LobbyGoBtn, "Join lobby", x, y, half);
    DrawButton(gr, LobbyBackBtn, "Back", x + half + 8, y, half);
    DrawHints(gr, x, y + kButtonH + 6, w);
}

void DrawPlace(void* gr, const View& v, const std::string& netError) {
    if (g.place != State::Create) { DrawJoinPlace(gr, v, netError); return; }
    const std::string status = ConnectStatus(v, netError);
    constexpr int label = 100, knob = 88, row = 34;
    const int h = 60 + 2 * kSmallLineH + 10 + 5 * row + 2 * kSmallLineH + 10 + (status.empty() ? 0 : kStatusH + 6) + kButtonH + 50;
    const int top = kMenuMid - h / 2, x = kMenuX + kPad, w = kMenuW - 2 * kPad, half = (w - 8) / 2;
    DrawDialog(gr, kMenuX, top, kMenuW, h, "Create lobby");
    int y = top + 60;
    Centered(gr, x, y, w, g.locked ? "Share your lobby name and password with your friend." : "Share your lobby name with your friend.", kWhite, TextSize::Small);
    Centered(gr, x, y + kSmallLineH, w, "Your friend then clicks Join lobby in this menu.", kDim, TextSize::Small);
    y += 2 * kSmallLineH + 10;
    DrawServer(gr, x, y, label, w); y += row;
    DrawField(gr, LobbyName, "Lobby name", x, y, label, w - label); y += row;
    constexpr int pool = 138;           // the longest name
    const int other = (w - label - pool - 8) / 2, gameX = x + label;
    Text(gr, x, y + 5, label, "Game", kDim);
    DrawToggle(gr, SayLaterBtn, "Later", gameX, y, other, !g.gameSaid);
    DrawToggle(gr, SayDuelBtn, "Duel", gameX + other + 4, y, other, g.gameSaid && !g.setup.pool);
    DrawToggle(gr, SayPoolBtn, "8-ball pool", gameX + 2 * (other + 4), y, pool, g.gameSaid && g.setup.pool);
    y += row;
    DrawToggle(gr, ListedBtn, g.listed ? "Show in the list: on" : "Show in the list: off", x, y, half, g.listed);
    DrawToggle(gr, LockedBtn, g.locked ? "Password: on" : "Password: off", x + half + 8, y, half, g.locked); y += row;
    if (g.locked) {
        DrawField(gr, Password, "Password", x, y, label, w - label - 2 * (knob + 4));
        DrawToggle(gr, ShowPassBtn, g.showPassword ? "Hide" : "Show", x + w - 2 * knob - 4, y - 1, knob, g.showPassword);
        DrawToggle(gr, NewPassBtn, "New", x + w - knob, y - 1, knob);
    } else {
        Text(gr, x, y + 4, w, !g.defaultServer.empty() && g.server.empty() ? g.listed ? "Anyone who has this mod can join!" : "Anyone who has this mod and knows the name can join!"
             : g.listed ? "Anyone who has the server's address can join!" : "Anyone who has the server's address and the name can join!", kRed);
    }
    y += row;
    Centered(gr, x, y, w, g.locked ? "Use at least 6 characters for the password." : "You can kick anyone you don't know.", kDim, TextSize::Small);
    const char* hint = !g.listed ? "This lobby is not in the list. Your friend must type its name."
                                : "Everyone sees the lobby's name and game, but not who you are.";
    Centered(gr, x, y + kSmallLineH, w, hint, kDim, TextSize::Small);
    y += 2 * kSmallLineH + 10;
    if (!status.empty()) { DrawStatus(gr, x, y, w, kStatusH, status, StatusColor(v)); y += kStatusH + 6; }
    DrawButton(gr, LobbyGoBtn, "Create lobby", x, y, half);
    DrawButton(gr, LobbyBackBtn, "Back", x + half + 8, y, half);
    DrawHints(gr, x, y + kButtonH + 6, w);
}

// Separate the lobby, direct connection and local games. Only the
// direct connection needs a code. Tab still follows the order shown.
void Divider(void* gr, int x, int y, int w, const char* title) {
    const int length = (w - game::TextWidth(title, TextSize::Small)) / 2 - 12;
    if (length > 0) {
        game::FillRect(gr, x, y + 7, length, 1, Fade(kTeal, 180));
        game::FillRect(gr, x + w - length, y + 7, length, 1, Fade(kTeal, 180));
    }
    Centered(gr, x, y, w, title, kValue, TextSize::Small);
}

void DrawConnect(void* gr, const View& v, const std::string& netError) {
    const std::string status = ConnectStatus(v, netError);
    const bool own = Enabled(OwnDuelBtn), pool = Enabled(PoolBtn);
    const bool footerSettings = pool && !g.inPeggle;
    const int h = 60 + 32 + kButtonH + 24 + 22 + 36 + kSideH + 8 + (status.empty() ? 0 : kStatusH + 6)
                  + 22 + kRowH + (footerSettings ? 54 : 42);
    const int top = kMenuMid - h / 2, x = kMenuX + kPad, w = kMenuW - 2 * kPad, half = (w - 8) / 2;
    DrawDialog(gr, kMenuX, top, kMenuW, h, "Multiplayer");
    int y = top + 60;
    DrawField(gr, Name, "Name", x, y, 64, w - 64); y += 32;
    DrawButton(gr, LobbyCreateBtn, "Create lobby", x, y, half);
    DrawButton(gr, LobbyJoinBtn, "Join lobby", x + half + 8, y, half);
    y += kButtonH + 2;
    Centered(gr, x, y, w, "You pick the game in the lobby. No code needed.", kWhite, TextSize::Small); y += 22;

    Divider(gr, x, y, w, "Direct connection"); y += 22;
    DrawField(gr, Code, "Code", x, y, 64, w - 64 - 212, 30);
    DrawToggle(gr, NewCodeBtn, "New code", x + w - 204, y + 2, 108);
    DrawToggle(gr, CopyBtn, "Copy", x + w - 88, y + 2, 88); y += 36;
    DrawSides(gr, x, y, half); y += kSideH + 8;
    if (!status.empty()) { DrawStatus(gr, x, y, w, kStatusH, status, StatusColor(v)); y += kStatusH + 6; }

    Divider(gr, x, y, w, "Offline"); y += 22;
    const struct { int item; const char* label; bool show; } more[] = {
        {BotBtn, "Play the bot", true}, {OwnDuelBtn, "Peggle's Duel", own},
        {PoolBtn, "8-ball pool", pool},
        {SettingsBtn, "Settings", !pool && !g.inPeggle}};
    int count = 0;
    for (const auto& b : more) if (b.show) ++count;
    const int width = std::min(half, (w - 6 * (count - 1)) / count);
    int left = x + (w - count * width - 6 * (count - 1)) / 2;
    for (const auto& b : more) if (b.show) {
        DrawToggle(gr, b.item, b.label, left, y, width);
        left += width + 6;
    }
    y += kRowH;
    if (footerSettings) DrawToggle(gr, SettingsBtn, "Settings", x + w - 106, y, 106);
    DrawHints(gr, x, y + (footerSettings ? 6 : 1), w - (footerSettings ? 114 : 0));
}

// Against the bot on this PC. The lobby is the next page, as with a friend.
void DrawBot(void* gr) {
    static const char* const levels[] = {"Easy", "Normal", "Hard"};
    static const char* const help[] = {"It misses a lot. Good for a first game.", "It aims well but sometimes misses.", "It looks for the best shot it can find."};
    const int h = 58 + kSmallLineH * 2 + 12 + kRowH + 4 + kStatusH + 10 + kButtonH + 40;
    const int top = kMenuMid - h / 2, x = kMenuX + kPad, w = kMenuW - 2 * kPad, half = (w - 8) / 2, third = (w - 8) / 3;
    DrawDialog(gr, kMenuX, top, kMenuW, h, "Play the bot");
    int y = top + 58;
    Centered(gr, x, y, w, "No friend and no internet needed. Pick how good the bot is,", kDim, TextSize::Small);
    Centered(gr, x, y + kSmallLineH, w, "then choose Duel or 8-ball pool on the next page.", kDim, TextSize::Small);
    y += kSmallLineH * 2 + 12;
    for (int i = 0; i < 3; ++i) DrawToggle(gr, BotLevels + i, levels[i], x + i * (third + 4), y, third, g.botLevel == i);
    y += kRowH + 4;
    DrawStatus(gr, x, y, w, kStatusH, help[g.botLevel], kWhite);
    y += kStatusH + 10;
    DrawButton(gr, BotGoBtn, "Start", x, y, half);
    DrawButton(gr, BotBackBtn, "Back", x + half + 8, y, half);
    DrawHints(gr, x, y + kButtonH + 6, w);
}

// The player's switches, for a Peggle whose own Options window is not the one we know.
void DrawSwitches(void* gr) {
    const int h = 58 + options::Count * kRowH + 4 + kStatusH + 10 + kButtonH + 40;
    const int top = kMenuMid - h / 2, x = kMenuX + kPad, w = kMenuW - 2 * kPad, half = (w - 8) / 2;
    const int label = 156, cw = (w - label - 6) / 2, c1 = x + label, c2 = c1 + cw + 6;
    DrawDialog(gr, kMenuX, top, kMenuW, h, "Settings");
    int y = top + 58;
    for (int i = 0; i < options::Count; ++i) {
        Text(gr, x, y + 6, label - 6, options::Label(static_cast<options::Which>(i)), kDim);
        DrawToggle(gr, SwitchBtns + 2 * i, "Off", c1, y, cw, !g.switches[i].on);
        DrawToggle(gr, SwitchBtns + 2 * i + 1, "On", c2, y, cw, g.switches[i].on);
        y += kRowH;
    }
    y += 4;
    const int which = g.focus >= SwitchBtns && g.focus < BackBtn ? (g.focus - SwitchBtns) / 2 : g.helped;
    const options::Switch& s = g.switches[which];
    DrawStatus(gr, x, y, w, kStatusH, options::Help(static_cast<options::Which>(which), s), !s.on && !s.why.empty() ? kRed : kWhite);
    y += kStatusH + 10;
    DrawButton(gr, BackBtn, "Back", x + (w - half) / 2, y, half);
    DrawHints(gr, x, y + kButtonH + 6, w);
}

// The host's side: what the other player needs from us.
void DrawWaiting(void* gr, int x, int y, int w, int h, const std::string& note) {
    const std::string code = FormatJoinCode(g.code);
    Plate(gr, x, y, w, h, kScreen);
    Centered(gr, x + 14, y + 8, w - 28, "Waiting for your friend", kValue);
    const std::string send = g.tunnel ? "Send your friend the address from ngrok" : "Send your friend your address with port " + g.port;
    Centered(gr, x + 14, y + 34, w - 28, send + (code.empty() ? "." : ", and this code."), kWhite, TextSize::Small);
    const int codeW = game::TextWidth(code, TextSize::Huge), left = x + (w - codeW - 120) / 2;
    Text(gr, left, y + 62, codeW, code, kWhite, TextSize::Huge);
    DrawToggle(gr, CopyBtn, "Copy", left + codeW + 20, y + 65, 100);
    if (!note.empty()) DrawLines(gr, x + 14, y + 105, w - 28, 2, note, kRed, TextSize::Small);
    else if (g.tunnel) Centered(gr, x + 14, y + 109, w - 28, "Leave ngrok open. Start it with: ngrok tcp " + g.port, kDim, TextSize::Small);
}

// The lobby is open: what the friend has to type.
void DrawLobbyWait(void* gr, int x, int y, int w, const std::string& note) {
    Plate(gr, x, y, w, kLobbyWaitH, kScreen);
    Centered(gr, x + 14, y + 6, w - 28, "Waiting for the other player", kValue);
    Centered(gr, x + 14, y + 30, w - 28, g.listed ? "Your friend clicks Join lobby and picks it from the list."
                                                : "It's hidden. Your friend clicks Join lobby and types this name.", kWhite, TextSize::Small);
    Text(gr, x + 24, y + 50, 90, "Lobby name", kDim);
    Text(gr, x + 124, y + 50, w - 148, g.lobbyName, kWhite);
    Text(gr, x + 24, y + 78, 90, "Password", kDim);
    Text(gr, x + 124, y + 78, w - 148 - 90, !g.locked ? "None" : g.showPassword ? g.password : std::string(g.password.size(), '*'), kWhite);
    if (g.locked) DrawToggle(gr, ShowPassBtn, g.showPassword ? "Hide" : "Show", x + w - 104, y + 73, 90, g.showPassword);
    if (!note.empty()) DrawLines(gr, x + 14, y + 107, w - 28, 2, note, kRed, TextSize::Small);
    else Centered(gr, x + 14, y + 112, w - 28, !g.locked ? "Strangers can join too. You can kick anyone you don't know."
                                              : g.server.empty() ? "Your friend's Server has to say Default too."
                                              : "Send your friend the server's address too.", kDim, TextSize::Small);
}

void DrawWait(void* gr, const std::string& netError) {
    const bool hosting = g.net == NetState::Listening;
    const int box = hosting ? g.viaLobby ? kLobbyWaitH : 142 : 58, h = 58 + box + 8 + kButtonH + 54;
    const int top = kMenuMid - h / 2, x = kMenuX + kPad, w = kMenuW - 2 * kPad, half = (w - 8) / 2;
    DrawDialog(gr, kMenuX, top, kMenuW, h, g.viaLobby ? (hosting ? "Your lobby" : "Lobby") : "Direct connection");
    int y = top + 58;
    if (hosting && g.viaLobby) DrawLobbyWait(gr, x, y, w, netError);
    else if (hosting) DrawWaiting(gr, x, y, w, box, netError);
    else if (g.net == NetState::Connected) DrawStatus(gr, x, y, w, box, "Connected! One moment...", kGreen);
    else DrawStatus(gr, x, y, w, box, !netError.empty() ? netError : g.viaLobby ? "Connecting to the lobby server" : "Connecting to " + Clean(Split(g.address).host, w - 140), kWhite);
    y += box + 8;
    DrawButton(gr, LeaveBtn, "Cancel", x + (w - half) / 2, y, half);
    DrawHints(gr, x, y + kButtonH + 6, w);
}

// ---------------------------------------------------------------- drawing: the lobby
// The host is always left, as in the game. Our own name is marked, as both may be the same.
void DrawCard(void* gr, int player, int x, int y, int w, int h) {
    Plate(gr, x, y, w, h, kScreen);
    game::FillRect(gr, x + 8, y + 24, w - 16, 1, Fade(kColor[player], 160));
    Centered(gr, x + 6, y + 3, w - 12, Named("", NameOf(player), player == Me() && NameOf(player) != "You" ? " (you)" : "", w - 12, TextSize::Plain),
             kColor[player], TextSize::Plain);
}

const char* AgreeLabel(const View& v) {
    if (v.iAgreed) return "Waiting";
    if (v.phase != Phase::Over) return "Ready to play";
    if (v.setup.pool || g.playedPool) return !v.setup.pool ? "Play Duel" : g.playedPool ? "Play again" : "Play pool";
    if (MatchGoesOn(v)) return "Next game";
    return RandomLevels(v.setup) || SameLevel(NextLevel(v), g.played) ? "Play again" : "Next level";
}

std::string AgreedText(const View& v, int w) {
    if (v.iAgreed) return Named("Waiting for ", NameOf(Them()), "", w, TextSize::Small);
    if (v.theyAgreed) return Named("", NameOf(Them()), " is ready. It starts when you are too.", w, TextSize::Small);
    if (v.phase == Phase::Lobby && !v.endText.empty()) return Named("", v.endText, "", w, TextSize::Small);
    return "The game starts when you are both ready";
}

// The host's first row: which game.
void DrawGames(void* gr, int x, int y, int w) {
    const int cw = (w - kRowLabelW - 6) / 2, c1 = x + kRowLabelW;
    Text(gr, x, y + 6, kRowLabelW - 6, "Game", kDim);
    DrawToggle(gr, DuelGameBtn, "Duel", c1, y, cw, !g.setup.pool);
    DrawToggle(gr, PoolGameBtn, "8-ball pool", c1 + cw + 6, y, cw, g.setup.pool);
}

void DrawAgree(void* gr, const View& v, int x, int y, int w) {
    const bool guest = Me() == 0 && g.viaLobby;     // in our own lobby we can kick them and stay
    const int leave = guest ? 114 : 130, away = guest ? 140 : -8;
    const int ready = w - leave - away - 16;
    DrawButton(gr, AgreeBtn, AgreeLabel(v), x, y, ready);
    DrawButton(gr, LeaveBtn, "Leave", x + w - leave - away - 8, y, leave);
    if (guest) DrawButton(gr, SendAwayBtn, "Kick", x + w - away, y, away);
    y += kButtonH + 2;
    Centered(gr, x, y, w, AgreedText(v, w), v.theyAgreed && !v.iAgreed ? kGreen : kDim, TextSize::Small);
    DrawHints(gr, x, y + 18, w);
}

void DrawShortLobby(void* gr, const View& v) {
    constexpr int card = 56;
    const bool host = Me() == 0;
    const int h = 58 + card + 10 + (host ? kRowH : kLineH + 2) + 2 * kLineH + 10 + kButtonH + 58;
    const int top = kMenuMid - h / 2, x = kMenuX + kPad, w = kMenuW - 2 * kPad, half = (w - 8) / 2;
    DrawDialog(gr, kMenuX, top, kMenuW, h, "8-ball pool");
    int y = top + 58;
    for (int p = 0; p < kPlayers; ++p) {
        const int cx = p ? x + half + 8 : x;
        const bool ready = p == Me() ? v.iAgreed : v.theyAgreed;
        DrawCard(gr, p, cx, y, half, card);
        Centered(gr, cx + 6, y + 32, half - 12, ready ? "Ready!" : "Not ready yet", ready ? kGreen : kDim, ready ? TextSize::Medium : TextSize::Small);
    }
    y += card + 10;
    if (host) { DrawGames(gr, x, y, w); y += kRowH; }
    else { Centered(gr, x, y, w, Named("", NameOf(0), " has chosen 8-ball pool", w), kValue); y += kLineH + 2; }
    Centered(gr, x, y, w, "Chance decides who breaks first, then you take turns", kWhite, TextSize::Small); y += kLineH;
    Centered(gr, x, y, w, host ? "You can change the table while you play, with T." : Named("", NameOf(0), " can change the table while you play.", w, TextSize::Small), kDim, TextSize::Small);
    y += kLineH + 10;
    DrawAgree(gr, v, x, y, w);
}

// What the wheels do, such as "4 wheels, every turn, stacking".
std::string ChaosText() {
    const Rules& r = g.setup.rules;
    const std::string often = Chosen(r, ChaosEvery).brief;
    if (ValueOf(r, ChaosWheels) == 1 && !ValueOf(r, ChaosStack)) return "The wheel spins " + often;
    return std::string(Chosen(r, ChaosWheels).brief) + ", " + often + (ValueOf(r, ChaosStack) ? ", stacking" : "");
}

// The switch for Chaos Mode. Off is the ordinary Duel. The friend sees which it is.
void DrawChaos(void* gr, int x, int y, int w, bool host) {
    const bool on = g.setup.rules[Chaos] != 0;
    // With three buttons the line below them needs the whole width.
    const bool three = on && host;
    const int kSwitch = three ? 80 : 84, right = host ? 2 * kSwitch + 4 + (on ? kSwitch + 4 : 0) : 70, text = w - right - 28;
    const int buttons = y + (three ? 4 : (kChaosH - kToggleH) / 2);
    Plate(gr, x, y, w, kChaosH, on ? 0xF05A1478 : kScreen);
    Text(gr, x + 14, y + 6, text, "Chaos Mode", on ? kGold : kWhite, TextSize::Large);
    Text(gr, x + 14, y + (three ? 33 : 30), three ? w - 28 : text, on ? ChaosText() : "Off: a normal Duel", on ? kWhite : kDim, TextSize::Small);
    int at = x + w - right - 10;
    if (host) {
        if (on) { DrawToggle(gr, ChaosRulesBtn, "Setup", at, buttons, kSwitch); at += kSwitch + 4; }
        DrawToggle(gr, ChaosOffBtn, "Off", at, buttons, kSwitch, !on);
        DrawToggle(gr, ChaosOnBtn, "On", at + kSwitch + 4, buttons, kSwitch, on);
    } else {
        Centered(gr, at, y + 13, right, on ? "On" : "Off", on ? kGreen : kDim, TextSize::Large);
    }
}

void DrawLobby(void* gr, const View& v) {
    if (g.setup.pool) { DrawShortLobby(gr, v); return; }
    const bool host = Me() == 0;
    const int rows = (host ? 5 * kRowH + kLineH + 8 : kRowH + 3 * kLineH + 14) + kRowH + 2;
    const int h = 58 + kCardH + 6 + kChaosH + 6 + rows + kButtonH + 58;
    const int top = kMenuMid - h / 2, x = kMenuX + kPad, w = kMenuW - 2 * kPad, half = (w - 8) / 2;
    DrawDialog(gr, kMenuX, top, kMenuW, h, "Duel lobby");
    int y = top + 58;
    for (int p = 0; p < kPlayers; ++p) {
        const int cx = p ? x + half + 8 : x;
        const bool ready = p == Me() ? v.iAgreed : v.theyAgreed;
        DrawCard(gr, p, cx, y, half, kCardH);
        Centered(gr, cx + 6, y + 31, half - 12, Played(p).name, kWhite);
        Centered(gr, cx + 6, y + 50, half - 12, Played(p).power, kValue);
        Centered(gr, cx + 6, y + 71, half - 12, ready ? "Ready!" : "Not ready yet", ready ? kGreen : kDim, ready ? TextSize::Medium : TextSize::Small);
    }
    y += kCardH + 6;
    if (host) { DrawGames(gr, x, y, w); y += kRowH; }
    DrawChaos(gr, x, y, w, host); y += kChaosH + 6;
    const int cw = (w - kRowLabelW - 6) / 2, c1 = x + kRowLabelW, c2 = c1 + cw + 6;
    const auto row = [&](const char* label) { Text(gr, x, y + 6, kRowLabelW - 6, label, kDim); };
    row("Your character");
    DrawToggle(gr, CharPrev, "< Previous", c1, y, cw);
    DrawToggle(gr, CharNext, "Next >", c2, y, cw); y += kRowH;
    const bool random = RandomLevels(g.setup);
    const std::string level = random ? "A random level for each game" : "Level " + LevelText(g.setup.level);
    if (host) {
        const auto stepper = [&](int left, int prev, const char* less, int next, const char* more, int n) {
            const int label = std::max(game::TextWidth(less, TextSize::Toggle), game::TextWidth(more, TextSize::Toggle));
            const int step = std::clamp(label + 16, 88, 96); // room for a two-digit stage in the middle
            DrawToggle(gr, prev, less, left, y, step);
            Plate(gr, left + step + 5, y + 1, half - 2 * (step + 5), kToggleH - 2, kScreen);
            Centered(gr, left + step, y + 5, half - 2 * step, random ? "?" : std::to_string(n), random ? kDim : kWhite);
            DrawToggle(gr, next, more, left + half - step, y, step);
        };
        y += 4;
        stepper(x, StagePrev, "< Stage", StageNext, "Stage >", g.setup.level.stage + 1);
        stepper(x + half + 8, LevelPrev, "< Level", LevelNext, "Level >", g.setup.level.level + 1); y += kRowH;
        Centered(gr, x, y, w, level, kValue); y += kLineH + 4;
        row("First shot");
        DrawToggle(gr, HostFirst, "You", c1, y, cw, g.setup.first == 0);
        DrawToggle(gr, JoinerFirst, NameOf(1), c2, y, cw, g.setup.first == 1); y += kRowH;
        row("Levels");
        DrawToggle(gr, OneBtn, "One level", c1, y, cw, !g.setup.inOrder);
        DrawToggle(gr, OrderBtn, "In order", c2, y, cw, g.setup.inOrder); y += kRowH;
    } else { // the host chooses, we see it
        y += 6;
        Centered(gr, x, y, w, level, kValue); y += kLineH;
        Centered(gr, x, y, w, g.setup.first == 1 ? "You shoot first" : Named("", NameOf(0), " shoots first", w), kWhite); y += kLineH;
        Centered(gr, x, y, w, random ? "Drawn when the game starts" : g.setup.inOrder ? "Then the next levels, in order" : "One level", kWhite);
        y += kLineH + 8;
    }
    DrawToggle(gr, RulesBtn, "Duel rules", x, y, kRowLabelW - 6);
    const std::vector<std::string> changed = ChangedRules(g.setup.rules, w - kRowLabelW - 6, 2);
    for (size_t i = 0; i < changed.size(); ++i)
        Text(gr, c1 + 6, y + (changed.size() == 1 ? 7 : 0) + static_cast<int>(i) * kSmallLineH, w - kRowLabelW - 6, changed[i],
             g.setup.rules == NormalBut(g.setup.rules) ? kDim : kValue, TextSize::Small);
    y += kRowH + 2;
    DrawAgree(gr, v, x, y, w);
}

// Every setting with its option. The friend sees the same page, without the buttons.
void DrawRules(void* gr, const View& v) {
    const bool host = Me() == 0;
    const int count = RowsShown(), help = g.chaosPage ? 3 * kSmallLineH + 6 : 0;
    const int h = 58 + count * kRowH + help + 26 + kButtonH + 40;
    const int top = kMenuMid - h / 2, x = kMenuX + kPad, w = kMenuW - 2 * kPad, half = (w - 8) / 2;
    const int step = 80, label = 174, value = w - label - 2 * step;
    DrawDialog(gr, kMenuX, top, kMenuW, h, g.chaosPage ? "Chaos Mode" : "Duel rules");
    int y = top + 58;
    // The visitor sees a read-only list in the same order as the host.
    if (!host) Plate(gr, x, y - 2, w, count * kRowH, kScreen);
    for (int i = 0; i < count; ++i, y += kRowH) {
        const int n = FirstRow() + i;
        const Rule rule = static_cast<Rule>(n);
        const bool changed = g.setup.rules[static_cast<size_t>(n)] != kRules[n].normal;
        if (!host && i) game::FillRect(gr, x + 12, y - 3, w - 24, 1, Fade(kTeal, 90));
        Text(gr, x + (host ? 0 : 14), y + 6, label - 4, kRules[n].name, kDim);
        if (host) DrawToggle(gr, RuleBtns + 2 * i, "<", x + label, y, step);
        const int valueW = host ? value - 4 : half - 24;
        const int valueX = host ? x + label + step + 2 : x + w - half + 12;
        Centered(gr, valueX, y + 6, valueW, OptionText(g.setup.rules, rule, valueW, TextSize::Medium, false), changed ? kValue : kWhite);
        if (host) DrawToggle(gr, RuleBtns + 2 * i + 1, ">", x + w - step, y, step);
    }
    y += 4;
    if (help) {
        const char* const lines[] = {"Every round: after both of you have had a turn", "Every wheel brings one effect, all on at the same time",
                                     "Stack effects: the old ones stay on as well"};
        for (int i = 0; i < 3; ++i) Centered(gr, x, y + i * kSmallLineH, w, lines[i], kWhite, TextSize::Small);
        y += help;
    }
    const std::string friendsays = v.theyAgreed ? Named("", NameOf(Them()), " is ready. If you change a rule, you both click Ready again.", w, TextSize::Small)
                                                : Named("", NameOf(Them()), " sees every change at once", w, TextSize::Small);
    Centered(gr, x, y, w, host ? friendsays : Named("", NameOf(0), " chooses the rules. You see every change at once.", w, TextSize::Small), host && v.theyAgreed ? kGreen : kDim, TextSize::Small);
    y += 20;
    if (host) DrawButton(gr, NormalBtn, "Normal rules", x, y, half);
    DrawButton(gr, BackBtn, "Back", host ? x + half + 8 : x + (w - half) / 2, y, half);
    DrawHints(gr, x, y + kButtonH + 6, w);
}

// ---------------------------------------------------------------- drawing: the end
std::string WithCommas(int n) {
    std::string s = std::to_string(std::max(0, n));
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), 1, ',');
    return s;
}

void DrawResult(void* gr, const View& v) {
    const int me = Me(), w = kResultW - 2 * kPad, x = kResultX + kPad, half = (w - 8) / 2;
    const bool tie = v.winner != 0 && v.winner != 1, won = v.winner == me;
    const bool match = v.toWin > 1 && !tie && !MatchGoesOn(v);      // this game has decided it
    const std::string title = tie ? "It's a tie!" : won ? match ? "You win the match!" : "You win!"
                            : Named("", NameOf(Them()), match ? " wins the match!" : " wins!", kResultW - 88, TextSize::Large);
    const bool goOn = CanGoOn();
    const std::string note = goOn ? "" : g.view.end == End::None ? "The connection is closed." : EndText(v);
    const bool changed = goOn && !v.setup.pool && v.setup.rules != NormalBut(v.setup.rules);
    const int card = g.playedPool ? 62 : 82;
    const int h = 60 + card + 10 + (goOn ? 28 + (changed ? kSmallLineH + 5 : 0) + kButtonH + 52 : 40 + kButtonH + 32);
    const int top = (kScreenH - h) / 2;
    DrawDialog(gr, kResultX, top, kResultW, h, title, tie ? kValue : won ? kWin : kColor[Them()]);
    int y = top + 60;
    for (int p = 0; p < kPlayers; ++p) {
        const size_t i = static_cast<size_t>(p);
        const int cx = p ? x + half + 8 : x;
        DrawCard(gr, p, cx, y, half, card);
        if (g.playedPool) {     // the score belongs to the game's own result page
            Centered(gr, cx + 6, y + 34, half - 12, "Games won: " + std::to_string(std::max(0, v.wins[i])), v.winner == p ? kWin : kWhite);
            continue;
        }
        const std::string score = WithCommas(v.score[i].points);
        const bool big = game::TextWidth(score, TextSize::Large) <= half - 12;
        Centered(gr, cx + 6, y + (big ? 31 : 34), half - 12, score, v.winner == p ? kWin : kWhite, big ? TextSize::Large : TextSize::Medium);
        Centered(gr, cx + 6, y + 60, half - 12, v.toWin > 1 ? "Won in this match: " + std::to_string(v.series[i]) + " of " + std::to_string(v.toWin)
                                                            : "Games won: " + std::to_string(std::max(0, v.wins[i])), kDim, TextSize::Small);
    }
    y += card + 10;
    if (!goOn) {
        const std::vector<std::string> lines = Wrap(note, w, 2, TextSize::Small);
        for (size_t i = 0; i < lines.size(); ++i)
            Centered(gr, x, y + (lines.size() == 1 ? 10 : 2) + static_cast<int>(i) * kSmallLineH, w, lines[i], kWhite, TextSize::Small);
        DrawButton(gr, LeaveBtn, "Leave", x + (w - half) / 2, y + 40, half);
        return;
    }
    const LevelRef next = NextLevel(v);
    const bool pool = v.setup.pool, random = !pool && RandomLevels(v.setup);
    const bool same = g.playedPool == pool && (pool || (!random && SameLevel(next, g.played)));
    const std::string name = pool ? "8-ball pool" : random ? "a random level" : LevelText(next);
    Centered(gr, x, y, w, (same ? "Again: " : "Next: ") + name, kValue);
    y += 28;
    if (changed) { Centered(gr, x, y - 6, w, ChangedRules(v.setup.rules, w, 1)[0], kDim, TextSize::Small); y += kSmallLineH + 5; }
    constexpr int rest = 128, gap = 8;
    const int wide = w - 2 * (rest + gap);
    DrawButton(gr, AgreeBtn, AgreeLabel(v), x, y, wide);
    DrawButton(gr, ChangeBtn, "Change", x + wide + gap, y, rest);
    DrawButton(gr, LeaveBtn, "Leave", x + w - rest, y, rest);
    Centered(gr, x, y + kButtonH + 6, w, AgreedText(v, w), v.theyAgreed && !v.iAgreed ? kGreen : kDim, TextSize::Small);
}

void DrawEnded(void* gr, const View& v) {
    const int w = kResultW - 2 * kPad, x = kResultX + kPad, half = (w - 8) / 2;
    const char* title = "Game over";
    switch (v.end) {
    case End::Dropped:   title = "Connection lost"; break;
    case End::Left:      title = "Your friend left"; break;
    case End::Refused:   title = "Can't play"; break;
    case End::OutOfStep: title = "Game stopped"; break;
    case End::None:      break;
    }
    const std::vector<std::string> lines = Wrap(EndText(v), w, 4);
    const int text = std::max(2, static_cast<int>(lines.size())) * kLineH;
    const int h = 64 + text + 14 + kButtonH + 34, top = (kScreenH - h) / 2;
    DrawDialog(gr, kResultX, top, kResultW, h, title, v.end == End::Left || v.end == End::None ? kValue : kRed);
    int y = top + 64 + (text - static_cast<int>(lines.size()) * kLineH) / 2;
    for (const std::string& line : lines) { Centered(gr, x, y, w, line, kWhite); y += kLineH; }
    DrawButton(gr, LeaveBtn, "OK", x + (w - half) / 2, top + 64 + text + 14, half);
}

void DrawAsk(void* gr) {
    DrawDialog(gr, kAskX, kAskY, kAskW, kAskH, "Leave game?");
    const int x = kAskX + kPad, w = kAskW - 2 * kPad, half = (w - 8) / 2;
    Centered(gr, x, kAskY + 64, w, "This ends the game for both players.", kWhite);
    Centered(gr, x, kAskY + 86, w, Named("", NameOf(Them()), " wins if you leave.", w), kColor[Them()]);
    DrawButton(gr, KeepBtn, "Keep playing", x, kAskY + 120, half);
    DrawButton(gr, QuitBtn, "Leave", x + half + 8, kAskY + 120, half);
}

// The match and the other player may have changed the setup. Our own character is ours,
// so a message that crossed with our choice never turns it back.
void FollowSetup(const View& v) {
    if (v.phase != Phase::Lobby && v.phase != Phase::Over) {
        if (!InGame(v.phase)) g.told = false;
        return;
    }
    if (!std::exchange(g.told, true)) g.cmd.chose = true;
    if (Me() == 0 && g.cmd.chose) { g.setup.character[1] = v.setup.character[1]; return; }
    const uint8_t mine = g.setup.character[static_cast<size_t>(Me())];
    g.setup = v.setup;
    g.setup.level = NextLevel(v);
    g.setup.character[static_cast<size_t>(Me())] = mine;
}

} // namespace

// ---------------------------------------------------------------- interface
void Init(void* hwnd) {
    HWND h = static_cast<HWND>(hwnd);
    if (!IsWindow(h) || (g.active && g.hwnd == h)) return;
    if (g.hwnd) Unhook(g.hwnd);
    const bool first = !g.active;
    char cls[128] = "";
    GetClassNameA(h, cls, sizeof cls);
    g.windowClass = cls;
    g.hwnd = h;
    ForgetHeld();
    g.active = true;
    Hook(h);
    if (first) Notice("Press F8 for Multiplayer");
}

void Shutdown() {
    const HWND h = g.hwnd;
    g = State{};
    if (h) Unhook(h);
}

void Open(bool open) {
    g.openedSince = open;       // even if it is open already: it now stands for something new
    if (open == g.open) return;
    OpenMenu(open);
    g.quietUntil = open ? GetTickCount64() + kOpenMs : 0;
}

void SetFirst(bool (*first)(void*, unsigned, uintptr_t, intptr_t)) { g_first = first; }
void Follow() { FollowWindow(); }

// Can be called before the game's fonts are loaded, so measure only when drawing.
void Notice(const std::string& text, bool everywhere, NoticeLife life) {
    const std::string t = Printable(text, 128);
    if (t.empty()) return;
    g.notices.erase(std::remove_if(g.notices.begin(), g.notices.end(),
                                   [&](const TimedNotice& n) { return n.text == t || (everywhere && n.everywhere); }),
                    g.notices.end());
    if (g.notices.size() >= kMaxNotices) g.notices.erase(g.notices.begin());
    g.notices.push_back({t, 0, everywhere, life});
}

// Everything that follows from what the match says. Also while another screen is drawn instead of ours.
void See(const View& v, NetState net) {
    FollowWindow();
    const ULONGLONG now = GetTickCount64();
    const Phase before = g.view.phase;
    if (!g.notices.empty()) {
        // The guest's character echo can change the offer id but keep
        // their Ready. Follow the match flags even between draws.
        const auto expired = [&](const TimedNotice& n) {
            if (n.life == NoticeLife::Timed) return false;
            if (v.phase != Phase::Lobby) return true;
            return (n.life == NoticeLife::IAgreed && !v.iAgreed) ||
                   (n.life == NoticeLife::TheyAgreed && !v.theyAgreed);
        };
        g.notices.erase(std::remove_if(g.notices.begin(), g.notices.end(), expired), g.notices.end());
    }
    const bool nowHosting = net == NetState::Listening && g.net != net;
    if (v.me == 1 && (g.cmd.agree || g.pressed == AgreeBtn) && !SameHostChoice(g.view.setup, v.setup)) {
        // Guests can be holding Ready as the offer changes underneath it.
        g.cmd.agree = false;
        if (g.pressed == AgreeBtn) g.pressed = None;
    }
    g.view = v;
    g.net = net;
    if (InGame(v.phase)) { g.played = v.setup.level; g.playedId = v.setup.id; g.hasPlayed = true; g.playedPool = v.setup.pool; }
    if (v.phase == Phase::Offline || v.phase == Phase::Waiting) { g.hasPlayed = g.playedPool = false; }
    if (v.phase != before) {
        g.phaseSince = now;
        g.resultSince = 0;
        if (v.phase == Phase::Lobby) { OpenMenu(true); g.quietUntil = now + kOpenMs; g.focus = AgreeBtn; }
        // Several frames can pass without a picture. Then the menu may already be there to say why it ended.
        else if (v.phase == Phase::Ended && g.open && g.openedSince) g.quietUntil = now + kOpenMs;
        else if (v.phase == Phase::Over || v.phase == Phase::Ended || (InGame(v.phase) && !InGame(before))) {
            OpenMenu(false);
            g.focus = AgreeBtn;
        }
    }
    g.openedSince = false;
    if (v.turn != g.turn) { g.turn = v.turn; g.againSince = v.again ? now : 0; }
    if (nowHosting && Enabled(CopyBtn)) g.focus = CopyBtn;
    FollowSetup(v);
    if (g.setup.pool) g.rules = false;   // the host switched games while we read Duel's rules
    FixFocus();
}

void Draw(void* graphics, const View& v, NetState net, const std::string& netError) {
    See(v, net);
    const ULONGLONG now = GetTickCount64();
    for (Rect& r : g.rects) r = Rect();
    g.panel = Rect();
    const bool playing = InGame(v.phase) && v.phase != Phase::Pool;
    const Screen screen = Where();
    if (playing && v.phase != Phase::Loading) {
        DrawTurn(graphics, v);
        if (screen == Screen::Nothing && g.againSince && now - g.againSince < kAgainMs) DrawAgain(graphics, v, now - g.againSince);
    }
    const std::string last = playing ? v.slow ? Named("Waiting for ", NameOf(Them()), "", kNoticeW - 21)
                                     : v.phase == Phase::Loading && !ChaosDuel(v.setup) ? "Getting the level ready" : ""    // not over the wheel
                           : v.phase == Phase::Pool ? "Your pool game is on in Peggle's main menu"     // where we are not
                           : g.open ? "" : v.phase == Phase::Waiting ? "Waiting for your friend.  F8: menu"
                           : v.phase == Phase::Lobby ? "Connected.  F8: menu" : "";
    switch (screen) {
    case Screen::Connect: DrawConnect(graphics, v, netError); break;
    case Screen::Place:   DrawPlace(graphics, v, netError); break;
    case Screen::Bot:     DrawBot(graphics); break;
    case Screen::Settings: DrawSwitches(graphics); break;
    case Screen::Wait:    DrawWait(graphics, netError); break;
    case Screen::Lobby:   DrawLobby(graphics, v); break;
    case Screen::Rules:   DrawRules(graphics, v); break;
    case Screen::Ask:     DrawAsk(graphics); break;
    case Screen::Ended:   DrawEnded(graphics, v); break;
    case Screen::Result:  // let the player enjoy the end of the last shot first
        if (!game::FeverShowing() || now - g.phaseSince >= kMaxFeverMs) DrawResult(graphics, v);
        break;
    case Screen::Nothing: break;
    }
    if (ResultShows() && !g.resultSince) g.resultSince = now;
    std::vector<std::string> effects;
    if (playing && v.phase != Phase::Loading && ChaosDuel(v.setup) && !game::FeverShowing()) {   // before that the wheel says it; Extreme Fever needs the room
        const uint32_t on = chaos::wheel::Showing() ? 0 : chaos::Active();
        for (int i = 0; i < chaos::EffectCount; ++i) {
            const chaos::Info& e = chaos::kEffects[i];
            if (on >> i & 1) effects.push_back(std::string(e.first) + (*e.second ? " " : "") + e.second);
        }
        if (effects.size() > kNamedEffects) effects = {std::to_string(effects.size()) + " effects at once!"};
    }
    DrawNotices(graphics, playing, last, effects); // on top: they say why a button did nothing
}

// Called once per tick, outside drawing.
Commands TakeCommands() {
    if (std::exchange(g.click, false)) game::PlayClick();
    Commands c = std::exchange(g.cmd, Commands{});
    c.display = std::exchange(g.display, false);
    c.name = g.name.empty() ? "Player" : g.name;
    c.code = FormatJoinCode(g.code);
    const ULONGLONG now = GetTickCount64();
    c.browsing = Where() == Screen::Place && g.place == State::JoinIt;
    if (c.browsing && g.focus != Server) {              // not for every letter of the address
        const std::string server = g.server.empty() ? g.defaultServer : FindAddress(g.server);
        const Target t = Split(server);
        if (std::exchange(g.listServer, server) != server) { g.list = {}; g.listPage = 0; g.askedAt = 0; }
        if (g.list.asking && g.askedAt) g.askedAt = now;
        c.list = !t.host.empty() && (!t.hasPort || t.port) && (!g.askedAt || now - g.askedAt >= kListMs);
        if (c.list) g.askedAt = now;
    }
    if (!c.browsing) { g.list.asking = false; g.askedAt = 0; }     // nobody listens to an answer any more: ask again when back
    if (c.lobby || c.list) {
        c.server = c.lobby || g.server.empty() ? g.server : g.listServer;
        const Target t = Split(c.server.empty() ? g.defaultServer : c.server);
        c.place.server = t.host;
        c.place.port = static_cast<uint16_t>(t.port ? t.port : kLobbyPort);
    }
    if (c.lobby) {
        c.place.name = g.lobbyName;
        c.place.open = c.host ? !g.locked : g.password.empty();
        c.place.listed = c.host && g.listed;
        if (!c.place.open) c.place.password = g.password;
    }
    c.lobbyGame = (!g.gameSaid && !g.view.iAgreed && !InGame(g.view.phase)) ? LobbyGame::Later : g.setup.pool ? LobbyGame::Pool : LobbyGame::Duel;
    c.localOnly = g.tunnel;
    c.botLevel = g.botLevel;
    c.setup = g.setup;
    const Target t = Split(g.address);
    c.address = t.host;
    const int port = !c.join ? PortValue(g.port) : t.hasPort ? t.port : kDefaultPort;
    c.port = port ? static_cast<uint16_t>(port) : kDefaultPort;
    return c;
}

void SetSwitches(const options::Switch (&now)[options::Count], bool inPeggle) {
    std::copy(std::begin(now), std::end(now), g.switches);
    g.inPeggle = inPeggle;
}

void SetCode(const std::string& code) {
    if (code.empty()) { Notice("Could not make a code. Try again."); return; }
    g.code.clear();
    TypeInto(Code, code);
}

void SetBotLevel(int level) { g.botLevel = std::clamp(level, 0, 2); }

void SetServer(const std::string& address) {
    g.server.clear();
    TypeInto(Server, address);
}

void SetDefaultServer(const std::string& address) { g.defaultServer = address; }

void SetLobbies(const LobbyList& l) {
    if (l.error.empty() || g.list.lobbies.empty()) g.list = l;
    else {                              // no answer this time: what was there may still be, and is marked
        g.list.asking = l.asking;
        g.list.error = l.error;
    }
    g.listPage = std::min(g.listPage, ListPages() - 1);
}

void SetSetup(const Setup& s) {
    g.setup = s;
    g.setup.level = Stepped(s.level, 0);
    g.setup.first = s.first == 1;
    if (!ValidRules(s.rules)) g.setup.rules = NormalRules();
    g.setup.series = {};
    for (uint8_t& c : g.setup.character) if (!Playable(c)) c = kPlayable[0];
}

} // namespace ui
} // namespace duel
} // namespace pvp
