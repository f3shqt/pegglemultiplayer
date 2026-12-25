// On-screen menu, opponent panel, notices and result banner.
//
// Input comes from subclassing the game's window; output goes only through
// game::FillRect / game::DrawText. Coordinates are Peggle's logical 800x600.
// DrawText's (x, y) is taken to be the top-left corner of the text.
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

namespace pvp {
namespace ui {
namespace {

// ---------------------------------------------------------------- layout
constexpr int kScreenW = 800, kScreenH = 600;

constexpr int kTextH = 16;

// Opponent panel: top-right corner, away from the gun (top centre) and bucket.
constexpr int kPanelX = 636, kPanelY = 8, kPanelW = 156, kPanelH = 194;
constexpr int kPanelPad = 6, kPanelLine = 18;
constexpr int kMiniW = kPanelW - 2 * kPanelPad, kMiniH = kMiniW * kScreenH / kScreenW;
constexpr int kMiniPeg = 4;

constexpr int kMenuW = 400, kMenuH = 306;
constexpr int kMenuX = (kScreenW - kMenuW) / 2, kMenuY = (kScreenH - kMenuH) / 2;
constexpr int kFieldX = kMenuX + 96, kFieldW = kMenuW - 96 - 16;
constexpr int kRowH = 24, kRowGap = 8;

constexpr int kBannerW = 380, kBannerH = 104;
constexpr int kBannerX = (kScreenW - kBannerW) / 2, kBannerY = 236;

constexpr int kNoticeBottom = 572, kNoticeH = 24, kNoticeGap = 4;
constexpr int kNoticeW = 600;
constexpr size_t kMaxNotices = 4;
constexpr ULONGLONG kNoticeMs = 4000;

constexpr size_t kMaxName = 24, kMaxAddress = 64, kMaxPort = 5;

constexpr uint32_t kBack = 0xE0101830, kPanelBack = 0xB0101830, kEdge = 0xFF6C8CD0;
constexpr uint32_t kFieldBack = 0xFF060A18, kFocus = 0xFFFFD040, kButton = 0xFF2C4684;
constexpr uint32_t kButtonOff = 0xFF1C2438, kWhite = 0xFFFFFFFF, kDim = 0xFF9AA6C0;
constexpr uint32_t kOff = 0xFF5C6680, kRed = 0xFFFF6A5A, kGreen = 0xFF60E070;
constexpr uint32_t kOrange = 0xFFFF8A1C, kBlue = 0xFF3C8CFF, kPurple = 0xFFD050F0;
constexpr uint32_t kMiniBack = 0xFF060A18;

// ---------------------------------------------------------------- state
enum Item { Name, Address, Port, HostBtn, JoinBtn, StartBtn, RematchBtn, LeaveBtn, ItemCount };

struct TimedNotice { std::string text; ULONGLONG until; };
struct Hooked { HWND hwnd; WNDPROC next; };

struct State {
    bool active = false;
    bool open = false;
    int focus = Address;
    std::string name = "Player", address, port = std::to_string(kDefaultPort);
    Commands cmd;
    std::vector<TimedNotice> notices;

    // Last values given to Draw, used to decide which buttons work.
    Phase phase = Phase::Offline;
    bool isHost = false;
    NetState net = NetState::Idle;

    // Keys whose press we swallowed: swallow the matching repeat/release too.
    std::bitset<256> held;
    bool eatChar = false;

    HWND hwnd = nullptr;
    std::string windowClass; // to find the new window if the game recreates it
};
State g;
std::vector<Hooked> g_hooks; // outlives Shutdown if someone subclassed after us

// ---------------------------------------------------------------- text
// The game picks the font and offers no measuring here, so estimate widths a
// little generously, based on a bold 14-pixel sans-serif.
int CharW(char c) {
    if (std::strchr("MW@%mw", c)) return 16;
    if (std::strchr("ijl.,:;'!|()[] frt-/", c)) return 7;
    return c >= 'A' && c <= 'Z' ? 12 : 10;
}

int TextW(const std::string& s) {
    int w = 0;
    for (char c : s) w += CharW(c);
    return w;
}

// Makes text printable and cuts it to maxW pixels.
std::string Clean(const std::string& s, int maxW) {
    std::string out;
    for (unsigned char c : s) {
        if (out.size() >= 256) break;
        out += (c >= 32 && c < 127) ? static_cast<char>(c) : '?';
    }
    if (TextW(out) <= maxW) return out;
    while (!out.empty() && TextW(out) + TextW("..") > maxW) out.pop_back();
    return out + "..";
}

void Text(void* gr, int x, int y, int maxW, const std::string& s, uint32_t color) {
    const std::string t = Clean(s, maxW);
    if (!t.empty()) game::DrawText(gr, x, y, t, color);
}

void Centered(void* gr, int x, int y, int w, const std::string& s, uint32_t color) {
    const std::string t = Clean(s, w);
    if (!t.empty()) game::DrawText(gr, x + (w - TextW(t)) / 2, y, t, color);
}

void Box(void* gr, int x, int y, int w, int h, uint32_t fill, uint32_t edge) {
    game::FillRect(gr, x, y, w, h, fill);
    game::FillRect(gr, x, y, w, 1, edge);
    game::FillRect(gr, x, y + h - 1, w, 1, edge);
    game::FillRect(gr, x, y + 1, 1, h - 2, edge);
    game::FillRect(gr, x + w - 1, y + 1, 1, h - 2, edge);
}

// ---------------------------------------------------------------- menu logic
bool Online() {
    return g.net == NetState::Listening || g.net == NetState::Connecting ||
           g.net == NetState::Connected;
}

bool IsResult(Phase p) { return p == Phase::Won || p == Phase::Lost || p == Phase::Draw; }

bool Enabled(int item) {
    switch (item) {
    case HostBtn: case JoinBtn: return !Online();
    case StartBtn:   return g.isHost && g.net == NetState::Connected && g.phase == Phase::Lobby;
    case RematchBtn: return g.net == NetState::Connected && IsResult(g.phase);
    case LeaveBtn:   return Online();
    default:         return true;
    }
}

void MoveFocus(int step) {
    do g.focus = (g.focus + step + ItemCount) % ItemCount; while (!Enabled(g.focus));
}

int PortValue() {
    const int p = g.port.empty() ? 0 : std::atoi(g.port.c_str());
    return p >= 1 && p <= 65535 ? p : 0;
}

void Activate() {
    if (g.focus <= Port) { MoveFocus(1); return; }
    if (!Enabled(g.focus)) return;
    switch (g.focus) {
    case HostBtn: case JoinBtn:
        if (!PortValue()) { Notice("Port must be 1 to 65535"); g.focus = Port; return; }
        if (g.focus == JoinBtn && g.address.empty()) {
            Notice("Enter the host's address first"); g.focus = Address; return;
        }
        // One connection request at a time; the last press wins.
        g.cmd.host = g.focus == HostBtn;
        g.cmd.join = g.focus == JoinBtn;
        g.cmd.leave = false;
        break;
    case StartBtn:   g.cmd.start = true; g.open = false; break;
    case RematchBtn: g.cmd.rematch = true; g.open = false; break;
    case LeaveBtn:   g.cmd = Commands{}; g.cmd.leave = true; break;
    }
}

bool Allowed(int item, char c) {
    const bool digit = c >= '0' && c <= '9';
    if (item == Name) return c >= 32 && c < 127;
    if (item == Port) return digit;
    return digit || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           c == '.' || c == '-' || c == '_' || c == ':';
}

std::string* Field(int item) {
    return item == Name ? &g.name : item == Address ? &g.address : item == Port ? &g.port : nullptr;
}

void TypeInto(int item, const std::string& text) {
    std::string* f = Field(item);
    if (!f) return;
    const size_t limit = item == Name ? kMaxName : item == Address ? kMaxAddress : kMaxPort;
    for (char c : text)
        if (f->size() < limit && Allowed(item, c)) *f += c;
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
#ifndef PVP_UI_READ_CLIPBOARD // the test replaces this to leave the real clipboard alone
#define PVP_UI_READ_CLIPBOARD ReadClipboard
#endif

void Paste() {
    std::string s;
    if (!Field(g.focus) || !PVP_UI_READ_CLIPBOARD(s)) return;
    if (g.focus == Address) {
        // A pasted address replaces the old one; "host:port" fills both fields.
        const size_t first = s.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return;
        s = s.substr(first, s.find_first_of(" \t\r\n", first) - first);
        const size_t colon = s.find(':');
        if (colon != std::string::npos && colon == s.rfind(':')) {
            const std::string port = s.substr(colon + 1);
            if (!port.empty()) { g.port.clear(); TypeInto(Port, port); }
            s.resize(colon);
        }
        g.address.clear();
    }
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
    case VK_ESCAPE: g.open = false; break;
    case VK_RETURN: if (!repeat) Activate(); break;
    case VK_BACK: if (std::string* f = Field(g.focus)) { if (!f->empty()) f->pop_back(); } break;
    case VK_DELETE: if (std::string* f = Field(g.focus)) f->clear(); break;
    }
}

// Returns true when the game must not see the message.
bool OnInput(UINT msg, WPARAM w, LPARAM l) {
    const size_t vk = static_cast<size_t>(w & 0xFF);
    const bool repeat = (l & (1L << 30)) != 0;
    switch (msg) {
    case WM_KEYDOWN:
        if (w == VK_F8) {
            if (!repeat) {
                g.open = !g.open;
                if (g.open && !Enabled(g.focus)) g.focus = Name;
            }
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

LRESULT CALLBACK HookProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    WNDPROC next = nullptr;
    for (const Hooked& k : g_hooks) if (k.hwnd == h) next = k.next;

    if (g.active && h == g.hwnd && OnInput(msg, w, l)) return 0;

    if (msg == WM_NCDESTROY) {
        if (GetProc(h) == reinterpret_cast<LONG_PTR>(HookProc) && next)
            SetProc(h, reinterpret_cast<LONG_PTR>(next));
        g_hooks.erase(std::remove_if(g_hooks.begin(), g_hooks.end(),
                                     [h](const Hooked& k) { return k.hwnd == h; }), g_hooks.end());
        if (h == g.hwnd) { g.hwnd = nullptr; g.held.reset(); g.eatChar = false; }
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

// ---------------------------------------------------------------- drawing
uint32_t PegColor(PegType t) {
    switch (t) {
    case PegType::Orange: return kOrange;
    case PegType::Purple: return kPurple;
    case PegType::Green:  return kGreen;
    default:              return kBlue;
    }
}

void DrawPanel(void* gr, const MatchView& v) {
    Box(gr, kPanelX, kPanelY, kPanelW, kPanelH, kPanelBack, kEdge);
    const int x = kPanelX + kPanelPad;
    int y = kPanelY + kPanelPad;
    Text(gr, x, y, kMiniW, v.theirName.empty() ? "Opponent" : v.theirName, kWhite);
    y += kPanelLine;
    Text(gr, x, y, kMiniW, "Orange " + std::to_string(v.theirs.orangeLeft), kOrange);
    y += kPanelLine;
    Text(gr, x, y, kMiniW, "Balls " + std::to_string(v.theirs.ballsLeft), kWhite);
    y += kPanelLine;

    game::FillRect(gr, x, y, kMiniW, kMiniH, kMiniBack);
    for (const Peg& p : v.theirs.pegs) {
        // Written so that NaN fails too: these numbers come from the other PC.
        if (p.cleared || !(p.x >= 0 && p.x <= kScreenW && p.y >= 0 && p.y <= kScreenH)) continue;
        const int px = x + static_cast<int>(p.x * (kMiniW - kMiniPeg) / kScreenW);
        const int py = y + static_cast<int>(p.y * (kMiniH - kMiniPeg) / kScreenH);
        game::FillRect(gr, px, py, kMiniPeg, kMiniPeg, PegColor(p.type));
    }
    y += kMiniH + 4;
    if (v.incoming > 0)
        Text(gr, x, y, kMiniW, "Incoming +" + std::to_string(v.incoming), kRed);
}

void DrawBanner(void* gr, const MatchView& v) {
    const char* title;
    uint32_t color;
    switch (v.phase) {
    case Phase::Won:          title = "YOU WIN!"; color = kGreen; break;
    case Phase::Lost:         title = "YOU LOSE"; color = kRed; break;
    case Phase::Draw:         title = "DRAW"; color = kFocus; break;
    case Phase::Disconnected: title = "OPPONENT DISCONNECTED"; color = kRed; break;
    default: return;
    }
    Box(gr, kBannerX, kBannerY, kBannerW, kBannerH, kBack, color);
    game::FillRect(gr, kBannerX + 1, kBannerY + 1, kBannerW - 2, 4, color);
    const int w = kBannerW - 20, x = kBannerX + 10;
    Centered(gr, x, kBannerY + 18, w, title, color);
    if (v.phase == Phase::Disconnected) {
        Centered(gr, x, kBannerY + 62, w, "Press F8 for the 1v1 menu", kDim);
        return;
    }
    Centered(gr, x, kBannerY + 44, w,
             "Orange left: you " + std::to_string(v.mine.orangeLeft) + ", them " +
                 std::to_string(v.theirs.orangeLeft), kWhite);
    Centered(gr, x, kBannerY + 74, w, "Press F8 and choose Rematch", kDim);
}

void DrawNotices(void* gr) {
    const ULONGLONG now = GetTickCount64();
    g.notices.erase(std::remove_if(g.notices.begin(), g.notices.end(),
                                   [now](const TimedNotice& n) { return now >= n.until; }),
                    g.notices.end());
    int y = kNoticeBottom - static_cast<int>(g.notices.size()) * (kNoticeH + kNoticeGap);
    for (const TimedNotice& n : g.notices) {
        const int w = TextW(n.text) + 24, x = (kScreenW - w) / 2;
        game::FillRect(gr, x, y, w, kNoticeH, kBack);
        Centered(gr, x, y + (kNoticeH - kTextH) / 2, w, n.text, kWhite);
        y += kNoticeH + kNoticeGap;
    }
}

void DrawField(void* gr, int item, const char* label, int y) {
    const bool focus = g.focus == item;
    Text(gr, kMenuX + 16, y + 4, 80, label, focus ? kFocus : kDim);
    Box(gr, kFieldX, y, kFieldW, kRowH, kFieldBack, focus ? kFocus : kOff);
    // Show the end of long text, because that is where typing happens.
    std::string s = *Field(item);
    while (TextW(s) + TextW("_") > kFieldW - 16) s.erase(0, 1);
    if (focus && GetTickCount64() / 500 % 2 == 0) s += '_';
    Text(gr, kFieldX + 8, y + 4, kFieldW - 16, s, kWhite);
}

void DrawButton(void* gr, int item, const char* label, int x, int y, int w) {
    const bool on = Enabled(item), focus = on && g.focus == item;
    Box(gr, x, y, w, kRowH, on ? kButton : kButtonOff, focus ? kFocus : on ? kEdge : kOff);
    Centered(gr, x, y + 4, w, label, focus ? kFocus : on ? kWhite : kOff);
}

void DrawMenu(void* gr, const MatchView& v, const std::string& netError) {
    Box(gr, kMenuX, kMenuY, kMenuW, kMenuH, kBack, kEdge);
    const int x = kMenuX + 16, w = kMenuW - 32, step = kRowH + kRowGap;
    int y = kMenuY + 12;
    Centered(gr, x, y, w, "PEGGLE 1v1", kFocus);
    y += 28;
    DrawField(gr, Name, "Name", y); y += step;
    DrawField(gr, Address, "Address", y); y += step;
    DrawField(gr, Port, "Port", y); y += step + 6;

    const int half = (w - 8) / 2, third = (w - 16) / 3;
    DrawButton(gr, HostBtn, "Host", x, y, half);
    DrawButton(gr, JoinBtn, "Join", x + half + 8, y, half);
    y += step;
    DrawButton(gr, StartBtn, "Start", x, y, third);
    DrawButton(gr, RematchBtn, "Rematch", x + third + 8, y, third);
    DrawButton(gr, LeaveBtn, "Leave", x + 2 * (third + 8), y, third);
    y += step + 4;

    std::string status;
    uint32_t color = kWhite;
    const std::string them = v.theirName.empty() ? "opponent" : v.theirName;
    switch (g.net) {
    case NetState::Idle:       status = "Not connected"; color = kDim; break;
    case NetState::Listening:  status = "Waiting for a player on port " + g.port; break;
    case NetState::Connecting: status = "Connecting to " + g.address; break;
    case NetState::Connected:
        status = "Connected to " + them;
        color = kGreen;
        break;
    case NetState::Failed:     status = netError.empty() ? "Connection failed" : netError; color = kRed; break;
    case NetState::Closed:     status = netError.empty() ? "Connection closed" : netError; color = kRed; break;
    }
    // Errors can be long, so allow a second line.
    size_t cut = status.size();
    while (cut > 0 && TextW(status.substr(0, cut)) > w) {
        const size_t space = status.rfind(' ', cut - 1);
        cut = space != std::string::npos && space > 0 ? space : cut - 1;
    }
    Text(gr, x, y, w, status.substr(0, cut), color);
    std::string second;
    if (cut < status.size()) second = status.substr(cut + (status[cut] == ' ' ? 1 : 0));
    else if (g.net == NetState::Connected && g.phase == Phase::Lobby)
        second = g.isHost ? "Open a level, then choose Start" : "Waiting for the host to start";
    Text(gr, x, y + 18, w, second, cut < status.size() ? color : kDim);
    Text(gr, x, kMenuY + kMenuH - 24, w, "Tab: next   Enter: select   F8: close", kDim);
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
    g.held.reset();
    g.eatChar = false;
    g.active = true;
    Hook(h);
    if (first) Notice("Press F8 for the 1v1 menu");
}

void Shutdown() {
    const HWND h = g.hwnd;
    g = State{};
    if (h) Unhook(h);
}

void Notice(const std::string& text) {
    const std::string t = Clean(text, kNoticeW);
    if (t.empty()) return;
    g.notices.erase(std::remove_if(g.notices.begin(), g.notices.end(),
                                   [&t](const TimedNotice& n) { return n.text == t; }),
                    g.notices.end());
    if (g.notices.size() >= kMaxNotices) g.notices.erase(g.notices.begin());
    g.notices.push_back({t, GetTickCount64() + kNoticeMs});
}

void Draw(void* graphics, const MatchView& v, NetState net, const std::string& netError) {
    FollowWindow();

    const bool newPhase = v.phase != g.phase;
    g.phase = v.phase;
    g.isHost = v.isHost;
    g.net = net;
    if (newPhase && (v.phase == Phase::Loading || v.phase == Phase::Playing)) g.open = false;
    if (newPhase && Enabled(StartBtn)) g.focus = StartBtn;
    if (newPhase && Enabled(RematchBtn)) g.focus = RematchBtn;
    if (!Enabled(g.focus)) g.focus = Name;

    if (v.phase == Phase::Loading || v.phase == Phase::Playing || IsResult(v.phase))
        DrawPanel(graphics, v);
    DrawNotices(graphics);
    if (g.open) DrawMenu(graphics, v, netError);
    else DrawBanner(graphics, v);
}

Commands TakeCommands() {
    Commands c = g.cmd;
    c.name = g.name.empty() ? "Player" : g.name;
    c.address = g.address;
    const int port = PortValue();
    c.port = port ? static_cast<uint16_t>(port) : kDefaultPort;
    g.cmd = Commands{};
    return c;
}

} // namespace ui
} // namespace pvp
