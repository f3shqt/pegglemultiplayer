// Tests duel_ui.cpp against a hidden window and a recording renderer.
// Usage: test_duel_ui [output folder] [unused] [font widths]
// The folder gets a BMP of the plain look and a list of drawing calls for each picture, so
// that a local tool can redraw it with the player's own copy of the game.
#define NOMINMAX
#include <windows.h>
#undef DrawText
#include <string>
static std::string g_clip; // stands in for the real clipboard, which the test never touches
static bool FakeClipboard(std::string& out) { out = g_clip; return !out.empty(); }
static bool FakeCopy(const std::string& s) { g_clip = s; return true; }
#define PVP_UI_READ_CLIPBOARD FakeClipboard
#define PVP_UI_WRITE_CLIPBOARD FakeCopy
static bool g_modifiers[256] = {};  // simulated key state belongs to the test alone
// Keep the cursor visible for both renders of a shot. Start well past the
// opening delays so Quiet() and the tests that age notices still work.
static ULONGLONG g_uiMs = 60000;
#define GetKeyState(vk) (g_modifiers[vk] ? -1 : 0)
#define GetTickCount64() g_uiMs
#include "../src/duel_ui.cpp"
static uint32_t g_active = 0;           // effects of Chaos Mode, and its wheel
static bool g_wheel = false;
namespace pvp { namespace chaos { uint32_t Active() { return g_active; } namespace wheel { bool Showing() { return g_wheel; } } } }
#undef GetTickCount64
#undef GetKeyState

#include <cstdio>
namespace duel = pvp::duel;
using pvp::LobbyGame;
using pvp::LobbyList;
namespace game = pvp::game;
namespace ui = pvp::duel::ui;
using duel::GoAgain;
using duel::Balls;
using duel::Seconds;
using duel::RandomLevel;
using duel::HeadStart;
using duel::RuleCount;
using duel::NormalRules;
using duel::Option;
using duel::kRules;
using duel::End;
using duel::Phase;
using duel::Setup;
using duel::View;
using pvp::LevelRef;
using pvp::NetState;
using pvp::kPlayer1Color;
using pvp::kPlayer2Color;
using pvp::kStageLevels;
using pvp::kStages;

enum Kind { Fill, Label, Picture };
struct Call { Kind kind; bool text; int x, y, w, h; std::string s; uint32_t color; int what, row; };
static std::vector<Call> g_calls;
static bool g_haveArt = false;      // does the game have its pictures loaded?
static bool g_mouseKnown = true, g_fever = false, g_mainMenu = false;
static int g_clicks;
static int g_offsetX, g_scale = 1;  // where the window shows the game
static int g_widths[15][128];
static bool g_real = false;         // are those of the game's own fonts?
static HDC g_dc;
static uint32_t* g_px;
static int g_passed, g_failed;
#define CHECK(c) ((c) ? (void)++g_passed : (void)(++g_failed, printf("FAIL line %d: %s\n", __LINE__, #c)))

static void Blend(int x, int y, int w, int h, uint32_t c) {
    GdiFlush();
    const uint32_t a = c >> 24;
    for (int j = std::max(y, 0); j < std::min(y + h, 600); ++j)
        for (int i = std::max(x, 0); i < std::min(x + w, 800); ++i) {
            uint32_t& d = g_px[j * 800 + i];
            uint32_t r = 0;
            for (int s = 0; s < 24; s += 8)
                r |= ((((c >> s) & 255) * a + ((d >> s) & 255) * (255 - a)) / 255) << s;
            d = r;
        }
}

namespace pvp { namespace game {
void FillRect(void*, int x, int y, int w, int h, uint32_t c) {
    g_calls.push_back({Fill, false, x, y, w, h, "", c, 0, 0});
    Blend(x, y, w, h, c);
}
int TextWidth(const std::string& s, TextSize size) {
    int w = 0;
    for (char c : s) w += g_widths[(int)size][c & 127];
    return w;
}
void DrawText(void*, int x, int y, const std::string& s, uint32_t c, TextSize size) {
    static const int high[] = {14, 17, 20, 24, 32, 32, 20, 20, 20, 20, 20, 20, 20, 20, 20};
    g_calls.push_back({Label, true, x, y, std::max(1, TextWidth(s, size)), high[(int)size], s, c, (int)size, 0});
    SetTextColor(g_dc, RGB((c >> 16) & 255, (c >> 8) & 255, c & 255));
    TextOutA(g_dc, x, y, s.c_str(), (int)s.size());
}
bool DrawArt(void*, Art art, int row, int x, int y, int w, int h, uint32_t tint) {
    static const int least[7][2] = {{164, 166}, {40, 40}, {22, 22}, {114, 34}, {80, 27}, {1, 1}, {1, 1}};
    static const int rows[7] = {1, 1, 1, 3, 3, 8, 1};
    CHECK(row >= 0 && row < rows[(int)art]);
    CHECK(w >= least[(int)art][0] && h >= least[(int)art][1]); // else it would never be drawn
    CHECK(art != Art::Button || h == 34);
    CHECK(art != Art::Toggle || h == 27);
    if (!g_haveArt) return false;
    g_calls.push_back({Picture, false, x, y, w, h, "", tint, (int)art, row});
    return true;
}
void PlayClick() { ++g_clicks; }
bool MouseToScreen(int cx, int cy, int& x, int& y) {
    if (g_mouseKnown) { x = (cx - g_offsetX) / g_scale; y = cy / g_scale; }
    return g_mouseKnown;
}
bool FeverShowing() { return g_fever; }
std::string LevelName(int stage, int level) { // one long, one missing
    return stage == 5 ? "" : stage == 1 ? "Infuriatingly Lengthy Level" : level == 0 ? "Peggleland" : "Slip and Slide";
}
bool CanOpenDuel() { return g_mainMenu; }
bool MainMenuFree() { return g_mainMenu; }
}}

static bool Shows(const std::string& s) {      // also over the end of a line: where it breaks depends on the font
    std::string all;
    for (const Call& c : g_calls) if (c.text) { if (c.s.find(s) != std::string::npos) return true; all += c.s + " "; }
    return all.find(s) != std::string::npos;
}
// All text in one color, joined: for messages that take several lines.
static std::string Said(uint32_t color) {
    std::string s;
    for (const Call& c : g_calls) if (c.text && c.color == color) s += (s.empty() ? "" : " ") + c.s;
    return s;
}
static uint32_t ColorOf(const std::string& s) {
    for (const Call& c : g_calls) if (c.text && c.s == s) return c.color;
    return 0;
}

static int g_seen[0x10000];
static LRESULT CALLBACK GameProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m < 0x10000) ++g_seen[m];
    return DefWindowProcA(h, m, w, l);
}
static WNDPROC g_laterNext;
static LRESULT CALLBACK LaterProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    return CallWindowProcA(g_laterNext, h, m, w, l);
}
static HWND NewWindow() {
    return CreateWindowA("DuelUiTest", "t", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, nullptr, nullptr,
                         GetModuleHandleA(nullptr), nullptr);
}

static HWND g_wnd;
static bool Down(WPARAM k, bool repeat = false) { // true if the game saw it
    const int n = g_seen[WM_KEYDOWN];
    SendMessageA(g_wnd, WM_KEYDOWN, k, repeat ? 0x40000001 : 1);
    return g_seen[WM_KEYDOWN] != n;
}
static bool Up(WPARAM k) {
    const int n = g_seen[WM_KEYUP];
    SendMessageA(g_wnd, WM_KEYUP, k, 0xC0000001);
    return g_seen[WM_KEYUP] != n;
}
static bool Chr(WPARAM c) {
    const int n = g_seen[WM_CHAR];
    SendMessageA(g_wnd, WM_CHAR, c, 1);
    return g_seen[WM_CHAR] != n;
}
static bool Press(WPARAM k) { const bool a = Down(k), b = Up(k); return a || b; }
static void Type(const char* s) {
    for (; *s; ++s) { const WPARAM vk = VkKeyScanA(*s) & 0xFF; Down(vk); Chr((BYTE)*s); Up(vk); }
}
// Mouse messages at a place in the 800x600 picture. True if the game saw them.
static bool Mouse(UINT m, int x, int y, WPARAM w = 0) {
    const int n = g_seen[m];
    SendMessageA(g_wnd, m, w, MAKELPARAM(x * g_scale + g_offsetX, y * g_scale));
    return g_seen[m] != n;
}
static bool Click(int x, int y) {
    const bool a = Mouse(WM_LBUTTONDOWN, x, y, MK_LBUTTON), b = Mouse(WM_LBUTTONUP, x, y);
    return a || b;
}
static POINT Middle(int item) {
    const ui::Rect& r = ui::g.rects[item];
    CHECK(r.w > 0);
    return {r.x + r.w / 2, r.y + r.h / 2};
}
static bool Click(int item) { const POINT p = Middle(item); return Click(p.x, p.y); }
static void Focus(int item) { for (int i = 0; i < 30 && ui::g.focus != item; ++i) Press(VK_DOWN); }

static void Render(const View& v, NetState n, const std::string& e = "") {
    g_calls.clear();
    for (int y = 0; y < 600; ++y) for (int x = 0; x < 800; ++x)
        g_px[y * 800 + x] = 0x305070 + ((uint32_t)(y / 8) << 8) + (uint32_t)(x / 16);
    ui::Draw(nullptr, v, n, e);
    // Everything stays on the screen, texts on the panel and apart from each other.
    const ui::Rect p = ui::g.panel;
    if (p.w) {
        CHECK(p.x >= 0 && p.y >= 0 && p.x + p.w <= 800 && p.y + p.h <= 600);
        CHECK(std::abs(2 * p.x + p.w - 800) <= 1 && std::abs(2 * p.y + p.h - 600) <= 1);
    }
    for (const Call& c : g_calls) {
        const bool in = c.x >= 0 && c.y >= 0 && c.w > 0 && c.h > 0 && c.x + c.w <= 800 && c.y + c.h <= 600;
        CHECK(in);
        if (!in) printf("  off the screen: '%s' %d,%d %dx%d\n", c.s.c_str(), c.x, c.y, c.w, c.h);
    }
    if (!ui::g.notices.empty()) return; // these may cover the menu for a moment
    for (size_t i = 0; i < g_calls.size(); ++i) {
        const Call& a = g_calls[i];
        if (!a.text) continue;
        const bool on = !p.w || a.y + a.h <= 52 || // whose turn it is, in the corner
                        (a.x >= p.x + 20 && a.x + a.w <= p.x + p.w - 20 && a.y >= p.y + 9 && a.y + a.h <= p.y + p.h - 20);
        CHECK(on);
        const bool cut = a.s.size() > 2 && a.s.find("..") != std::string::npos && a.s.find("...") == std::string::npos;
        const bool words = a.s.find("WW") != std::string::npos || a.s.find("ww") != std::string::npos || a.s.find("Maxi") != std::string::npos;
        CHECK(!g_real || !cut || words); // with the game's letters only names are ever cut
        if (g_real && cut && !words) printf("  cut: '%s'\n", a.s.c_str());
        if (!on) printf("  off the panel: '%s'\n", a.s.c_str());
        for (size_t j = i + 1; j < g_calls.size(); ++j) {
            const Call& b = g_calls[j];
            // Lines of small text are 15 apart, and the letters leave some room above and below.
            const bool over = b.text && a.x < b.x + b.w && b.x < a.x + a.w && a.y + 3 < b.y + b.h && b.y + 3 < a.y + a.h;
            CHECK(!over);
            if (over) printf("  overlap: '%s' and '%s'\n", a.s.c_str(), b.s.c_str());
        }
    }
    // Every enabled item can be seen, inside the panel, and none lies on another.
    for (int i = 0; i < ui::ItemCount; ++i) {
        const ui::Rect& r = ui::g.rects[i];
        CHECK(!ui::Enabled(i) || r.w > 0 || (!ui::g.open && !p.w));
        if (!r.w) continue;
        CHECK(r.x >= p.x + 9 && r.y >= p.y + 50 && r.x + r.w <= p.x + p.w - 9 && r.y + r.h <= p.y + p.h - 9);
        for (int k = i + 1; k < ui::ItemCount; ++k) {
            const ui::Rect& q = ui::g.rects[k];
            CHECK(!q.w || r.x + r.w <= q.x || q.x + q.w <= r.x || r.y + r.h <= q.y || q.y + q.h <= r.y);
        }
    }
}
// Is the item drawn exactly where a click finds it? Needs the game's pictures.
static void CheckHitAreas() {
    for (int i = 0; i < ui::ItemCount; ++i) {
        const ui::Rect& r = ui::g.rects[i];
        if (!r.w) continue;
        int found = 0;
        if (ui::IsField(i)) { // rounded outline and fill, both exactly inside the click area
            for (int inset : {0, 1}) {
                int plates = 0;
                for (const Call& c : g_calls) plates += c.kind == Picture && c.what == (int)game::Art::Plate &&
                    c.x == r.x + inset && c.y == r.y + inset && c.w == r.w - 2 * inset && c.h == r.h - 2 * inset;
                CHECK(plates == 1);
            }
            CHECK(ui::ItemAt(r.x, r.y) == i && ui::ItemAt(r.x + r.w - 1, r.y + r.h - 1) == i);
            CHECK(ui::ItemAt(r.x - 1, r.y) != i && ui::ItemAt(r.x + r.w, r.y) != i);
            continue;
        }
        if (i >= ui::ListRows && i < ui::ListPrev) {        // a line of the list: no picture, but the same area
            for (const POINT p : {POINT{r.x, r.y}, POINT{r.x + r.w - 1, r.y + r.h - 1}}) CHECK(ui::ItemAt(p.x, p.y) == i);
            continue;
        }
        for (const Call& c : g_calls)
            found += c.kind == Picture && (c.what == (int)game::Art::Button || c.what == (int)game::Art::Toggle) &&
                     c.x == r.x && c.y == r.y && c.w == r.w && c.h == r.h;
        CHECK(found == 1);
        for (const POINT p : {POINT{r.x, r.y}, POINT{r.x + r.w - 1, r.y + r.h - 1}}) CHECK(ui::ItemAt(p.x, p.y) == i);
        CHECK(ui::ItemAt(r.x - 1, r.y) != i && ui::ItemAt(r.x + r.w, r.y) != i && ui::ItemAt(r.x, r.y + r.h) != i);
    }
    int drawn = 0, areas = 0;
    for (const Call& c : g_calls) drawn += c.kind == Picture && (c.what == (int)game::Art::Button || c.what == (int)game::Art::Toggle);
    for (int i = 0; i < ui::ItemCount; ++i) areas += ui::g.rects[i].w > 0 && !ui::IsField(i) && !(i >= ui::ListRows && i < ui::ListPrev);
    CHECK(drawn == areas);
}
static void Save(const std::string& path) {
    GdiFlush();
    BITMAPFILEHEADER f{}; BITMAPINFOHEADER b{};
    b.biSize = sizeof b; b.biWidth = 800; b.biHeight = -600; b.biPlanes = 1; b.biBitCount = 32;
    f.bfType = 0x4D42; f.bfOffBits = sizeof f + sizeof b; f.bfSize = f.bfOffBits + 800 * 600 * 4;
    FILE* o = nullptr;
    if (fopen_s(&o, path.c_str(), "wb") || !o) { CHECK(!"cannot write BMP"); return; }
    fwrite(&f, sizeof f, 1, o); fwrite(&b, sizeof b, 1, o); fwrite(g_px, 4, 800 * 600, o);
    fclose(o);
}
static std::string g_out;
// The same screen twice: plain, and as calls that use Peggle's pictures.
static void Shot(const std::string& name, const View& v, NetState n, const std::string& e = "") {
    for (ui::TimedNotice& t : ui::g.notices) if (t.shown) t.shown = g_uiMs - 500; // past the fade
    ui::g.flash = ui::None; ui::g.mouseX = -1;
    Render(v, n, e); Save(g_out + "/" + name + ".bmp");
    g_haveArt = true;
    Render(v, n, e);
    CheckHitAreas();
    g_haveArt = false;
    FILE* o = nullptr;
    if (fopen_s(&o, (g_out + "/" + name + ".txt").c_str(), "w") || !o) { CHECK(!"cannot write calls"); return; }
    for (const Call& c : g_calls)
        fprintf(o, "%c %d %d %d %d %d %d %08X %s\n", "FLP"[c.kind], c.what, c.row, c.x, c.y, c.w, c.h, c.color, c.s.c_str());
    fclose(o);
}
static void LoadWidths(const char* path) {
    static const int guess[] = {8, 9, 11, 13, 18, 18, 11, 11, 11, 11, 11, 11, 11, 11, 11};
    for (int f = 0; f < 15; ++f) for (int& w : g_widths[f]) w = guess[f];
    FILE* f = nullptr;
    if (!path || fopen_s(&f, path, "r") || !f) return;
    int font, c, w;
    while (fscanf_s(f, "%d %d %d", &font, &c, &w) == 3) if (font >= 0 && font < 15 && c >= 0 && c < 128) g_widths[font][c] = w;
    fclose(f);
}

static ui::Commands Take() { return ui::TakeCommands(); }
static bool Any(const ui::Commands& c) {
    return c.host || c.join || c.agree || c.leave || c.newCode || c.ownDuel || c.pool || c.chose || c.sendAway || *std::max_element(std::begin(c.want), std::end(c.want)) >= 0;
}
static void Quiet() { ui::g.quietUntil = 0; ui::g.resultSince = 1; ui::g.notices.clear(); } // skip the waiting times
static void PasteInto(int item, const char* text) { Focus(item); CHECK(ui::g.focus == item); g_clip = text; Chr(0x16); }

static void ExampleLobbyName() {
    // Check the real suggestion before using a repeatable example for the gallery.
    CHECK(ui::g.lobbyName.size() == 11 && ui::g.lobbyName.rfind("lobby ", 0) == 0);
    ui::g.lobbyName = "lobby k7pm4";
}

// Presses the item once with the mouse and once with the keyboard. Each time the command comes
// exactly once.
template <class F> static void Both(int item, const View& v, NetState n, F got) {
    const bool open = ui::g.open || (v.phase != Phase::Over && v.phase != Phase::Ended);
    for (const bool mouse : {true, false}) {
        Take();
        ui::g.view = v; ui::g.open = open;
        Quiet(); Render(v, n); Quiet(); Take();
        if (mouse) { CHECK(!Click(item)); }
        else { Focus(item); CHECK(ui::g.focus == item); CHECK(!Down(VK_RETURN)); Down(VK_RETURN, true); Up(VK_RETURN); }
        CHECK(got(Take()));
        CHECK(!Any(Take()));
    }
}

// This large, straight-line test script runs only once. Keep the real UI
// and its frequently called test helpers above at their normal settings.
#ifdef _MSC_VER
#pragma optimize("", off)
#endif
int main(int argc, char** argv) {
    g_out = argc > 1 ? argv[1] : ".";
    // The optional offline gallery exports widths from the local font
    // sheets. Keep the command-line paths and the plain CI run unchanged.
    char path[MAX_PATH] = {};
    const DWORD traceLength = argc == 1 ? GetEnvironmentVariableA("PVP_UI_TRACES", path, MAX_PATH) : 0;
    if (traceLength >= MAX_PATH) return 2;
    if (traceLength) g_out = path;
    const std::string widths = g_out + "/widths.txt";
    if (traceLength && GetFileAttributesA(widths.c_str()) == INVALID_FILE_ATTRIBUTES) {
        puts("Run draw once with PVP_UI_TRACES to prepare the font widths.");
        return 2;
    }
    LoadWidths(argc > 3 ? argv[3] : traceLength ? widths.c_str() : nullptr);
    g_real = argc > 3 || traceLength != 0;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = 800; bi.bmiHeader.biHeight = -600;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    g_dc = CreateCompatibleDC(nullptr);
    SelectObject(g_dc, CreateDIBSection(g_dc, &bi, DIB_RGB_COLORS, (void**)&g_px, nullptr, 0));
    SelectObject(g_dc, CreateFontA(-12, 0, 0, 0, FW_BOLD, 0, 0, 0, ANSI_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Verdana"));
    SetBkMode(g_dc, TRANSPARENT);
    WNDCLASSA wc{};
    wc.lpfnWndProc = GameProc; wc.lpszClassName = "DuelUiTest"; wc.hInstance = GetModuleHandleA(nullptr);
    RegisterClassA(&wc);
    g_wnd = NewWindow();
    const LONG_PTR original = GetWindowLongPtrA(g_wnd, GWLP_WNDPROC);
    const std::string longName = "WWWWWWWWWWWWWWWWWWWWWWWW", longOther = "Maximilian the Unicorn 24"; // both too long for most places

    // ---------------------------------------------------------------- closed, and the keys
    ui::Init(g_wnd); ui::Init(g_wnd);
    CHECK(ui::g_hooks.size() == 1);
    View off;
    Render(off, NetState::Idle); CHECK(Shows("Press F8 for Multiplayer") && !ui::g.panel.w);
    CHECK(Press('A') && Chr('a') && Press(VK_RETURN) && Press(VK_ESCAPE) && Click(400, 300)); // all the game's
    CHECK(Down(VK_SPACE)); CHECK(!Press(VK_F8)); CHECK(ui::g.open); CHECK(Up(VK_SPACE));
    CHECK(!Press('A') && !Chr('a') && !Press(VK_TAB) && !Press(VK_LEFT)); CHECK(Press(VK_F5));
    CHECK(!Click(400, 300));    // not drawn yet: kept from the game, and nothing happens
    CHECK(!Any(Take()));
    CHECK(!Down(VK_ESCAPE)); CHECK(!ui::g.open); CHECK(!Down(VK_ESCAPE, true)); CHECK(!Chr(27)); CHECK(!Up(VK_ESCAPE));
    CHECK(Press(VK_ESCAPE));
    ui::Open(true); CHECK(ui::g.open); Render(off, NetState::Idle);
    CHECK(!Click(ui::HostBtn)); CHECK(!Any(Take())); // a double click on "Multiplayer" presses nothing
    Quiet();

    // ---------------------------------------------------------------- connecting
    CHECK(ui::g.tunnel && ui::g.port == "27500" && ui::g.address.empty() && ui::g.focus == ui::LobbyCreateBtn);
    Render(off, NetState::Idle);
    CHECK(Shows("You host") && Shows("Your friend hosts") && Shows("Your port") && Shows("Friend's address") && (!g_real || Shows("ngrok: on")));
    // The lobby is the main way: first, large, and what Enter presses
    CHECK(Shows("Create lobby") && Shows("Join lobby") && ui::g.rects[ui::LobbyJoinBtn].h == ui::g.rects[ui::HostBtn].h);
    for (const int item : {ui::Code, ui::HostBtn, ui::JoinBtn, ui::TunnelBtn, ui::PoolBtn}) CHECK(!ui::g.rects[item].w || ui::g.rects[item].y > ui::g.rects[ui::LobbyJoinBtn].y + ui::kButtonH);
    CHECK(ui::g.rects[ui::Port].x < 400 && ui::g.rects[ui::HostBtn].x < 400 && ui::g.rects[ui::Address].x > 400 && ui::g.rects[ui::JoinBtn].x > 400);
    CHECK(!ui::Enabled(ui::OwnDuelBtn) && !ui::Enabled(ui::CopyBtn));
    g_mainMenu = true;
    Shot("connect", off, NetState::Idle);
    CHECK(Shows("Multiplayer") && Shows("Direct connection") && Shows("Offline"));
    CHECK(!g_real || Shows("You pick the game in the lobby."));
    CHECK(ui::g.rects[ui::LobbyJoinBtn].w == ui::g.rects[ui::LobbyCreateBtn].w && ui::g.rects[ui::LobbyJoinBtn].y == ui::g.rects[ui::LobbyCreateBtn].y);
    for (int item : {ui::OwnDuelBtn, ui::PoolBtn}) {
        CHECK(ui::g.rects[item].w == ui::g.rects[ui::BotBtn].w && ui::g.rects[item].y == ui::g.rects[ui::BotBtn].y);
        CHECK(ui::g.rects[item].w >= 116);
    }
    Both(ui::OwnDuelBtn, off, NetState::Idle, [](const ui::Commands& c) { return c.ownDuel && !c.host && !c.join; });
    CHECK(!ui::g.open);
    ui::g.open = true;
    Both(ui::PoolBtn, off, NetState::Idle, [](const ui::Commands& c) { return c.pool && !c.ownDuel && !c.host && !c.join; });
    CHECK(!ui::g.open);

    // ---------------------------------------------------------------- a lobby on a server
    ui::g.open = true; Quiet(); Render(off, NetState::Idle);
    CHECK(!Click(ui::LobbyCreateBtn)); Render(off, NetState::Idle); Quiet();
    CHECK(Shows("Create lobby") && Shows("Lobby name") && !Shows("You host") && ui::g.focus == ui::Server && !Any(Take()));   // no server known yet
    CHECK(ui::g.listed && ui::g.locked);
    ExampleLobbyName();
    Shot("lobby_create_empty", off, NetState::Idle);
    CHECK(!g_real || Shows("Your friend then clicks Join lobby in this menu."));
    // The empty server field blinks at 500 ms. Finish back at the gallery phase.
    CHECK(ColorOf("_") == ui::kWhite);
    g_uiMs += 499; Render(off, NetState::Idle); CHECK(ColorOf("_") == ui::kWhite);
    ++g_uiMs; Render(off, NetState::Idle); CHECK(!ColorOf("_"));
    g_uiMs += 500; Render(off, NetState::Idle); CHECK(ColorOf("_") == ui::kWhite);
    CHECK(!Click(ui::LobbyGoBtn)); CHECK(!Any(Take()) && ui::g.focus == ui::Server); Quiet();
    PasteInto(ui::Server, " tcp://192.0.2.7:27601 \r\n"); CHECK(ui::g.server == "192.0.2.7:27601");
    ui::g.lobbyName.clear(); CHECK(!Click(ui::LobbyGoBtn)); CHECK(!Any(Take()) && ui::g.focus == ui::LobbyName); Quiet();
    Type("Our 100% Lobby|\\"); CHECK(ui::g.lobbyName == "Our 100% Lobby");  // no picture in the font for the last two
    CHECK(!Click(ui::LobbyGoBtn)); CHECK(!Any(Take()) && ui::g.focus == ui::LobbyName); Quiet();     // and no % in the list
    ui::g.lobbyName.clear(); Type("Our Lobby");
    CHECK(!Click(ui::LobbyGoBtn)); CHECK(!Any(Take()) && ui::g.focus == ui::Password); Quiet();
    Type("Abc 1"); CHECK(!Click(ui::LobbyGoBtn)); CHECK(!Any(Take()) && ui::g.focus == ui::Password); Quiet();     // too short
    Type("2");
    Render(off, NetState::Idle); CHECK(!Shows("Abc 12") && Shows("******"));
    Quiet(); CHECK(!Click(ui::ShowPassBtn)); Render(off, NetState::Idle); CHECK(Shows("Abc 12"));
    Shot("lobby_create", off, NetState::Idle);
    const auto place = [](const ui::Commands& c, const char* host, int port) {
        return c.lobby && !c.ownDuel && !c.leave && c.place.server == host && c.place.port == port && c.place.name == "Our Lobby" && c.place.password == "Abc 12" && !c.place.open;
    };
    Both(ui::LobbyGoBtn, off, NetState::Idle, [&](const ui::Commands& c) { return c.host && !c.join && c.place.listed && place(c, "192.0.2.7", 27601) && c.server == "192.0.2.7:27601" && c.lobbyGame == LobbyGame::Later; });
    // Which game the list tells: nothing until the host has said it
    for (const auto& w : std::initializer_list<std::pair<int, LobbyGame>>{{ui::SayPoolBtn, LobbyGame::Pool}, {ui::SayDuelBtn, LobbyGame::Duel}, {ui::SayLaterBtn, LobbyGame::Later}}) {
        Quiet(); Render(off, NetState::Idle); CHECK(!Click(w.first)); const ui::Commands c = Take();
        CHECK(c.lobbyGame == w.second && (w.second == LobbyGame::Later || c.setup.pool == (w.second == LobbyGame::Pool)));
    }
    // Hidden, then without a password: plainly said, and nothing of an old password goes along
    Quiet(); Render(off, NetState::Idle); CHECK(!Click(ui::ListedBtn)); Shot("lobby_create_hidden", off, NetState::Idle); CHECK(Shows("Show in the list") && Shows("not in"));
    Both(ui::LobbyGoBtn, off, NetState::Idle, [&](const ui::Commands& c) { return c.host && !c.place.listed && place(c, "192.0.2.7", 27601); });
    Quiet(); Render(off, NetState::Idle); CHECK(!Click(ui::LockedBtn)); Shot("lobby_create_hidden_open", off, NetState::Idle);
    CHECK(Said(ui::kRed).find("the server's address and") != std::string::npos && !ui::Enabled(ui::Password) && !ui::g.rects[ui::Password].w);
    Quiet(); Render(off, NetState::Idle); CHECK(!Click(ui::ListedBtn)); Shot("lobby_create_open", off, NetState::Idle);
    CHECK(Said(ui::kRed).find("Anyone who has the server's address can join!") != std::string::npos);
    Both(ui::LobbyGoBtn, off, NetState::Idle, [&](const ui::Commands& c) { return c.host && c.lobby && c.place.open && c.place.password.empty() && c.place.listed; });
    Quiet(); Shot("lobby_wait_open", off, NetState::Listening); CHECK(Shows("None") && Shows("Strangers can join too") && !ui::Enabled(ui::ShowPassBtn));
    Quiet(); Render(off, NetState::Idle); CHECK(!Click(ui::LockedBtn)); CHECK(ui::g.locked && ui::g.password == "Abc 12");
    Render(off, NetState::Connecting); CHECK(Shows("Connecting to the lobby server") && !Shows("192.0.2.7"));
    Quiet(); Render(off, NetState::Listening);
    CHECK(Shows("Waiting for the other player") && Shows("picks it from the list") && Shows("Our Lobby") && !Shows("Abc 12") && !Shows("ngrok") && !Shows("192.0.2.7") && !ui::Enabled(ui::CopyBtn));
    CHECK(!Click(ui::ShowPassBtn)); Render(off, NetState::Listening); CHECK(Shows("Abc 12"));
    Shot("lobby_wait", off, NetState::Listening);
    { // A Ready guest leaves before either player starts the game.
        const auto saved = ui::g;
        View oldGuest, waiting;
        oldGuest.phase = Phase::Lobby;
        oldGuest.names = {"Sam", "Alex"};
        oldGuest.setup.id = 1;
        oldGuest.theyAgreed = true;
        waiting.phase = Phase::Waiting;
        waiting.names = {"Sam", ""};
        Quiet();
        ui::See(oldGuest, NetState::Connected);
        ui::Notice("Alex is ready", false, ui::NoticeLife::TheyAgreed);
        ui::Notice("Alex left. Your lobby is still open.");
        Render(waiting, NetState::Listening);
        Shot("lobby_ready_left", waiting, NetState::Listening);
        CHECK(Shows("Alex left. Your lobby is still open.") && !Shows("Alex is ready"));
        ui::g = saved;
    }
    ui::g.listed = false; Shot("lobby_wait_hidden", off, NetState::Listening); ui::g.listed = true; CHECK(Shows("It's hidden."));
    Shot("lobby_wait_wrong", off, NetState::Listening, "Wrong passwords so far: 3. If it goes on, choose a new name and password.");
    Quiet(); CHECK(!Click(ui::LeaveBtn)); { const ui::Commands c = Take(); CHECK(c.leave && !c.host); }
    Render(off, NetState::Idle); CHECK(Shows("Create lobby") && ui::g.password == "Abc 12" && !ui::g.showPassword);    // to change something and try again
    Quiet(); Render(off, NetState::Idle); CHECK(!Click(ui::NewPassBtn)); CHECK(ui::g.password.size() == 11 && ui::g.password[5] == '-' && ui::g.showPassword);
    const std::string first = ui::g.password;
    Quiet(); Render(off, NetState::Idle); CHECK(!Click(ui::NewPassBtn)); CHECK(ui::g.password.size() == 11 && ui::g.password != first && !Any(Take()));
    CHECK(!Press(VK_ESCAPE)); CHECK(ui::g.open); Render(off, NetState::Idle); CHECK(Shows("You host") && ui::g.focus == ui::LobbyCreateBtn);

    // ---------------------------------------------------------------- the list of lobbies
    CHECK(!Take().browsing);
    ui::g.server.clear(); Quiet(); CHECK(!Click(ui::LobbyJoinBtn)); Render(off, NetState::Idle);
    CHECK(Shows("Join lobby") && ui::g.focus == ui::Server && ui::g.lobbyName.empty() && ui::g.password.empty() && !ui::Enabled(ui::NewPassBtn) && !ui::g.rects[ui::NewPassBtn].w);
    { const ui::Commands c = Take(); CHECK(c.browsing && !c.list && !c.lobby); }
    Shot("list_no_server", off, NetState::Idle);
    CHECK(!g_real || Shows("Pick your friend's lobby from the list"));
    PasteInto(ui::Server, "my.server.example:27700"); CHECK(!Take().list);  // still typing
    Shot("list_typing", off, NetState::Idle);
    CHECK(!Press(VK_RETURN));
    { const ui::Commands c = Take(); CHECK(c.browsing && c.list && !c.lobby && !Any(c) && c.place.server == "my.server.example" && c.place.port == 27700 && c.server == "my.server.example:27700" && c.place.password.empty()); }
    LobbyList list; list.asking = true; ui::SetLobbies(list);
    Quiet(); Shot("list_asking", off, NetState::Idle); CHECK(Shows("Asking the lobby server...") && !Take().list);
    list.asking = false; list.error = "The lobby server doesn't answer. Try again later."; ui::SetLobbies(list);
    Shot("list_unreachable", off, NetState::Idle); CHECK(Said(ui::kRed).find("doesn't answer") != std::string::npos);
    list.error = "The lobby server is too old for this mod. Its owner has to update it."; ui::SetLobbies(list);
    Shot("list_old_server", off, NetState::Idle);
    list.error.clear(); list.known = true; ui::SetLobbies(list);
    Shot("list_empty", off, NetState::Idle); CHECK(Shows("No lobbies right now."));
    CHECK(!Take().list); ui::g.askedAt -= ui::kListMs; CHECK(Take().list && !Take().list);      // by itself, after a while
    CHECK(!Click(ui::RefreshBtn)); CHECK(Take().list && !Take().list);
    // Joining while the list is on its way: back here it is asked for anew, not waited for without end
    {
        LobbyList l = ui::g.list; l.asking = true; ui::SetLobbies(l); CHECK(!Take().list);
        View busy = off; Render(busy, NetState::Connecting); CHECK(!Take().browsing);
        Render(off, NetState::Failed); CHECK(Take().list && !Take().list);
        l.asking = false; ui::SetLobbies(l); Render(off, NetState::Idle);
    }
    list.lobbies = {{"our lobby", true, false, LobbyGame::Later}, {"pool night", false, false, LobbyGame::Pool}, {"friday duel", true, true, LobbyGame::Duel}};
    ui::SetLobbies(list); Quiet(); Render(off, NetState::Idle);
    CHECK(Shows("3 lobbies") && Shows("pool night") && Shows("8-ball pool") && Shows("Not chosen") && Shows("2/2") && ColorOf("friday duel") == ui::kDim && !ui::Enabled(ui::ListRows + 3) && !ui::Enabled(ui::ListNext));
    Shot("list_some", off, NetState::Idle);
    // Click one with a password, type it, join
    CHECK(!Click(ui::ListRows)); CHECK(ui::g.lobbyName == "our lobby" && ui::g.focus == ui::Password && !Any(Take())); Quiet(); Render(off, NetState::Idle);
    CHECK(!Click(ui::LobbyGoBtn)); CHECK(!Any(Take()) && ui::g.focus == ui::Password); Quiet();     // it needs one
    ui::g.lobbyName = "Our Lobby";                                                                  // typed: the same lobby
    PasteInto(ui::Password, "Abc 12\r\nand more"); CHECK(ui::g.password == "Abc 12");
    Shot("list_picked", off, NetState::Idle); CHECK(Shows("Spaces count, capital letters don't."));
    Both(ui::LobbyGoBtn, off, NetState::Idle, [&](const ui::Commands& c) { return c.join && !c.host && !c.place.listed && place(c, "my.server.example", 27700); });
    // The server now says that it has none: what was typed goes on being used
    list.lobbies[0].password = false; ui::SetLobbies(list); Quiet(); Render(off, NetState::Idle);
    Both(ui::LobbyGoBtn, off, NetState::Idle, [&](const ui::Commands& c) { return c.join && place(c, "my.server.example", 27700); });
    list.lobbies[0].password = true; ui::SetLobbies(list);
    // One without: no field, and the password for the other one is forgotten
    Quiet(); Render(off, NetState::Idle); CHECK(!Click(ui::ListRows + 1)); CHECK(ui::g.password.empty() && ui::g.focus == ui::LobbyGoBtn); Quiet();
    Shot("list_picked_open", off, NetState::Idle); CHECK(Shows("This lobby has none") && !ui::g.rects[ui::Password].w && Shows("including strangers"));
    Both(ui::LobbyGoBtn, off, NetState::Idle, [&](const ui::Commands& c) { return c.join && c.lobby && c.place.open && c.place.password.empty() && c.place.name == "pool night"; });
    // One that is full, by the keyboard: it says so. Then it is gone, and nothing is pressed by accident
    Quiet(); Render(off, NetState::Idle); Focus(ui::ListRows + 2); CHECK(!Press(VK_RETURN)); CHECK(ui::g.lobbyName == "friday duel"); ui::g.password = "Abc 12";
    Quiet(); Render(off, NetState::Idle); CHECK(!Click(ui::LobbyGoBtn)); CHECK(!Any(Take()) && !ui::g.notices.empty() && ui::g.notices.back().text == "Two players are already in that lobby");
    Quiet(); Focus(ui::ListRows + 2); list.lobbies.pop_back(); ui::SetLobbies(list); Render(off, NetState::Idle); CHECK(ui::g.focus == ui::LobbyName && ui::g.lobbyName == "friday duel");
    // A hidden one, typed; with and without a password
    CHECK(Shows("Hidden lobby?")); Both(ui::LobbyGoBtn, off, NetState::Idle, [&](const ui::Commands& c) { return c.join && !c.place.open && c.place.name == "friday duel"; });
    ui::g.password.clear(); Both(ui::LobbyGoBtn, off, NetState::Idle, [&](const ui::Commands& c) { return c.join && c.place.open && c.place.name == "friday duel"; });
    ui::g.password = "Abc"; Quiet(); Render(off, NetState::Idle); CHECK(!Click(ui::LobbyGoBtn)); CHECK(!Any(Take()) && ui::g.focus == ui::Password); Quiet();
    // No answer any more: the old list stays, and says that it is old
    { LobbyList none; none.error = "The lobby server doesn't answer."; ui::SetLobbies(none); }
    Shot("list_from_before", off, NetState::Idle); CHECK(Shows("pool night") && Said(ui::kRed).find("an old list") != std::string::npos);
    // Many, with the widest names there can be: pages
    list.lobbies.clear();
    for (int i = 0; i < 64; ++i) list.lobbies.push_back({i % 3 ? std::string(24, 'w') : "lobby " + std::to_string(i), i % 2 == 0, i % 5 == 0, LobbyGame(i % 3)});
    ui::SetLobbies(list); Quiet(); ui::g.password.clear();
    Shot("list_many", off, NetState::Idle); CHECK(Shows("1 to 6 of 64 lobbies") && !ui::Enabled(ui::ListPrev));
    for (int i = 0; i < 20; ++i) { Render(off, NetState::Idle); if (ui::Enabled(ui::ListNext)) CHECK(!Click(ui::ListNext)); Quiet(); }
    Shot("list_last_page", off, NetState::Failed, "There is no lobby with that name. Check the name, or pick one from the list.");
    CHECK(Shows("61 to 64 of 64 lobbies") && Shows("lobby 60") && ui::Enabled(ui::ListRows + 3) && !ui::Enabled(ui::ListRows + 4) && ui::g.listPage == 10);
    CHECK(!Click(ui::ListRows)); CHECK(ui::g.lobbyName == "lobby 60"); Quiet();
    list.lobbies.resize(2); ui::SetLobbies(list); CHECK(ui::g.listPage == 0); Render(off, NetState::Idle); CHECK(Shows("2 lobbies"));
    // Another address: nothing of the old server's list is left
    PasteInto(ui::Server, "my.server.example"); CHECK(!Press(VK_RETURN)); CHECK(Take().list && ui::g.list.lobbies.empty());
    ui::g.lobbyName = "Our Lobby"; ui::g.password = "Abc 12"; Quiet(); Render(off, NetState::Idle);
    Both(ui::LobbyGoBtn, off, NetState::Idle, [&](const ui::Commands& c) { return c.join && !c.host && place(c, "my.server.example", 27600); });
    Quiet();
    Shot("lobby_join_wrong", off, NetState::Failed, "Wrong password. Spaces count, capital letters don't.");
    CHECK(Said(ui::kRed).find("Wrong password.") != std::string::npos);
    ui::g.focus = ui::Server; for (int i = 0; i < 60; ++i) Type("W"); CHECK(ui::g.server.size() == ui::kMaxAddress);
    ui::g.lobbyName = std::string(24, 'W'); ui::g.password = std::string(40, 'W'); ui::g.showPassword = true;
    Shot("lobby_join_long", off, NetState::Failed, "The lobby server isn't running, or the port is wrong.");
    ui::g.viaLobby = true; Render(off, NetState::Listening); ui::g.viaLobby = false;

    // ---------------------------------------------------------------- a server that came with the mod
    ui::g.lobbyName.clear(); ui::g.password.clear(); ui::g.server.clear();
    ui::SetDefaultServer("default.example:27650"); Quiet(); Render(off, NetState::Idle); CHECK(!Click(ui::LobbyBackBtn));
    Render(off, NetState::Idle); CHECK(Shows("You host") && ui::g.focus == ui::LobbyJoinBtn); Quiet();
    CHECK(!Click(ui::LobbyJoinBtn)); Render(off, NetState::Idle);
    { const ui::Commands c = Take(); CHECK(c.list && c.place.server == "default.example" && c.place.port == 27650 && c.server.empty()); }    // at once, and nothing to remember
    CHECK(!ui::g.rects[ui::Server].w && !ui::Enabled(ui::Server) && !Shows("default.example") && Shows("Default"));
    list.lobbies = {{"our lobby", true, false, LobbyGame::Duel}, {"pool night", false, false, LobbyGame::Pool}}; ui::SetLobbies(list); Quiet();
    Shot("list_default_server", off, NetState::Idle);
    CHECK(!Click(ui::ListRows)); Type("Abc 12"); ui::g.lobbyName = "Our Lobby"; Quiet(); Render(off, NetState::Idle);
    Both(ui::LobbyGoBtn, off, NetState::Idle, [&](const ui::Commands& c) { return c.join && place(c, "default.example", 27650) && c.server.empty(); });
    // Another one: typed, used and remembered, until the button brings the default back
    Quiet(); Render(off, NetState::Idle); CHECK(!Click(ui::ServerBtn)); CHECK(ui::g.focus == ui::Server); Quiet(); Render(off, NetState::Idle);
    PasteInto(ui::Server, "192.0.2.9"); Shot("list_other_server", off, NetState::Idle); CHECK(!Shows("default.example")); CHECK(!Press(VK_RETURN));
    { const ui::Commands c = Take(); CHECK(c.list && c.place.server == "192.0.2.9" && c.place.port == 27600 && c.server == "192.0.2.9" && !c.forgetServer); }
    Both(ui::LobbyGoBtn, off, NetState::Idle, [&](const ui::Commands& c) { return c.join && place(c, "192.0.2.9", 27600) && c.server == "192.0.2.9"; });
    Quiet(); Render(off, NetState::Idle); CHECK(!Click(ui::LobbyBackBtn)); Quiet(); Render(off, NetState::Idle); CHECK(!Click(ui::LobbyCreateBtn)); Quiet();
    Render(off, NetState::Idle); CHECK(Shows("Custom server") && !Shows("192.0.2.9") && !ui::g.rects[ui::Server].w);
    CHECK(!Click(ui::ServerBtn)); Quiet(); Render(off, NetState::Idle); CHECK(!Click(ui::DefaultBtn));
    { const ui::Commands c = Take(); CHECK(c.forgetServer && !Any(c) && ui::g.server.empty() && ui::g.focus == ui::ServerBtn); } CHECK(!Take().forgetServer);
    ExampleLobbyName();
    Quiet(); Shot("lobby_create_default", off, NetState::Idle); CHECK(!Shows("default.example"));
    ui::g.lobbyName = "Our Lobby"; ui::g.password = "Abc 12";
    Both(ui::LobbyGoBtn, off, NetState::Idle, [&](const ui::Commands& c) { return c.host && place(c, "default.example", 27650) && c.server.empty(); });
    Quiet(); ui::g.locked = false; Shot("lobby_create_default_open", off, NetState::Idle); CHECK(Said(ui::kRed).find("Anyone who has this mod can join!") != std::string::npos); ui::g.locked = true;
    ui::g.viaLobby = true; Quiet(); Shot("lobby_wait_default", off, NetState::Listening); CHECK(Shows("Your friend's Server has to say Default too.") && !Shows("default.example")); ui::g.viaLobby = false;
    ui::g.server = "***"; ui::g.serverOpen = false; Quiet(); Render(off, NetState::Idle); CHECK(!Click(ui::LobbyGoBtn));      // nonsense is not the default
    CHECK(!Any(Take()) && ui::g.focus == ui::Server && ui::g.serverOpen);
    ui::SetDefaultServer("");
    Quiet(); Render(off, NetState::Idle); CHECK(!Click(ui::LobbyBackBtn)); Render(off, NetState::Idle); CHECK(Shows("You host") && ui::g.focus == ui::LobbyCreateBtn);
    ui::g.lobbyName.clear(); ui::g.password.clear(); ui::g.server.clear(); ui::g.focus = ui::LobbyCreateBtn; ui::g.open = false; Quiet(); Take();
    ui::g.open = true;
    { // The bot: its page, the three strengths, and one command that needs no code.
        const std::string code = ui::g.code;
        ui::g.code.clear(); ui::SetBotLevel(1); Quiet(); Render(off, NetState::Idle);
        CHECK(!Click(ui::BotBtn)); CHECK(!Any(Take()) && ui::g.focus == ui::BotGoBtn);
        const char* const says[] = {"misses a lot", "aims well", "best shot"};
        for (const int level : {0, 2, 1}) {
            Quiet(); Render(off, NetState::Idle); CHECK(!Click(ui::BotLevels + level)); CHECK(!Any(Take()) && Take().botLevel == level);
            Quiet(); Render(off, NetState::Idle); CHECK(Shows("Easy") && Shows("Normal") && Shows("Hard") && Said(ui::kWhite).find(says[level]) != std::string::npos);
            Shot("bot_" + std::to_string(level), off, NetState::Idle);
        }
        CHECK(!ui::Enabled(ui::HostBtn) && !ui::Enabled(ui::Name) && ui::Enabled(ui::BotBackBtn));
        ui::g.focus = ui::BotGoBtn; CHECK(!Press(VK_RETURN));
        { const ui::Commands c = Take(); CHECK(c.host && c.bot && c.botLevel == 1 && !c.join && !c.lobby && !c.leave); }
        Quiet(); Render(off, NetState::Idle); CHECK(!Press(VK_ESCAPE)); CHECK(ui::Where() == ui::Screen::Connect && ui::g.focus == ui::BotBtn);
        CHECK(!Any(Take()));
        ui::g.code = code; ui::g.focus = ui::LobbyCreateBtn;
    }
    { // The player's switches: a page only if Peggle's own Options window could not take them.
        using namespace pvp::options;
        Switch now[Count];
        now[Signal].on = true;
        const auto page = [&](bool inPeggle = false) { ui::SetSwitches(now, inPeggle); Quiet(); Render(off, NetState::Idle); };
        page(true); CHECK(!ui::Enabled(ui::SettingsBtn) && !Shows("Settings") && ui::Enabled(ui::PoolBtn) && (!g_real || Shows("8-ball pool"))); Shot("connect_switches_in_peggle", off, NetState::Idle);
        g_mainMenu = false; page(true); CHECK(!Shows("8-ball pool")); Shot("connect_in_level_in_peggle", off, NetState::Idle);
        page(); CHECK(ui::Enabled(ui::SettingsBtn)); Shot("connect_in_level", off, NetState::Idle); g_mainMenu = true;
        page(); Shot("connect_switches_here", off, NetState::Idle);
        CHECK(!Click(ui::SettingsBtn)); CHECK(!Any(Take()) && ui::g.focus == ui::BackBtn); page();
        CHECK(ui::Where() == ui::Screen::Settings && !ui::Enabled(ui::HostBtn) && !ui::Enabled(ui::JoinBtn) && !ui::Enabled(ui::Name) && !ui::Enabled(ui::PoolBtn));
        for (int i = 0; i < Count; ++i) CHECK(Shows(pvp::options::Label(static_cast<Which>(i))));
        Shot("switches", off, NetState::Idle);
        for (int i = 0; i < Count; ++i) for (const bool on : {true, false}) {
            const int button = ui::SwitchBtns + 2 * i;
            now[i].on = on; page();
            CHECK(!Click(button + on)); CHECK(!Any(Take()));                 // it is so already
            static int s_i; static bool s_want; s_i = i; s_want = !on;
            Both(button + !on, off, NetState::Idle, [](const ui::Commands& d) {
                bool alone = !d.host && !d.join && !d.leave && !d.chose;
                for (int k = 0; k < Count; ++k) alone = alone && d.want[k] == (k == s_i ? int(s_want) : -1);
                return alone;
            });
            page(); CHECK(Said(ui::kWhite).find(Help(static_cast<Which>(i), {})) != std::string::npos);                // the line is for the one just used
        }
        ui::g.focus = ui::SwitchBtns + 2 * Signal; page(); CHECK(Shows("Flashes and chimes"));
        now[Sharper].why = "The picture files are not there."; page();
        CHECK(!Click(ui::SwitchBtns + 2 * Sharper + 1)); CHECK(!Any(Take())); page(); CHECK(Said(ui::kRed) == now[Sharper].why); Shot("switches_no_files", off, NetState::Idle);
        now[Uncap].note = "It makes no difference on this one."; ui::g.focus = ui::SwitchBtns + 2 * Uncap; page();
        CHECK(Said(ui::kWhite).find("Matches your monitor's refresh rate. It makes no difference on this one.") != std::string::npos); Shot("switches_slow_screen", off, NetState::Idle);
        for (const int way : {0, 1, 2}) {       // Back, Esc, and closing the menu
            ui::g.open = true; ui::TurnSettings(true); page(); CHECK(ui::Where() == ui::Screen::Settings);
            if (way == 0) CHECK(!Click(ui::BackBtn)); else if (way == 1) CHECK(!Press(VK_ESCAPE)); else { Press(VK_F8); CHECK(!ui::g.open); Press(VK_F8); }
            page(); CHECK(ui::g.open && ui::Where() == ui::Screen::Connect && Shows("You host") && (way == 2 || ui::g.focus == ui::SettingsBtn) && !Any(Take()));
        }
        ui::TurnSettings(true); Render(off, NetState::Connecting); CHECK(ui::Where() != ui::Screen::Settings); Render(off, NetState::Idle); ui::TurnSettings(false);
        // The keys, anywhere, once for a key held down, and the menu stays as it is.
        now[Sharper].why.clear();
        const struct { WPARAM key; int which; } keys[] = {{VK_F8, Uncap}, {VK_F9, Sharper}};
        page(true); Take(); CHECK(!Down(VK_F11) && Take().fullscreen && !Down(VK_F11, true) && !Take().fullscreen && !Up(VK_F11));
        for (const auto& k : keys) for (const bool open : {false, true}) for (const bool on : {false, true}) {
            ui::g.open = open; now[k.which].on = on; page(true); Take();
            g_modifiers[VK_CONTROL] = k.key == VK_F8;
            CHECK(!Down(k.key)); CHECK(Take().want[k.which] == (on ? 0 : 1)); CHECK(!Down(k.key, true)); CHECK(!Any(Take())); CHECK(!Up(k.key));
            g_modifiers[VK_CONTROL] = false;
            CHECK(ui::g.open == open);
            now[k.which].on = false;
        }
        // One that is not possible says why, also over the pool table.
        ui::g.open = false; now[Sharper].why = "The picture files are not there."; page(true); Take();
        CHECK(!Down(VK_F9)); CHECK(!Any(Take())); CHECK(!Up(VK_F9));
        g_calls.clear(); ui::DrawEverywhere(nullptr); CHECK(!g_calls.empty() && (!g_real || Shows("The picture files are not there.")));
        ui::Notice("one"); ui::Notice("Sharp Pictures: on", true); ui::Notice("Sharp Pictures: off", true);
        g_calls.clear(); ui::DrawEverywhere(nullptr); CHECK(Shows("Sharp Pictures: off") && !Shows("Sharp Pictures: on") && !Shows("one") && !Shows("not there"));
        // Between the shot clock and the wood of the table, left of the round window, in one line
        for (const char* text : {"Sharp Pictures: off", "Sharp Pictures don't work here", "Uncap Framerate doesn't work here", "Borderless doesn't work here",
                                 "The picture files are not there.", "This screen is too small for it.", "The old borderless mod is running.", "It doesn't know this Peggle version."}) {
            ui::Notice(text, true); g_calls.clear(); ui::DrawEverywhere(nullptr); CHECK(!g_calls.empty() && (!g_real || Shows(text)));
            for (const Call& c : g_calls) CHECK(c.x >= 85 && c.x + c.w <= 335 && c.y >= 110 && c.y + c.h <= 137);
        }
        now[Sharper].why.clear(); page(true);
        SendMessageA(g_wnd, WM_DISPLAYCHANGE, 32, MAKELPARAM(1920, 1080)); CHECK(Take().display && !Take().display);
        ui::g.open = true;
    }
    ui::g.open = false;
    // A screen in front of everything has the first word on each message.
    static UINT s_first; static bool s_keep; s_keep = true;
    ui::SetFirst([](void* h, unsigned m, uintptr_t, intptr_t) { s_first = m; return s_keep && h == g_wnd; });
    CHECK(!Press(VK_F8) && s_first == WM_KEYUP && !ui::g.open && !Mouse(WM_MOUSEMOVE, 5, 5) && !Chr('a'));
    s_keep = false; CHECK(!Press(VK_F8) && ui::g.open && Mouse(WM_MOUSEMOVE, 5, 5));
    ui::SetFirst(nullptr); Press(VK_F8); CHECK(!ui::g.open); Quiet();
    ui::g.open = true; Render(off, NetState::Idle);

    Focus(ui::Name); Press(VK_DELETE); Type("ABCDEFGHIJKLMNOPQRSTUVWXYZ123"); CHECK(ui::g.name == "ABCDEFGHIJKLMNOPQRSTUVWX");
    Press(VK_BACK); CHECK(ui::g.name.size() == 23); Chr(200); CHECK(ui::g.name.size() == 23);
    CHECK(Take().name == ui::g.name); Press(VK_DELETE); CHECK(Take().name == "Player"); Type("Sam");
    Press(VK_RETURN); CHECK(ui::g.focus == ui::Code); // Enter goes to what a joiner needs next, never to New code
    Type("k7pm4"); Press(VK_RETURN); CHECK(ui::g.focus == ui::Address);
    Type("10.0.0.5 !"); CHECK(ui::g.address == "10.0.0.5"); Press(VK_RETURN); CHECK(ui::g.focus == ui::JoinBtn);
    Press(VK_RETURN); ui::Commands c = Take();
    CHECK(c.join && !c.host && c.address == "10.0.0.5" && c.port == 27500 && c.code == "K7PM4" && c.name == "Sam");
    Focus(ui::Port); Press(VK_DELETE); Type("2a7501"); CHECK(ui::g.port == "27501"); Press(VK_RETURN); CHECK(ui::g.focus == ui::HostBtn);
    g_modifiers[VK_SHIFT] = true;
    Press(VK_TAB); CHECK(ui::g.focus == ui::TunnelBtn);
    g_modifiers[VK_SHIFT] = false;
    { // Tab goes everywhere and comes back.
        std::bitset<ui::ItemCount> seen;
        for (int i = 0; i < ui::ItemCount; ++i) { seen[(size_t)ui::g.focus] = true; Press(VK_TAB); }
        for (int i = 0; i < ui::ItemCount; ++i) CHECK(seen[(size_t)i] == ui::Enabled(i));
    }

    // Addresses as people send them. None of them, pasted anywhere, changes the port we host on.
    // port 0: Join refuses and says why.
    const struct { const char *text, *address; int port; } addresses[] = {
        {"tcp://0.tcp.ngrok.io:12345", "0.tcp.ngrok.io", 12345}, {" tcp://4.tcp.eu.ngrok.io:9/ \r\n", "4.tcp.eu.ngrok.io", 9},
        {"0.tcp.ngrok.io:12346 code", "0.tcp.ngrok.io", 12346}, {"0.tcp.ngrok.io 12345", "0.tcp.ngrok.io", 12345},
        {"0.tcp.ngrok.io port 12345", "0.tcp.ngrok.io", 12345}, {"0.tcp.ngrok.io: 12345", "0.tcp.ngrok.io", 12345},
        {"Forwarding                    tcp://2.tcp.eu.ngrok.io:15432 -> localhost:27500", "2.tcp.eu.ngrok.io", 15432},
        {"Address: 0.tcp.ngrok.io:12345, code K7PM4", "0.tcp.ngrok.io", 12345}, {"<tcp://0.tcp.ngrok.io:12345>", "0.tcp.ngrok.io", 12345},
        {"\"0.tcp.ngrok.io:12345\"", "0.tcp.ngrok.io", 12345}, {"here: 0.tcp.ngrok.io:12345.", "0.tcp.ngrok.io", 12345},
        {"https://example.com:8080/x", "example.com", 8080}, {"192.168.1.20:4000\r\nrest", "192.168.1.20", 4000},
        {"192.168.1.20", "192.168.1.20", 27500}, {"example.com:", "example.com", 27500}, {"localhost", "localhost", 27500},
        {"localhost:5", "localhost", 5}, {"fe80::1", "fe80::1", 27500}, {"[fe80::1]:123", "fe80::1", 123}, {"[fe80::1]", "fe80::1", 27500},
        {"a:b", "a", 0}, {"a:0", "a", 0}, {"a:65536", "a", 0}, {"a:99999999999", "a", 0}, {":5", "", 0}, {"tcp://", "", 0},
        {"0.tcp.ngrok.io", "0.tcp.ngrok.io", 0}, {"hello my friend", "", 0}};
    for (const auto& a : addresses) {
        for (const int wrong : {ui::Port, ui::Code}) {
            PasteInto(wrong, a.text); CHECK(ui::g.port == "27501" && pvp::FormatJoinCode(ui::g.code) == "K7PM4"); // a code beside the address is welcome
            CHECK(ui::g.notices.size() == 1 || (wrong == ui::Code && std::strstr(a.text, "K7PM4"))); Quiet();
        }
        Focus(ui::Address); Press(VK_DELETE);
        PasteInto(ui::Address, a.text); CHECK(ui::g.port == "27501"); Quiet();
        Render(off, NetState::Idle); CHECK(Shows("27501"));
        Focus(ui::JoinBtn); Press(VK_RETURN); c = Take();
        CHECK(c.join == (a.port != 0) && (!c.join || (c.address == a.address && c.port == a.port)));
        if (c.join != (a.port != 0)) printf("  '%s' gave '%s' %d\n", a.text, c.address.c_str(), c.port);
        CHECK(c.join || (ui::g.focus == ui::Address && ui::g.notices.size() == 1)); Quiet();
        Focus(ui::HostBtn); Press(VK_RETURN); c = Take(); CHECK(c.host && !c.join && c.port == 27501); // whatever is in there
    }
    PasteInto(ui::Address, "tcp://0.tcp.ngrok.io:12345"); PasteInto(ui::Address, " \r\n"); CHECK(ui::g.address == "0.tcp.ngrok.io:12345");
    Press(VK_DELETE); Type("tcp://0.tcp.ngrok.io:12345"); Press(VK_RETURN); Press(VK_RETURN); c = Take(); // typed
    CHECK(c.join && c.address == "0.tcp.ngrok.io" && c.port == 12345);
    PasteInto(ui::Port, " 4000 "); CHECK(ui::g.port == "4000"); PasteInto(ui::Port, "70000"); CHECK(ui::g.port == "4000"); Quiet();
    for (const char* bad : {"", "0", "99999"}) {
        Focus(ui::Port); Press(VK_DELETE); Type(bad); Focus(ui::HostBtn); Press(VK_RETURN);
        CHECK(!Any(Take()) && ui::g.focus == ui::Port); Quiet();
    }
    Focus(ui::Port); Press(VK_DELETE); Type("27500");

    // Codes: 5 characters. Half a code is a mistake; none is made by the host or asked of the joiner.
    for (const char* good : {"K7PM4", "\r\n k7 pm-4\r\n", "Code: K7PM4"}) { ui::g.code = "x"; PasteInto(ui::Code, good); CHECK(ui::g.code == "K7PM4"); }
    for (const char* bad : {"k7p", "K7PM4XQD9R", ""}) {
        ui::g.code = bad; Render(off, NetState::Idle); CHECK(!ui::Enabled(ui::CopyBtn));
        for (const int item : {ui::HostBtn, ui::JoinBtn}) {
            Focus(item); Press(VK_RETURN); c = Take(); Quiet();
            if (!*bad && item == ui::HostBtn) CHECK(c.host && c.localOnly && c.code.empty()); // main makes one
            else CHECK(!Any(c) && c.code.empty() && ui::g.focus == ui::Code);
        }
    }
    Both(ui::NewCodeBtn, off, NetState::Idle, [](const ui::Commands& d) { return d.newCode && !d.host; });
    ui::SetCode("K7PM4"); ui::SetCode(""); CHECK(ui::g.code == "K7PM4"); Quiet();
    Render(off, NetState::Idle); g_clip.clear(); CHECK(!Click(ui::CopyBtn)); CHECK(g_clip == "K7PM4");
    for (const auto& n : ui::g.notices) CHECK(n.text.find("K7PM4") == std::string::npos); // notices are logged
    Quiet();
    Both(ui::TunnelBtn, off, NetState::Idle, [](const ui::Commands& d) { return !Any(d); }); CHECK(ui::g.tunnel);
    Render(off, NetState::Idle); CHECK(!Click(ui::TunnelBtn)); Render(off, NetState::Idle); CHECK((!g_real || Shows("ngrok: off")) && !Take().localOnly);
    CHECK(!Click(ui::TunnelBtn));
    Both(ui::HostBtn, off, NetState::Idle, [](const ui::Commands& d) { return d.host && !d.join && d.localOnly && d.code == "K7PM4" && d.port == 27500; });
    PasteInto(ui::Address, "tcp://0.tcp.eu.ngrok.io:12345");
    Both(ui::JoinBtn, off, NetState::Idle, [](const ui::Commands& d) { return d.join && !d.host && d.address == "0.tcp.eu.ngrok.io" && d.port == 12345; });
    Quiet(); ui::g.name = "Alex"; Focus(ui::Address); Shot("connect_join", off, NetState::Idle);
    { // The mouse: other places are the game's, a press must end where it began.
        const POINT p = Middle(ui::HostBtn);
        CHECK(Click(5, 5)); CHECK(!Mouse(WM_LBUTTONDOWN, p.x, p.y, MK_LBUTTON)); CHECK(!Mouse(WM_LBUTTONUP, 5, 5)); CHECK(!Any(Take()));
        g_scale = 2; g_offsetX = 60; CHECK(!Click(ui::HostBtn)); CHECK(Take().host); g_scale = 1; g_offsetX = 0;
        g_mouseKnown = false; CHECK(!Click(p.x, p.y)); CHECK(!Any(Take())); g_mouseKnown = true;
        const int clicks = g_clicks; Click(ui::HostBtn); Take(); CHECK(g_clicks == clicks + 1);
    }
    ui::g.name = longName; ui::g.code = "W W W W W W W W W W W"; ui::g.address = std::string(70, 'W'); ui::g.port = "65535";
    Shot("connect_long", off, NetState::Idle);
    ui::g.name = "Sam"; ui::SetCode("K7PM4"); ui::g.address.clear(); ui::g.port = "27500";
    { const std::string why = "The host isn't using a join code, or has an older version of the mod. Clear the code or ask them to update.";
      Shot("connect_error", off, NetState::Failed, why); CHECK(Said(ui::kRed) == why);
      Render(off, NetState::Failed); CHECK(Shows("Could not connect")); Render(off, NetState::Closed); CHECK(Shows("closed"));
      Render(off, NetState::Failed, std::string(400, 'W')); Render(off, NetState::Failed, std::string("bad\n\x80|\\")); }

    // Waiting and connecting.
    View wait; wait.phase = Phase::Waiting; wait.names = {"Sam", ""};
    Shot("waiting_host", wait, NetState::Listening);
    CHECK(ui::g.focus == ui::CopyBtn && Shows("K7PM4") && Shows("ngrok tcp 27500") && !Shows("Friend's address"));
    g_clip.clear(); Quiet(); CHECK(!Click(ui::CopyBtn)); CHECK(g_clip == "K7PM4"); Quiet();
    { const std::string note = "Wrong codes tried so far: 21600. If that isn't your friend, cancel and host again with a new code.";
      Render(wait, NetState::Listening, note); CHECK(Said(ui::kRed) == note && Shows("K7PM4")); }
    ui::g.tunnel = false; Shot("waiting_direct", wait, NetState::Listening); CHECK(Shows("your address with port 27500") && Shows("K7PM4") && !Shows("ngrok"));
    ui::g.tunnel = true;
    Press(VK_F8); Render(wait, NetState::Listening); CHECK(!ui::g.panel.w && Shows("Waiting for your friend.")); Press(VK_F8);
    Both(ui::LeaveBtn, wait, NetState::Listening, [](const ui::Commands& d) { return d.leave && !d.host; });
    CHECK(ui::g.open);          // Cancel goes back to the fields
    wait.me = 1; wait.names = {"", "Alex"}; ui::g.address = "0.tcp.eu.ngrok.io:12345";
    Shot("waiting_joiner", wait, NetState::Connecting); CHECK(Shows("Connecting to 0.tcp.eu.ngrok.io"));
    ui::g.address = std::string(70, 'W'); Render(wait, NetState::Connecting); Render(wait, NetState::Connecting, "The host is busy."); CHECK(Shows("The host is busy."));
    Render(wait, NetState::Connected); CHECK(Shows("Connected!") && ui::Enabled(ui::LeaveBtn));

    // ---------------------------------------------------------------- lobby
    Setup saved; saved.level.stage = 2; saved.level.level = 3; saved.character = {3, 0}; saved.inOrder = true;
    ui::SetSetup(saved);
    { Setup bad; bad.level.stage = -3; bad.level.level = 900; bad.character = {200, 255}; bad.first = 9; ui::SetSetup(bad);
      const Setup& s = ui::g.setup; CHECK(s.level.stage >= 0 && s.level.stage < kStages && s.level.level >= 0 && s.level.level < kStageLevels && s.first == 0 && s.character[0] == 0 && s.character[1] == 0); }
    ui::SetSetup(saved); ui::Open(false); Take();
    View lobby; lobby.phase = Phase::Lobby; lobby.names = {"Sam", "Alex"}; lobby.setup.id = 1; lobby.setup.character[1] = 0;
    Render(lobby, NetState::Connected);
    CHECK(ui::g.open && ui::g.focus == ui::AgreeBtn);   // it opens by itself, but a stray click agrees to nothing
    CHECK(!Click(ui::AgreeBtn)); c = Take();
    CHECK(c.chose && !c.agree && c.setup.level.stage == 2 && c.setup.level.level == 3 && c.setup.character[0] == 3 && c.setup.inOrder); // what was saved
    CHECK(!Any(Take()));
    const auto Match = [&](View& v, const ui::Commands& d) { // what the match does with a choice
        if (!d.chose) return;
        const Setup old = v.setup;
        v.setup = d.setup; v.setup.id = old.id + 1; v.iAgreed = v.theyAgreed = false;
        v.setup.character[(size_t)(1 - v.me)] = old.character[(size_t)(1 - v.me)];
        if (v.me == 1) { v.setup.level = old.level; v.setup.first = old.first; v.setup.inOrder = old.inOrder; v.setup.rules = old.rules; }
    };
    Match(lobby, c); Quiet(); Render(lobby, NetState::Connected); CHECK(!Any(Take()));
    CHECK(Shows("Bjorn") && Shows("Super Guide") && Shows("Splork") && Shows("Space Blast") && Shows("Level 3-4  Slip and Slide"));
    CHECK(ColorOf("Sam (you)") == kPlayer1Color && ColorOf("Alex") == kPlayer2Color);
    const struct { int item, stage, level, first, order, mine; } steps[] = {
        {ui::StageNext, 3, 3, 0, 1, 3}, {ui::StagePrev, 2, 3, 0, 1, 3}, {ui::LevelNext, 2, 4, 0, 1, 3}, {ui::LevelNext, 3, 0, 0, 1, 3},
        {ui::LevelPrev, 2, 4, 0, 1, 3}, {ui::JoinerFirst, 2, 4, 1, 1, 3}, {ui::OneBtn, 2, 4, 1, 0, 3}, {ui::OrderBtn, 2, 4, 1, 1, 3},
        {ui::HostFirst, 2, 4, 0, 1, 3}, {ui::CharNext, 2, 4, 0, 1, 5}, {ui::CharPrev, 2, 4, 0, 1, 3}, {ui::CharPrev, 2, 4, 0, 1, 2}, {ui::CharNext, 2, 4, 0, 1, 3}};
    for (const auto& s : steps) {
        CHECK(!Click(s.item)); c = Take();
        CHECK(c.chose && !c.agree && c.setup.level.stage == s.stage && c.setup.level.level == s.level && c.setup.first == s.first &&
              c.setup.inOrder == (s.order == 1) && c.setup.character[0] == s.mine);
        Match(lobby, c); Render(lobby, NetState::Connected); CHECK(!Any(Take()));
        CHECK(ui::g.setup.level.stage == s.stage && ui::g.setup.level.level == s.level);
    }
    CHECK(!Click(ui::HostFirst)); CHECK(!Click(ui::OrderBtn)); CHECK(!Any(Take())); // already chosen: does not undo "Ready"
    for (int i = 0; i < kStages * kStageLevels; ++i) { Click(ui::LevelNext); Match(lobby, Take()); Render(lobby, NetState::Connected); }
    CHECK(ui::g.setup.level.stage == 2 && ui::g.setup.level.level == 4);
    for (int i = 0; i < 2 * (int)std::size(duel::kPlayable); ++i) { Click(ui::CharPrev); Match(lobby, Take()); Render(lobby, NetState::Connected); CHECK(Shows(ui::kCast[ui::g.setup.character[0]].power) && duel::Playable(ui::g.setup.character[0])); }
    CHECK(ui::g.setup.character[0] == 3); // only those that can play online, and round again
    Click(ui::LevelPrev); Click(ui::LevelPrev); Click(ui::LevelPrev); // faster than the frames
    c = Take(); CHECK(c.setup.level.level == 1); Match(lobby, c); lobby.setup.level.level = 0; lobby.setup.level.stage = 0; ++lobby.setup.id;
    Shot("lobby_host", lobby, NetState::Connected); CHECK(Shows("Duel lobby") && Shows("Ready to play") && Shows("when you are both ready") && Shows("Level 1-1  Peggleland"));
    // Chaos Mode: off by default, and one click away. The other settings stay as they are.
    CHECK(Shows("Chaos Mode") && Shows("Off: a normal Duel") && !lobby.setup.rules[duel::Chaos]);
    CHECK(!Click(ui::ChaosOffBtn)); CHECK(!Any(Take()));
    Both(ui::ChaosOnBtn, lobby, NetState::Connected, [](const ui::Commands& d) { return d.chose && !d.agree && d.setup.rules[duel::Chaos] == 1; });
    { View on = lobby; on.setup.rules[duel::Chaos] = 1; ++on.setup.id; Shot("lobby_host_chaos", on, NetState::Connected); CHECK(Shows("The wheel spins every game") && Shows("Normal rules"));
      // Its own page: three rows, which leave the other settings alone.
      CHECK(!Click(ui::ChaosRulesBtn)); CHECK(!Any(Take())); Shot("lobby_host_chaos_setup", on, NetState::Connected);
      CHECK(Shows("Wheels at once") && Shows("Stack effects") && !Shows("Missing every") && !ui::Enabled(ui::RuleBtns + 2 * duel::kChaosRules));
      ui::Commands d;
      const auto step = [&](int row, int times) { for (int i = 0; i < times; ++i) { CHECK(!Click(ui::RuleBtns + 2 * row + 1)); d = Take(); CHECK(d.chose); on.setup.rules = d.setup.rules; ++on.setup.id; Render(on, NetState::Connected); } };
      step(0, 2); step(1, 3); step(2, 1);
      CHECK(on.setup.rules[duel::ChaosEvery] == 2 && on.setup.rules[duel::ChaosWheels] == 3 && on.setup.rules[duel::ChaosStack] == 1 && on.setup.rules[duel::Balls] == NormalRules()[duel::Balls]);
      Shot("lobby_host_chaos_setup_most", on, NetState::Connected); CHECK(Shows("Every turn"));
      CHECK(!Click(ui::BackBtn)); Shot("lobby_host_chaos_most", on, NetState::Connected); CHECK(Shows("8 wheels, every turn, stacking"));
      { const duel::Rules chosen = on.setup.rules; CHECK(!Click(ui::RulesBtn)); Render(on, NetState::Connected); CHECK(Shows("Missing every") && !Shows("Wheels at once")); CHECK(!Click(ui::BackBtn)); Render(on, NetState::Connected); CHECK(ui::g.setup.rules == chosen); }
      CHECK(!Click(ui::ChaosRulesBtn)); Render(on, NetState::Connected); CHECK(!Click(ui::NormalBtn)); d = Take();
      CHECK(d.setup.rules[duel::Chaos] == 1 && d.setup.rules[duel::ChaosEvery] == 0 && d.setup.rules[duel::ChaosWheels] == 0 && d.setup.rules[duel::ChaosStack] == 0);
      on.setup.rules = d.setup.rules; ++on.setup.id; Render(on, NetState::Connected); CHECK(!Click(ui::BackBtn)); Render(on, NetState::Connected); Take();
      CHECK(!Click(ui::ChaosOffBtn)); CHECK(Take().setup.rules == NormalRules()); lobby.setup.id = on.setup.id + 1; Render(lobby, NetState::Connected); Take(); }
    Both(ui::AgreeBtn, lobby, NetState::Connected, [](const ui::Commands& d) { return d.agree && !d.leave && !d.chose; });
    lobby.theyAgreed = true; Shot("lobby_host_friend_ready", lobby, NetState::Connected); CHECK(Shows("Alex is ready.") && ColorOf("Ready!") == ui::kGreen);
    ui::g.focus = ui::AgreeBtn; lobby.theyAgreed = false; lobby.iAgreed = true; Render(lobby, NetState::Connected);
    CHECK(Shows("Waiting for Alex") && !ui::Enabled(ui::AgreeBtn)); CHECK(!Click(ui::AgreeBtn)); CHECK(!Any(Take()));
    CHECK(ui::g.focus == ui::AgreeBtn); CHECK(!Press(VK_RETURN)); CHECK(!Any(Take())); // a second Enter does not leave
    CHECK(!Click(ui::StageNext)); c = Take(); CHECK(c.chose); Match(lobby, c); Render(lobby, NetState::Connected); CHECK(ui::Enabled(ui::AgreeBtn));
    Press(VK_F8); Render(lobby, NetState::Connected); CHECK(!ui::g.panel.w && Shows("F8: menu")); Press(VK_F8); Quiet();
    Both(ui::LeaveBtn, lobby, NetState::Connected, [](const ui::Commands& d) { return d.leave && !d.agree && !d.chose; });

    // ---------------------------------------------------------------- the settings page
    lobby.theyAgreed = lobby.iAgreed = false; ui::g.open = true; Render(lobby, NetState::Connected); CHECK(Shows("Duel rules") && Shows("Normal rules"));
    Quiet(); CHECK(!Click(ui::RulesBtn)); CHECK(!Any(Take())); Render(lobby, NetState::Connected);
    CHECK(ui::g.focus == ui::BackBtn && Shows("Missing every") && !Shows("First shot") && !ui::Enabled(ui::AgreeBtn) && !ui::Enabled(ui::LeaveBtn));
    CHECK(Shows("Alex sees every change at once") && Shows("Back"));
    { // Tab goes everywhere on it
        std::bitset<ui::ItemCount> seen;
        for (int i = 0; i < ui::ItemCount; ++i) { seen[(size_t)ui::g.focus] = true; Press(VK_TAB); }
        for (int i = 0; i < ui::ItemCount; ++i) CHECK(seen[(size_t)i] == ui::Enabled(i));
        CHECK(seen.count() == 2 * duel::kListedRules + 2);
    }
    Shot("settings_host", lobby, NetState::Connected);
    for (int i = 0; i < duel::kListedRules; ++i) for (const int by : {1, -1}) for (int k = 0; k < kRules[i].count; ++k) {
        const int want = (lobby.setup.rules[(size_t)i] + by + kRules[i].count) % kRules[i].count, item = ui::RuleBtns + 2 * i + (by > 0);
        if (k % 2) { ui::g.focus = item; CHECK(!Press(VK_RETURN)); } else CHECK(!Click(item));
        c = Take(); CHECK(c.chose && !c.agree && c.setup.rules[(size_t)i] == want);
        Match(lobby, c); Render(lobby, NetState::Connected); CHECK(!Any(Take()));
        const Option& o = kRules[i].options[want]; CHECK(Shows(i == HeadStart && o.value ? o.brief : o.label));
        if (i == HeadStart && o.value) CHECK(Shows(o.value > 0 ? "Sam +" : "Alex +"));
    }
    CHECK(lobby.setup.rules == NormalRules()); CHECK(!Click(ui::NormalBtn)); CHECK(!Any(Take())); // nothing to undo
    for (const int rule : {(int)GoAgain, (int)Balls, (int)Seconds, (int)RandomLevel}) { Click(ui::RuleBtns + 2 * rule + 1); Match(lobby, Take()); Render(lobby, NetState::Connected); }
    lobby.theyAgreed = true; Shot("settings_changed", lobby, NetState::Connected); CHECK(Shows(" is ready. If you change a rule, you both click Ready again.")); lobby.theyAgreed = false;
    CHECK(!Press(VK_ESCAPE)); CHECK(ui::g.open); Render(lobby, NetState::Connected); CHECK(ui::g.focus == ui::RulesBtn && Shows("First shot") && !Any(Take()));
    // Back in the lobby: what is changed, and no level to choose.
    Shot("lobby_random", lobby, NetState::Connected); CHECK(Shows("no extra go") && Shows("7 balls") && Shows("15 seconds") && Shows("random levels") && Shows("A random level"));
    for (const int item : {ui::StagePrev, ui::StageNext, ui::LevelPrev, ui::LevelNext, ui::OneBtn, ui::OrderBtn}) CHECK(!ui::Enabled(item));
    CHECK(ui::Enabled(ui::HostFirst) && ui::Enabled(ui::JoinerFirst));
    CHECK(!Press(VK_RETURN)); Render(lobby, NetState::Connected); CHECK(Shows("Missing every")); // by the keyboard
    CHECK(!Click(ui::NormalBtn)); c = Take(); CHECK(c.chose && c.setup.rules == NormalRules()); Match(lobby, c); Render(lobby, NetState::Connected);
    Click(ui::RuleBtns); CHECK(!Click(ui::BackBtn)); c = Take(); CHECK(c.chose && !c.setup.rules[GoAgain]); Match(lobby, c); // back at once: the change counts
    Render(lobby, NetState::Connected); CHECK(Shows("First shot") && Shows("no extra go"));
    for (int i = 0; i < 3; ++i) { ui::g.rules = true; Press(VK_F8); CHECK(!ui::g.open && !ui::g.rules); Press(VK_F8); Render(lobby, NetState::Connected); CHECK(Shows("First shot")); }
    for (const int me : {0, 1}) for (const bool wide : {false, true}) for (const bool most : {false, true}) { // the longest of everything
        View v = lobby; v.me = me; v.names = {wide ? longName : "Sam", wide ? longOther : "Alex"}; v.setup.character = {3, 3}; ui::g.setup.character = {3, 3};
        v.setup.rules = most ? duel::Rules{0, 12, 4, 1, 3, 1, 2, 1, 8, 1} : duel::Rules{1, 3, 2, 1, 0, 0, 1, 0, 3, 0};
        v.setup.id = ++lobby.setup.id; ui::g.rules = false; Quiet();
        const std::string end = std::string(me ? "_joiner" : "_host") + (wide ? "_long" : "") + (most ? "_all" : "_some");
        Shot("lobby_rules" + end, v, NetState::Connected); CHECK(Shows("Duel rules") && !Shows("Normal rules") && Shows(most ? "more" : "best of 3"));
        ui::g.rules = true; ui::g.focus = ui::BackBtn; v.theyAgreed = true; Shot("settings" + end, v, NetState::Connected);
        for (int item = ui::RuleBtns; item <= ui::NormalBtn; ++item) CHECK(ui::Enabled(item) == (me == 0) && (ui::g.rects[item].w > 0) == (me == 0));
        CHECK(Shows("100,000") == most && Shows("Best of 3") == !most);
        ui::g.rules = false;
    }
    lobby.setup.rules = NormalRules(); ++lobby.setup.id; lobby.setup.character = {3, 0}; Render(lobby, NetState::Connected); Take(); Quiet();

    Render(off, NetState::Idle); // the same as the joiner, who sees the host's choices but can't change them
    ui::SetSetup(saved); Take();
    View join = lobby; join.me = 1; join.setup = Setup(); join.setup.id = 9; join.setup.level.stage = 1; join.setup.level.level = 2; join.setup.first = 1; join.setup.character = {3, 0};
    Quiet(); Render(join, NetState::Connected); c = Take(); CHECK(c.chose && c.setup.character[1] == 0); Quiet();
    Render(join, NetState::Connected); CHECK(Shows("Splork") && Shows("Space Blast") && Shows("Bjorn")); // their old view of ours changes nothing
    Match(join, c); Shot("lobby_joiner", join, NetState::Connected);
    CHECK(Shows("Level 2-3  Infuriatingly") && Shows("You shoot first") && Shows("One level") && Shows("Alex (you)") && ColorOf("Sam") == kPlayer1Color);
    for (const int item : {ui::StagePrev, ui::StageNext, ui::LevelPrev, ui::LevelNext, ui::HostFirst, ui::JoinerFirst, ui::OneBtn, ui::OrderBtn, ui::ChaosOffBtn, ui::ChaosOnBtn})
        CHECK(!ui::Enabled(item) && !ui::g.rects[item].w);
    CHECK(Shows("Chaos Mode") && Shows("Off")); { View on = join; on.setup.rules[duel::Chaos] = 1; ++on.setup.id; Shot("lobby_joiner_chaos", on, NetState::Connected); CHECK(Shows("On")); ++join.setup.id; ++join.setup.id; }
    join.setup.first = 0; join.setup.inOrder = true; join.setup.level.stage = 5; ++join.setup.id;
    Render(join, NetState::Connected); CHECK(Shows("Sam shoots first") && Shows("in order") && Shows("Level 6-3"));
    Both(ui::CharNext, join, NetState::Connected, [](const ui::Commands& d) { return d.chose; }); CHECK(ui::g.setup.character[1] == 2); // twice
    Both(ui::AgreeBtn, join, NetState::Connected, [](const ui::Commands& d) { return d.agree; });
    for (const int me : {0, 1}) for (const bool a : {false, true}) for (const bool b : {false, true}) { // the longest of everything
        View v = lobby; v.me = me; v.names = {longName, longOther}; v.iAgreed = a; v.theyAgreed = b;
        v.setup.level.stage = 1; v.setup.character = {3, 3}; ui::g.setup.character = {3, 3}; Quiet();
        if (a == b) Render(v, NetState::Connected); else Shot(me ? "lobby_long_joiner" : "lobby_long_host", v, NetState::Connected);
        CHECK(Shows("(you)"));
        v.names = {"", ""}; Render(v, NetState::Connected); CHECK(Shows("Your friend"));
    }
    for (const uint8_t a : duel::kPlayable) for (const int me : {0, 1}) { // every name and power fits, for both players
        View v = lobby; v.me = me; v.names = {"Sam", "Alex"}; v.setup.character = {a, duel::kPlayable[std::size(duel::kPlayable) - 1]};
        ui::g.setup.character = v.setup.character; Quiet();
        if (me) Render(v, NetState::Connected); else Shot("lobby_character_" + std::to_string(a), v, NetState::Connected);
        CHECK(Shows(ui::kCast[a].name) && Shows(ui::kCast[a].power) && Shows("Lord Cinderbottom") && Shows("Fireball"));
    }
    Take(); Quiet();

    // Our own lobby on a server: whoever came can be sent away. Only by its host
    ui::g.viaLobby = true; Quiet(); Shot("lobby_send_away", lobby, NetState::Connected);
    Both(ui::SendAwayBtn, lobby, NetState::Connected, [](const ui::Commands& d) { return d.sendAway && !d.leave && !d.agree && !d.host; });
    // Focus can leave the game before either release arrives. A late
    // mouse-up must never complete the Kick, and new input still works.
    for (UINT lost : {WM_KILLFOCUS, WM_CANCELMODE, WM_ACTIVATEAPP, WM_ACTIVATE}) {
        Quiet(); Take();
        const POINT p = Middle(ui::SendAwayBtn);
        CHECK(!Mouse(WM_LBUTTONDOWN, p.x, p.y, MK_LBUTTON) && !Down('A'));
        CHECK(!ui::OnInput(lost, 0, 0));
        CHECK(!ui::g.held.any() && !ui::g.heldMouse.any() && !ui::g.eatChar);
        CHECK(Up('A') && Mouse(WM_LBUTTONUP, p.x, p.y) && !Any(Take()));
        CHECK(!Click(ui::AgreeBtn) && Take().agree);
    }
    {
        const POINT p = Middle(ui::SendAwayBtn);
        CHECK(!Mouse(WM_LBUTTONDOWN, p.x, p.y, MK_LBUTTON) && !Down('A'));
        CHECK(!ui::OnInput(WM_CAPTURECHANGED, 0, 0));
        CHECK(!Up('A') && Mouse(WM_LBUTTONUP, p.x, p.y) && !Any(Take()));
    }
    // The guest changed while the mouse was down. There may be no picture
    // between the two lobbies, even when they have the same name.
    for (const int item : {ui::SendAwayBtn, ui::AgreeBtn}) {
        Quiet(); Take();
        const POINT p = Middle(item);
        CHECK(!Mouse(WM_LBUTTONDOWN, p.x, p.y, MK_LBUTTON) && ui::g.pressed == item);
        ui::See(wait, NetState::Listening);
        Render(lobby, NetState::Connected);
        CHECK(!Mouse(WM_LBUTTONUP, p.x, p.y));
        CHECK(!Click(item));                             // still settling
        c = Take(); CHECK(!c.sendAway && !c.agree);
        Quiet(); CHECK(!Click(item));
        c = Take(); CHECK(item == ui::SendAwayBtn ? c.sendAway : c.agree);
    }
    { View me = lobby; me.me = 1; Render(me, NetState::Connected); CHECK(!ui::Enabled(ui::SendAwayBtn) && !ui::g.rects[ui::SendAwayBtn].w); }
    ui::g.viaLobby = false; Render(lobby, NetState::Connected); CHECK(!ui::Enabled(ui::SendAwayBtn) && !ui::g.rects[ui::SendAwayBtn].w); Take(); Quiet();
    // ---------------------------------------------------------------- the lobby for pool
    {
        View host = lobby; host.me = 0; host.names = {"Sam", "Alex"}; host.setup.pool = false; host.iAgreed = host.theyAgreed = false; ++host.setup.id;
        Quiet(); Render(host, NetState::Connected); CHECK(!Any(Take()) && Shows("Duel") && Shows("8-ball pool") && ui::Enabled(ui::PoolGameBtn));
        CHECK(!Click(ui::DuelGameBtn)); CHECK(!Any(Take()));                // already chosen
        CHECK(!Click(ui::PoolGameBtn)); c = Take(); CHECK(c.chose && c.setup.pool && !c.agree); Match(host, c);
        Shot("pool_lobby_host", host, NetState::Connected);
        CHECK(Shows("Sam (you)") && Shows("Alex") && Shows("Chance decides who breaks first") && Shows("Ready to play") && !Shows("Level") && !Shows("Your character"));
        for (const int item : {ui::CharNext, ui::StageNext, ui::LevelNext, ui::HostFirst, ui::OneBtn}) CHECK(!ui::Enabled(item) && !ui::g.rects[item].w);
        host.theyAgreed = true; Shot("pool_lobby_host_friend_ready", host, NetState::Connected); CHECK(Shows("Alex is ready."));
        host.theyAgreed = false;
        Both(ui::AgreeBtn, host, NetState::Connected, [](const ui::Commands& d) { return d.agree && !d.chose; });
        Both(ui::LeaveBtn, host, NetState::Connected, [](const ui::Commands& d) { return d.leave; });
        ui::g.open = true; Quiet(); Render(host, NetState::Connected);
        CHECK(!Click(ui::DuelGameBtn)); c = Take(); CHECK(c.chose && !c.setup.pool); Match(host, c); Render(host, NetState::Connected); CHECK(Shows("Level") && Shows("Your character"));
        Render(off, NetState::Idle); Take();
        View guest = host; guest.me = 1; guest.setup.pool = true; ++guest.setup.id; Quiet(); ui::g.open = true;
        Render(guest, NetState::Connected); Match(guest, Take()); Quiet();
        Shot("pool_lobby_joiner", guest, NetState::Connected); CHECK(Shows("Sam has chosen 8-ball pool") && Shows("Sam can change the table"));
        CHECK(!ui::Enabled(ui::DuelGameBtn) && !ui::Enabled(ui::PoolGameBtn) && !ui::g.rects[ui::PoolGameBtn].w && ui::Enabled(ui::AgreeBtn));
        Both(ui::AgreeBtn, guest, NetState::Connected, [](const ui::Commands& d) { return d.agree && !d.chose; });
        for (const int me : {0, 1}) for (const bool ready : {false, true}) {
            View v = guest; v.me = me; v.names = {longName, longOther}; v.iAgreed = v.theyAgreed = ready; ++v.setup.id; ui::g.open = true; Quiet();
            Shot(std::string(me ? "pool_lobby_long_joiner" : "pool_lobby_long_host") + (ready ? "_ready" : ""), v, NetState::Connected);
        }
        // The game itself is on another screen, which asks us only to keep up
        View on = guest; on.names = {"Sam", "Alex"}; on.phase = Phase::Pool; Quiet(); Render(on, NetState::Connected); CHECK(!ui::g.open && !ui::g.panel.w && Shows("Your pool game is on") && !Shows("turn"));
        View done = on; done.phase = Phase::Over; done.winner = 1; done.wins = {1, 2}; done.iAgreed = done.theyAgreed = false; Quiet(); Render(done, NetState::Connected); Quiet();
        Shot("pool_result_joiner", done, NetState::Connected); CHECK(Shows("You win!") && Shows("Games won: 2") && Shows("Play again") && Shows("Again: 8-ball pool"));
        done.me = 0; Quiet(); Shot("pool_result_host", done, NetState::Connected); CHECK(Shows("Alex wins!"));
        done.setup.pool = false; ++done.setup.id; Quiet(); Render(done, NetState::Connected); CHECK(Shows("Play Duel") && Shows("Next: "));
        Both(ui::ChangeBtn, done, NetState::Connected, [](const ui::Commands& d) { return !Any(d); });
        Render(off, NetState::Idle); ui::SetSetup(saved); Take(); Quiet(); ui::Open(false);
        Render(lobby, NetState::Connected); Take(); Quiet();
    }

    // Guests get the exact title and instructions and cannot change the host's selection.
    {
        View host = lobby;
        host.me = 0; host.names = {"Sam", "Alex"}; host.setup.pool = false;
        host.iAgreed = host.theyAgreed = false;
        Render(host, NetState::Connected); Quiet(); Take();
        Shot("online_host", host, NetState::Connected);
        CHECK(ui::Enabled(ui::PoolGameBtn) && Shows("8-ball pool"));
        CHECK(Shows("< Stage") && Shows("Stage >") && Shows("< Level") && Shows("Level >"));
        Both(ui::PoolGameBtn, host, NetState::Connected, [](const ui::Commands& d) {
            return d.chose && d.setup.pool && !d.agree && !d.host;
        });
        ui::g.viaLobby = true;
        {
            host.setup.pool = true; ++host.setup.id;
            Quiet(); Shot("pool_host", host, NetState::Connected);
            CHECK(Shows("8-ball pool") && Shows("Kick"));
            CHECK(!ui::Enabled(ui::LevelNext) && !ui::Enabled(ui::RulesBtn));
            Take();
            View guest = host; guest.me = 1; guest.theyAgreed = true;
            Shot("pool_guest", guest, NetState::Connected);
            CHECK(Shows("Sam has chosen") && Shows("Sam is ready") && !ui::Enabled(ui::PoolGameBtn));
            CHECK(!ui::g.rects[ui::PoolGameBtn].w && !ui::Enabled(ui::CharNext));
            Both(ui::AgreeBtn, guest, NetState::Connected, [](const ui::Commands& d) { return d.agree && !d.chose; });
            // No picture of the new choice was on screen at mouse-down.
            // A fresh offer of the same choice, however, is harmless.
            for (bool same : {false, true}) {
                Quiet(); Render(guest, NetState::Connected); Take();
                const POINT p = Middle(ui::AgreeBtn);
                CHECK(!Mouse(WM_LBUTTONDOWN, p.x, p.y, MK_LBUTTON));
                View offered = guest; ++offered.setup.id;
                if (!same) offered.setup.pool = false;
                Render(offered, NetState::Connected);
                CHECK(!Mouse(WM_LBUTTONUP, p.x, p.y));
                CHECK(Take().agree == same);
                CHECK(!Click(ui::AgreeBtn) && Take().agree);
            }
            guest.names = {longName, longOther};
            Shot("pool_long_guest", guest, NetState::Connected);
            Take(); Quiet(); Render(host, NetState::Connected);
            CHECK(!Click(ui::DuelGameBtn)); c = Take();
            CHECK(c.chose && !c.setup.pool);
        }
        ui::g.viaLobby = false;
        Render(off, NetState::Idle); Take(); Quiet(); ui::SetSetup(saved); ui::Open(false);
        Render(lobby, NetState::Connected); Take(); Quiet();
    }

    // ---------------------------------------------------------------- during a game
    View play = lobby; play.iAgreed = play.theyAgreed = true; play.setup.level = LevelRef(); play.setup.inOrder = false; play.phase = Phase::Loading;
    Render(play, NetState::Connected); CHECK(!ui::g.open && !ui::g.panel.w && Shows("Getting the level ready"));
    Shot("turn_loading", play, NetState::Connected);
    const struct { Phase phase; int me, shooter, turn; } turns[] = {
        {Phase::MyTurn, 0, 0, 0}, {Phase::TheirTurn, 0, 1, 1}, {Phase::MyTurn, 1, 1, 1}, {Phase::TheirTurn, 1, 0, 0},
        {Phase::Settling, 0, 0, 0}, {Phase::Settling, 0, 1, 1}, {Phase::Settling, 1, 0, 0}, {Phase::Settling, 1, 1, 1}};
    for (const auto& t : turns) {
        play.phase = t.phase; play.me = t.me; play.shooter = t.shooter; play.repairs = 7; play.score = {{{123456, 7}, {98765, 6}}};
        for (const bool wide : {false, true}) {
            play.names = {wide ? longName : "Sam", wide ? longOther : "Alex"};
            Render(play, NetState::Connected);
            CHECK(Shows("Your") == (t.me == t.turn) && Shows("turn") && (wide || t.me == t.turn || Shows(t.turn ? "Alex's" : "Sam's")));
            for (const Call& d : g_calls) { // only the ornament at that player's side, where no level has a peg
                CHECK(d.y + d.h <= 52 && (t.turn ? d.x >= 722 : d.x + d.w <= 78));
                CHECK(!d.text || (d.s.find("123") == std::string::npos && d.s.find("987") == std::string::npos && d.s.find('7') == std::string::npos));
            }
            CHECK(ui::g.rects[ui::LeaveBtn].w == 0);
        }
        CHECK(Click(400, 300) && Click(40, 20) && Press(VK_RETURN) && Press(VK_TAB)); // all of it is the game's
    }
    play.names = {"Sam", "Alex"}; play.me = 0;
    play.phase = Phase::MyTurn; play.shooter = 0; Shot("turn_mine", play, NetState::Connected);
    {   // Chaos Mode: the name of the effect, all game long, but not before the wheel has shown it
        View on = play; on.setup.rules[duel::Chaos] = 1; on.setup.level.seed = 7;
        const pvp::chaos::Info& effect = pvp::chaos::kEffects[pvp::chaos::LightsOut];
        g_active = 1u << pvp::chaos::LightsOut;
        Render(play, NetState::Connected); CHECK(!Shows(effect.first));
        Shot("turn_chaos", on, NetState::Connected); CHECK(Shows(effect.first) && Shows(effect.second));
        g_wheel = true; Render(on, NetState::Connected); CHECK(!Shows(effect.first)); g_wheel = false;
        g_active |= 1u << pvp::chaos::BumperCars; Shot("turn_chaos_two", on, NetState::Connected); CHECK(Shows(effect.first) && Shows("Bumper Cars"));
        g_active = 0xFF; Shot("turn_chaos_many", on, NetState::Connected); CHECK(!Shows(effect.first) && Shows("8 effects at once!"));
        g_active = 1u << pvp::chaos::LightsOut;
        on.phase = Phase::Loading; Render(on, NetState::Connected); CHECK(!Shows(effect.first) && !Shows("Getting the level ready"));
        Render(play, NetState::Connected);
    }
    play.phase = Phase::TheirTurn; play.shooter = 1; Shot("turn_theirs", play, NetState::Connected);
    play.slow = true; Shot("turn_slow", play, NetState::Connected); CHECK(Shows("Waiting for Alex"));
    play.names = {longName, longOther}; Shot("turn_slow_long", play, NetState::Connected); play.slow = false;
    // Seconds to shoot, in place of "turn".
    const struct { int ms; const char* text; uint32_t color; } clocks[] = {{60000, "1:00", ui::kWhite}, {59001, "1:00", ui::kWhite}, {59000, "0:59", ui::kWhite},
        {10001, "0:11", ui::kWhite}, {5001, "0:06", ui::kWhite}, {5000, "0:05", ui::kRed}, {1, "0:01", ui::kRed}, {0, "0:00", ui::kRed}};
    play.names = {"Sam", "Alex"};
    for (const auto& k : clocks) for (const int who : {0, 1}) {
        play.shooter = who; play.phase = who ? Phase::TheirTurn : Phase::MyTurn; play.timeLeft = k.ms; Render(play, NetState::Connected);
        CHECK(Shows(k.text) && !Shows("turn") && ColorOf(k.text) == (who && k.color != ui::kRed ? ui::kDim : k.color));
        if (k.ms == 59000 || k.ms == 5000) Shot(std::string(who ? "turn_theirs_" : "turn_mine_") + (k.ms == 5000 ? "5s" : "59s"), play, NetState::Connected);
    }
    play.timeLeft = -1;
    // Another go by the bucket: said once, in the middle, and only for a moment.
    for (const bool wide : {false, true}) for (const int me : {0, 1}) {
        play.names = {wide ? longName : "Sam", wide ? longOther : "Alex"};
        play.me = me; play.shooter = 1; play.phase = me ? Phase::MyTurn : Phase::TheirTurn;
        play.again = false; ++play.turn; Render(play, NetState::Connected); CHECK(!Shows("Bucket!"));
        play.again = true; ++play.turn; Render(play, NetState::Connected);
        ui::g.againSince -= 1000; Shot(wide ? me ? "again_long_mine" : "again_long" : me ? "again_mine" : "again_theirs", play, NetState::Connected);
        CHECK(Shows(me ? "Bucket! Go again" : "goes again") && (me || wide || Shows("Bucket! Alex goes again")));
        ui::g.againSince -= ui::kAgainMs; Render(play, NetState::Connected); CHECK(!Shows("Bucket!"));
        ++play.turn; Render(play, NetState::Connected); CHECK(Shows("Bucket!"));     // and again
        play.phase = Phase::Loading; play.turn = 0; Render(play, NetState::Connected); CHECK(!Shows("Bucket!"));
    }
    play.again = false; play.me = 0; play.phase = Phase::TheirTurn; Render(play, NetState::Connected);
    play.names = {"Sam", "Alex"};
    ui::Notice("Alex has left the level, so you have won this game"); Render(play, NetState::Connected); Shot("notice", play, NetState::Connected); Quiet();
    // F8 during a game asks before leaving.
    CHECK(!Press(VK_F8)); Shot("ask", play, NetState::Connected); CHECK(Shows("Alex wins if you leave") && ui::g.focus == ui::KeepBtn);
    Both(ui::KeepBtn, play, NetState::Connected, [](const ui::Commands& d) { return !Any(d); }); CHECK(!ui::g.open);
    CHECK(!Press(VK_F8)); Both(ui::QuitBtn, play, NetState::Connected, [](const ui::Commands& d) { return d.leave; });
    ui::g.open = true; play.names = {longName, longOther}; Render(play, NetState::Connected); play.names = {"Sam", "Alex"}; ui::Open(false);

    // ---------------------------------------------------------------- results
    View over = play; over.phase = Phase::Over; over.iAgreed = over.theyAgreed = false; over.winner = 0; over.wins = {2, 1};
    g_fever = true; Render(over, NetState::Connected); CHECK(!ui::g.panel.w); g_fever = false; // let the end of the shot play
    Render(over, NetState::Connected); CHECK(Shows("You win!") && Shows("123,456") && Shows("98,765") && Shows("Games won: 2") && Shows("Games won: 1"));
    CHECK(!Click(ui::AgreeBtn)); CHECK(!Press(VK_RETURN)); CHECK(!Any(Take())); // meant for the last shot
    Quiet(); Shot("result_win", over, NetState::Connected); CHECK(Shows("Play again") && Shows("Again: 1-1"));
    const ui::Rect playAgain = ui::g.rects[ui::AgreeBtn], change = ui::g.rects[ui::ChangeBtn], leave = ui::g.rects[ui::LeaveBtn];
    CHECK(playAgain.w > change.w && change.w == leave.w);
    CHECK(playAgain.x + playAgain.w + 8 == change.x && change.x + change.w + 8 == leave.x);
    Both(ui::AgreeBtn, over, NetState::Connected, [](const ui::Commands& d) { return d.agree && !d.leave; });
    CHECK(Press('A') && Chr('a') && Click(5, 5)); // no menu: only the keys that choose a button
    over.winner = 1; over.theyAgreed = true; Shot("result_loss", over, NetState::Connected); CHECK(Shows("Alex wins!") && Shows("Alex is ready."));
    over.iAgreed = true; over.theyAgreed = false; Render(over, NetState::Connected); CHECK(!ui::Enabled(ui::AgreeBtn) && Shows("Waiting for Alex")); over.iAgreed = false;
    over.winner = -1; Shot("result_tie", over, NetState::Connected); CHECK(Shows("It's a tie!"));
    // In order: the next level, whether or not the match has already moved on.
    over.winner = 0; over.setup.inOrder = play.setup.inOrder = true; Render(play, NetState::Connected); Quiet();
    Render(over, NetState::Connected); Quiet(); Shot("result_next", over, NetState::Connected); CHECK(Shows("Next level") && Shows("Next: 1-2  Slip"));
    { View moved = over; ++moved.setup.id; moved.setup.level.level = 1; Render(moved, NetState::Connected); CHECK(Shows("Next level") && Shows("Next: 1-2  Slip"));
      moved.setup.level.level = 0; Render(moved, NetState::Connected); CHECK(Shows("Play again") && Shows("Again: 1-1")); } // the host chose it again
    { // A match of several games, with other settings.
        View v = over; v.setup.inOrder = false; v.setup.rules = {1, 0, 2, 0, 2, 0, 1, 1, 1}; v.toWin = 2; v.series = {1, 0}; v.winner = 0;
        Render(play, NetState::Connected); Render(v, NetState::Connected); Quiet();
        Shot("result_match_goes_on", v, NetState::Connected);
        CHECK(Shows("You win!") && Shows("Next game") && Shows("Won in this match: 1") && Shows("Won in this match: 0") && Shows("Next: a random level") && Shows("3 balls"));
        v.series = {1, 2}; v.winner = 1; Shot("result_match_lost", v, NetState::Connected); CHECK(Shows("Alex wins the match!") && Shows("Play again"));
        v.series = {2, 1}; v.winner = 0; Render(v, NetState::Connected); CHECK(Shows("You win the match!"));
        v.series = {1, 1}; v.winner = -1; Render(v, NetState::Connected); CHECK(Shows("It's a tie!") && Shows("Next game"));
        v.setup.rules = {0, 12, 4, 1, 3, 1, 2, 1, 8}; v.toWin = 3; v.series = {2, 3}; v.winner = 1; v.names = {longName, longOther}; v.theyAgreed = true;
        Shot("result_match_long", v, NetState::Connected); CHECK(Shows("wins the match!") && Shows("more"));
        v.end = End::Left; Render(v, NetState::Idle); CHECK(!Shows("more"));
        Render(play, NetState::Connected); Render(over, NetState::Connected); Quiet();
    }
    // "Change" opens the lobby; the level offered there is the next one.
    Both(ui::ChangeBtn, over, NetState::Connected, [](const ui::Commands& d) { return !Any(d); });
    ui::g.open = true; Quiet(); Shot("result_change", over, NetState::Connected); CHECK(Shows("Level 1-2") && ui::Enabled(ui::StageNext) && Shows("Next level"));
    CHECK(!Click(ui::LevelNext)); c = Take(); CHECK(c.chose && c.setup.level.level == 2); Match(over, c); Render(over, NetState::Connected); CHECK(Shows("Level 1-3"));
    Both(ui::LeaveBtn, over, NetState::Connected, [](const ui::Commands& d) { return d.leave; }); CHECK(!ui::g.open);
    for (const int me : {0, 1}) for (const int won : {0, 1, -1}) {
        View v = over; v.me = me; v.winner = (int8_t)won; v.names = {longName, longOther}; v.wins = {999, 999}; v.setup.level.stage = 1;
        v.score = {{{2147483647, 0}, {-5, 0}}}; Quiet();
        if (me == 0 && won == 1) Shot("result_long", v, NetState::Connected); else Render(v, NetState::Connected);
        CHECK(won != 1 - me || Shows("wins!"));
    }
    over.end = End::Left; Shot("result_friend_left", over, NetState::Idle); CHECK(!ui::Enabled(ui::AgreeBtn) && Shows("Alex left the game."));
    Both(ui::LeaveBtn, over, NetState::Idle, [](const ui::Commands& d) { return d.leave; });

    // How it can end.
    const struct { End end; const char *file, *title, *text; } ends[] = {
        {End::None, "ended_other", "Game over", "ended"}, {End::Dropped, "ended_dropped", "Connection lost", "connection to Alex was lost"},
        {End::Left, "ended_left", "Your friend left", "Alex left the game"}, {End::Refused, "ended_refused", "Can't play", "same version"},
        {End::OutOfStep, "ended_out_of_step", "Game stopped", "Nobody loses"}};
    for (const auto& e : ends) {
        View v = play; v.phase = Phase::Ended; v.end = e.end; Quiet();
        Render(play, NetState::Connected); Render(v, NetState::Idle); Quiet();
        Shot(e.file, v, NetState::Idle); CHECK(Shows(e.title));
        std::string said = Said(ui::kWhite); CHECK(said.find(e.text) != std::string::npos);
        Both(ui::LeaveBtn, v, NetState::Idle, [](const ui::Commands& d) { return d.leave; }); CHECK(!ui::g.open); // after a game: no menu
        v.names = {longName, longOther}; Render(v, NetState::Idle);
        v.endText = "Your friend has another version of the mod. Please both download the newest one."; Render(v, NetState::Idle);
        said = Said(ui::kWhite); CHECK(said.find(v.endText) != std::string::npos);
        ui::g.open = true; Render(v, NetState::Idle); // the menu says it too, and everything in it works
        CHECK(Said(v.end == End::Left ? ui::kWhite : ui::kRed).find("Please both download the newest one.") != std::string::npos && ui::Enabled(ui::HostBtn) && ui::Enabled(ui::JoinBtn));
        ui::g.open = false;
    }
    for (const int key : {VK_F8, VK_ESCAPE}) { // closing the menu that says why: that is read, nothing else follows
        View v = play; Render(v, NetState::Connected); v.phase = Phase::Ended; v.end = End::Dropped; Render(v, NetState::Idle);
        CHECK(!ui::g.open && !Take().leave); ui::Open(true); Render(v, NetState::Idle); Quiet();
        CHECK(!Press(key)); CHECK(Take().leave && !ui::g.open);
        v = View(); Render(v, NetState::Idle); CHECK(!Press(VK_F8)); CHECK(ui::g.open && !Press(key)); CHECK(!Take().leave && !ui::g.open);
    }
    // The match ends, the level closes and the menu says why, all before the next picture (Peggle was
    // minimized or hung): the menu stays. Whether it was open during the game or not, and from any phase.
    for (const Phase from : {Phase::Loading, Phase::MyTurn, Phase::TheirTurn, Phase::Over})
        for (const End end : {End::None, End::Dropped, End::Left, End::Refused, End::OutOfStep}) for (const bool open : {false, true}) {
            View v = play; v.phase = Phase::Lobby; Render(v, NetState::Connected); v.phase = from; Render(v, NetState::Connected);
            CHECK(!ui::g.open); if (open) { Quiet(); CHECK(!Press(VK_F8) && ui::g.open); ui::Draw(nullptr, v, NetState::Connected, ""); }
            Take(); v.phase = Phase::Ended; v.end = end; ui::Open(true); Render(v, NetState::Idle);
            CHECK(ui::g.open && ui::Where() == ui::Screen::Connect && !ui::Enabled(ui::AgreeBtn));
            const POINT p = Middle(ui::HostBtn); CHECK(!Click(p.x, p.y) && !Any(Take())); // it has only just appeared
            Render(v, NetState::Idle); Quiet(); CHECK(ui::g.open && !Press(VK_F8)); CHECK(Take().leave && !ui::g.open);
            Render(v, NetState::Idle); CHECK(!ui::g.open);
        }
    // Seen in time, the end still closes the question or the lobby that was open, for its own panel.
    for (const bool asked : {false, true}) {
        View v = play; Render(v, NetState::Connected); if (asked) ui::Open(true); Render(v, NetState::Connected); CHECK(ui::g.open == asked);
        v.phase = Phase::Ended; v.end = End::Dropped; Render(v, NetState::Idle); CHECK(!ui::g.open && ui::Where() == ui::Screen::Ended);
    }
    // A result or a new game closes the menu even if it was opened since the last picture.
    for (const Phase to : {Phase::Loading, Phase::MyTurn, Phase::TheirTurn, Phase::Over}) for (const bool open : {false, true}) {
        View v = play; if (to == Phase::Over) Render(v, NetState::Connected); else { v.phase = Phase::Lobby; Render(v, NetState::Connected); }
        ui::Open(open); ui::Open(true); v.phase = to; Render(v, NetState::Connected); CHECK(!ui::g.open);
        CHECK(ui::Where() == (to == Phase::Over ? ui::Screen::Result : ui::Screen::Nothing));
        v.phase = Phase::Ended; v.end = End::Left; Render(v, NetState::Idle); CHECK(!ui::g.open); // and nothing of that is left for later
    }
    { View v; Render(v, NetState::Idle); Take(); ui::Open(false); }
    { // The level could not be opened: the lobby says so until both are ready.
        View v = play; Render(v, NetState::Connected); v.phase = Phase::Lobby; v.theyAgreed = v.iAgreed = false; v.endText = "No such level.";
        for (int i = 0; i < 5; ++i) Render(v, NetState::Connected);
        CHECK(ui::g.open && Shows("No such level.")); v.iAgreed = true; Render(v, NetState::Connected); CHECK(!Shows("No such level."));
    }
    { // Refused before any game: OK leads back to the fields.
        View v; Render(v, NetState::Idle); v.phase = Phase::Ended; v.end = End::Refused; Render(v, NetState::Idle); Quiet();
        CHECK(!Press(VK_RETURN)); CHECK(Take().leave && ui::g.open); }

    { // The next player can join before there is time for a waiting screen.
        Quiet();
        ui::See(lobby, NetState::Connected);
        ui::Notice("Code copied");
        ui::Notice("Sharp Pictures: on", true);
        View offer = lobby;
        offer.iAgreed = true;
        offer.theyAgreed = false;
        ui::Notice("Alex joined", false, ui::NoticeLife::Lobby);
        ui::Notice("Waiting for Alex", false, ui::NoticeLife::IAgreed);
        ui::See(offer, NetState::Connected);
        ++offer.setup.id; // a new id may still confirm the same choice
        ui::See(offer, NetState::Connected);
        CHECK(ui::g.notices.size() == 4);
        // A different offer may already have a Ready from the other side.
        offer.iAgreed = false;
        offer.theyAgreed = true;
        ui::Notice("Alex is ready", false, ui::NoticeLife::TheyAgreed);
        ui::See(offer, NetState::Connected);
        CHECK(ui::g.notices.size() == 4 && ui::g.notices.back().text == "Alex is ready");
        offer.theyAgreed = false;
        ui::See(offer, NetState::Connected);
        CHECK(ui::g.notices.size() == 3 && ui::g.notices.back().text == "Alex joined");
        ui::Notice("Alex is ready", false, ui::NoticeLife::TheyAgreed);
        ui::See(wait, NetState::Listening);
        ui::Notice("Sam is ready", false, ui::NoticeLife::TheyAgreed); // another goes before the next draw
        ui::See(wait, NetState::Listening);
        ui::See(lobby, NetState::Connected);
        CHECK(ui::g.notices.size() == 2 && ui::g.notices.front().text == "Code copied" &&
              ui::g.notices.back().text == "Sharp Pictures: on");
        Quiet();
    }
    // ---------------------------------------------------------------- the window
    LoadWidths(nullptr);
    for (int i = 0; i < 9; ++i) ui::Notice("notice " + std::to_string(i));
    Render(off, NetState::Idle); CHECK(ui::g.notices.size() == ui::kMaxNotices && Shows("notice 3") && !Shows("notice 5"));
    DestroyWindow(g_wnd); CHECK(!ui::g.hwnd && ui::g_hooks.empty());
    g_wnd = NewWindow(); ui::Draw(nullptr, off, NetState::Idle, ""); CHECK(ui::g.hwnd == g_wnd); // found again by itself
    const bool was = ui::g.open; CHECK(!Press(VK_F8)); CHECK(ui::g.open != was);
    g_laterNext = (WNDPROC)SetWindowLongPtrA(g_wnd, GWLP_WNDPROC, (LONG_PTR)LaterProc);
    ui::Shutdown(); CHECK(Press(VK_F8) && !ui::g.open); // someone hooked after us: still passes through
    DestroyWindow(g_wnd); CHECK(ui::g_hooks.empty());
    g_wnd = NewWindow(); ui::Init(g_wnd); ui::Shutdown(); CHECK(GetWindowLongPtrA(g_wnd, GWLP_WNDPROC) == original);
    printf("%d passed, %d failed\n", g_passed, g_failed);
    return g_failed != 0;
}
#ifdef _MSC_VER
#pragma optimize("", on)
#endif
