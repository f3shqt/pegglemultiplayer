// Tests ui.cpp against a hidden window and a recording renderer.
// Usage: test_ui [output folder] [800x600 32-bit BMP to draw on] [font widths]
// The folder gets a BMP of the plain look and a list of drawing calls for each
// picture, so that a local tool can redraw it with the player's own copy of the game.
#define NOMINMAX
#include <windows.h>
#undef DrawText
#include <string>
static std::string g_clip; // stands in for the real clipboard, which the test never touches
static bool FakeClipboard(std::string& out) { out = g_clip; return !out.empty(); }
static bool FakeCopy(const std::string& s) { g_clip = s; return true; }
#define PVP_UI_READ_CLIPBOARD FakeClipboard
#define PVP_UI_WRITE_CLIPBOARD FakeCopy
#include "../src/ui.cpp"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <limits>
using namespace pvp;

enum Kind { Fill, Label, Picture };
struct Call { Kind kind; bool text; int x, y, w, h; std::string s; uint32_t color; int what, row; };
static std::vector<Call> g_calls;
static bool g_haveArt = false;      // does the game have its pictures loaded?
static bool g_mouseKnown = true, g_fever = false;
static int g_clicks;
static int g_offsetX, g_scale = 1;  // where the window shows the game
static bool g_mainMenu = false;     // is Peggle's main menu showing, with nothing on it?
static bool g_menuClick = false;    // its "Multiplayer" button was clicked
static int g_duels = 0;             // times Peggle's own Duel was opened
static int g_widths[15][128];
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
    g_calls.push_back({Label, true, x, y, std::max(1, TextWidth(s, size)), 16, s, c, (int)size, 0});
    SetTextColor(g_dc, RGB((c >> 16) & 255, (c >> 8) & 255, c & 255));
    TextOutA(g_dc, x, y, s.c_str(), (int)s.size());
}
bool DrawArt(void*, Art art, int row, int x, int y, int w, int h, uint32_t tint) {
    static const int least[7][2] = {{164, 166}, {40, 40}, {22, 22}, {114, 34}, {80, 27}, {1, 1}, {1, 1}};
    static const int rows[7] = {1, 1, 1, 3, 3, 8, 1};
    CHECK(row >= 0 && row < rows[(int)art]);
    if (!g_haveArt || w < least[(int)art][0] || h < least[(int)art][1]) return false;
    CHECK(art != Art::Button || h == 34);
    CHECK(art != Art::Toggle || h == 27);
    g_calls.push_back({Picture, false, x, y, w, h, "", tint, (int)art, row});
    return true;
}
void PlayClick() { ++g_clicks; }
bool MouseToScreen(int cx, int cy, int& x, int& y) {
    if (g_mouseKnown) { x = (cx - g_offsetX) / g_scale; y = cy / g_scale; }
    return g_mouseKnown;
}
bool FeverShowing() { return g_fever; }
std::string LevelName(int stage, int level) { return stage == 5 ? "" : "Test Name " + std::to_string(stage * 5 + level); }
bool TakeMenuClick() { return std::exchange(g_menuClick, false); }
bool CanOpenDuel() { return g_mainMenu; }
void OpenDuel() { ++g_duels; }
}}

static bool InBounds() {
    for (const Call& c : g_calls)
        if (c.x < 0 || c.y < 0 || c.w <= 0 || c.h <= 0 || c.x + c.w > 800 || c.y + c.h > 600) {
            printf("  out of bounds: %d,%d %dx%d '%s'\n", c.x, c.y, c.w, c.h, c.s.c_str());
            return false;
        }
    return true;
}
static uint32_t ColorOf(const char* s) { // of this text, or else the first one containing it
    for (const Call& c : g_calls) if (c.text && c.s == s) return c.color;
    for (const Call& c : g_calls) if (c.text && c.s.find(s) != std::string::npos) return c.color;
    return 0;
}
static int Contrast(uint32_t a, uint32_t b) { // WCAG contrast ratio, times 10
    const auto lum = [](uint32_t c) {
        double l = 0; const double k[] = {.0722, .7152, .2126};
        for (int i = 0; i < 3; ++i) {
            const double s = ((c >> (8 * i)) & 255) / 255.0;
            l += k[i] * (s <= .03928 ? s / 12.92 : std::pow((s + .055) / 1.055, 2.4));
        }
        return l + .05;
    };
    const double x = lum(a), y = lum(b);
    return (int)(10 * std::max(x, y) / std::min(x, y));
}
static bool Shows(const char* s) {
    for (const Call& c : g_calls) if (c.text && c.s.find(s) != std::string::npos) return true;
    return false;
}
static int CountPegs(uint32_t color) {
    int n = 0;
    // Orange is 4x4, blue 2x2; the ring and the plus start with a bar 6 wide.
    const int w = color == ui::kMiniBlue ? 2 : color == ui::kMiniOrange ? 4 : 6;
    for (const Call& c : g_calls) n += c.kind == Fill && c.w == w && c.y > 54 && c.y < 134 && c.color == color;
    return color == ui::kMiniPurple ? n / 2 : n; // top and bottom of the ring
}
static int MiniAt() { // left edge of the small board, 0 if there is none
    for (const Call& c : g_calls) if (c.kind == Fill && c.color == ui::kMiniBack) return c.x - 1;
    return 0;
}
static int Row(int item) { // which look the button was drawn with: normal, over, down
    const ui::Rect& r = ui::g.rects[item];
    for (const Call& c : g_calls)
        if (c.kind == Picture && c.what == (int)game::Art::Button && c.x == r.x && c.y == r.y) return c.row;
    return -1;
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
    return CreateWindowA("PvpUiTest", "t", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, nullptr, nullptr,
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

static std::vector<uint32_t> g_photo; // a real screenshot, if one was given
static void LoadPhoto(const char* path) {
    FILE* f = nullptr;
    if (fopen_s(&f, path, "rb") || !f) return;
    BITMAPFILEHEADER h; BITMAPINFOHEADER b;
    if (fread(&h, sizeof h, 1, f) == 1 && fread(&b, sizeof b, 1, f) == 1 && b.biBitCount == 32 &&
        b.biWidth == 800 && std::abs(b.biHeight) == 600) {
        g_photo.resize(800 * 600);
        for (int y = 0; y < 600; ++y) {
            const int row = b.biHeight > 0 ? 599 - y : y;
            fseek(f, (long)h.bfOffBits + row * 3200, SEEK_SET);
            if (fread(&g_photo[y * 800], 4, 800, f) != 800) { g_photo.clear(); break; }
        }
    }
    fclose(f);
}
static void Backdrop() {
    if (!g_photo.empty()) { std::copy(g_photo.begin(), g_photo.end(), g_px); return; }
    for (int y = 0; y < 600; ++y) for (int x = 0; x < 800; ++x)
        g_px[y * 800 + x] = 0x305070 + ((uint32_t)(y / 8) << 8) + (uint32_t)(x / 16);
}
static void Render(const MatchView& v, NetState n, const std::string& e = "") {
    g_calls.clear(); Backdrop();
    ui::Draw(nullptr, v, n, e);
    CHECK(InBounds());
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
// The same screen twice: plain, and as calls that use Peggle's pictures.
static void Shot(const std::string& name, const MatchView& v, NetState n, const std::string& e = "") {
    for (ui::TimedNotice& t : ui::g.notices) if (t.shown) t.shown = GetTickCount64() - 500; // past the fade
    ui::g.flash = ui::None; ui::g.popSince = 0; ui::g.mouseX = -1;
    Render(v, n, e); Save(name + ".bmp");
    g_haveArt = true;
    Render(v, n, e);
    g_haveArt = false;
    FILE* o = nullptr;
    if (fopen_s(&o, (name + ".txt").c_str(), "w") || !o) { CHECK(!"cannot write calls"); return; }
    for (const Call& c : g_calls)
        fprintf(o, "%c %d %d %d %d %d %d %08X %s\n", "FLP"[c.kind], c.what, c.row, c.x, c.y, c.w, c.h, c.color, c.s.c_str());
    fclose(o);
    printf("%s: %d calls\n", name.c_str(), (int)g_calls.size());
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

int main(int argc, char** argv) {
    const std::string out = argc > 1 ? argv[1] : ".";
    if (argc > 2) LoadPhoto(argv[2]);
    LoadWidths(argc > 3 ? argv[3] : nullptr);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = 800; bi.bmiHeader.biHeight = -600;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    g_dc = CreateCompatibleDC(nullptr);
    SelectObject(g_dc, CreateDIBSection(g_dc, &bi, DIB_RGB_COLORS, (void**)&g_px, nullptr, 0));
    SelectObject(g_dc, CreateFontA(-14, 0, 0, 0, FW_BOLD, 0, 0, 0, ANSI_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Verdana"));
    SetBkMode(g_dc, TRANSPARENT);

    WNDCLASSA wc{};
    wc.lpfnWndProc = GameProc; wc.lpszClassName = "PvpUiTest"; wc.hInstance = GetModuleHandleA(nullptr);
    RegisterClassA(&wc);
    g_wnd = NewWindow();
    const LONG_PTR original = GetWindowLongPtrA(g_wnd, GWLP_WNDPROC);

    ui::Init(g_wnd);
    ui::Init(g_wnd); // harmless twice
    CHECK(ui::g_hooks.size() == 1);
    MatchView v;
    Render(v, NetState::Idle);
    CHECK(Shows("Press F8"));

    // Closed: everything but F8 reaches the game.
    CHECK(Press('A')); CHECK(Chr('a')); CHECK(Press(VK_RETURN)); CHECK(Press(VK_ESCAPE));
    CHECK(Down(VK_SPACE)); // held while the menu opens: the game must get the release
    CHECK(!Press(VK_F8)); CHECK(ui::g.open);
    CHECK(Up(VK_SPACE));
    CHECK(!Down(VK_F8, true)); CHECK(ui::g.open); // auto-repeat does not flicker
    Up(VK_F8);

    // Open: menu keys are swallowed, others pass.
    CHECK(!Press('A')); CHECK(!Chr('a')); CHECK(!Press(VK_TAB)); CHECK(!Press(VK_LEFT));
    CHECK(Press(VK_F5));
    CHECK(Press(VK_F9)); // no match, no panel: the key is the game's
    CHECK(SendMessageA(g_wnd, WM_GETTEXTLENGTH, 0, 0) == 1);

    // Text entry and limits.
    Focus(ui::Name); Press(VK_DELETE);
    Type("ABCDEFGHIJKLMNOPQRSTUVWXYZ1234567890");
    CHECK(ui::g.name == "ABCDEFGHIJKLMNOPQRSTUVWX");
    Press(VK_BACK); CHECK(ui::g.name.size() == 23);
    Chr(200); CHECK(ui::g.name.size() == 23);
    Press(VK_DELETE); Type("Sam 1");
    Press(VK_RETURN); CHECK(ui::g.focus == ui::Code); Press(VK_TAB); CHECK(ui::g.focus == ui::Address);
    Press(VK_DELETE); Type("10.0/0 .5!"); CHECK(ui::g.address == "10.0/0.5"); // a slash is part of tcp://
    Press(VK_DELETE);
    Type(std::string(100, 'x').c_str()); CHECK(ui::g.address.size() == 70);
    Render(v, NetState::Idle);
    g_clip = "  192.168.1.20:4000\r\nrest"; CHECK(!Chr(0x16));
    CHECK(ui::g.address == "192.168.1.20:4000" && ui::g.port == std::to_string(kDefaultPort));
    g_clip = "fe80::1"; Chr(0x16); CHECK(ui::g.address == "fe80::1" && ui::g.port == std::to_string(kDefaultPort));
    g_clip = " \r\n"; Chr(0x16); CHECK(ui::g.address == "fe80::1");
    Press(VK_TAB); CHECK(ui::g.focus == ui::Port);
    BYTE keys[256] = {}; keys[VK_SHIFT] = 0x80; SetKeyboardState(keys);
    Press(VK_TAB); CHECK(ui::g.focus == ui::Address);
    keys[VK_SHIFT] = 0; SetKeyboardState(keys);
    Press(VK_TAB); Press(VK_DELETE); Type("1a2345678"); CHECK(ui::g.port == "12345");

    // Host / Join validation and commands.
    Press(VK_DELETE); Type("99999"); Focus(ui::HostBtn); Press(VK_RETURN);
    CHECK(!ui::TakeCommands().host); CHECK(ui::g.focus == ui::Port);
    Press(VK_DELETE); Type("27501"); Focus(ui::Address); Press(VK_DELETE);
    Focus(ui::JoinBtn); Press(VK_RETURN); CHECK(!ui::TakeCommands().join); CHECK(ui::g.focus == ui::Address);
    Type("example.com"); Focus(ui::JoinBtn); Press(VK_RETURN);
    ui::Commands c = ui::TakeCommands();
    CHECK(c.join && !c.host && c.address == "example.com" && c.port == 27501 && c.name == "Sam 1");
    CHECK(!ui::TakeCommands().join); // taken once
    Focus(ui::HostBtn); Down(VK_RETURN); Down(VK_RETURN, true); Up(VK_RETURN);
    c = ui::TakeCommands(); CHECK(c.host && !c.join);

    CHECK(ui::State().tunnel);      // on until the player says otherwise
    Render(v, NetState::Idle); CHECK(Shows(("Version " + std::to_string(kProtocolVersion)).c_str()) && Shows("To host: choose Host"));
    // Buttons follow the connection.
    Shot(out + "/menu_idle", v, NetState::Idle);
    { // The longest message fits in full, whatever the letters' width.
        const std::string error = "The host isn't using a join code, or has an older version of the mod. Clear the code or ask them to update.";
        Shot(out + "/menu_error", v, NetState::Failed, error);
        std::string shown;
        for (const Call& d : g_calls) if (d.text && d.color == ui::kRed) shown += (shown.empty() ? "" : " ") + d.s;
        CHECK(shown == error);
        Render(v, NetState::Failed, std::string(400, 'W')); // in bounds, no endless loop
        Render(v, NetState::Closed); CHECK(Shows("Connection closed"));
    }
    ui::TakeCommands();

    // The join code: letters, digits, spaces and dashes; pasting replaces it.
    Render(v, NetState::Idle);
    Focus(ui::Code); Type("ab!1 -_.:/c"); CHECK(ui::g.code == "ab1 -c");
    Type(std::string(40, 'x').c_str()); CHECK(ui::g.code.size() == 20);
    for (const int item : {ui::HostBtn, ui::JoinBtn}) { // half a code is a mistake, not "no code"
        Focus(item); Press(VK_RETURN);
        c = ui::TakeCommands(); CHECK(!c.host && !c.join && c.code.empty() && ui::g.focus == ui::Code);
    }
    ui::g.code = "K7PM4XQD9R"; Focus(ui::HostBtn); Press(VK_RETURN); // the longer codes of earlier versions
    c = ui::TakeCommands(); CHECK(!c.host && c.code.empty() && ui::g.focus == ui::Code);
    CHECK(!ui::Enabled(ui::CopyBtn));
    g_clip = "\r\n k7 pm-4\r\n"; Chr(0x16); Render(v, NetState::Idle);
    CHECK(Shows("K7PM4") && ui::Enabled(ui::CopyBtn));
    CHECK(!Click(ui::CopyBtn)); CHECK(g_clip == "K7PM4");
    Focus(ui::HostBtn); Press(VK_RETURN); c = ui::TakeCommands();
    CHECK(c.host && c.code == "K7PM4" && c.localOnly);
    for (const auto& n : ui::g.notices) CHECK(n.text.find("K7PM4") == std::string::npos); // notices are logged

    // New code: asked once, shown when it comes. A failure keeps the old one.
    Render(v, NetState::Idle); CHECK(!Click(ui::NewCodeBtn));
    CHECK(ui::TakeCommands().newCode); CHECK(!ui::TakeCommands().newCode);
    const std::string made = GenerateJoinCode();
    CHECK(made.size() == 5);
    ui::SetCode(made); Render(v, NetState::Idle); CHECK(Shows(made.c_str()) && ui::TakeCommands().code == made);
    ui::SetCode(""); CHECK(ui::TakeCommands().code == made);

    // With a tunnel, no code asks main.cpp for one; half a code is still a mistake. Without a tunnel it is optional.
    for (const bool on : {false, true}) {
        CHECK(ui::g.tunnel != on);
        Focus(ui::TunnelBtn); Press(VK_RETURN); Render(v, NetState::Idle);
        CHECK(ui::g.tunnel == on && Shows(on ? "Host through ngrok: on (" : "Host through ngrok: off ("));
        Focus(ui::Code); Press(VK_DELETE); Type(" - "); Focus(ui::HostBtn); Press(VK_RETURN);
        c = ui::TakeCommands(); CHECK(c.host && c.localOnly == on && c.code.empty());
        Focus(ui::Code); Type("k7p"); Focus(ui::HostBtn); Press(VK_RETURN);
        CHECK(!ui::TakeCommands().host && ui::g.focus == ui::Code);
    }
    ui::SetCode("K7PM4"); Focus(ui::HostBtn); Press(VK_RETURN);
    c = ui::TakeCommands(); CHECK(c.host && c.localOnly && c.code == "K7PM4");
    ui::g.notices.clear();
    Shot(out + "/menu_code", v, NetState::Idle);

    // Waiting for the friend: what to send, and nothing to edit.
    { MatchView h; h.phase = Phase::Waiting; h.isHost = true;
      Shot(out + "/menu_waiting", h, NetState::Listening);
      CHECK(Shows("Waiting for a player") && Shows("ngrok shows") && Shows("K7PM4") && Shows("ngrok tcp 27501"));
      CHECK(ui::g.focus == ui::CopyBtn && ui::g.rects[ui::Code].w == 0 && !ui::Enabled(ui::Code));
      g_clip.clear(); CHECK(!Click(ui::CopyBtn)); CHECK(g_clip == "K7PM4");
      { const std::string note = "Wrong codes tried so far: 21600. If that isn't your friend, cancel and host again with a new code.";
        Shot(out + "/menu_guesses", h, NetState::Listening, note);
        std::string shown;
        for (const Call& d : g_calls) if (d.text && d.color == ui::kRed) shown += (shown.empty() ? "" : " ") + d.s;
        CHECK(shown == note && Shows("K7PM4")); }
      Type("x"); CHECK(ui::g.code == "K7PM4");
      ui::g.tunnel = false; ui::g.code.clear(); ui::g.notices.clear();
      Render(h, NetState::Listening); CHECK(Shows("your address") && Shows("no join code") && !Shows("ngrok") && !Shows("and this code"));
      CHECK(ui::Enabled(ui::g.focus)); CHECK(!Click(ui::LeaveBtn)); CHECK(ui::TakeCommands().leave);
      h.phase = Phase::Offline; h.isHost = false;
      Shot(out + "/menu_connecting", h, NetState::Connecting); CHECK(Shows("Connecting to example.com") && Shows("Cancel"));
      Render(h, NetState::Connecting, "The host is busy."); CHECK(Shows("The host is busy.") && Shows("Cancel"));
      Render(v, NetState::Idle);
    }

    // A tunnel's address, pasted or typed, is split into its parts.
    // The port in it is only for joining: ours stays what it was. port 0: Join refuses.
    struct { const char *text, *address; int port; } addresses[] = {
        {"tcp://0.tcp.ngrok.io:12345", "0.tcp.ngrok.io", 12345}, {" tcp://4.tcp.eu.ngrok.io:9/ \r\n", "4.tcp.eu.ngrok.io", 9},
        {"0.tcp.ngrok.io:12346 code", "0.tcp.ngrok.io", 12346}, {"tcp://example.com", "example.com", 27501},
        {"example.com:", "example.com", 27501}, {"fe80::1", "fe80::1", 27501}, {"tcp://", "", 0}, {"a:b", "a", 0},
        {"a:0", "a", 0}, {"a:65536", "a", 0}, {"a:99999999999", "a", 0}, {":5", "", 0}};
    for (const auto& a : addresses) {
        Focus(ui::Address); g_clip = a.text; Chr(0x16); Render(v, NetState::Idle);
        CHECK(ui::g.port == "27501" && Shows(a.port != 27501 && std::strcmp(a.text, "tcp://") ? "Host port" : "Port"));
        Focus(ui::JoinBtn); Press(VK_RETURN); c = ui::TakeCommands();
        CHECK(c.join == (a.port != 0) && (!c.join || (c.address == a.address && c.port == a.port)));
        CHECK(c.join || ui::g.focus == ui::Address);
        Focus(ui::HostBtn); Press(VK_RETURN); c = ui::TakeCommands(); CHECK(c.host && c.port == 27501);
    }
    g_clip = "tcp://0.tcp.eu.ngrok.io:12345"; Focus(ui::Address); Chr(0x16); Shot(out + "/menu_join", v, NetState::Idle);
    Focus(ui::Address); Press(VK_DELETE); Type("tcp://0.tcp.ngrok.io:12345"); Focus(ui::JoinBtn); Press(VK_RETURN);
    c = ui::TakeCommands(); CHECK(c.join && c.address == "0.tcp.ngrok.io" && c.port == 12345);
    ui::g.notices.clear();
    v.phase = Phase::Waiting; v.isHost = true;
    Render(v, NetState::Listening);
    CHECK(!ui::Enabled(ui::HostBtn) && !ui::Enabled(ui::StartBtn) && ui::Enabled(ui::LeaveBtn));
    CHECK(ui::Enabled(ui::g.focus));
    v.phase = Phase::Lobby; v.theirName = "Alex"; v.myName = "Sam 1"; v.isHost = false;
    ui::g.notices.clear(); ui::Notice("Alex joined");
    Render(v, NetState::Connected); CHECK(!ui::Enabled(ui::StartBtn)); CHECK(Shows("Waiting for the host"));
    CHECK(ColorOf("Sam 1 (you)") == kPlayer2Color && ColorOf("Alex") == kPlayer1Color);
    CHECK((ColorOf("Alex joined") & 0xFFFFFF) == (kPlayer1Color & 0xFFFFFF));
    CHECK(Contrast(kPlayer1Color, ui::kBody) >= 70 && Contrast(kPlayer2Color, ui::kBody) >= 60);
    CHECK(Contrast(ui::kDim, ui::kBody) >= 45 && Contrast(ui::kRed, ui::kBody) >= 45);
    v.phase = Phase::Waiting; Render(v, NetState::Listening);
    v.phase = Phase::Lobby; v.isHost = true;
    Render(v, NetState::Connected); CHECK(ui::g.focus == ui::StartBtn);
    CHECK(ColorOf("Sam 1 (you)") == kPlayer1Color && ColorOf("Alex") == kPlayer2Color);
    Shot(out + "/menu_lobby", v, NetState::Connected);
    CHECK(Row(ui::StartBtn) == 1 && Row(ui::LeaveBtn) == 0); // the focused button stands out
    CHECK(!Down(VK_RETURN)); CHECK(!ui::g.open);
    CHECK(!Chr('\r')); CHECK(!Down(VK_RETURN, true)); CHECK(!Up(VK_RETURN)); // tail of the closing key
    CHECK(Press(VK_RETURN)); CHECK(Chr('\r'));                               // next press is the game's
    g_clicks = 0; CHECK(ui::TakeCommands().start); CHECK(g_clicks == 1);
    ui::TakeCommands(); CHECK(g_clicks == 1);
    Press(VK_F8); CHECK(!Down(VK_ESCAPE)); CHECK(!ui::g.open); CHECK(!Down(VK_ESCAPE, true)); CHECK(!Up(VK_ESCAPE));
    Press(VK_F8); Focus(ui::LeaveBtn); Press(VK_RETURN); CHECK(ui::TakeCommands().leave);
    CHECK(!ui::g.asking); // nothing to forfeit in the lobby

    // Mouse in the menu, first in a plain window, then scaled with bars at the sides.
    for (const int scale : {1, 2}) {
        g_scale = scale; g_offsetX = scale == 1 ? 0 : 240;
        CHECK(ui::g.open); Render(v, NetState::Connected);
        CHECK(!Click(ui::CoopBtn)); CHECK(!Click(ui::VersusBtn)); CHECK(ui::g.focus == ui::VersusBtn);
        CHECK(!Click(ui::g.panel.x + 8, ui::g.panel.y + 100));                        // frame: nothing, but not a shot
        CHECK(!Mouse(WM_RBUTTONDOWN, 400, 300)); CHECK(!Mouse(WM_RBUTTONUP, 400, 300));
        CHECK(Click(40, 300)); CHECK(ui::g.open);                               // outside: the game's
        if (scale == 2) CHECK(Click(-60, 300));                                 // on a side bar
        CHECK(ui::g.rects[ui::HostBtn].w == 0 && ui::g.rects[ui::Name].w == 0); // of no use now
        CHECK(!Click(ui::RematchBtn)); CHECK(!ui::TakeCommands().rematch);      // disabled
        const POINT p = Middle(ui::StartBtn);
        CHECK(Mouse(WM_MOUSEMOVE, p.x, p.y));                                   // the game follows the mouse too
        g_haveArt = true;
        ui::g.focus = ui::LeaveBtn; Render(v, NetState::Connected); CHECK(Row(ui::StartBtn) == 1);
        CHECK(!Mouse(WM_LBUTTONDOWN, p.x, p.y, MK_LBUTTON));
        Render(v, NetState::Connected); CHECK(Row(ui::StartBtn) == 2);
        Mouse(WM_MOUSEMOVE, p.x, p.y + 60, MK_LBUTTON);
        Render(v, NetState::Connected); CHECK(Row(ui::StartBtn) == 1);          // slid off: focused, not down
        g_haveArt = false;
        CHECK(!Mouse(WM_LBUTTONUP, p.x, p.y + 60)); CHECK(!ui::TakeCommands().start); CHECK(ui::g.open);
        Mouse(WM_LBUTTONDOWN, p.x, p.y, MK_LBUTTON); Mouse(WM_MOUSEMOVE, p.x, p.y); // released outside the window
        CHECK(ui::g.pressed == ui::None); CHECK(Mouse(WM_LBUTTONUP, p.x, p.y)); CHECK(!ui::TakeCommands().start);
        CHECK(!Mouse(WM_LBUTTONDBLCLK, p.x, p.y, MK_LBUTTON)); CHECK(!Mouse(WM_LBUTTONUP, p.x, p.y));
        CHECK(!ui::g.open); CHECK(ui::TakeCommands().start);
        Render(v, NetState::Connected);
        CHECK(Click(p.x, p.y));                                                 // closed: the game's again
        CHECK(Mouse(WM_LBUTTONDOWN, p.x, p.y, MK_LBUTTON));                     // held while the menu opens
        Press(VK_F8); CHECK(Mouse(WM_LBUTTONUP, p.x, p.y));
        CHECK(!Click(p.x, p.y)); CHECK(!ui::TakeCommands().start);              // before the menu was ever drawn
    }
    g_scale = 1; g_offsetX = 0;
    Render(v, NetState::Connected);
    g_mouseKnown = false; CHECK(!Click(40, 300)); g_mouseKnown = true;          // cannot tell where: no shot

    // "Multiplayer" on Peggle's main menu, in the place of Duel.
    ui::OpenMenu(false); ui::g.focus = ui::Name;
    { const MatchView off;
      ui::g.notices.clear();
      Render(off, NetState::Idle); CHECK(!ui::g.open && !ui::g.panel.w);
      CHECK(Click(680, 370)); CHECK(!ui::g.open);                               // the button is Peggle's own: we take no click
      g_haveArt = true; g_mainMenu = true; g_menuClick = true;
      Render(off, NetState::Idle); CHECK(ui::g.open && !g_menuClick);
      Render(off, NetState::Idle); CHECK(InBounds() && Shows("Peggle's own Duel"));
      for (int item = 0; item < ui::ItemCount; ++item)                          // the second half of a double click presses nothing
          if (ui::g.rects[item].w) { CHECK(!Click(item)); }
      const ui::Commands none = ui::TakeCommands();
      CHECK(!none.host && !none.join && !none.newCode && !ui::g.tunnel && g_duels == 0);
      ui::g.quietUntil = 0; CHECK(!Click(ui::TunnelBtn)); CHECK(ui::g.tunnel); ui::g.tunnel = false;
      g_menuClick = true; Render(off, NetState::Idle); CHECK(ui::g.open && !g_menuClick); // again, while open: stays open
      Shot(out + "/menu_duel", off, NetState::Idle);

      Render(off, NetState::Idle); CHECK(!Click(ui::DuelBtn));                  // Peggle's own Duel
      CHECK(!ui::g.open && g_duels == 0);                                       // not from inside the window procedure
      ui::TakeCommands(); CHECK(g_duels == 1); ui::TakeCommands(); CHECK(g_duels == 1);

      // Not offered in a level, over a dialog, or while hosting, joining or connected.
      ui::OpenMenu(true); ui::g.quietUntil = 0;
      g_mainMenu = false; Render(off, NetState::Idle); CHECK(!Shows("own Duel") && !ui::g.rects[ui::DuelBtn].w);
      g_mainMenu = true;
      for (const NetState s : {NetState::Listening, NetState::Connecting, NetState::Connected}) {
          Render(off, s); CHECK(!Shows("own Duel") && !ui::g.rects[ui::DuelBtn].w);
      }
      MatchView gone; gone.phase = Phase::Disconnected;
      Render(gone, NetState::Closed); CHECK(!Shows("own Duel"));
      Render(off, NetState::Failed, std::string(107, 'w')); CHECK(InBounds());  // still room for the longest error
      Shot(out + "/menu_duel_error", off, NetState::Failed, "The other player's game did not accept the join code. Check it with them, then try once more, please.");
      ui::OpenMenu(false); Render(off, NetState::Idle);
      CHECK(!Press(VK_F8)); CHECK(ui::g.open); CHECK(!Press(VK_F8)); CHECK(!ui::g.open); // F8 as before
      g_haveArt = false; g_mainMenu = false;
      Render(off, NetState::Idle); ui::TakeCommands(); ui::g.notices.clear(); ui::g.focus = ui::Name;
    }

    // During a match.
    v.phase = Phase::Playing; v.incoming = 4; v.theirs.orangeLeft = 13; v.theirs.ballsLeft = 7; v.mine.orangeLeft = 19;
    for (int i = 0; i < 90; ++i) {
        Peg p; p.id = (uint16_t)i;
        p.x = 35.f + (i % 15) * 41 + (i / 15 % 2) * 20 - (i % 15 == 14) * 12; p.y = 150.f + (i / 15) * 55 + 18 * std::sin(i * .7f);
        p.type = i % 4 == 0 ? PegType::Orange : i == 21 ? PegType::Purple : i == 34 || i == 50 ? PegType::Green : PegType::Blue;
        p.cleared = i % 9 == 1;
        v.theirs.pegs.push_back(p);
    }
    int live[4] = {};
    for (const Peg& p : v.theirs.pegs) live[(int)p.type] += !p.cleared;
    ui::g.notices.clear();
    Render(v, NetState::Connected);
    CHECK(!ui::g.open); // play closes the menu
    CHECK(CountPegs(ui::kMiniOrange) == live[1] && CountPegs(ui::kMiniBlue) == live[0]);
    CHECK(CountPegs(ui::kMiniPurple) == live[2] && CountPegs(ui::kMiniGreen) == live[3]);
    CHECK(Shows("Alex") && Shows("Sam 1") && Shows("19") && Shows("13") && Shows("7") && Shows("+4"));
    CHECK(ColorOf("Alex") == kPlayer2Color && ColorOf("Sam 1") == kPlayer1Color);
    CHECK(g_calls.size() < 450);
    { // Parts of Peggle's screen that must stay clear during play.
        const RECT keep[] = {{0, 60, 97, 600}, {703, 60, 800, 600},     // ball column, Fever Meter, buttons
                             {85, 0, 715, 53}, {330, 0, 470, 160},      // scores, character and gun
                             {97, 135, 703, 600}};                      // the playfield below the sky
        for (const Call& d : g_calls) {
            const RECT r = {d.x, d.y, d.x + d.w, d.y + d.h};
            RECT hit;
            for (const RECT& k : keep) CHECK(!IntersectRect(&hit, &k, &r));
        }
    }
    CHECK(Click(200, 300)); // the overlay never takes a shot away during play
    CHECK(Click(500, 90) && Click(20, 20));

    // The small board moves away from our own pegs. Positions count from (75, 40).
    CHECK(MiniAt() == ui::kMiniRight);
    Peg mine; mine.x = 520 - 75.f; mine.y = 100 - 40.f; v.mine.pegs = {mine};
    Render(v, NetState::Connected); CHECK(MiniAt() == ui::kMiniLeft);
    ui::g.notices.clear(); ui::Notice("Sent 3"); Render(v, NetState::Connected);
    for (const Call& d : g_calls) if (d.s == "Sent 3") CHECK(d.x > 470);        // notices change sides with it
    mine.x = 280 - 75.f; v.mine.pegs.push_back(mine);
    Render(v, NetState::Connected); CHECK(MiniAt() == 0 && Shows("Alex"));
    v.mine.pegs[0].cleared = true;
    Render(v, NetState::Connected); CHECK(MiniAt() == ui::kMiniRight);
    v.mine.pegs[0].cleared = false;
    CHECK(!Press(VK_F9)); Render(v, NetState::Connected); CHECK(MiniAt() == ui::kMiniRight); // always
    CHECK(!Press(VK_F9)); Render(v, NetState::Connected); CHECK(MiniAt() == 0);              // off
    CHECK(!Down(VK_F9)); CHECK(!Down(VK_F9, true)); CHECK(!Up(VK_F9));                       // auto again
    v.mine.pegs.clear(); Render(v, NetState::Connected); CHECK(MiniAt() == ui::kMiniRight);
    int f9 = 0; for (const auto& n : ui::g.notices) f9 += n.text.compare(0, 3, "F9:") == 0;
    CHECK(f9 == 1);

    ui::g.notices.clear();
    ui::Notice("Incoming: 4"); ui::Notice("Sent 3"); ui::Notice("Go!");
    Render(v, NetState::Connected); CHECK(Shows("Incoming: 4") && Shows("Sent 3") && !Shows("Go!")); // two at a time
    const auto hue = [](const char* s) { return ColorOf(s) & 0xFFFFFF; };
    CHECK(hue("Incoming: 4") == (kPlayer2Color & 0xFFFFFF) && hue("Sent 3") == (kPlayer1Color & 0xFFFFFF));
    CHECK((ColorOf("Sent 3") >> 24) < 255); // fades in
    Shot(out + "/play", v, NetState::Connected);
    for (auto& n : ui::g.notices) if (n.shown) n.shown -= 10000;
    Render(v, NetState::Connected); Render(v, NetState::Connected); CHECK(Shows("Go!") && !Shows("Sent 3"));
    ui::g.notices.clear(); ui::Notice("Blocked!"); ui::Notice("+3 orange"); Render(v, NetState::Connected);
    CHECK(hue("Blocked!") == (ui::kGreen & 0xFFFFFF) && hue("+3 orange") == (kPlayer2Color & 0xFFFFFF));

    // Choosing the mode: before connecting and as host in the lobby, not as guest.
    { MatchView l; l.phase = Phase::Lobby; l.isHost = true; l.theirName = "Alex";
      ui::g.notices.clear();
      Press(VK_F8); Render(l, NetState::Connected);
      CHECK(!Click(ui::CoopBtn)); CHECK(ui::g.rules.mode == Mode::Coop && !ui::Enabled(ui::AttacksBtn));
      Shot(out + "/menu_coop", l, NetState::Connected);
      CHECK(!Click(ui::StartBtn));
      const ui::Commands t = ui::TakeCommands();
      CHECK(t.start && t.haveRules && t.rules.mode == Mode::Coop && t.rules.balls == kCoopBalls);
      Press(VK_F8); Render(l, NetState::Connected);
      Focus(ui::VersusBtn); Press(VK_RETURN); Focus(ui::AttacksBtn); Press(VK_RETURN);
      CHECK(ui::g.rules.mode == Mode::Versus && !ui::g.rules.attacks);
      Render(l, NetState::Connected); CHECK(Shows("Attack"));
      Focus(ui::StartBtn); Press(VK_RETURN);
      const ui::Commands u = ui::TakeCommands();
      CHECK(u.start && u.rules.mode == Mode::Versus && !u.rules.attacks && u.rules.balls == 10);
      CHECK(!ui::TakeCommands().haveRules);
      ui::g.rules = Rules();
      l.isHost = false; Press(VK_F8); Render(l, NetState::Connected);
      CHECK(!ui::Enabled(ui::CoopBtn) && ui::g.rects[ui::CoopBtn].w == 0 && Shows("The host picks"));
      Press(VK_F8);
      l.isHost = true; l.phase = Phase::Playing; l.rules.mode = Mode::Coop; l.pool = 9; l.mine.orangeLeft = l.theirs.orangeLeft = 17;
      l.myName = "Sam 1"; l.theirs.pegs = v.theirs.pegs; l.theirShots = 2; l.theirLastShot = 6; l.myShots = 1;
      Render(l, NetState::Connected);
      CHECK(MiniAt() == 0 && Shows("17") && Shows("9") && Shows("last +6")); CHECK(Press(VK_F9));
      l.theyShooting = true; ui::Notice("Alex cleared 6 pegs"); Shot(out + "/coop", l, NetState::Connected); CHECK(Shows("shooting"));
      Press(VK_F8); Render(l, NetState::Connected); CHECK(!Click(ui::LeaveBtn)); Render(l, NetState::Connected);
      CHECK(Shows("Leave this match?") && !Shows("Forfeit")); Press(VK_ESCAPE); Press(VK_ESCAPE); CHECK(!ui::g.open);
      l.mine.score = 159180; l.theirs.score = 105160; l.phase = Phase::Won; l.theyShooting = false;
      Shot(out + "/coop_won", l, NetState::Connected);
      CHECK(Shows("Board cleared!") && Shows("Team score 264,340") && Shows("1 shot") && Shows("2 shots") && !Shows("orange left"));
      l.phase = Phase::Lost; l.mine.score = l.theirs.score = std::numeric_limits<int>::max(); l.partnerLeft = true;
      Render(l, NetState::Connected); CHECK(Shows("Out of balls") && Shows("17 orange left"));
      ui::TakeCommands(); ui::g.notices.clear();
      Render(v, NetState::Connected); CHECK(MiniAt() != 0);
    }

    // Choosing the level: only as host, between games, by mouse and keyboard.
    { ui::g.level = LevelRef(); ui::g.rules = Rules(); ui::TakeCommands(); ui::g.notices.clear();
      MatchView h; h.phase = Phase::Waiting; h.isHost = true; h.myName = "Sam 1";
      ui::OpenMenu(true); Render(h, NetState::Idle); CHECK(ui::g.rects[ui::StageNext].w == 0 && !ui::Enabled(ui::StageNext));
      Render(h, NetState::Listening); CHECK(Shows("1-1  Test Name 0") && !Shows("levels after it"));
      CHECK(!Click(ui::LevelNext)); CHECK(!Click(ui::StageNext)); CHECK(!Click(ui::OrderBtn));
      ui::Commands p = ui::TakeCommands();
      CHECK(p.pick && !p.start && p.level.stage == 1 && p.level.level == 1 && p.rules.inOrder && p.rules.balls == 10);
      p = ui::TakeCommands(); CHECK(!p.pick && p.level.stage == 1 && p.level.level == 1 && p.rules.inOrder); // still told
      Shot(out + "/menu_levels_waiting", h, NetState::Listening); CHECK(Shows("2-2  Test Name 6, then the levels after it"));
      for (int n = 0; n < 6; ++n) { Focus(ui::LevelPrev); Press(VK_RETURN); }
      p = ui::TakeCommands(); CHECK(p.level.stage == 0 && p.level.level == 0);
      Press(VK_RETURN); p = ui::TakeCommands(); CHECK(p.level.stage == 10 && p.level.level == 4);    // around the end
      Focus(ui::StageNext); Press(VK_RETURN); p = ui::TakeCommands(); CHECK(p.level.stage == 0 && p.level.level == 4);
      for (int n = 0; n < 5; ++n) Press(VK_RETURN);
      Render(h, NetState::Listening); CHECK(ColorOf("6-5, then the levels after it") == ui::kValue); // no name known
      h.phase = Phase::Lobby; h.theirName = "Alex"; Render(h, NetState::Connected);
      Shot(out + "/menu_levels", h, NetState::Connected); CHECK(Shows("Choose a level, then Start"));
      Focus(ui::StartBtn); Press(VK_RETURN); p = ui::TakeCommands();
      CHECK(p.start && p.haveRules && p.level.stage == 5 && p.level.level == 4 && p.rules.inOrder);

      // The match's own next level takes the place of the choice, but not of a click it has not heard of.
      h.phase = Phase::Won; h.rules.inOrder = true; h.run.level.stage = 5; h.run.level.level = 4; h.run.planned = true;
      h.run.next.id = 7; h.run.next.fresh = false; h.run.next.level.stage = 6; h.run.next.rules = h.rules; h.run.usual = h.run.next;
      h.run.myWins = 12; h.run.theirWins = 3;
      Render(h, NetState::Connected);
      CHECK(ui::TakeCommands().level.stage == 6 && Shows("Next level") && Shows("Games won: 12 - 3") && Shows("Next: 7-1  Test Name 30"));
      ui::g.resultSince -= 5000; Shot(out + "/won_order", h, NetState::Connected);
      MatchView j = h; j.isHost = false; j.myName = "Alex"; j.theirName = "Sam 1"; std::swap(j.run.myWins, j.run.theirWins);
      Render(j, NetState::Connected); CHECK(Shows("Games won: 12 - 3") && !Shows("Levels") && !ui::Enabled(ui::LevelsBtn)); // the same numbers for both
      j.run.theyAgreed = true; Render(j, NetState::Connected); CHECK(Shows("Sam 1 is ready") && ui::Enabled(ui::RematchBtn));
      j.run.iAgreed = true; Render(j, NetState::Connected); CHECK(Shows("Waiting for Sam 1") && !ui::Enabled(ui::RematchBtn));
      ui::OpenMenu(true); Render(j, NetState::Connected);
      CHECK(Shows("Next: 7-1") && ui::g.rects[ui::LevelNext].w == 0 && Shows("Waiting for Sam 1")); ui::OpenMenu(false);
      Render(h, NetState::Connected); ui::g.resultSince -= 5000;
      CHECK(!Click(ui::LevelsBtn)); CHECK(ui::g.open); Render(h, NetState::Connected);
      Shot(out + "/menu_levels_after", h, NetState::Connected); CHECK(!Click(ui::StageNext));
      h.run.next.id = 8; h.run.next.level.level = 3; Render(h, NetState::Connected);
      p = ui::TakeCommands(); CHECK(p.pick && p.level.stage == 7 && p.level.level == 0);
      Press(VK_F8); CHECK(!ui::g.open);
      h.run.next.level = LevelRef(); h.run.over = h.run.next.fresh = true; h.run.next.id = h.run.usual.id = 9;
      Render(h, NetState::Connected); Shot(out + "/won_last", h, NetState::Connected);
      CHECK(Shows("Final score: 12 - 3") && Shows("All levels done! Again from 1-1"));
      h.run.next.id = 10; h.run.next.level.stage = 3; h.run.next.rules.mode = Mode::Coop;
      Render(h, NetState::Connected); CHECK(Shows("Next: 4-1  Test Name 15, co-op") && !Shows("All levels done"));
      h.rules.mode = Mode::Coop; h.run.over = false; h.phase = Phase::Lost; h.run.next.level = h.run.level; h.run.next.fresh = false;
      Render(h, NetState::Connected); Shot(out + "/coop_retry", h, NetState::Connected);
      CHECK(Shows("Try again") && Shows("Again: 6-5") && !Shows("Games won") && Shows("Team score"));
      h.linkLost = true; Render(h, NetState::Closed); CHECK(!Shows("Again: ") && !ui::Enabled(ui::LevelsBtn) && !ui::Enabled(ui::RematchBtn));
      h.phase = Phase::Lobby; h.linkLost = false; h.isHost = false; ui::OpenMenu(true); Render(h, NetState::Connected);
      Shot(out + "/menu_levels_joiner", h, NetState::Connected); CHECK(Shows("Next: 6-5") && Shows("Co-op: you share"));
      h.run.planned = false; Render(h, NetState::Connected); CHECK(!Shows("Next: "));
      ui::OpenMenu(false); ui::TakeCommands(); ui::SetLevel({2, 3, 0}, true); p = ui::TakeCommands();
      CHECK(p.level.stage == 2 && p.level.level == 3 && p.rules.inOrder && !p.pick);
      ui::SetLevel(LevelRef(), false); ui::g.rules = Rules(); ui::g.notices.clear();
      Render(v, NetState::Connected);
    }

    // Leaving a match asks first.
    Press(VK_F8); Render(v, NetState::Connected); Shot(out + "/menu_playing", v, NetState::Connected);
    Focus(ui::LeaveBtn); Press(VK_RETURN); CHECK(ui::g.asking && !ui::TakeCommands().leave);
    CHECK(ui::g.focus == ui::KeepBtn);
    Render(v, NetState::Connected); CHECK(Shows("Forfeit this match?")); Shot(out + "/forfeit_ask", v, NetState::Connected);
    CHECK(ui::g.rects[ui::Name].w == 0);
    Press(VK_ESCAPE); CHECK(ui::g.open && !ui::g.asking && !ui::TakeCommands().leave);
    Press(VK_RETURN); CHECK(ui::g.asking); Press(VK_RETURN); CHECK(!ui::g.open && !ui::TakeCommands().leave); // keep playing
    Press(VK_F8); Render(v, NetState::Connected); CHECK(!Click(ui::LeaveBtn)); Render(v, NetState::Connected);
    CHECK(!Click(ui::ForfeitBtn)); CHECK(ui::TakeCommands().leave && !ui::g.asking);
    ui::g.focus = ui::LeaveBtn; Press(VK_RETURN); CHECK(ui::g.asking);
    { MatchView over = v; over.phase = Phase::Won; Render(over, NetState::Connected); CHECK(!ui::g.asking); } // too late to ask
    Render(v, NetState::Connected); CHECK(!ui::g.open);

    // Hostile values from the other PC stay on screen.
    MatchView bad = v;
    bad.theirName = std::string("\x01%s\n") + std::string(300, 'W');
    bad.theirs.orangeLeft = bad.theirs.ballsLeft = bad.incoming = std::numeric_limits<int>::max();
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
    for (float f : {nan, inf, -inf, -1e30f, 1e30f, -1.f, 0.f, 650.f, 560.f}) {
        Peg p; p.x = f; p.y = 300; bad.theirs.pegs.push_back(p); p.x = 400; p.y = f; bad.theirs.pegs.push_back(p);
    }
    bad.mine.pegs = bad.theirs.pegs;
    Render(bad, NetState::Connected);
    for (const Call& d : g_calls) if (d.color == ui::kMiniBlue) CHECK(d.x > 474 && d.x + d.w < 568 && d.y > 56 && d.y + d.h < 132);

    // Notices: capped, clipped, and they expire.
    for (int i = 0; i < 10; ++i) ui::Notice(std::string(200, 'W') + std::to_string(i));
    for (int i = 0; i < 10; ++i) ui::Notice(std::to_string(i) + std::string(200, 'W'));
    CHECK(ui::g.notices.size() == ui::kMaxNotices);
    Render(v, NetState::Connected);
    for (int i = 0; i < 4; ++i) { for (auto& n : ui::g.notices) if (n.shown) n.shown -= 10000; Render(v, NetState::Connected); }
    CHECK(ui::g.notices.empty());

    // Results.
    v.mine.orangeLeft = 0; v.incoming = 0; v.mine.score = 159180; v.theirs.score = 105160;
    v.phase = Phase::Won; g_fever = true;
    Render(v, NetState::Connected); CHECK(!Shows("You win!") && ui::g.panel.w == 0); // Extreme Fever first
    g_fever = false;
    Render(v, NetState::Connected); CHECK(Shows("You win!") && Shows("Rematch"));
    CHECK(Shows("cleared the board") && Shows("13 orange left") && Shows("Sam 1 (you)") && Shows("score 159,180"));
    CHECK(MiniAt() == 0);
    CHECK(!Click(ui::LeaveBtn)); CHECK(!ui::TakeCommands().leave);              // was aiming when the panel appeared
    ui::g.resultSince -= 5000;
    CHECK(!Click(ui::RematchBtn)); CHECK(ui::TakeCommands().rematch);
    CHECK(!Click(ui::LeaveBtn)); CHECK(ui::TakeCommands().leave && !ui::g.asking);
    CHECK(Click(100, 300)); CHECK(Press(VK_RETURN));                            // everything else is the game's
    ui::g.notices.clear();
    Shot(out + "/won", v, NetState::Connected);
    v.phase = Phase::Lost; v.mine.orangeLeft = 3; Render(v, NetState::Connected); CHECK(Shows("You lose"));
    Shot(out + "/lost", v, NetState::Connected);
    v.mine.ballsLeft = -1; Render(v, NetState::Connected); CHECK(Shows("left the level"));
    v.mine.ballsLeft = 3; v.theirs.ballsLeft = -1; Render(v, NetState::Connected);
    CHECK(Shows("left the level") && !Shows(" -1")); v.theirs.ballsLeft = 7;
    Render(v, NetState::Closed); CHECK(!ui::Enabled(ui::RematchBtn) && ui::Enabled(ui::LeaveBtn));
    MatchView tie = v; tie.phase = Phase::Lost; tie.isHost = false; tie.theirs.orangeLeft = 0; tie.mine.orangeLeft = 0;
    tie.mine.score = 64220; tie.theirs.score = 1133620;
    Render(tie, NetState::Connected); CHECK(ColorOf("score 64,220") == ui::kValue && ColorOf("score 1,133,620") == ui::kValue);
    tie.myName = tie.theirName = std::string(24, 'W'); Render(tie, NetState::Connected); CHECK(Shows("(you)"));
    v.phase = Phase::Draw; Shot(out + "/draw", v, NetState::Connected); CHECK(Shows("Draw"));
    Press(VK_F8); CHECK(ui::g.focus == ui::RematchBtn); Press(VK_RETURN); CHECK(ui::TakeCommands().rematch);
    for (const bool said : {true, false}) { // the other player is gone, but the result stays
        v.phase = Phase::Won; v.linkLost = true; v.end = said ? End::Left : End::Dropped; v.endText = said ? "Alex left" : "";
        Shot(out + "/won_left", v, NetState::Idle);
        CHECK(Shows("You win!") && Shows(said ? "Alex left" : "Connection lost") && !Shows("Again:") && !ui::Enabled(ui::RematchBtn) && ui::Enabled(ui::LeaveBtn));
        v.linkLost = false; v.end = End::Dropped; v.endText.clear();
    }
    v.phase = Phase::Disconnected; Render(v, NetState::Closed); CHECK(Shows("Disconnected") && Shows("connection to Alex was lost"));
    Shot(out + "/disconnected", v, NetState::Closed);
    for (const bool open : {false, true}) {
        ui::OpenMenu(open);
        v.end = End::Left; v.endText = "Alex left"; Render(v, NetState::Idle);
        CHECK(Shows("Alex left") && Shows("OK") && !Shows("Disconnected") && !Shows("lost"));
        v.end = End::Refused; v.endText = "Your multiplayer mod is older (version 4, not 5). Get the one " + std::string(24, 'W') + " has.";
        Shot(out + (open ? "/version_menu" : "/version"), v, NetState::Idle); CHECK(Shows("Your multiplayer mod is older") && Shows("has.") && Shows("OK"));
        v.end = End::Dropped; v.endText.clear();
    }
    ui::OpenMenu(false); Render(v, NetState::Closed);
    ui::g.resultSince -= 5000; CHECK(!Click(ui::LeaveBtn)); CHECK(ui::TakeCommands().leave);

    // The game recreates its window (full screen switch): the menu follows it.
    DestroyWindow(g_wnd); CHECK(ui::g_hooks.empty());
    g_wnd = NewWindow(); Render(v, NetState::Closed);
    CHECK(!Press(VK_F8)); CHECK(ui::g.open);

    // Shutdown restores the original procedure.
    ui::Shutdown();
    CHECK(GetWindowLongPtrA(g_wnd, GWLP_WNDPROC) == original); CHECK(ui::g_hooks.empty());
    CHECK(Press(VK_F8)); ui::Shutdown();

    // Someone subclasses after us: their hook survives and ours goes quiet.
    ui::Init(g_wnd);
    g_laterNext = (WNDPROC)SetWindowLongPtrA(g_wnd, GWLP_WNDPROC, (LONG_PTR)LaterProc);
    ui::Shutdown();
    CHECK(GetWindowLongPtrA(g_wnd, GWLP_WNDPROC) == (LONG_PTR)LaterProc);
    CHECK(Press(VK_F8)); CHECK(Press('A')); CHECK(!ui::g.open);
    ui::Init(g_wnd); CHECK(ui::g_hooks.size() == 1); // reuses the link already in the chain
    CHECK(!Press(VK_F8)); CHECK(ui::g.open);
    SetWindowLongPtrA(g_wnd, GWLP_WNDPROC, (LONG_PTR)g_laterNext);
    ui::Shutdown(); CHECK(GetWindowLongPtrA(g_wnd, GWLP_WNDPROC) == original);
    DestroyWindow(g_wnd);

    printf("%d checks passed, %d failed\n", g_passed, g_failed);
    return g_failed != 0;
}
