// On-screen menu, player badges, opponent's board, notices and results.
//
// Input comes from subclassing the game's window; output goes only through the
// drawing helpers of pvp::game. Coordinates are Peggle's logical 800x600.
// Everything drawn with one of Peggle's own pictures also has a plain version,
// used while the picture is not available. docs/UI_STYLE.md explains the look.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef DrawText // windows.h renames it to DrawTextA, which would break game::DrawText
#include "pvp.h"

#include <algorithm>
#include <bitset>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <utility>

namespace pvp {
namespace ui {
namespace {

using game::Art;
using game::TextSize;

// ---------------------------------------------------------------- layout
constexpr int kScreenW = 800, kScreenH = 600;

// Peg positions count from the playfield's corner, not from the screen's.
constexpr int kBoardX = 75, kBoardY = 40, kBoardW = 650, kBoardH = 560;

// Badges sit on the two ornaments in the top corners, which show nothing.
constexpr int kBadgeW = 77, kBadgeH = 50, kBadgeY = 1;
constexpr int kMyBadgeX = 1, kTheirBadgeX = kScreenW - 1 - kBadgeW;

// The opponent's board: beside the character, on the side without pegs under it.
constexpr int kMiniW = 98, kMiniH = 80, kMiniY = 54;
constexpr int kMiniRight = 472, kMiniLeft = 230;
constexpr int kMiniClear = 10; // a peg this close is in the way

constexpr int kNoticeW = 230, kNoticeH = 24, kNoticeStep = 26;
constexpr int kNoticeX = 98, kNoticeOtherX = 476, kNoticeY = 54;
constexpr int kNoticeWide = 600, kNoticeLow = 564; // outside a match

constexpr int kMenuW = 520, kMenuX = (kScreenW - kMenuW) / 2, kMenuMid = 332; // its height depends on what it shows
constexpr int kResultW = 456, kResultH = 222, kResultLineH = 20, kResultX = (kScreenW - kResultW) / 2, kResultY = 190;
constexpr int kAskW = 360, kAskH = 172, kAskX = (kScreenW - kAskW) / 2, kAskY = 270;
constexpr int kLineH = 18, kSmallLineH = 15;
constexpr int kPad = 35; // from a dialog's edge to its contents, as in the game
constexpr int kButtonH = 34, kToggleH = 27, kFieldH = 24; // both button heights are fixed by the art
constexpr int kPickerH = 2 * (kToggleH + 4) + 22, kLevelLineH = 18; // what the menu grows by while connected

constexpr size_t kShownNotices = 2, kMaxNotices = 6;
constexpr ULONGLONG kNoticeMs = 3000, kNoticeBusyMs = 1500, kFadeInMs = 120, kFadeOutMs = 250;
constexpr ULONGLONG kPopMs = 240, kPressMs = 120;
constexpr ULONGLONG kSettleMs = 700, kOpenMs = 400; // a click meant for a shot must not press a new button
constexpr ULONGLONG kMaxFeverMs = 40000;

constexpr size_t kMaxName = 24, kMaxAddress = 70, kMaxPort = 5, kMaxCode = 20;

constexpr uint32_t kWhite = 0xFFFFFFFF, kDim = 0xFFB4C8F0, kOff = 0xFF8C96AA;
constexpr uint32_t kValue = 0xFF74E2FF, kTitle = 0xFF63F7FF;
constexpr uint32_t kRed = 0xFFFF9A8A, kGreen = 0xFF7CF08A;
constexpr uint32_t kDark = 0xFF1C1410, kTeal = 0xFF2E8C96, kBronze = 0xFFBE8E58;
constexpr uint32_t kBody = 0xF024137B, kEnamel = 0xFF14229A, kScreen = 0xC0050C38;
constexpr uint32_t kMiniBack = 0xC4060C38;
constexpr uint32_t kMiniBlue = 0xFF5C9CFF, kMiniOrange = 0xFFFF8A2A, kMiniGreen = 0xFF7CF08A, kMiniPurple = 0xFFE070FF;

// ---------------------------------------------------------------- state
// The text fields come first, up to Port. Tab follows this order.
enum Item { Name, Code, Address, Port, NewCodeBtn, CopyBtn, TunnelBtn, VersusBtn, CoopBtn, AttacksBtn,
            OneBtn, OrderBtn, StagePrev, StageNext, LevelPrev, LevelNext, HostBtn, JoinBtn, StartBtn, RematchBtn, LeaveBtn,
            LevelsBtn, KeepBtn, ForfeitBtn, DuelBtn, ItemCount, None = -1 };
enum class Board { Auto, Always, Off }; // F9

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    bool Has(int px, int py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};
struct TimedNotice { std::string text; ULONGLONG shown; }; // shown = 0 while it waits its turn
struct Hooked { HWND hwnd; WNDPROC next; };

struct State {
    bool active = false;
    bool open = false;
    bool asking = false;        // "Forfeit this match?"
    Board board = Board::Auto;
    bool toldAboutF9 = false;
    int focus = Address;
    std::string name = "Player";
    std::string address;        // to join; may end in a port, which then counts instead of `port`
    std::string port = std::to_string(kDefaultPort); // to host, and for an address without one
    std::string code;           // as typed; FormatJoinCode tells if it is complete. Never log it
    bool tunnel = true;         // host for a tunnel program on this PC. Hosting then always has a code
    Rules rules;                // what Start will use when we host
    LevelRef level;             // the same
    Deal next;                  // the match's own idea of it when we last looked
    Commands cmd;
    std::vector<TimedNotice> notices;

    // Last values given to Draw, used to decide which buttons work.
    Phase phase = Phase::Offline;
    bool isHost = false;
    bool coop = false;          // the current or last level was co-op
    bool agreed = false;        // to go on with the next level
    NetState net = NetState::Idle;
    ULONGLONG phaseSince = 0, resultSince = 0;
    ULONGLONG quietUntil = 0;   // the second half of a double click must not press anything
    int incoming = 0;
    ULONGLONG popSince = 0;

    // Mouse. The rectangles are the ones last drawn, so a click always means
    // what the player saw.
    Rect rects[ItemCount], panel;
    int mouseX = -1, mouseY = -1;
    int pressed = None;         // mouse button went down on it and is still down
    int flash = None;           // chosen with the keyboard: looks pressed for a moment
    ULONGLONG flashUntil = 0;
    std::bitset<3> heldMouse;   // left, right, middle: their release is ours too
    bool click = false;         // play the sound at the next chance
    bool duel = false;          // open Peggle's own Duel at the next chance

    // Keys whose press we swallowed: swallow the matching repeat/release too.
    std::bitset<256> held;
    bool eatChar = false;

    HWND hwnd = nullptr;
    std::string windowClass; // to find the new window if the game recreates it
};
State g;
std::vector<Hooked> g_hooks; // outlives Shutdown if someone subclassed after us

// ---------------------------------------------------------------- text
uint32_t Fade(uint32_t argb, int alpha) { // alpha 0 to 255 scales the color's own
    return (argb & 0xFFFFFF) | ((argb >> 24) * static_cast<uint32_t>(alpha) / 255) << 24;
}

uint32_t Shade(uint32_t argb) { // a dark version, for behind text in the color itself
    uint32_t dark = 0xFF000000;
    for (int s = 0; s < 24; s += 8) dark |= ((argb >> s & 255) * 2 / 5) << s;
    return dark;
}

// Makes text printable and cuts it to maxW pixels.
std::string Clean(const std::string& s, int maxW, TextSize size = TextSize::Medium) {
    std::string out;
    for (unsigned char c : s) {
        if (out.size() >= 128) break;
        out += (c >= 32 && c < 127) ? static_cast<char>(c) : '?';
    }
    if (game::TextWidth(out, size) <= maxW) return out;
    while (!out.empty() && game::TextWidth(out + "..", size) > maxW) out.pop_back();
    return out.empty() ? out : out + "..";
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

// ---------------------------------------------------------------- menu logic
bool Online() {
    return g.net == NetState::Listening || g.net == NetState::Connecting ||
           g.net == NetState::Connected;
}

bool IsResult(Phase p) { return p == Phase::Won || p == Phase::Lost || p == Phase::Draw; }
bool InMatch(Phase p) { return p == Phase::Loading || p == Phase::Playing; }
bool HasBadges(Phase p) { return InMatch(p) || IsResult(p); }

// Between games. The level is only shown once we host: a player who joins has no use for it.
bool CanPickLevel() {
    return Online() && g.isHost && (g.phase == Phase::Waiting || g.phase == Phase::Lobby || IsResult(g.phase));
}
bool CanPickRules() { return !Online() || CanPickLevel(); }

bool Enabled(int item) {
    if (g.asking) return item == KeepBtn || item == ForfeitBtn;
    switch (item) {
    case Name: case Code: case Address: case Port: case NewCodeBtn: case TunnelBtn: return !Online();
    case CopyBtn: return (!Online() || g.net == NetState::Listening) && !FormatJoinCode(g.code).empty();
    case DuelBtn: return !Online() && !HasBadges(g.phase) && game::CanOpenDuel();
    case VersusBtn: case CoopBtn: return CanPickRules();
    case AttacksBtn: return CanPickRules() && g.rules.mode == Mode::Versus;
    case OneBtn: case OrderBtn: case StagePrev: case StageNext: case LevelPrev: case LevelNext: return CanPickLevel();
    case LevelsBtn:  return !g.open && CanPickLevel() && IsResult(g.phase);
    case HostBtn: case JoinBtn: return !Online();
    case StartBtn:   return g.isHost && g.net == NetState::Connected && g.phase == Phase::Lobby;
    case RematchBtn: return g.net == NetState::Connected && IsResult(g.phase) && !g.agreed;
    case LeaveBtn:   return Online() || HasBadges(g.phase) || g.phase == Phase::Disconnected;
    case KeepBtn: case ForfeitBtn: case None: return false;
    default:         return true;
    }
}

// Ends, because something always works: the fields, or Leave while connected.
void MoveFocus(int step) {
    do g.focus = (g.focus + step + ItemCount) % ItemCount; while (!Enabled(g.focus));
}

void FixFocus() {
    if (Enabled(g.focus)) return;
    g.focus = Name;
    if (!Enabled(Name)) MoveFocus(1);
}

int PortValue(const std::string& s) {
    if (s.empty() || s.size() > kMaxPort || s.find_first_not_of("0123456789") != std::string::npos) return 0;
    const int p = std::atoi(s.c_str());
    return p >= 1 && p <= 65535 ? p : 0;
}

// Where the port in the address begins. More than one colon is an IPv6 address.
size_t AddressColon() {
    const size_t colon = g.address.find(':');
    return colon != std::string::npos && colon == g.address.rfind(':') && colon + 1 < g.address.size() ? colon : std::string::npos;
}

int JoinPort() {
    const size_t colon = AddressColon();
    return PortValue(colon == std::string::npos ? g.port : g.address.substr(colon + 1));
}

void OpenMenu(bool open) {
    g.open = open;
    g.asking = false;
    g.pressed = None;
    g.quietUntil = 0;
    if (!open) return;
    g.panel = Rect();           // unknown until it is drawn
    FixFocus();
}

void TypeInto(int item, const std::string& text);

// Takes "host", "host:port" and full addresses such as tcp://0.tcp.ngrok.io:12345. The port
// stays in the address: it is the host's, and has nothing to do with the port we host on.
void SetAddress(std::string s) {
    s.erase(0, s.find_first_not_of(" \t\r\n"));
    s.resize(std::min(s.size(), s.find_first_of(" \t\r\n")));
    const size_t scheme = s.find("://");
    if (scheme != std::string::npos) s.erase(0, scheme + 3);
    s.resize(std::min(s.size(), s.find('/')));
    if (!s.empty() && s.find(':') == s.size() - 1) s.pop_back();
    g.address.clear();
    TypeInto(Address, s);
}

// Says what is missing and goes there. True if we can connect.
bool ReadyTo(int item) {
    const auto stop = [](const char* why, int where) { Notice(why); g.focus = where; return false; };
    if (item == JoinBtn) SetAddress(g.address);
    if (item == JoinBtn && (g.address.empty() || g.address[0] == ':')) return stop("Enter the host's address first", Address);
    const bool inAddress = item == JoinBtn && AddressColon() != std::string::npos;
    if (!(item == JoinBtn ? JoinPort() : PortValue(g.port)))
        return stop(inAddress ? "The port after the address must be 1 to 65535" : "Port must be 1 to 65535", inAddress ? Address : Port);
    if (!FormatJoinCode(g.code).empty()) return true;
    if (g.code.find_first_not_of(" -") != std::string::npos) return stop("A join code has exactly 5 letters and digits", Code);
    return true;                // no code: with a tunnel, hosting makes one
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

// Goes through all levels, and from the last to the first.
void StepLevel(int step) {
    const int all = kStages * kStageLevels;
    const int n = (g.level.stage * kStageLevels + g.level.level + step + all) % all;
    g.level.stage = n / kStageLevels;
    g.level.level = n % kStageLevels;
}

void Activate(int item) {
    if (!Enabled(item)) return;
    if (item <= Port) { g.focus = item; MoveFocus(1); return; }
    g.focus = item;
    switch (item) {
    case DuelBtn:    g.duel = true; OpenMenu(false); break;
    case NewCodeBtn: g.cmd.newCode = true; break;
    case CopyBtn:    Notice(PVP_UI_WRITE_CLIPBOARD(FormatJoinCode(g.code)) ? "Code copied" : "Could not copy the code"); break;
    case TunnelBtn:  g.tunnel = !g.tunnel; break;
    case VersusBtn:  g.rules.mode = Mode::Versus; g.cmd.pick = true; break;
    case CoopBtn:    g.rules.mode = Mode::Coop; g.cmd.pick = true; break;
    case AttacksBtn: g.rules.attacks = !g.rules.attacks; g.cmd.pick = true; break;
    case OneBtn: case OrderBtn: g.rules.inOrder = item == OrderBtn; g.cmd.pick = true; break;
    case StagePrev: case StageNext: StepLevel(item == StagePrev ? -kStageLevels : kStageLevels); g.cmd.pick = true; break;
    case LevelPrev: case LevelNext: StepLevel(item == LevelPrev ? -1 : 1); g.cmd.pick = true; break;
    case LevelsBtn:  OpenMenu(true); g.focus = LevelNext; break;
    case HostBtn: case JoinBtn:
        if (!ReadyTo(item)) return;
        // One connection request at a time; the last press wins.
        g.cmd.host = item == HostBtn;
        g.cmd.join = item == JoinBtn;
        g.cmd.leave = false;
        break;
    case StartBtn:
        g.cmd.start = g.cmd.haveRules = true;
        OpenMenu(false);
        break;
    case RematchBtn: g.cmd.rematch = true; OpenMenu(false); break;
    case LeaveBtn:
        if (InMatch(g.phase)) { g.asking = true; g.focus = KeepBtn; break; }
        g.cmd = Commands{}; g.cmd.leave = true;
        break;
    case KeepBtn:    g.asking = false; g.focus = LeaveBtn; OpenMenu(false); break;
    case ForfeitBtn: g.asking = false; g.focus = Name; g.cmd = Commands{}; g.cmd.leave = true; break;
    }
}

bool Allowed(int item, char c) {
    const bool digit = c >= '0' && c <= '9';
    if (item == Name) return c >= 32 && c < 127;
    if (item == Port) return digit;
    if (digit || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-') return true;
    return item == Code ? c == ' ' : c == '.' || c == '_' || c == ':' || c == '/';
}

std::string* Field(int item) {
    return item == Name ? &g.name : item == Code ? &g.code : item == Address ? &g.address : item == Port ? &g.port : nullptr;
}

void TypeInto(int item, const std::string& text) {
    std::string* f = Field(item);
    if (!f) return;
    const size_t limit = item == Name ? kMaxName : item == Code ? kMaxCode : item == Address ? kMaxAddress : kMaxPort;
    for (char c : text)
        if (f->size() < limit && Allowed(item, c)) *f += c;
}

void Paste() {
    std::string s;
    if (!Field(g.focus) || !PVP_UI_READ_CLIPBOARD(s)) return;
    const size_t first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return;
    s.erase(0, first);
    // A pasted address or code replaces the old one.
    if (g.focus == Address) { SetAddress(s); return; }
    if (g.focus == Code) g.code.clear();
    TypeInto(g.focus, s);
}

bool MenuUses(WPARAM vk) {
    switch (vk) {
    case VK_TAB: case VK_RETURN: case VK_ESCAPE: case VK_BACK: case VK_DELETE:
    case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT:
        return true;
    }
    return MapVirtualKeyA(static_cast<UINT>(vk), MAPVK_VK_TO_CHAR) != 0; // types something
}

void MenuKey(WPARAM vk, bool repeat) {
    switch (vk) {
    case VK_TAB: MoveFocus(GetKeyState(VK_SHIFT) < 0 ? -1 : 1); break;
    case VK_DOWN: case VK_RIGHT: MoveFocus(1); break;
    case VK_UP: case VK_LEFT: MoveFocus(-1); break;
    case VK_ESCAPE:
        if (g.asking) { g.asking = false; g.focus = LeaveBtn; }
        else OpenMenu(false);
        break;
    case VK_RETURN:
        if (repeat) break;
        if (g.focus > Port) { g.flash = g.focus; g.flashUntil = GetTickCount64() + kPressMs; g.click = true; }
        Activate(g.focus);
        break;
    case VK_BACK: if (std::string* f = Field(g.focus)) { if (!f->empty()) f->pop_back(); } break;
    case VK_DELETE: if (std::string* f = Field(g.focus)) f->clear(); break;
    }
}

void NextBoardMode() {
    g.board = g.board == Board::Auto ? Board::Always : g.board == Board::Always ? Board::Off : Board::Auto;
    g.notices.erase(std::remove_if(g.notices.begin(), g.notices.end(),
                                   [](const TimedNotice& n) { return n.text.compare(0, 4, "F9: ") == 0; }),
                    g.notices.end());
    Notice(g.board == Board::Auto ? "F9: small board auto" : g.board == Board::Always ? "F9: small board on"
                                                                                      : "F9: small board off");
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
            if (item > Port && g.mouseX >= 0 && ItemAt(x, y) == item) Activate(item);
        }
        return ours;
    }
    default: return false;
    }
    // A menu that was just opened, or a mouse we cannot place: better safe than a lost ball.
    const bool unsure = g.open && (!known || g.panel.w == 0);
    if (!unsure && !(known && g.panel.Has(x, y))) { g.heldMouse[button] = false; return false; }
    g.heldMouse[button] = true;
    if (button != 0 || unsure) return true;
    if (!g.open && GetTickCount64() - g.resultSince < kSettleMs) return true;
    if (GetTickCount64() < g.quietUntil) return true;
    const int item = ItemAt(x, y);
    if (!Enabled(item)) return true;
    if (g.open) g.focus = item;
    if (item > Port) { g.pressed = item; g.click = true; }
    return true;
}

// Returns true when the game must not see the message.
bool OnInput(UINT msg, WPARAM w, LPARAM l) {
    if (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) return OnMouse(msg, w, l);
    const size_t vk = static_cast<size_t>(w & 0xFF);
    const bool repeat = (l & (1L << 30)) != 0;
    switch (msg) {
    case WM_KEYDOWN:
        if (w == VK_F8) {
            if (!repeat) OpenMenu(!g.open);
        } else if (w == VK_F9 && HasBadges(g.phase) && !g.coop) {
            if (!repeat) NextBoardMode();
        } else if (g.open && MenuUses(w)) {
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

// Keys and mouse buttons held in one window are never released in the next.
void ForgetHeld() {
    g.held.reset();
    g.heldMouse.reset();
    g.eatChar = false;
    g.pressed = None;
}

LRESULT CALLBACK HookProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    WNDPROC next = nullptr;
    for (const Hooked& k : g_hooks) if (k.hwnd == h) next = k.next;

    if (g.active && h == g.hwnd && OnInput(msg, w, l)) return 0;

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
bool IsCoop(const MatchView& v) { return v.rules.mode == Mode::Coop; }
uint32_t MyColor(const MatchView& v) { return v.isHost ? kPlayer1Color : kPlayer2Color; }
uint32_t TheirColor(const MatchView& v) { return v.isHost ? kPlayer2Color : kPlayer1Color; }
std::string MyName(const MatchView& v) { return v.myName.empty() ? "Player" : v.myName; }
std::string TheirName(const MatchView& v) { return v.theirName.empty() ? IsCoop(v) ? "Partner" : "Opponent" : v.theirName; }

void Box(void* gr, int x, int y, int w, int h, uint32_t fill, uint32_t edge) {
    game::FillRect(gr, x, y, w, 1, edge);
    game::FillRect(gr, x, y + h - 1, w, 1, edge);
    game::FillRect(gr, x, y + 1, 1, h - 2, edge);
    game::FillRect(gr, x + w - 1, y + 1, 1, h - 2, edge);
    game::FillRect(gr, x + 1, y + 1, w - 2, h - 2, fill);
}

// A filled shape with round corners.
void Plate(void* gr, int x, int y, int w, int h, uint32_t color) {
    if (!game::DrawArt(gr, Art::Plate, 0, x, y, w, h, color)) game::FillRect(gr, x, y, w, h, color);
}

// One of Peggle's dialogs: bronze frame, blue title bar, dark body.
void DrawDialog(void* gr, int x, int y, int w, int h, const std::string& title, uint32_t color) {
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

void DrawIcon(void* gr, Art art, PegType type, int x, int y, int size, int alpha = 255) {
    if (game::DrawArt(gr, art, art == Art::Peg ? static_cast<int>(type) : 0, x, y, size, size, Fade(kWhite, alpha))) return;
    const uint32_t color = art == Art::Ball ? 0xFFD8DCE8 : type == PegType::Orange ? kMiniOrange : kMiniGreen;
    game::FillRect(gr, x + 3, y + 3, size - 6, size - 6, Fade(color, alpha));
}

void DrawButton(void* gr, int item, const char* label, int x, int y, int w) {
    g.rects[item] = {x, y, w, kButtonH};
    const bool on = Enabled(item), under = g.rects[item].Has(g.mouseX, g.mouseY);
    const bool flash = g.flash == item && GetTickCount64() < g.flashUntil;
    const bool down = flash || (on && g.pressed == item && under);
    const bool focus = on && g.open && g.focus == item;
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
void DrawToggle(void* gr, int item, const char* label, int x, int y, int w, bool lit) {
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
    const bool focus = !g.asking && g.focus == item;
    Text(gr, x, y + (h - 16) / 2, labelW, label, focus ? kWhite : kDim);
    x += labelW;
    g.rects[item] = {x, y, w, h};
    if (focus) Plate(gr, x - 2, y - 2, w + 4, h + 4, 0x6074E2FF);
    Box(gr, x, y, w, h, 0xFF050B34, focus ? kWhite : kTeal);
    if (item == Code) { // a complete code is shown large, in the form both players see
        const std::string code = FormatJoinCode(g.code);
        if (!code.empty() && game::TextWidth(code, TextSize::Large) <= w - 14) {
            Text(gr, x + 7, y + 4, w - 14, code, kWhite, TextSize::Large);
            return;
        }
    }
    // Show the end of long text, because that is where typing happens.
    std::string s = *Field(item);
    while (!s.empty() && game::TextWidth(s + "_") > w - 14) s.erase(0, 1);
    if (focus && GetTickCount64() / 500 % 2 == 0) s += '_';
    Text(gr, x + 7, y + (h - 16) / 2, w - 14, s, kWhite);
}

// ---------------------------------------------------------------- drawing: during a match
std::string Amount(int n) { return std::to_string(std::max(0, std::min(n, 999))); }

void DrawBadge(void* gr, int x, const std::string& name, uint32_t color) {
    game::FillRect(gr, x + 4, kBadgeY + 4, kBadgeW - 8, kBadgeH - 8, 0xF0101C70);
    game::FillRect(gr, x + 5, kBadgeY + 5, kBadgeW - 10, 16, Shade(color));
    game::FillRect(gr, x + 5, kBadgeY + 21, kBadgeW - 10, 1, color);
    if (!game::DrawArt(gr, Art::Frame, 0, x, kBadgeY, kBadgeW, kBadgeH)) {
        game::FillRect(gr, x, kBadgeY, kBadgeW, 4, kTeal);
        game::FillRect(gr, x, kBadgeY + kBadgeH - 4, kBadgeW, 4, kTeal);
        game::FillRect(gr, x, kBadgeY + 4, 4, kBadgeH - 8, kTeal);
        game::FillRect(gr, x + kBadgeW - 4, kBadgeY + 4, 4, kBadgeH - 8, kTeal);
    }
    Centered(gr, x + 7, kBadgeY + 7, kBadgeW - 14, name, color, TextSize::Small);
}

// An icon with a number, `w` pixels wide in all.
void DrawCount(void* gr, Art art, int x, int y, int w, int n) {
    DrawIcon(gr, art, PegType::Orange, x, y, 14);
    const std::string s = Amount(n);
    const bool fits = game::TextWidth(s) <= w - 15;
    Text(gr, x + 15, y + (fits ? 0 : 2), w - 15, s, kWhite, fits ? TextSize::Medium : TextSize::Small);
}

void DrawBadges(void* gr, const MatchView& v) {
    const int y = kBadgeY + 26;
    DrawBadge(gr, kMyBadgeX, MyName(v), MyColor(v));
    DrawCount(gr, Art::Peg, kMyBadgeX + 6, y, 34, v.mine.orangeLeft);
    DrawBadge(gr, kTheirBadgeX, TheirName(v), TheirColor(v));
    if (IsCoop(v)) {
        // Pegs and balls belong to both, so the partner's badge tells what they are doing.
        DrawCount(gr, Art::Ball, kMyBadgeX + 40, y, 32, v.pool);
        const std::string doing = v.linkLost || v.partnerLeft ? "gone" : v.theyShooting ? "shooting"
                                : v.theirShots > 0 ? "last +" + Amount(v.theirLastShot) : "ready";
        Centered(gr, kTheirBadgeX + 6, y + 2, kBadgeW - 12, doing, v.theyShooting ? kWhite : kDim, TextSize::Small);
        return;
    }
    DrawCount(gr, Art::Peg, kTheirBadgeX + 6, y, 34, v.theirs.orangeLeft);
    DrawCount(gr, Art::Ball, kTheirBadgeX + 40, y, 32, v.theirs.ballsLeft);

    const ULONGLONG now = GetTickCount64();
    if (v.incoming > g.incoming) g.popSince = now;
    g.incoming = v.incoming;
    if (v.incoming <= 0) return;
    // Grows for a moment when an attack arrives, then stays still.
    const ULONGLONG t = now - g.popSince;
    const int grow = t >= kPopMs ? 0 : t < 60 ? 1 : t < 120 ? 3 : t < 180 ? 2 : 1;
    const int x = kMyBadgeX + 41 - grow, w = 31 + 2 * grow, top = y - 5 - grow, h = 24 + 2 * grow;
    Plate(gr, x, top, w, h, grow ? kWhite : 0xFFFFB0A0);
    Plate(gr, x + 1, top + 1, w - 2, h - 2, 0xFFC02418);
    const std::string s = "+" + Amount(v.incoming);
    const bool fits = game::TextWidth(s) <= w - 4;
    Centered(gr, x + 1, y - 1 + (fits ? 0 : 2), w - 2, s, kWhite, fits ? TextSize::Medium : TextSize::Small);
}

// Where the small board goes now, or 0 if it would hide our own pegs.
int MiniX(const MatchView& v) {
    if (g.board == Board::Off || !InMatch(v.phase) || IsCoop(v)) return 0; // in co-op both boards are the same
    if (g.board == Board::Always) return kMiniRight;
    for (const int x : {kMiniRight, kMiniLeft}) {
        const Rect around = {x - kMiniClear, kMiniY - kMiniClear, kMiniW + 2 * kMiniClear, kMiniH + 2 * kMiniClear};
        const auto hides = [&](const Peg& p) {
            return !p.cleared && around.Has(kBoardX + static_cast<int>(p.x), kBoardY + static_cast<int>(p.y));
        };
        if (std::none_of(v.mine.pegs.begin(), v.mine.pegs.end(), hides)) return x;
    }
    return 0;
}

// Every type has its own shape as well as its own color. (x, y) is the center.
void DrawMiniPeg(void* gr, int x, int y, PegType t) {
    switch (t) {
    case PegType::Orange: // big square
        game::FillRect(gr, x - 2, y - 2, 4, 4, kMiniOrange);
        break;
    case PegType::Purple: // ring
        game::FillRect(gr, x - 3, y - 3, 6, 1, kMiniPurple);
        game::FillRect(gr, x - 3, y + 2, 6, 1, kMiniPurple);
        game::FillRect(gr, x - 3, y - 2, 1, 4, kMiniPurple);
        game::FillRect(gr, x + 2, y - 2, 1, 4, kMiniPurple);
        break;
    case PegType::Green:  // plus sign
        game::FillRect(gr, x - 3, y - 1, 6, 2, kMiniGreen);
        game::FillRect(gr, x - 1, y - 3, 2, 6, kMiniGreen);
        break;
    default:              // dot
        game::FillRect(gr, x - 1, y - 1, 2, 2, kMiniBlue);
    }
}

// The whole playfield to scale, so positions compare with our own board.
void DrawMini(void* gr, int x, const std::vector<Peg>& pegs, uint32_t color) {
    Box(gr, x, kMiniY, kMiniW, kMiniH, kMiniBack, kDark);
    game::FillRect(gr, x + 1, kMiniY + 1, kMiniW - 2, 2, color);
    game::FillRect(gr, x + 1, kMiniY + kMiniH - 3, kMiniW - 2, 2, color);
    game::FillRect(gr, x + 1, kMiniY + 3, 2, kMiniH - 6, color);
    game::FillRect(gr, x + kMiniW - 3, kMiniY + 3, 2, kMiniH - 6, color);
    constexpr float kH = kMiniH - 12, kScale = kH / kBoardH, kLeft = (kMiniW - kBoardW * kScale) / 2;
    for (const bool blue : {true, false}) // blue pegs never cover the ones that matter
        for (const Peg& p : pegs) {
            if (p.cleared || blue != (p.type == PegType::Blue)) continue;
            // Written so that NaN fails too: these numbers come from the other PC.
            if (!(p.x >= 0 && p.x <= kBoardW && p.y >= 0 && p.y <= kBoardH)) continue;
            DrawMiniPeg(gr, x + static_cast<int>(kLeft + p.x * kScale), kMiniY + 6 + static_cast<int>(p.y * kScale), p.type);
        }
}

// ---------------------------------------------------------------- drawing: notices
// Notices arrive as plain text, so tell whose they are from how they start.
struct NoticeLook { uint32_t color; bool icon; PegType peg; };
NoticeLook LookOf(const std::string& text, const MatchView& v) {
    const auto starts = [&](const std::string& s) { return !s.empty() && text.compare(0, s.size(), s) == 0; };
    if (v.phase == Phase::Offline || v.phase == Phase::Waiting) return {kWhite, false, PegType::Blue};
    if (starts("Blocked")) return {kGreen, true, PegType::Green};
    if (starts("Sent ")) return {MyColor(v), true, PegType::Orange};
    if (starts("Incoming") || starts("+")) return {TheirColor(v), true, PegType::Orange};
    for (const char* mine : {"You ", "Out of balls"})
        if (starts(mine)) return {MyColor(v), false, PegType::Blue};
    if (starts(Clean(v.theirName, kNoticeWide))) return {TheirColor(v), false, PegType::Blue};
    return {kWhite, false, PegType::Blue};
}

void DrawNotice(void* gr, int x, int y, int w, const std::string& text, const NoticeLook& look, int alpha) {
    Plate(gr, x, y, w, kNoticeH, Fade(kTeal, alpha));
    Plate(gr, x + 1, y + 1, w - 2, kNoticeH - 2, Fade(0xFF0C1660, alpha));
    game::FillRect(gr, x + 5, y + 4, 3, kNoticeH - 8, Fade(look.color, alpha));
    int left = 13;
    if (look.icon) { DrawIcon(gr, Art::Peg, look.peg, x + 11, y + 3, 18, alpha); left = 32; }
    const int room = w - left - 8;
    const bool fits = game::TextWidth(text) <= room;
    Text(gr, x + left, y + (fits ? 4 : 6), room, text, Fade(look.color, alpha), fits ? TextSize::Medium : TextSize::Small);
}

void DrawNotices(void* gr, const MatchView& v, bool miniOnLeft) {
    const ULONGLONG now = GetTickCount64();
    const ULONGLONG life = g.notices.size() > kShownNotices ? kNoticeBusyMs : kNoticeMs;
    g.notices.erase(std::remove_if(g.notices.begin(), g.notices.end(),
                                   [&](const TimedNotice& n) { return n.shown && now - n.shown >= life; }),
                    g.notices.end());
    const size_t count = std::min(g.notices.size(), kShownNotices);
    const bool match = HasBadges(v.phase);
    for (size_t i = 0; i < count; ++i) {
        TimedNotice& n = g.notices[i];
        if (!n.shown) n.shown = now;
        const ULONGLONG age = now - n.shown, left = life - age;
        const int alpha = age < kFadeInMs ? 60 + static_cast<int>(age * 195 / kFadeInMs)
                        : left < kFadeOutMs ? static_cast<int>(left * 255 / kFadeOutMs) : 255;
        const NoticeLook look = LookOf(n.text, v);
        if (match) {
            DrawNotice(gr, miniOnLeft ? kNoticeOtherX : kNoticeX, kNoticeY + static_cast<int>(i) * kNoticeStep,
                       kNoticeW, n.text, look, alpha);
        } else {
            const int w = std::min(game::TextWidth(n.text) + (look.icon ? 42 : 23), kNoticeWide);
            DrawNotice(gr, (kScreenW - w) / 2, kNoticeLow - static_cast<int>(count - 1 - i) * kNoticeStep, w, n.text, look, alpha);
        }
    }
}

// ---------------------------------------------------------------- drawing: levels
std::string LevelText(const LevelRef& l) {
    const std::string name = game::LevelName(l.stage, l.level);
    return std::to_string(l.stage + 1) + "-" + std::to_string(l.level + 1) + (name.empty() ? "" : "  " + name);
}

std::string DealText(const Deal& d) {
    return LevelText(d.level) + (d.rules.inOrder ? ", then the levels after it" : "");
}

// The button that both players press to go on.
const char* NextLabel(const MatchView& v) {
    const LevelRef &next = v.run.next.level, &now = v.run.level;
    if (v.run.iAgreed) return "Waiting";
    if (next.stage != now.stage || next.level != now.level) return v.run.next.fresh ? "Play" : "Next level";
    return !IsCoop(v) ? "Rematch" : v.phase == Phase::Lost ? "Try again" : "Play again";
}

std::string AgreedText(const MatchView& v) {
    if (v.linkLost) return v.endText.empty() ? "Connection lost" : v.endText;
    return v.run.iAgreed ? "Waiting for " + TheirName(v) : v.run.theyAgreed ? TheirName(v) + " is ready" : "";
}

// ---------------------------------------------------------------- drawing: panels
// Two players side by side: player 1 always left, player 2 always right.
void DrawPlayer(void* gr, int x, int y, int w, int h, const std::string& name, bool me, uint32_t color) {
    Plate(gr, x, y, w, h, kScreen);
    game::FillRect(gr, x + 8, y + 24, w - 16, 1, Fade(color, 160));
    // Both players may use the same name, so mark our own.
    const std::string you = me ? " (you)" : "";
    Centered(gr, x + 6, y + 3, w - 12, Clean(name, w - 12 - game::TextWidth(you, TextSize::Plain), TextSize::Plain) + you,
             color, TextSize::Plain);
}

void DrawPlayers(void* gr, const MatchView& v, int x, int y, int w, int h) {
    const int half = (w - 8) / 2;
    DrawPlayer(gr, x, y, half, h, v.isHost ? MyName(v) : TheirName(v), v.isHost, kPlayer1Color);
    DrawPlayer(gr, x + half + 8, y, half, h, v.isHost ? TheirName(v) : MyName(v), !v.isHost, kPlayer2Color);
}

std::string WithCommas(int n) {
    std::string s = std::to_string(std::max(0, n));
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), 1, ',');
    return s;
}

void DrawResult(void* gr, const MatchView& v) {
    const char* title;
    uint32_t color;
    switch (v.phase) {
    case Phase::Won:          title = "You win!"; color = 0xFFB8FF6C; break;
    case Phase::Lost:         title = "You lose"; color = kRed; break;
    case Phase::Draw:         title = "Draw"; color = kValue; break;
    case Phase::Disconnected:
        title = v.end == End::Left ? "Player left" : v.end == End::Refused ? "Cannot play" : "Disconnected";
        color = v.end == End::Left ? kValue : kRed;
        break;
    default: return;
    }
    const bool coop = IsCoop(v) && v.phase != Phase::Disconnected;
    if (coop) title = v.phase == Phase::Won ? "Board cleared!" : "Out of balls";
    const int x = kResultX + kPad, w = kResultW - 2 * kPad, half = (w - 8) / 2;
    const bool goOn = v.phase != Phase::Disconnected && !v.linkLost && g.net == NetState::Connected;
    const bool games = !coop && v.phase != Phase::Disconnected && v.rules.inOrder;
    DrawDialog(gr, kResultX, kResultY, kResultW, kResultH + kResultLineH * (goOn + games + coop), title, color);
    int y = kResultY + 60;
    if (v.phase == Phase::Disconnected) {
        const std::string why = v.endText.empty() ? "The connection to " + TheirName(v) + " was lost" : v.endText;
        const std::vector<std::string> lines = Wrap(why, w, 3);
        int ly = y + 32 - 10 * static_cast<int>(lines.size());
        for (const std::string& line : lines) { Centered(gr, x, ly, w, line, kWhite); ly += kLineH; }
        DrawButton(gr, LeaveBtn, "OK", x + (w - half) / 2, y + 74, half);
        return;
    }
    // Under each name, what decided the round. Match marks a player who left the
    // level with a negative ball count.
    const bool left = v.mine.ballsLeft < 0 || v.theirs.ballsLeft < 0;
    const auto why = [&](const BoardState& b) {
        if (b.ballsLeft < 0) return std::string("left the level");
        return b.orangeLeft == 0 && !left ? std::string("cleared the board")
                                          : std::to_string(b.orangeLeft) + " orange left";
    };
    // The score only counts when the orange pegs are equal; then it is highlighted.
    const uint32_t scoreColor = !left && v.mine.orangeLeft == v.theirs.orangeLeft ? kValue : kDim;
    DrawPlayers(gr, v, x, y, w, 70);
    for (const bool host : {true, false}) {
        const BoardState& b = host == v.isHost ? v.mine : v.theirs;
        const int cx = (host ? x : x + half + 8) + 6;
        if (coop) {
            const int shots = host == v.isHost ? v.myShots : v.theirShots;
            Centered(gr, cx, y + 29, half - 12, Amount(shots) + (shots == 1 ? " shot" : " shots"), kWhite);
            Centered(gr, cx, y + 49, half - 12, "score " + WithCommas(b.score), kDim);
            continue;
        }
        Centered(gr, cx, y + 29, half - 12, why(b), kWhite);
        if (b.ballsLeft >= 0) Centered(gr, cx, y + 49, half - 12, "score " + WithCommas(b.score), scoreColor);
    }
    y += 78;
    if (coop) {
        const long long team = static_cast<long long>(v.mine.score) + v.theirs.score;
        std::string sum = "Team score " + WithCommas(static_cast<int>(std::min(team, 2000000000LL)));
        if (v.phase != Phase::Won) sum = std::to_string(std::max(0, v.mine.orangeLeft)) + " orange left.  " + sum;
        Centered(gr, x, y - 3, w, sum, kValue); y += kResultLineH;
    }
    if (games) {    // player 1's number on the left, like their name above
        const int one = v.isHost ? v.run.myWins : v.run.theirWins, two = v.isHost ? v.run.theirWins : v.run.myWins;
        Centered(gr, x, y - 3, w, (v.run.over ? "Final score: " : "Games won: ") + std::to_string(one) + " - " + std::to_string(two), kValue);
        y += kResultLineH;
    }
    if (goOn) {
        const Deal& next = v.run.next;
        const bool same = next.level.stage == v.run.level.stage && next.level.level == v.run.level.level;
        const char* before = v.run.over && next.id == v.run.usual.id ? "All levels done! Again from " : same ? "Again: " : "Next: ";
        const char* mode = next.rules.mode == v.rules.mode ? "" : next.rules.mode == Mode::Coop ? ", co-op" : ", 1v1";
        Centered(gr, x, y - 3, w, before + LevelText(next.level) + mode, kWhite); y += kResultLineH;
    }
    if (Enabled(LevelsBtn)) {       // only the host can choose
        const int rest = 114, wide = w - 2 * rest - 16; // no less, or the art does not fit
        DrawButton(gr, RematchBtn, NextLabel(v), x, y, wide);
        DrawButton(gr, LevelsBtn, "Levels", x + wide + 8, y, rest);
        DrawButton(gr, LeaveBtn, "Leave", x + wide + rest + 16, y, rest);
    } else {
        DrawButton(gr, RematchBtn, NextLabel(v), x, y, half);
        DrawButton(gr, LeaveBtn, "Leave", x + half + 8, y, half);
    }
    const std::string agreed = AgreedText(v);
    Centered(gr, x, y + 37, w, agreed.empty() ? "Click, or press F8 for the menu" : agreed, agreed.empty() ? kDim : kWhite, TextSize::Small);
}

void DrawAsk(void* gr) {
    for (Rect& r : g.rects) r = Rect();     // the menu behind it does not react
    const Rect menu = g.panel;
    game::FillRect(gr, menu.x + 9, menu.y + 50, menu.w - 18, menu.h - 60, 0x90000018);
    DrawDialog(gr, kAskX, kAskY, kAskW, kAskH, g.coop ? "Leave?" : "Forfeit?", kTitle);
    g.panel = menu;
    const int x = kAskX + 28, w = kAskW - 56, half = (w - 6) / 2;
    Centered(gr, x, kAskY + 62, w, g.coop ? "Leave this match?" : "Forfeit this match?", kWhite);
    Centered(gr, x, kAskY + 82, w, g.coop ? "Your partner plays on alone." : "Your opponent wins.", kDim);
    DrawButton(gr, KeepBtn, "Keep playing", x, kAskY + 108, half);
    DrawButton(gr, ForfeitBtn, g.coop ? "Leave" : "Forfeit", x + half + 6, kAskY + 108, half);
}

// Where the text fields are before connecting: what the other player needs from us.
void DrawWaiting(void* gr, int x, int y, int w, int h, const std::string& note) {
    const std::string code = FormatJoinCode(g.code);
    Plate(gr, x, y, w, h, kScreen);
    Centered(gr, x + 14, y + 8, w - 28, "Waiting for a player", kValue);
    std::string send = g.tunnel ? "Send your friend the address that ngrok shows"
                                : "Send your friend your address and port " + g.port;
    DrawLines(gr, x + 14, y + 32, w - 28, 2, send + (code.empty() ? "." : ", and this code:"), kWhite, TextSize::Small);
    if (code.empty()) {
        DrawLines(gr, x + 14, y + 72, w - 28, 2, "There is no join code, so anyone who has the address can join.", kDim, TextSize::Small);
    } else {
        Text(gr, x + 24, y + 64, w - 146, code, kWhite, TextSize::Huge);
        DrawToggle(gr, CopyBtn, "Copy", x + w - 106, y + 70, 90, false);
    }
    if (!note.empty()) DrawLines(gr, x + 14, y + 110, w - 28, 2, note, kRed, TextSize::Small); // many wrong codes
    else if (g.tunnel) DrawLines(gr, x + 14, y + 110, w - 28, 2, "Leave ngrok running. Start it with: ngrok tcp " + g.port,
                            kDim, TextSize::Small);
}

void DrawStatus(void* gr, int x, int y, int w, int h, const std::string& text, uint32_t color) {
    Plate(gr, x, y, w, h, kScreen);
    if (color == kRed) game::FillRect(gr, x + 6, y + 8, 4, h - 16, kRed); // not by color alone
    const size_t room = static_cast<size_t>((h - 10) / kLineH);
    const bool fits = Wrap(text, w - 30, room + 1).size() <= room;
    const TextSize size = fits ? TextSize::Medium : TextSize::Small;
    const int step = fits ? kLineH : kSmallLineH;
    const size_t most = static_cast<size_t>((h - 8) / step);
    const int lines = static_cast<int>(Wrap(text, w - 30, most, size).size());
    DrawLines(gr, x + 16, y + (h - lines * step) / 2, w - 30, most, text, color, size);
}

void DrawPicker(void* gr, int x, int y, int w) {
    const int half = (w - 8) / 2, step = 80;    // the art is not made for narrower buttons
    DrawToggle(gr, OneBtn, "One level", x, y, half, !g.rules.inOrder);
    DrawToggle(gr, OrderBtn, "In order", x + half + 8, y, half, g.rules.inOrder); y += kToggleH + 4;
    const auto stepper = [&](int left, int prev, const char* less, int next, const char* more, int n) {
        DrawToggle(gr, prev, less, left, y, step, false);
        Centered(gr, left + step, y + 5, half - 2 * step, std::to_string(n), kWhite);
        DrawToggle(gr, next, more, left + half - step, y, step, false);
    };
    stepper(x, StagePrev, "< Stage", StageNext, "Stage >", g.level.stage + 1);
    stepper(x + half + 8, LevelPrev, "< Level", LevelNext, "Level >", g.level.level + 1); y += kToggleH + 4;
    Deal d;
    d.level = g.level;
    d.rules = g.rules;
    Centered(gr, x, y, w, DealText(d), kValue);
}

// Only what is useful now: how to connect, then whom we wait for, then the match.
void DrawMenu(void* gr, const MatchView& v, const std::string& netError) {
    const bool online = Online(), connected = g.net == NetState::Connected;
    const bool names = connected && !v.theirName.empty();
    const bool waiting = g.net == NetState::Listening;
    const bool pick = CanPickLevel(), tell = !pick && names; // choose the level, or see it
    const int menuH = !online ? 402 : (waiting ? 326 : 262) + (pick ? kPickerH : tell ? kLevelLineH : 0);
    const int top = kMenuMid - menuH / 2;
    DrawDialog(gr, kMenuX, top, kMenuW, menuH, "Multiplayer", kTitle);
    const int x = kMenuX + kPad, w = kMenuW - 2 * kPad;
    const int half = (w - 8) / 2, third = (w - 8) / 3;
    int y = top + 58;

    if (!online) {
        DrawField(gr, Name, "Name", x, y, 78, w - 78); y += 30;
        DrawField(gr, Code, "Code", x, y, 78, w - 78 - 180, 30);
        DrawToggle(gr, NewCodeBtn, "New code", x + w - 176, y + 2, 92, false);
        DrawToggle(gr, CopyBtn, "Copy", x + w - 80, y + 2, 80, false); y += 36;
        // An address with a port leaves the other field to hosting.
        DrawField(gr, Address, "Address", x, y, 78, 212);
        DrawField(gr, Port, AddressColon() != std::string::npos ? "Host port" : "Port", x + 298, y, 84, w - 382); y += 30;
        DrawToggle(gr, TunnelBtn, g.tunnel ? "Host through ngrok: on (always with a code)"
                                           : "Host through ngrok: off (home network or bot)", x, y, w, g.tunnel); y += 31;
    } else if (waiting) {
        DrawWaiting(gr, x, y, w, 142, netError); y += 148;
    } else if (names) {
        DrawPlayers(gr, v, x, y, w, 30);
        Centered(gr, x, y + 38, w, IsResult(g.phase) ? AgreedText(v) : g.phase != Phase::Lobby ? "" : g.isHost ? "Choose a level, then Start"
                                                                        : "Waiting for the host to start", kDim);
        y += 64;
    } else {
        DrawStatus(gr, x, y, w, 58, connected ? "Connected, waiting for the other player" : !netError.empty() ? netError : "Connecting to " + g.address,
                   connected ? kGreen : kWhite);
        y += 64;
    }

    if (CanPickRules()) {
        const bool coop = g.rules.mode == Mode::Coop;
        DrawToggle(gr, VersusBtn, "1v1", x, y, third, !coop);
        DrawToggle(gr, CoopBtn, "Co-op", x + third + 4, y, third, coop);
        DrawToggle(gr, AttacksBtn, g.rules.attacks ? "Attacks on" : "Attacks off", x + 2 * (third + 4), y, third, g.rules.attacks);
    } else {
        const bool ahead = !InMatch(v.phase);   // about the next level, not this one
        const Rules& r = ahead ? v.run.next.rules : v.rules;
        const char* line = !HasBadges(v.phase) && !v.run.planned ? "The host picks the mode and the level"
                         : r.mode == Mode::Coop ? "Co-op: you share the pegs and the balls"
                         : r.attacks ? "1v1: big shots attack!" : "1v1 without attacks";
        Centered(gr, x, y + 6, w, line, kValue, TextSize::Small);
        if (tell && (InMatch(v.phase) || v.run.planned))
            Centered(gr, x, y + 25, w, ahead ? "Next: " + DealText(v.run.next) : "Level " + LevelText(v.run.level), kWhite);
    }
    y += 31;
    if (pick) { DrawPicker(gr, x, y, w); y += kPickerH; }
    if (tell) y += kLevelLineH;

    if (!online) {
        DrawButton(gr, HostBtn, "Host", x, y, half);
        DrawButton(gr, JoinBtn, "Join", x + half + 8, y, half); y += kButtonH + 4;
        int left = top + menuH - 48 - y;
        if (Enabled(LeaveBtn)) { // the connection is gone, but its match is still open
            left -= kButtonH + 4;
            DrawButton(gr, LeaveBtn, HasBadges(v.phase) ? "Leave the match" : "OK", x + (w - half) / 2, y + left + 4, half);
        } else if (Enabled(DuelBtn)) { // our button took its place on the main menu
            left -= kToggleH + 4;
            DrawToggle(gr, DuelBtn, "Peggle's own Duel", x + (w - 240) / 2, y + left + 4, 240, false);
        }
        std::string status = "To host: choose Host, then send your friend what it shows. To join: fill in the code and address you were sent, then choose Join.";
        const bool ended = v.phase == Phase::Disconnected && !v.endText.empty();
        if (ended) status = v.endText;
        else if (g.net != NetState::Idle)
            status = !netError.empty() ? netError : g.net == NetState::Failed ? "Connection failed" : "Connection closed";
        DrawStatus(gr, x, y, w, left, status, g.net == NetState::Idle && !ended ? kDim : v.end == End::Left && ended ? kWhite : kRed);
    } else if (connected) {
        DrawButton(gr, StartBtn, "Start", x, y, third);
        DrawButton(gr, RematchBtn, IsResult(v.phase) ? NextLabel(v) : "Rematch", x + third + 4, y, third);
        DrawButton(gr, LeaveBtn, "Leave", x + 2 * (third + 4), y, third);
    } else {
        DrawButton(gr, LeaveBtn, "Cancel", x + (w - half) / 2, y, half);
    }
    Centered(gr, x, top + menuH - 44, w, "Version " + std::to_string(kProtocolVersion) + "   Tab: next   Enter: select   F8: close", kDim, TextSize::Small);
    if (g.asking) DrawAsk(gr);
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
    if (first) Notice("Press F8 for multiplayer");
}

void Shutdown() {
    const HWND h = g.hwnd;
    g = State{};
    if (h) Unhook(h);
}

// Can be called before the game's fonts are loaded, so measure only when drawing.
void Notice(const std::string& text) {
    std::string t;
    for (unsigned char c : text.substr(0, 128)) t += (c >= 32 && c < 127) ? static_cast<char>(c) : '?';
    if (t.empty()) return;
    g.notices.erase(std::remove_if(g.notices.begin(), g.notices.end(),
                                   [&t](const TimedNotice& n) { return n.text == t; }),
                    g.notices.end());
    if (g.notices.size() >= kMaxNotices) g.notices.erase(g.notices.begin());
    g.notices.push_back({t, 0});
}

void Draw(void* graphics, const MatchView& v, NetState net, const std::string& netError) {
    FollowWindow();

    const ULONGLONG now = GetTickCount64();
    const bool newPhase = v.phase != g.phase;
    if (newPhase) { g.phaseSince = now; g.resultSince = 0; }
    g.phase = v.phase;
    g.isHost = v.isHost;
    g.coop = IsCoop(v);
    g.agreed = v.run.iAgreed;
    const Deal& next = v.run.next;  // the match moved on, or a partner chose: begin there next time
    if (next.id && !g.cmd.pick && (next.id != g.next.id || next.level.stage != g.next.level.stage || next.level.level != g.next.level.level)) {
        g.next = next;
        g.level = next.level;
        g.rules = next.rules;
    }
    const bool nowHosting = net == NetState::Listening && g.net != net;
    g.net = net;
    if (newPhase && InMatch(v.phase)) OpenMenu(false);
    if (game::TakeMenuClick() && !g.open) { // "Multiplayer" on Peggle's main menu
        OpenMenu(true);
        g.quietUntil = now + kOpenMs;
    }
    if (!InMatch(v.phase)) g.asking = false;
    if (newPhase && Enabled(StartBtn)) g.focus = StartBtn;
    if (newPhase && Enabled(RematchBtn)) g.focus = RematchBtn;
    if (nowHosting && Enabled(CopyBtn)) g.focus = CopyBtn;
    FixFocus();

    if (newPhase && v.phase == Phase::Playing && !g.coop && !g.toldAboutF9) {
        g.toldAboutF9 = true;
        Notice("F9: opponent's small board");
    }

    for (Rect& r : g.rects) r = Rect();
    g.panel = Rect();
    int mini = 0;
    if (HasBadges(v.phase)) {
        DrawBadges(graphics, v);
        mini = MiniX(v);
        if (mini) DrawMini(graphics, mini, v.theirs.pegs, TheirColor(v));
    }
    DrawNotices(graphics, v, mini == kMiniLeft);
    if (g.open) {
        DrawMenu(graphics, v, netError);
    } else if (v.phase == Phase::Won && game::FeverShowing() && now - g.phaseSince < kMaxFeverMs) {
        // Let the player enjoy Extreme Fever first; a notice already told the result.
    } else {
        DrawResult(graphics, v);
        if (g.panel.w && !g.resultSince) g.resultSince = now;
    }
}

// Called once per tick, outside drawing.
Commands TakeCommands() {
    if (std::exchange(g.click, false)) game::PlayClick();
    if (std::exchange(g.duel, false)) game::OpenDuel();
    Commands c = g.cmd;
    c.name = g.name.empty() ? "Player" : g.name;
    c.address = g.address;
    c.code = FormatJoinCode(g.code);
    c.localOnly = g.tunnel;
    c.level.stage = g.level.stage;
    c.level.level = g.level.level;
    c.rules = g.rules;
    c.rules.balls = g.rules.mode == Mode::Coop ? kCoopBalls : Rules().balls;
    const int port = c.join ? JoinPort() : PortValue(g.port);
    if (AddressColon() != std::string::npos) c.address.resize(AddressColon());
    c.port = port ? static_cast<uint16_t>(port) : kDefaultPort;
    g.cmd = Commands{};
    return c;
}

void SetCode(const std::string& code) {
    if (code.empty()) { Notice("Could not make a code. Try again."); return; }
    g.code.clear();
    TypeInto(Code, code);
}

void SetLevel(const LevelRef& level, bool inOrder) {
    g.level = level;
    g.rules.inOrder = inOrder;
}

} // namespace ui
} // namespace pvp
