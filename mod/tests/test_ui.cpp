// Tests ui.cpp against a hidden window and a recording renderer.
// Usage: test_ui [output folder for BMP previews]
#define NOMINMAX
#include <windows.h>
#undef DrawText
#include <string>
static std::string g_clip; // stands in for the real clipboard, which the test never touches
static bool FakeClipboard(std::string& out) { out = g_clip; return !out.empty(); }
#define PVP_UI_READ_CLIPBOARD FakeClipboard
#include "../src/ui.cpp"

#include <cmath>
#include <cstdio>
#include <limits>
using namespace pvp;

struct Call { bool text; int x, y, w, h; std::string s; uint32_t color; };
static std::vector<Call> g_calls;
static HDC g_dc;
static uint32_t* g_px;
static int g_passed, g_failed;
#define CHECK(c) ((c) ? (void)++g_passed : (void)(++g_failed, printf("FAIL line %d: %s\n", __LINE__, #c)))

namespace pvp { namespace game {
void FillRect(void*, int x, int y, int w, int h, uint32_t c) {
    g_calls.push_back({false, x, y, w, h, "", c});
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
void DrawText(void*, int x, int y, const std::string& s, uint32_t c) {
    SIZE z;
    GetTextExtentPoint32A(g_dc, s.c_str(), (int)s.size(), &z);
    // Bounds are checked with the larger of the real and the budgeted width.
    g_calls.push_back({true, x, y, std::max((int)z.cx, ui::TextW(s)), 16, s, c});
    SetTextColor(g_dc, RGB((c >> 16) & 255, (c >> 8) & 255, c & 255));
    TextOutA(g_dc, x, y, s.c_str(), (int)s.size());
}
}}

static bool InBounds() {
    for (const Call& c : g_calls)
        if (c.x < 0 || c.y < 0 || c.w <= 0 || c.h <= 0 || c.x + c.w > 800 || c.y + c.h > 600) {
            printf("  out of bounds: %d,%d %dx%d '%s'\n", c.x, c.y, c.w, c.h, c.s.c_str());
            return false;
        }
    return true;
}
static bool Shows(const char* s) {
    for (const Call& c : g_calls) if (c.text && c.s.find(s) != std::string::npos) return true;
    return false;
}
static int CountPegs(uint32_t color) {
    int n = 0;
    for (const Call& c : g_calls) n += !c.text && c.w == ui::kMiniPeg && c.h == ui::kMiniPeg && c.color == color;
    return n;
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
static void Focus(int item) { for (int i = 0; i < 20 && ui::g.focus != item; ++i) Press(VK_DOWN); }

static void Backdrop() {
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
    printf("wrote %s\n", path.c_str());
}

int main(int argc, char** argv) {
    const std::string out = argc > 1 ? argv[1] : ".";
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
    CHECK(SendMessageA(g_wnd, WM_GETTEXTLENGTH, 0, 0) == 1);

    // Text entry and limits.
    Focus(ui::Name); Press(VK_DELETE);
    Type("ABCDEFGHIJKLMNOPQRSTUVWXYZ1234567890");
    CHECK(ui::g.name == "ABCDEFGHIJKLMNOPQRSTUVWX");
    Press(VK_BACK); CHECK(ui::g.name.size() == 23);
    Chr(200); CHECK(ui::g.name.size() == 23);
    Press(VK_DELETE); Type("Sam 1");
    Press(VK_RETURN); CHECK(ui::g.focus == ui::Address);
    Press(VK_DELETE); Type("10.0/0 .5!"); CHECK(ui::g.address == "10.00.5");
    Type(std::string(100, 'x').c_str()); CHECK(ui::g.address.size() == 64);
    Render(v, NetState::Idle);
    g_clip = "  192.168.1.20:4000\r\nrest"; CHECK(!Chr(0x16));
    CHECK(ui::g.address == "192.168.1.20" && ui::g.port == "4000");
    g_clip = "fe80::1"; Chr(0x16); CHECK(ui::g.address == "fe80::1" && ui::g.port == "4000");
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

    // Buttons follow the connection.
    Render(v, NetState::Idle); Save(out + "/menu_idle.bmp");
    Render(v, NetState::Failed, "Could not connect to example.com: the other computer refused the connection (10061)");
    CHECK(Shows("Could not connect")); Save(out + "/menu_error.bmp");
    v.phase = Phase::Waiting; v.isHost = true;
    Render(v, NetState::Listening);
    CHECK(!ui::Enabled(ui::HostBtn) && !ui::Enabled(ui::StartBtn) && ui::Enabled(ui::LeaveBtn));
    CHECK(ui::Enabled(ui::g.focus));
    v.phase = Phase::Lobby; v.theirName = "Alex"; v.isHost = false;
    Render(v, NetState::Connected); CHECK(!ui::Enabled(ui::StartBtn)); CHECK(Shows("Waiting for the host"));
    v.phase = Phase::Waiting; Render(v, NetState::Listening);
    v.phase = Phase::Lobby; v.isHost = true;
    Render(v, NetState::Connected); CHECK(ui::g.focus == ui::StartBtn); Save(out + "/menu_lobby.bmp");
    CHECK(!Down(VK_RETURN)); CHECK(!ui::g.open);
    CHECK(!Chr('\r')); CHECK(!Down(VK_RETURN, true)); CHECK(!Up(VK_RETURN)); // tail of the closing key
    CHECK(Press(VK_RETURN)); CHECK(Chr('\r'));                               // next press is the game's
    CHECK(ui::TakeCommands().start);
    Press(VK_F8); CHECK(!Down(VK_ESCAPE)); CHECK(!ui::g.open); CHECK(!Down(VK_ESCAPE, true)); CHECK(!Up(VK_ESCAPE));
    Press(VK_F8); Focus(ui::LeaveBtn); Press(VK_RETURN); CHECK(ui::TakeCommands().leave);

    // Opponent panel.
    v.phase = Phase::Playing; v.incoming = 4; v.theirs.orangeLeft = 13; v.theirs.ballsLeft = 7;
    for (int i = 0; i < 90; ++i) {
        Peg p; p.id = (uint16_t)i;
        p.x = 110.f + (i % 15) * 41 + (i / 15 % 2) * 20; p.y = 190.f + (i / 15) * 55 + 18 * std::sin(i * .7f);
        p.type = i % 4 == 0 ? PegType::Orange : i == 21 ? PegType::Purple : i == 34 || i == 50 ? PegType::Green : PegType::Blue;
        p.cleared = i % 9 == 1;
        v.theirs.pegs.push_back(p);
    }
    int live[4] = {};
    for (const Peg& p : v.theirs.pegs) live[(int)p.type] += !p.cleared;
    Render(v, NetState::Connected);
    CHECK(!ui::g.open); // play closes the menu
    CHECK(CountPegs(ui::kOrange) == live[1] && CountPegs(ui::kBlue) == live[0]);
    CHECK(CountPegs(ui::kPurple) == live[2] && CountPegs(ui::kGreen) == live[3]);
    CHECK(Shows("Alex") && Shows("Orange 13") && Shows("Balls 7") && Shows("Incoming +4"));
    ui::Notice("Sent 3 orange pegs"); ui::Notice("Blocked an attack!");
    Render(v, NetState::Connected); Save(out + "/play.bmp");

    // Hostile values from the other PC stay on screen.
    MatchView bad = v;
    bad.theirName = std::string("\x01%s\n") + std::string(300, 'W');
    bad.theirs.orangeLeft = bad.theirs.ballsLeft = bad.incoming = std::numeric_limits<int>::max();
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
    for (float f : {nan, inf, -inf, -1e30f, 1e30f, -1.f, 0.f, 800.f, 600.f}) {
        Peg p; p.x = f; p.y = 300; bad.theirs.pegs.push_back(p); p.x = 400; p.y = f; bad.theirs.pegs.push_back(p);
    }
    Render(bad, NetState::Connected);

    // Notices: capped, clipped, and they expire.
    for (int i = 0; i < 10; ++i) ui::Notice(std::string(200, 'W') + std::to_string(i));
    for (int i = 0; i < 10; ++i) ui::Notice(std::to_string(i) + std::string(200, 'W'));
    CHECK(ui::g.notices.size() == ui::kMaxNotices);
    Render(v, NetState::Connected);
    for (auto& n : ui::g.notices) n.until = 0;
    Render(v, NetState::Connected); CHECK(ui::g.notices.empty());

    // Results.
    v.mine.orangeLeft = 0; v.incoming = 0;
    v.phase = Phase::Won; Render(v, NetState::Connected); CHECK(Shows("YOU WIN!") && Shows("Rematch")); Save(out + "/won.bmp");
    v.phase = Phase::Lost; Render(v, NetState::Connected); CHECK(Shows("YOU LOSE"));
    v.phase = Phase::Draw; Render(v, NetState::Connected); CHECK(Shows("DRAW"));
    Press(VK_F8); CHECK(ui::g.focus == ui::RematchBtn); Press(VK_RETURN); CHECK(ui::TakeCommands().rematch);
    v.phase = Phase::Disconnected; Render(v, NetState::Closed); CHECK(Shows("DISCONNECTED")); Save(out + "/disconnected.bmp");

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
