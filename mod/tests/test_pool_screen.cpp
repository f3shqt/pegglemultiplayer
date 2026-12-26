// Tests pool_screen.cpp without a game or a window, with a recording renderer.
// Usage: test_pool_screen [output folder] [font widths]
// With a folder, each screen is written as a BMP of the plain look and as a list of drawing
// calls, so that a local tool can redraw it with the player's own copy of the game.
#include "../src/pool/pool_screen.h"
#define NOMINMAX
#include <windows.h>
// No real mouse capture, even for a simulated pull with the window set to nullptr.
#define SetCapture(window) ((void)(window))
#define ReleaseCapture() ((void)0)
#include "../src/pool/pool_screen.cpp"
#undef SetCapture
#undef ReleaseCapture
#include <cstdio>

namespace ps = pool::screen;
using pool::Foul;
using pool::Happened;
using pool::Phase;
using pool::Point;
using pool::Tuning;
using pool::View;
using pool::What;

struct Call { char kind; int x, y, w, h; std::string s; uint32_t color; int what, row; };
static std::vector<Call> g_calls;
struct Played { pool::art::Sound sound; double volume, pan, pitch, at; };
static std::vector<Played> g_played;
static bool g_mute = false;             // draws nothing and notes nothing: faster
static bool g_haveArt = false, g_menu = true, g_mouseKnown = true, g_soundOk = true, g_real = false, g_throw = false;
static int g_clicks = 0, g_passed = 0, g_failed = 0;
static double g_clock = 1000, g_scale = 1;
static int g_widths[15][128];
static std::vector<uint32_t> g_px(800 * 600);
#define CHECK(c) ((c) ? (void)++g_passed : (void)(++g_failed, printf("FAIL line %d: %s\n", __LINE__, #c)))

static void Blend(int x, int y, int w, int h, uint32_t c) {
    const uint32_t a = c >> 24;
    for (int j = std::max(y, 0); j < std::min(y + h, 600); ++j) for (int i = std::max(x, 0); i < std::min(x + w, 800); ++i) {
        uint32_t& d = g_px[j * 800 + i];
        uint32_t r = 0;
        for (int s = 0; s < 24; s += 8) r |= ((((c >> s) & 255) * a + ((d >> s) & 255) * (255 - a)) / 255) << s;
        d = r;
    }
}

namespace pvp { namespace game {
void FillRect(void*, int x, int y, int w, int h, uint32_t c) {
    if (g_throw) throw 1;
    if (g_mute) return;
    g_calls.push_back({'F', x, y, w, h, "", c, 0, 0});
    if (!g_haveArt) Blend(x, y, w, h, c);
}
int TextWidth(const std::string& s, TextSize size) {
    int w = 0;
    for (char c : s) w += g_widths[(int)size][c & 127];
    return w;
}
void DrawText(void*, int x, int y, const std::string& s, uint32_t c, TextSize size) {
    if (g_mute) return;
    static const int high[] = {14, 17, 20, 24, 32, 32, 20, 20, 20, 20, 20, 20, 20, 20, 20};
    g_calls.push_back({'L', x, y, TextWidth(s, size), high[(int)size], s, c, (int)size, 0});
}
bool DrawArt(void*, Art art, int row, int x, int y, int w, int h, uint32_t tint) {
    static const int least[7][2] = {{164, 166}, {40, 40}, {22, 22}, {114, 34}, {80, 27}, {1, 1}, {1, 1}};
    CHECK(w >= least[(int)art][0] && h >= least[(int)art][1]);  // else it would never be drawn
    CHECK((art != Art::Button || h == 34) && (art != Art::Toggle || h == 27));
    if (!g_haveArt) return false;
    g_calls.push_back({'P', x, y, w, h, "", tint, (int)art, row});
    return true;
}
void PlayClick() { ++g_clicks; }
bool OnMainMenu() { return g_menu; }
bool MouseToScreen(int cx, int cy, double& x, double& y) { x = cx / g_scale; y = cy / g_scale; return g_mouseKnown; }
}}
namespace pool { namespace art {
static int g_steps[static_cast<size_t>(Kind::Count)] = {};
void Step(Kind kind, int number, uint32_t) { CHECK(number >= 0 && number < 64); ++g_steps[static_cast<size_t>(kind)]; }
static bool g_noPegs = false;
bool Has(Pic p) { return g_haveArt && !(g_noPegs && p == Pic::Peg); }
bool Draw(void*, Pic p, int cell, int x, int y, uint32_t tint, bool add, int rows) {
    if (g_haveArt && !g_mute) g_calls.push_back({'R', x, y, add, rows, "", tint, (int)p, cell});
    return g_haveArt;
}
bool DrawAt(void*, Pic p, int cell, const Place& a, const Part& q) {
    CHECK(std::isfinite(a.x + a.y + a.sx + a.sy + a.angle) && a.sx > 0 && a.sy > 0);
    if (!Has(p)) return false;
    if (g_mute) return true;
    char t[200];
    sprintf_s(t, "%.3f %.3f %.4f %.4f %.4f %d %d %d %d %d", a.x, a.y, a.sx, a.sy, a.angle, (int)a.add, q.x, q.y, q.w, q.h);
    g_calls.push_back({'Q', 0, 0, 0, 0, t, a.tint, (int)p, cell});
    return true;
}
bool Play(Sound s, double volume, double pan, double pitch) {
    CHECK(volume > 0 && volume <= 1 && std::fabs(pan) <= 1 && std::fabs(pitch) <= 24);
    if (g_soundOk) g_played.push_back({s, volume, pan, pitch, g_clock});
    return g_soundOk;
}
}}

// ------------------------------------------------------------- a game that shows what we want
struct Fake final : pool::IPlay {
    View v;
    Tuning t;
    std::vector<Happened> events;
    std::string log;                    // one letter per call
    double advanced = 0, clock = -1;
    Fake() { Start(0); }
    void Start(int who) {
        v = View(); log += 'N';
        v.game.turn = who; v.game.breaking = true;
        v.balls[0] = {{260, 312}, true, 0, {1, 0}};
        int n = 1;
        for (int c = 0; c < 5; ++c) for (int r = 0; r <= c; ++r, ++n)
            v.balls[n] = {{540 + c * 15.7, 312 + (r - c / 2.0) * 18.2}, true, 0, {1, 0}};
        std::swap(v.balls[5].at, v.balls[8].at);
        v.phase = Phase::Aiming; v.aimHits = true; v.aimEnd = {522, 312}; v.aimBall = 1; v.aimBallTo = {585, 312}; v.aimCueTo = {524, 312}; v.angle = 0;
    }
    void New(uint32_t, int who) override { Start(who); }
    void SetTuning(const Tuning& n) override { t = n; t.rollPerMille = std::clamp(t.rollPerMille, 400, 4000); t.pocketPerMille = std::clamp(t.pocketPerMille, 700, 1400); t.powerPerMille = std::clamp(t.powerPerMille, 250, 2000); v.tuning = t; }
    Tuning GetTuning() const override { return t; }
    void SetClock(double s, bool decides) override { CHECK(decides); clock = s; v.timeLeft = s > 0 ? s : -1; }
    void TimeUp() override {}
    void MouseMove(double, double) override { log += 'm'; }
    void MouseDown(double, double) override { log += 'd'; if (v.phase == Phase::Aiming) v.pulling = true; }
    void MouseUp(double, double) override { log += 'u'; v.pulling = false; }
    void CancelPull() override { log += 'c'; v.pulling = false; v.power = 0; }
    void FineAim(int steps) override { log += 'a'; v.angle += steps * ps::kPi / 1800.; }
    void Advance(double s) override { CHECK(s > 0); advanced += s; }
    const View& Now() const override { return v; }
    std::vector<Happened> TakeHappened() override { return std::exchange(events, {}); }
};
static Fake* g_fake = nullptr;
static Fake& Scene() {                  // a fresh table with the fake behind it
    ps::Close(); ps::g_tuning = Tuning(); ps::g_shotClock = false; g_menu = g_mouseKnown = true;
    ps::Open(7);
    auto f = std::make_unique<Fake>();
    g_fake = f.get();
    ps::g.play = std::move(f);
    ps::NewGame();
    g_clock += 5;                       // the banner is gone
    ps::Frame();
    g_played.clear();
    return *g_fake;
}

// ------------------------------------------------------------- driving it
static bool Send(unsigned m, uintptr_t w = 0, intptr_t l = 0) { return ps::OnInput(nullptr, m, w, l); }
static intptr_t At(double x, double y) { return MAKELPARAM((WORD)(short)std::lround(x * g_scale), (WORD)(short)std::lround(y * g_scale)); }
static bool Down(unsigned vk) { return Send(WM_KEYDOWN, vk, 1); }
static bool Up(unsigned vk) { return Send(WM_KEYUP, vk, (intptr_t)(int32_t)0xC0000001); }
static bool Press(unsigned vk) { const bool a = Down(vk), b = Up(vk); CHECK(a == b); return a; }
static bool Wheel(int units) { return Send(WM_MOUSEWHEEL, MAKEWPARAM(0, WORD(units)), MAKELPARAM(918, 832)); }
static void Pass(double seconds) { for (double t = 0; t < seconds; t += 0.01) { g_clock += 0.01; ps::Frame(); } }
static void Paint() { g_calls.clear(); ps::Draw(&g_calls); }
static void Paint2() { g_calls.clear(); ps::Draw(&g_calls, true); }      // more pictures than ticks
static bool Click(int item) {
    const ps::Box r = ps::g.rects[item];
    CHECK(r.w > 0);
    const intptr_t at = At(r.x + r.w / 2, r.y + r.h / 2);
    const bool a = Send(WM_LBUTTONDOWN, MK_LBUTTON, at), b = Send(WM_LBUTTONUP, 0, at);
    ps::Frame();
    return a && b;
}
static bool Shows(const std::string& s) {
    for (const Call& c : g_calls) if (c.kind == 'L' && c.s.find(s) != std::string::npos) return true;
    return false;
}

static void CheckPicture(const std::string& name) {
    CHECK(!g_calls.empty() && g_calls[0].kind == 'F' && g_calls[0].x == 0 && g_calls[0].y == 0 &&
          g_calls[0].w == 800 && g_calls[0].h == 600 && g_calls[0].color >> 24 == 255);    // hides the menu
    std::vector<const Call*> text;
    size_t from = 1;                    // a dialog covers what was written before it
    for (size_t i = 1; i < g_calls.size(); ++i) if (g_calls[i].kind == 'F' && g_calls[i].w == 800 && g_calls[i].h == 600) from = i;
    for (size_t i = from; i < g_calls.size(); ++i) {
        const Call& c = g_calls[i];
        if (c.kind == 'F') { const bool ok = c.w > 0 && c.h > 0; CHECK(ok); if (!ok) printf("  %s: empty box %d,%d %dx%d\n", name.c_str(), c.x, c.y, c.w, c.h); }
        if (c.kind != 'L') continue;
        const bool in = c.x >= 0 && c.y >= 0 && c.x + c.w <= 800 && c.y + c.h <= 600;
        const bool cut = c.s.size() > 2 && c.s.substr(c.s.size() - 2) == "..";
        CHECK(in && (!g_real || !cut));
        if (!in || (g_real && cut)) printf("  %s: '%s' %d,%d %d wide\n", name.c_str(), c.s.c_str(), c.x, c.y, c.w);
        for (const Call* b : text) {
            const bool over = c.x < b->x + b->w && b->x < c.x + c.w && c.y + 3 < b->y + b->h && b->y + 3 < c.y + c.h;
            CHECK(!over);
            if (over) printf("  %s: '%s' and '%s' overlap\n", name.c_str(), c.s.c_str(), b->s.c_str());
        }
        if (ps::g.front == ps::Front::Table) CHECK(c.x >= 340 || c.x + c.w <= 80 || c.y >= 137 || c.y + c.h <= 110);    // kept free for notices, see duel_ui.cpp
        text.push_back(&c);
    }
    for (int i = 0; i < ps::ItemCount; ++i) {
        const ps::Box& r = ps::g.rects[i];
        CHECK(!ps::Enabled(i) || r.w > 0);
        if (!ps::Enabled(i)) continue;
        CHECK(ps::ItemAt(r.x, r.y) == i && ps::ItemAt(r.x + r.w - 1, r.y + r.h - 1) == i && ps::ItemAt(r.x - 1, r.y) != i);
        for (int j = 0; j < i; ++j) if (ps::Enabled(j)) {
            const ps::Box& q = ps::g.rects[j];
            CHECK(r.x >= q.x + q.w || q.x >= r.x + r.w || r.y >= q.y + q.h || q.y >= r.y + r.h);
        }
    }
}

// The part of a ball that lies over a black hole, counted in small squares.
static double Over(Point ball, const ps::Hole& h) {
    int in = 0, all = 0;
    for (double y = -8.5; y < 9; ++y) for (double x = -8.5; x < 9; ++x) {
        if (x * x + y * y > 81) continue;
        ++all; in += std::hypot(ball.x + x - h.x, ball.y + y - h.y) < h.r;
    }
    return double(in) / all;
}
static double Over(Point ball, const pool::Table& t) {
    double most = 0;
    for (int k = 0; k < 6; ++k) { const ps::Hole h = ps::HoleOf(t, k); if (std::hypot(ball.x - h.x, ball.y - h.y) < h.r + 9) most = std::max(most, Over(ball, h)); }
    return most;
}

// Balls in the picture, from its drawing calls. Each colored ball on the cloth is either where the
// game has one, or on its way into a pocket and no farther out than its edge; and none lies on
// another. Only for pictures with the game's art.
static void CheckBalls(const std::string& name) {
    const View& v = ps::g.play->Now();
    const pool::Table table(ps::g_tuning.rollPerMille, ps::g_tuning.powerPerMille, ps::g_tuning.pocketPerMille);
    std::vector<Point> all;
    if (v.balls[0].in && v.phase != Phase::Placing) all.push_back(v.balls[0].at);
    int still = 0;
    for (const Call& c : g_calls) {
        double x, y;
        if (c.kind != 'Q' || c.what != (int)pool::art::Pic::Peg || sscanf_s(c.s.c_str(), "%lf %lf", &x, &y) != 2) continue;
        if (x < 80 || x > 720 || y < 132 || y > 492) continue;     // on the displays
        bool known = false;
        for (int i = 1; i < pool::kBalls; ++i) known |= v.balls[i].in && std::hypot(v.balls[i].at.x - x, v.balls[i].at.y - y) < 0.01;
        if (known) { all.push_back({x, y}); ++still; continue; }
        double out = 1e9;
        for (int k = 0; k < 6; ++k) { const ps::Hole h = ps::HoleOf(table, k); out = std::min(out, std::hypot(h.x - x, h.y - y) - h.r); }
        CHECK(out < 3.5);               // it also sinks by 3
        if (out >= 3.5) printf("  %s: a ball at %.1f,%.1f falls %.1f px outside its pocket\n", name.c_str(), x, y, out);
    }
    for (const Point& b : all) {
        const double over = Over(b, table);
        CHECK(over < 0.53);             // more, and it should have fallen
        if (over >= 0.53) printf("  %s: %.0f%% of the ball at %.1f,%.1f lies over a hole\n", name.c_str(), over * 100, b.x, b.y);
    }
    int in = 0;
    for (int i = 1; i < pool::kBalls; ++i) in += v.balls[i].in;
    CHECK(still == in);
    for (size_t i = 0; i < all.size(); ++i) for (size_t j = 0; j < i; ++j) {
        const double d = std::hypot(all[i].x - all[j].x, all[i].y - all[j].y);
        CHECK(d > 17.95);
        if (d <= 17.95) printf("  %s: balls at %.1f,%.1f and %.1f,%.1f are %.2f px apart\n", name.c_str(), all[i].x, all[i].y, all[j].x, all[j].y, d);
    }
}

static void TestRoom() {
    using pool::art::Pic;
    const auto uses = [](Pic pic) {
        return std::count_if(g_calls.begin(), g_calls.end(), [&](const Call& c) {
            return (c.kind == 'Q' || c.kind == 'R') && c.what == int(pic);
        });
    };
    for (bool art : {false, true}) for (float margin : {0.0f, 42.0f, 80.0f, 133.33f}) {
        g_calls.clear();
        g_haveArt = art;
        pvp::widescreen::g_beside = margin;
        ps::DrawBackground(&g_calls);
        CHECK(!uses(Pic::Sky) && !uses(Pic::Hill));
        CHECK(pvp::widescreen::g_place == pvp::widescreen::Middle);
        if (art) {
            CHECK(uses(Pic::Disc101) > 0 && uses(Pic::Glow) > 0);
            CHECK(std::all_of(g_calls.begin(), g_calls.end(), [](const Call& c) { return c.kind != 'L'; }));
        } else {
            // Even with no usable sprites, the old sky/grass seam is gone.
            for (int shift : {0, 8, 16}) {
                const auto channel = [=](int y) { return int(g_px[800 * y + 400] >> shift & 255); };
                CHECK(std::abs(channel(478) - channel(482)) < 5);
            }
        }
    }
    pvp::widescreen::g_beside = 0;
    g_haveArt = false;
    g_calls.clear();
}

static std::string g_out;
static void SavePlain(FILE* o) {
    BITMAPFILEHEADER f{}; BITMAPINFO bi{};
    BITMAPINFOHEADER& b = bi.bmiHeader;
    b.biSize = sizeof b; b.biWidth = 800; b.biHeight = -600; b.biPlanes = 1; b.biBitCount = 32;
    f.bfType = 0x4D42; f.bfOffBits = sizeof f + sizeof b; f.bfSize = f.bfOffBits + 800 * 600 * 4;
    HDC dc = CreateCompatibleDC(nullptr);
    void* px = nullptr;
    HGDIOBJ old = SelectObject(dc, CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &px, nullptr, 0));
    memcpy(px, g_px.data(), 800 * 600 * 4);
    HFONT font[2] = {CreateFontA(-11, 0, 0, 0, FW_BOLD, 0, 0, 0, 0, 0, 0, ANTIALIASED_QUALITY, 0, "Verdana"),
                     CreateFontA(-18, 0, 0, 0, FW_BOLD, 0, 0, 0, 0, 0, 0, ANTIALIASED_QUALITY, 0, "Verdana")};
    HGDIOBJ oldFont = SelectObject(dc, font[0]);
    SetBkMode(dc, TRANSPARENT);
    for (const Call& c : g_calls) if (c.kind == 'L') {
        SelectObject(dc, font[c.what >= 3 && c.what <= 5]);
        SetTextColor(dc, RGB(c.color >> 16 & 255, c.color >> 8 & 255, c.color & 255));
        TextOutA(dc, c.x, c.y, c.s.c_str(), (int)c.s.size());
    }
    GdiFlush();
    fwrite(&f, sizeof f, 1, o); fwrite(&b, sizeof b, 1, o); fwrite(px, 4, 800 * 600, o);
    SelectObject(dc, oldFont); DeleteObject(font[0]); DeleteObject(font[1]);
    DeleteObject(SelectObject(dc, old)); DeleteDC(dc);
}
static void Shot(const std::string& name) {
    for (const bool art : {false, true}) {
        g_haveArt = art;
        Paint();
        CheckPicture(name);
        if (g_out.empty()) continue;
        FILE* o = nullptr;
        if (fopen_s(&o, (g_out + "/" + name + (art ? ".txt" : ".bmp")).c_str(), art ? "w" : "wb") || !o) { CHECK(!"cannot write"); continue; }
        if (!art) SavePlain(o);
        else for (const Call& c : g_calls) fprintf(o, "%c %d %d %d %d %d %d %08X %s\n", c.kind, c.what, c.row, c.x, c.y, c.w, c.h, c.color, c.s.c_str());
        fclose(o);
    }
}

static void Tell(What what, int ball = 0, double force = 0, Point at = {400, 312}) { Happened h; h.what = what; h.ball = ball; h.force = force; h.at = at; g_fake->events.push_back(h); }
static void Middle(Fake& f, int turn, int orangeOwner) {    // in the middle of a game
    f.v.game.breaking = false; f.v.game.turn = turn;
    f.v.game.color[orangeOwner] = 1; f.v.game.color[1 - orangeOwner] = 2;
    const Point at[pool::kBalls] = {{250, 370}, {180, 210}, {0, 0}, {330, 250}, {0, 0}, {520, 420}, {611, 240}, {0, 0}, {470, 330},
                                    {390, 200}, {0, 0}, {640, 400}, {300, 430}, {560, 300}, {0, 0}, {215, 300}};
    f.v.potted.clear();
    for (int i = 0; i < pool::kBalls; ++i) {
        f.v.balls[i].in = at[i].x > 0;
        if (at[i].x > 0) f.v.balls[i].at = at[i]; else f.v.potted.push_back(i);
        f.v.balls[i].rolled += 31.7 * i; f.v.balls[i].heading = {std::cos(i * 1.1), std::sin(i * 1.1)};
    }
}
// How near a line comes to touching a ball before its end: below 0 it goes through one.
static double Room(const View& v, int except) {
    const Point c = v.balls[0].at;
    const double dx = v.aimEnd.x - c.x, dy = v.aimEnd.y - c.y, len = std::max(1e-9, std::hypot(dx, dy));
    double least = 1000;
    for (int i = 1; i < pool::kBalls; ++i) if (v.balls[i].in && i != except) {
        const double t = std::clamp(((v.balls[i].at.x - c.x) * dx + (v.balls[i].at.y - c.y) * dy) / (len * len), 0.0, 1.0);
        least = std::min(least, std::hypot(c.x + dx * t - v.balls[i].at.x, c.y + dy * t - v.balls[i].at.y) - 18);
    }
    return least;
}
static void Aim(Fake& f, int ball) {    // nothing may be in the way: the real game would stop there
    const Point c = f.v.balls[0].at, b = f.v.balls[ball].at;
    const double d = std::hypot(b.x - c.x, b.y - c.y), a = std::atan2(b.y - c.y, b.x - c.x) + 7 / d;
    const double along = (b.x - c.x) * std::cos(a) + (b.y - c.y) * std::sin(a), off = std::sqrt(std::max(0.0, d * d - along * along));
    const double to = along - std::sqrt(std::max(0.0, 18 * 18 - off * off));
    f.v.aimBall = ball; f.v.aimHits = true; f.v.angle = a;
    f.v.aimEnd = {c.x + std::cos(a) * to, c.y + std::sin(a) * to};
    f.v.aimBallTo = {b.x + (b.x - f.v.aimEnd.x) * 3, b.y + (b.y - f.v.aimEnd.y) * 3};
    const double nx = (b.x - f.v.aimEnd.x) / 18, ny = (b.y - f.v.aimEnd.y) / 18, side = nx * std::sin(a) - ny * std::cos(a);
    f.v.aimCueTo = {f.v.aimEnd.x + ny * side * 70, f.v.aimEnd.y - nx * side * 70};     // away from the other one
    CHECK(Room(f.v, ball) > -0.01);
}

static void TestPictures() {
    printf("pictures\n");
    Scene(); ps::g.banner.since = g_clock - 0.6; Shot("01_break");
    { Fake& f = Scene(); Middle(f, 0, 0); Aim(f, 3); Shot("02_aim"); }
    { Fake& f = Scene(); Middle(f, 1, 0); Aim(f, 15); f.v.pulling = true; f.v.power = 0.62; Shot("03_pull"); }
    { Fake& f = Scene(); Middle(f, 0, 1); Aim(f, 5); Shot("04_wrong_ball"); }
    { Fake& f = Scene(); Middle(f, 0, 0); Aim(f, 8);
      for (int i = 1; i < 8; ++i) if (f.v.balls[i].in) { f.v.balls[i].in = false; f.v.potted.push_back(i); }
      Shot("05_eight"); }
    { Fake& f = Scene(); Middle(f, 1, 0); f.v.phase = Phase::Placing; f.v.placeOk = true; f.v.game.inHand = true;
      Tell(What::CuePotted, 0, 0.4, {680, 172}); Tell(What::Foul, 1); Tell(What::TurnChanged, 1); ps::Frame(); g_clock += 0.4; Shot("06_placing"); }
    { Fake& f = Scene(); Middle(f, 1, 0); f.v.phase = Phase::Placing; f.v.placeOk = false; f.v.balls[0].at = {462, 322}; Shot("07_placing_bad"); }
    { Fake& f = Scene(); Middle(f, 0, 0); f.v.phase = Phase::Rolling;
      ps::Draw(&f); Tell(What::Shot, 0, 0.8, {250, 370}); Tell(What::Potted, 4, 0.5, {400, 164}); ps::g.shown[4] = {396, 176};
      ps::Frame(); g_clock += 0.1; Shot("08_shot"); g_clock += 0.35; Shot("09_potted"); }
    { Fake& f = Scene(); Middle(f, 0, 0); Aim(f, 3); Tell(What::ColorsChosen, 1); ps::Frame(); g_clock += 0.6; Shot("10_colors"); }
    { Fake& f = Scene(); f.v.game.breaking = false; Aim(f, 1); Shot("11_open_table"); }
    { Fake& f = Scene(); Middle(f, 0, 0); Aim(f, 3); Press('T'); Shot("12_tuning"); }
    { Fake& f = Scene(); Middle(f, 0, 0); Aim(f, 3); Press(VK_ESCAPE); Pass(0.1); Shot("13_leave"); }
    for (const int winner : {0, 1}) {
        Fake& f = Scene(); Middle(f, winner, 0); f.v.phase = Phase::Over; f.v.game.over = true; f.v.game.winner = winner;
        f.v.balls[8].in = false; f.v.potted.push_back(8);
        Tell(What::GameOver, winner); ps::Frame(); Pass(1.0); g_clock += 1; Shot("14_result" + std::to_string(winner));
        f.v.game.turn = 1 - winner; Shot("15_result_early" + std::to_string(winner));
    }
    { Fake& f = Scene(); Middle(f, 0, 0); Aim(f, 3); pool::art::g_noPegs = true; Shot("16_no_pegs"); pool::art::g_noPegs = false; }
    { Fake& f = Scene(); Middle(f, 0, 0); Aim(f, 3); f.SetTuning({1000, 1000, 1400}); ps::g_tuning = f.t; Shot("17_big_pockets");
      f.SetTuning({1000, 1000, 700}); ps::g_tuning = f.t; Shot("18_small_pockets"); }
    // Both players for each message that is not in a picture above.
    for (int foul = 1; foul <= 6; ++foul) for (int turn = 0; turn < 2; ++turn) {
        Fake& f = Scene(); Middle(f, turn, 0); f.v.phase = Phase::Placing; f.v.placeOk = true;
        Tell(What::Foul, foul); Tell(What::TurnChanged, turn); ps::Frame(); g_clock += 0.4;
        g_haveArt = true; Paint(); CheckPicture("foul"); CHECK(Shows("Foul: ") && Shows("ball in hand"));
        CHECK(Shows("no ball reached a cushion") == (foul == 4));
        CHECK(Shows("fewer than 4 balls hit a cushion") == (foul == 5) && Shows("the time is up") == (foul == 6));
        if (foul == 4 && turn) Shot("23_no_cushion");
        if (foul == 5 && turn) Shot("24_weak_break");
    }
    { Fake& f = Scene(); f.v.phase = Phase::Placing; f.v.placeOk = true; f.v.balls[0].at = {214, 350}; Shot("25_break_place"); CHECK(Shows("left of the line")); }
    { Fake& f = Scene(); Middle(f, 0, 0); Aim(f, 3); f.v.timeLeft = 23.4; Shot("26_clock"); CHECK(Shows("24")); }
    { Fake& f = Scene(); Middle(f, 1, 0); Aim(f, 15); f.v.pulling = true; f.v.power = 0.4; f.v.timeLeft = 2.97; Shot("27_clock_hurry"); CHECK(Shows("3")); }
    { Fake& f = Scene(); f.v.game.turn = 1; f.v.phase = Phase::Placing; f.v.placeOk = true; f.v.timeLeft = 29.9;    // the break was never played
      Tell(What::Foul, 6); Tell(What::TurnChanged, 1); ps::Frame(); g_clock += 0.4; Shot("28_time_break"); CHECK(Shows("the time is up. Player 2 breaks") && !Shows("in hand")); }
    { Fake& f = Scene(); Middle(f, 0, 0); f.v.phase = Phase::Rolling; f.v.timeLeft = 30; Paint(); CHECK(!Shows("30")); }
    // Decisions that a player could wonder about.
    { Fake& f = Scene(); f.v.game.breaking = false; Tell(What::EightBack, 8); ps::Frame(); g_clock += 0.4; Shot("19_eight_back"); CHECK(Shows("it goes back. Player 1 goes on")); }
    { Fake& f = Scene(); f.v.game.breaking = false; f.v.game.turn = 1; f.v.phase = Phase::Placing; f.v.placeOk = true;
      Tell(What::Foul, 1); Tell(What::EightBack, 8); Tell(What::TurnChanged, 1); ps::Frame(); g_clock += 0.4; Shot("20_eight_back_foul"); CHECK(Shows("Foul in the break. The 8-ball is back, Player 2")); }
    { Fake& f = Scene(); f.v.game.turn = 1; f.v.phase = Phase::Placing; f.v.placeOk = true;
      Tell(What::Foul, 2); Tell(What::TurnChanged, 1); ps::Frame(); g_clock += 0.4; Shot("21_empty_break"); CHECK(Shows("the break hit no ball. Player 2 breaks") && Shows("Player 2 breaks") && !Shows("in hand")); }
    for (int why = 0; why < 4; ++why) {
        static const char* const text[] = {"too early", "the cue ball with the 8-ball", "the wrong ball before", "fell with Player 1's last ball"};
        Fake& f = Scene(); Middle(f, 0, 0); f.v.phase = Phase::Over; f.v.game.over = true; f.v.game.winner = 1; f.v.balls[8].in = false;
        if (why) for (int i = 1; i < 8; ++i) f.v.balls[i].in = false;
        f.v.game.foul = why == 1 ? Foul::CueBall : why == 2 ? Foul::WrongBall : Foul::None;
        Tell(What::GameOver, 1); ps::Frame(); Pass(1.0); g_clock += 1; Shot("22_lost" + std::to_string(why)); CHECK(Shows(text[why]) && Shows("Player 2 wins!"));
    }
    {   // all balls gone before there were colors: the eight is for both
        Fake& f = Scene(); f.v.game.breaking = false; for (int i = 1; i < pool::kBalls; ++i) if (i != 8) f.v.balls[i].in = false;
        CHECK(ps::OnEight(f.v, 0) && ps::OnEight(f.v, 1) && ps::Allowed(f.v, 8));
        f.v.balls[9].in = true; CHECK(!ps::OnEight(f.v, 0) && !ps::Allowed(f.v, 8) && ps::Allowed(f.v, 9));
    }
}

static void TestInput() {
    printf("mouse and keys\n");
    ps::Close();
    CHECK(!Down('A') && !Up('A') && !Send(WM_MOUSEMOVE, 0, At(5, 5)) && !Send(WM_LBUTTONDOWN, 0, At(5, 5)) && !Send(WM_LBUTTONUP, 0, At(5, 5)) && !Send(WM_CHAR, 'a'));
    ps::Frame(); Paint(); CHECK(g_calls.empty());
    {   // everything is ours while it shows, but for what the window itself needs
        Scene(); Paint();
        for (unsigned vk : {(unsigned)'A', (unsigned)VK_SPACE, (unsigned)VK_F1, (unsigned)VK_RETURN, (unsigned)VK_TAB}) CHECK(Press(vk));
        CHECK(Send(WM_CHAR, 'a') && Send(WM_RBUTTONDOWN, 0, At(5, 5)) && Send(WM_RBUTTONUP, 0, At(5, 5)) && Send(WM_MOUSEWHEEL, 0, 0) &&
              Send(WM_MBUTTONDOWN, 0, At(5, 5)) && Send(WM_MBUTTONUP, 0, At(5, 5)) && Send(WM_LBUTTONDBLCLK, MK_LBUTTON, At(400, 300)) && Send(WM_LBUTTONUP, 0, At(400, 300)));
        CHECK(!Down(VK_F11) && !Send(WM_SYSKEYDOWN, VK_F4) && !Send(WM_CLOSE) && !Send(WM_SIZE) && !Send(WM_PAINT) && !Send(WM_ACTIVATEAPP, 1) && !Send(WM_SETCURSOR, 0, HTCAPTION));
        CHECK(!Up('B'));                // pressed before we were there
        CHECK(ps::IsOpen() && ps::g.front == ps::Front::Table);
    }
    {   // the pull
        Fake& f = Scene(); Paint(); f.log.clear();
        CHECK(Send(WM_MOUSEMOVE, 0, At(300, 300)) && f.log == "m");
        Send(WM_LBUTTONDOWN, MK_LBUTTON, At(300, 300)); CHECK(f.log == "md" && ps::g_capture);
        Send(WM_MOUSEMOVE, MK_LBUTTON, At(200, 300)); Send(WM_LBUTTONUP, 0, At(200, 300)); CHECK(f.log == "mdmu" && !ps::g_capture);
        f.log.clear(); Send(WM_LBUTTONDOWN, MK_LBUTTON, At(300, 300)); Send(WM_RBUTTONDOWN, 0, At(300, 300)); CHECK(f.log == "dc" && !f.v.pulling);
        Send(WM_LBUTTONUP, 0, At(300, 300)); Send(WM_RBUTTONUP, 0, At(300, 300));
        for (int way = 0; way < 6; ++way) {     // each of these must cancel, and leave the game as it is
            f.v.pulling = false; Send(WM_LBUTTONDOWN, MK_LBUTTON, At(300, 300)); CHECK(f.v.pulling); f.log.clear();
            if (way == 0) CHECK(!Send(WM_KILLFOCUS));
            if (way == 1) CHECK(!Send(WM_ACTIVATEAPP, 0));
            if (way == 2) CHECK(!Send(WM_CAPTURECHANGED, 0, 0x1234));
            if (way == 3) Send(WM_MOUSEMOVE, 0, At(200, 200));  // the button was let go elsewhere
            if (way == 4) { g_menu = false; ps::Frame(); g_menu = true; }
            if (way == 5) Press(VK_ESCAPE);
            CHECK(!f.v.pulling && !ps::g_capture && f.log.find('u') == std::string::npos && f.log.find('N') == std::string::npos);
            CHECK(ps::IsOpen() && ps::g.front == ps::Front::Table);
            Send(WM_LBUTTONUP, 0, At(300, 300));
        }
        g_mouseKnown = false; f.log.clear(); Send(WM_MOUSEMOVE, 0, At(1, 1)); CHECK(Send(WM_LBUTTONDOWN, MK_LBUTTON, At(1, 1)) && f.log.empty());
        Send(WM_LBUTTONUP, 0, At(1, 1)); CHECK(f.log == "c"); g_mouseKnown = true;
        g_scale = 1.8; Paint(); CHECK(Click(ps::MenuBtn) && ps::g.front == ps::Front::Ask); g_scale = 1;
    }
    {   // the question
        Scene(); Paint(); Press(VK_ESCAPE); CHECK(ps::g.front == ps::Front::Ask); Pass(0.5); Paint();
        g_fake->log.clear(); Send(WM_LBUTTONDOWN, MK_LBUTTON, At(300, 450)); Send(WM_LBUTTONUP, 0, At(300, 450)); CHECK(g_fake->log.empty());
        Press(VK_ESCAPE); Pass(0.1); CHECK(ps::g.front == ps::Front::Table && ps::IsOpen());
        Paint(); Press(VK_F8); Pass(0.5); Paint(); Press(VK_RETURN); Pass(0.2); CHECK(ps::g.front == ps::Front::Table);   // the safe one comes first
        Paint(); Press(VK_ESCAPE); Pass(0.5); Paint(); Press(VK_TAB); CHECK(Down(VK_RETURN)); Pass(0.2); CHECK(!ps::IsOpen());
        CHECK(Send(WM_KEYDOWN, VK_RETURN, 0x40000001) && Send(WM_CHAR, 13) && Up(VK_RETURN));    // still held: not for the menu below
        CHECK(!Down(VK_RETURN) && !Up(VK_RETURN) && !Send(WM_CHAR, 13));
        Scene(); Paint(); Press(VK_ESCAPE); Pass(0.5); Paint(); CHECK(Click(ps::KeepBtn) && ps::g.front == ps::Front::Table && ps::IsOpen());
        // Pressed on one thing and let go on another: nothing.
        Paint(); Press(VK_ESCAPE); Pass(0.5); Paint();
        const ps::Box q = ps::g.rects[ps::QuitBtn];
        Send(WM_LBUTTONDOWN, MK_LBUTTON, At(q.x + 5, q.y + 5)); Send(WM_LBUTTONUP, 0, At(5, 5)); Pass(0.1); CHECK(ps::g.front == ps::Front::Ask);
        CHECK(Click(ps::QuitBtn) && !ps::IsOpen());
        // Closed while a button is down: its release is still ours, once.
        Scene(); Send(WM_LBUTTONDOWN, MK_LBUTTON, At(300, 300)); ps::Close(); CHECK(Send(WM_LBUTTONUP, 0, At(300, 300)) && !Send(WM_LBUTTONUP, 0, At(300, 300)));
    }
    {   // one of the game's own windows comes up
        Fake& f = Scene(); g_menu = false; f.advanced = 0; f.log.clear(); Pass(1); Paint();
        CHECK(!Down('A') && !Up('A') && !Send(WM_MOUSEMOVE, 0, At(5, 5)) && g_calls.empty() && f.advanced == 0 && ps::IsOpen() && !ps::Showing());
        g_menu = true; Pass(0.1); CHECK(ps::Showing() && f.advanced < 0.2);
    }
    // Alt-Tab can arrive while a Peggle dialog covers the table or after
    // the table closed. Held input from the table cannot leak into a menu.
    for (unsigned lost : {WM_KILLFOCUS, WM_CANCELMODE, WM_ACTIVATEAPP, WM_ACTIVATE})
        for (int state = 0; state < 3; ++state) {
            Fake& f = Scene(); Paint();
            CHECK(Down('A') && Send(WM_LBUTTONDOWN, MK_LBUTTON, At(300, 300)) && f.v.pulling);
            if (state == 1) g_menu = false;
            if (state == 2) ps::Close();
            CHECK(!Send(lost) && !ps::g_capture && ps::g_keys.none() && ps::g_buttons.none());
            CHECK(!Up('A'));
            if (state == 2) { CHECK(!Send(WM_CHAR, 'a')); continue; }
            CHECK(!f.v.pulling);
            g_menu = true;
            f.log.clear();
            CHECK(Send(WM_LBUTTONUP, 0, At(220, 300)) && f.log.empty());
            CHECK(Send(WM_LBUTTONDOWN, MK_LBUTTON, At(300, 300)) && f.v.pulling);
            CHECK(Send(WM_LBUTTONUP, 0, At(220, 300)) && !f.v.pulling && f.log == "du");
        }
}

static void TestFineInput() {
    Fake& f = Scene();
    Paint();
    CHECK(Shows("fine aim") && Shows("Left/Right") && Shows("wheel"));
    const auto aim = At(439, 312);
    CHECK(Send(WM_MOUSEMOVE, 0, aim));
    const double one = ps::kPi / 1800.;
    CHECK(Wheel(80) && Wheel(-20) && f.v.angle == 0);
    CHECK(Send(WM_MOUSEMOVE, 0, aim) && Wheel(60) && f.v.angle == -one);
    CHECK(Wheel(-3 * WHEEL_DELTA) && std::abs(f.v.angle - 2 * one) < 1e-8);
    CHECK(Send(0x020E, MAKEWPARAM(0, 120), At(13, 71)) && ps::g.x == 439 && ps::g.y == 312);
    CHECK(Press(VK_LEFT) && Down(VK_RIGHT) && Send(WM_KEYDOWN, VK_RIGHT, 0x40000001));
    CHECK(std::abs(f.v.angle - 3 * one) < 1e-8 && Up(VK_RIGHT));

    // A partial notch and a held key belong only to the current aim.
    for (int way = 0; way < 6; ++way) {
        CHECK(Down(VK_LEFT) && Wheel(60));
        const double angle = f.v.angle;
        if (way == 0) { CHECK(!Send(WM_KILLFOCUS)); }
        if (way == 1) { CHECK(!Send(WM_CANCELMODE)); }
        if (way == 2) {
            CHECK(Press(VK_ESCAPE) && Press(VK_RIGHT) && ps::g.focus == ps::QuitBtn);
            CHECK(Wheel(120) && Press(VK_ESCAPE)); Pass(.2);
        }
        if (way == 3) { CHECK(Press('T') && Wheel(120) && Press(VK_RIGHT) && Press('T')); }
        if (way == 4) { g_menu = false; ps::Frame(); CHECK(!Wheel(120)); g_menu = true; }
        if (way == 5) { CHECK(Send(WM_MOUSEMOVE, 0, At(440, 312))); }
        CHECK(Send(WM_KEYDOWN, VK_LEFT, 0x40000001) && Up(VK_LEFT));
        CHECK(Wheel(60) && Wheel(-60) && f.v.angle == angle && ps::g.front == ps::Front::Table);
    }
    for (Phase phase : {Phase::Placing, Phase::Rolling, Phase::Over}) {
        f.v.phase = phase;
        const double angle = f.v.angle;
        CHECK(Press(VK_RIGHT) && Wheel(120) && f.v.angle == angle);
    }
    ps::Close();
}

static void TestLeaving() {
    printf("leaving in every state\n");
    for (int state = 0; state < 7; ++state) {
        Fake& f = Scene(); Middle(f, 0, 0);
        if (state == 1) { f.v.pulling = true; f.v.power = 0.5; }
        if (state == 2) f.v.phase = Phase::Placing;
        if (state == 3) f.v.phase = Phase::Rolling;
        if (state == 4) { f.v.phase = Phase::Over; f.v.game.over = true; f.v.game.winner = 1; Tell(What::GameOver, 1); }
        if (state == 5) Press('T');
        if (state == 6) { Tell(What::Potted, 3, 1); Tell(What::Foul, 2); }
        ps::Frame(); Paint();
        if (state == 1) { Press(VK_ESCAPE); CHECK(!f.v.pulling); }
        if (state == 4) { Pass(2); Paint(); Press(VK_ESCAPE); }
        else { Press(VK_ESCAPE); Pass(0.5); Paint(); Press(VK_RIGHT); Press(VK_RETURN); }
        Pass(0.2);
        CHECK(!ps::IsOpen() && !ps::Showing() && ps::g.wins[0] + ps::g.wins[1] == 0 && ps::g.tube.empty() && !ps::g_panel);
        ps::Frame(); Paint(); CHECK(g_calls.empty() && !Press('T'));
        ps::Close(); CHECK(!ps::IsOpen());
    }
}

static void TestResult() {
    printf("the end of a game\n");
    ps::Report r; ps::TakeReport(r);
    Fake& f = Scene(); f.log.clear();
    f.v.phase = Phase::Over; f.v.game.over = true; f.v.game.winner = 1; f.v.game.turn = 1;
    Tell(What::GameOver, 1); ps::Frame(); CHECK(ps::g.front == ps::Front::Table);
    Pass(1.2); CHECK(ps::g.front == ps::Front::Result && ps::g.wins[1] == 1 && ps::g.wins[0] == 0); Paint();
    CHECK(Shows("Player 2 wins!") && Shows("Player 2 potted the 8-ball."));
    ps::g.overSince = g_clock; Press(VK_RETURN); Click(ps::LeaveBtn); Pass(0.2); CHECK(ps::IsOpen() && ps::g.front == ps::Front::Result);   // too soon
    Pass(1); Paint();
    const int breaker = ps::g.breaker;
    CHECK(Click(ps::AgainBtn) && ps::g.front == ps::Front::Table && ps::g.breaker == 1 - breaker && f.log.find('N') != std::string::npos && ps::g.wins[1] == 1);
    CHECK(ps::TakeReport(r) && r.games == 1 && !r.failed && !ps::TakeReport(r));
}

static void TestTuning() {
    printf("tuning\n");
    Fake& f = Scene(); ps::Report r; ps::TakeReport(r);
    Paint(); CHECK(!ps::Enabled(ps::RollMore) && !Shows("Friction"));
    Press('T'); Paint(); CHECK(Shows("Friction") && Shows("100%"));
    f.log.clear();
    CHECK(Click(ps::RollMore) && f.t.rollPerMille == 1100 && Click(ps::PowerLess) && f.t.powerPerMille == 950 && Click(ps::PocketMore) && f.t.pocketPerMille == 1025);
    Send(WM_LBUTTONDOWN, MK_LBUTTON, At(400, 583)); Send(WM_LBUTTONUP, 0, At(400, 583)); CHECK(f.log.find('d') == std::string::npos);   // no pull behind the panel
    CHECK(ps::TakeReport(r) && r.tuning.rollPerMille == 1100 && r.tuning.powerPerMille == 950);
    for (int i = 0; i < 60; ++i) { Paint(); Click(ps::PocketLess); }
    CHECK(f.t.pocketPerMille == 700 && ps::g_tuning == f.t);
    Paint(); Click(ps::ResetBtn); CHECK(f.t == Tuning());
    Paint(); Click(ps::RollLess); Press('T'); Paint(); CHECK(!Shows("Friction") && f.t.rollPerMille == 900);
    ps::Close(); ps::Open(3); CHECK(ps::g.play->GetTuning().rollPerMille == 900);  // kept until Peggle ends
}

static void TestClock() {
    printf("shot clock\n");
    Scene(); ps::Close(); ps::Open(5);                      // the real game from here on
    const auto now = [] { return ps::g.play->Now(); };
    Pass(1); Paint(); CHECK(now().timeLeft < 0 && now().phase == Phase::Placing && now().game.breaking);
    Pass(60); CHECK(now().turnNumber == 1);                 // off: all the time in the world
    ps::Report r; ps::TakeReport(r);
    Press('T'); Paint(); CHECK(Shows("Clock") && Shows("Off") && Click(ps::ClockBtn) && ps::g_shotClock && std::fabs(now().timeLeft - 30) < 0.1);
    CHECK(ps::TakeReport(r) && r.clock);
    Paint(); CHECK(Shows("30 sec") && Click(ps::ClockBtn) && now().timeLeft < 0); Paint(); Click(ps::ClockBtn); Press('T');
    Send(WM_MOUSEMOVE, 0, At(600, 250)); CHECK(now().balls[0].at.x <= pool::kLineX + 1e-6);    // the ball stays behind the line
    Send(WM_LBUTTONDOWN, MK_LBUTTON, At(200, 300)); Send(WM_LBUTTONUP, 0, At(200, 300)); CHECK(now().phase == Phase::Aiming);
    Pass(20); const double left = now().timeLeft; CHECK(left > 9 && left < 11);
    Press(VK_ESCAPE); Pass(15); CHECK(std::fabs(now().timeLeft - left) < 0.05);     // a question stops it
    Press(VK_ESCAPE); Pass(0.05); g_menu = false; Pass(15); g_menu = true; CHECK(std::fabs(now().timeLeft - left) < 0.15);
    const int who = now().game.turn;
    g_played.clear();
    Send(WM_LBUTTONDOWN, MK_LBUTTON, At(400, 300)); Send(WM_MOUSEMOVE, MK_LBUTTON, At(300, 300)); CHECK(now().pulling && ps::g_capture);
    Pass(left - 0.3); CHECK(now().pulling && now().game.turn == who);
    CHECK(std::count_if(g_played.begin(), g_played.end(), [](const Played& p) { return p.pitch == 12; }) == 5);   // one tick for each of the last seconds
    Pass(0.4); Paint(); CheckPicture("time up");
    CHECK(now().game.turn == 1 - who && now().phase == Phase::Placing && !now().pulling && !ps::g_capture && Shows("the time is up"));
    Send(WM_LBUTTONUP, 0, At(300, 300)); Send(WM_LBUTTONDOWN, MK_LBUTTON, At(200, 300)); Send(WM_LBUTTONUP, 0, At(200, 300));
    CHECK(now().phase == Phase::Placing);                   // that click was meant for the shot
    Pass(0.6); Send(WM_LBUTTONDOWN, MK_LBUTTON, At(200, 300)); Send(WM_LBUTTONUP, 0, At(200, 300)); CHECK(now().phase == Phase::Aiming);
    ps::Close(); ps::Open(6); CHECK(ps::g_shotClock && std::fabs(now().timeLeft - 30) < 0.1);  // kept until Peggle ends
    ps::Close(); ps::g_shotClock = false;
}

static void TestSounds() {
    printf("sounds\n");
    using pool::art::Sound;
    Scene();
    const auto count = [](Sound s) { return std::count_if(g_played.begin(), g_played.end(), [s](const Played& p) { return p.sound == s; }); };
    for (int i = 0; i < 40; ++i) Tell(What::BallHit, 1, 0.1 + 0.02 * i);
    ps::Frame(); CHECK(count(Sound::Hit) == 1);
    const double loud = g_played.empty() ? 0 : g_played[0].volume;
    g_clock += 0.5; Tell(What::BallHit, 1, 0.05); ps::Frame(); CHECK(count(Sound::Hit) == 2 && g_played.back().volume < loud);
    g_played.clear(); g_clock += 1;
    size_t most = 0;                    // a break: many of everything for a second
    for (int i = 0; i < 100; ++i) {
        for (int k = 0; k < 6; ++k) Tell(k % 2 ? What::Cushion : What::BallHit, 1, 0.5);
        g_clock += 0.01; ps::Frame();
        size_t now = 0;
        for (const Played& p : g_played) now += g_clock - p.at < ps::kVoiceTime - 0.001;
        most = std::max(most, now);
    }
    CHECK(most <= ps::kMostVoices && most >= 4);
    Tell(What::Potted, 3, 0.5); Tell(What::Foul, 1); ps::Frame(); CHECK(count(Sound::Pocket) == 1 && count(Sound::Foul) == 1);  // never lost
    g_played.clear(); g_clock += 1;
    Tell(What::Shot, 0, 1); Tell(What::ColorsChosen, 1); Tell(What::GameOver, 0); ps::Frame();
    CHECK(count(Sound::Shot) == 1 && count(Sound::Colors) == 1 && count(Sound::Win) == 1 && count(Sound::Applause) == 1);
    g_soundOk = false; for (int i = 0; i < 20; ++i) { g_clock += 0.1; Tell(What::BallHit, 1, 1); ps::Frame(); }
    g_soundOk = true;
    g_played.clear(); g_clock += 0.1; Tell(What::BallHit, 1, 1); ps::Frame(); CHECK(g_played.size() == 1);
}

static void TestRolling() {
    printf("rolling balls\n");
    ps::Turned t;
    pool::BallView b; b.in = true; b.heading = {1, 0};
    b.rolled = ps::kBallR * ps::kPi / 2; ps::Roll(t, b);            // a quarter turn to the right: the top goes right
    CHECK(std::fabs(t.m[0][2] - 1) < 1e-9 && std::fabs(t.m[2][2]) < 1e-9 && std::fabs(t.m[2][0] + 1) < 1e-9);
    t = ps::Turned(); b.heading = {0, 1}; ps::Roll(t, b); CHECK(std::fabs(t.m[1][2] - 1) < 1e-9);
    for (int i = 0; i < 100000; ++i) { b.rolled += 0.37; b.heading = {std::cos(i * 0.01), std::sin(i * 0.01)}; ps::Roll(t, b); }
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) {
        double d = 0; for (int k = 0; k < 3; ++k) d += t.m[k][i] * t.m[k][j];
        CHECK(std::fabs(d - (i == j)) < 1e-9);
    }
    b.rolled = NAN; ps::Roll(t, b); b.rolled = 5; b.heading = {0, 0}; ps::Roll(t, b); CHECK(std::isfinite(t.m[0][0]));
}

static void TestSkippedPictures() {
    printf("balls potted while no picture was drawn\n");
    g_haveArt = true;
    const pool::Table table;
    for (int k = 0; k < 6; ++k) for (int ball : {0, 1, 8, 9}) for (int from = 0; from < 5; ++from) {
        Fake& f = Scene(); Middle(f, 0, 0); f.v.phase = Phase::Rolling;
        f.v.balls[8].at = {470, 330}; f.v.balls[1].at = {180, 210};
        Paint();                        // the last picture; then it falls somewhere else
        static const Point last[] = {{130, 180}, {670, 440}, {400, 312}, {-5000, 7}, {NAN, NAN}};
        ps::g.shown[ball] = last[from];
        f.v.balls[ball].in = false;
        const ps::Hole h = ps::HoleOf(table, k);
        Tell(ball ? What::Potted : What::CuePotted, ball, 1, {h.x + 6, h.y - 5}); ps::Frame();
        CHECK(ps::g.drops.size() == 1);
        for (int i = 0; i < 28; ++i) {
            Paint(); CheckBalls("skipped");
            for (const ps::Drop& d : ps::g.drops) {
                CHECK(std::hypot(d.from.x - h.x, d.from.y - h.y) < h.r + 0.01 && d.to.x == h.x && d.to.y == h.y);
                const double side = (last[from].x - h.x) * (d.from.x - h.x) + (last[from].y - h.y) * (d.from.y - h.y);
                CHECK(from > 2 || side > 0);    // from where it came, if that can be true
            }
            g_clock += 0.01; ps::Frame();
        }
    }
}

// Every place where a ball can be without falling, by the numbers of the game's table.
static void TestHoles() {
    printf("holes\n");
    for (int size = 700; size <= 1400; size += 100) {
        const pool::Table t(1000, 1000, size);
        const double px = ps::kPixel;
        double worst = 0, late = 1000;
        for (int k = 0; k < 6; ++k) {
            const ps::Hole h = ps::HoleOf(t, k);
            CHECK(std::fabs(h.r - ps::HoleOf(t, 0).r) < 1e-9);      // all the same size
            const double cx = t.pocket[k].x / px, cy = t.pocket[k].y / px, fall = t.pocket[k].r / px;
            for (double y = cy - 45; y <= cy + 45; y += 0.75) for (double x = cx - 45; x <= cx + 45; x += 0.75) {
                if (x < -4 || x > 564 || y < -4 || y > 284) continue;   // nothing gets behind the cushions
                const double gone = fall - std::hypot(x - cx, y - cy);
                if (gone >= 0.75) continue;     // long since fallen
                bool free = true;
                for (const pool::Pt& j : t.jaw) free &= std::hypot(x - j.x / px, y - j.y / px) >= 14;
                const double c = t.corner / px, s = t.side / px;
                if ((y < 9 || y > 271) && x >= c && x <= 560 - c && std::fabs(x - 280) >= s) free = false;
                if ((x < 9 || x > 551) && y >= c && y <= 280 - c) free = false;
                if (!free) continue;
                const double over = Over({pool::kTableX + x, pool::kTableY + y}, h);
                if (gone <= 0) worst = std::max(worst, over);
                else late = std::min(late, over);   // just now: it must be at the hole
            }
        }
        CHECK(worst < 0.53 && late > 0.05);
        if (!(worst < 0.53 && late > 0.05)) printf("  pockets %d%%: %.4f of a ball that stays, %.4f of one that has just fallen\n", size / 10, worst, late);
        if (size == 700 || size == 1000 || size == 1400) printf("  pockets %d%%: radius %.1f, at most %.0f%% of a ball that stays lies over a hole\n", size / 10, ps::HoleOf(t, 0).r, worst * 100);
    }
}

static void TestErrors() {
    printf("errors\n");
    ps::Draw(nullptr); Scene(); ps::Draw(nullptr);
    ps::g_panel = true; ps::g_wish = ps::Wish::Again;
    g_haveArt = false; g_throw = true; int dummy = 0; ps::Draw(&dummy); g_throw = false;
    CHECK(!ps::IsOpen() && !ps::g_panel && ps::TakeWish() == ps::Wish::None);
    ps::Report r; CHECK(ps::TakeReport(r) && r.failed);
    ps::Open(1); CHECK(ps::IsOpen()); ps::Open(2); ps::Close();
    Fake& f = Scene();                  // nonsense from the game's side
    f.v.aimBall = 99; f.v.game.color[0] = 1; f.v.potted = {0, 55, -3, 4, 4};
    Tell(What::Potted, 77); Tell(What::Foul, -9);
    f.v.power = 7; f.v.pulling = true; f.v.balls[3].at = {-5000, 9};
    ps::Frame(); g_haveArt = false; Paint(); CHECK(ps::IsOpen());
}

// The real game behind it: whole games played with the mouse by someone who looks for the
// easiest pot, drawn all the time. These pictures are what a player sees.
static bool Look(double x, double y) { Send(WM_MOUSEMOVE, 0, At(x, y)); return true; }
static Point Easiest() {                // where to point the mouse
    const View v = ps::g.play->Now();
    const pool::Table table(1000, 1000, ps::g_tuning.pocketPerMille);
    const Point c = v.balls[0].at;
    Point best = {400, 312}, any = best;
    double least = 1e9;
    for (int i = 1; i < pool::kBalls; ++i) if (v.balls[i].in && ps::Allowed(v, i)) {
        const Point b = v.balls[i].at;
        any = b;
        for (int k = 0; k < 6; ++k) {
            const ps::Hole h = ps::HoleOf(table, k);
            const double d = std::hypot(h.x - b.x, h.y - b.y), gx = b.x - (h.x - b.x) / d * 18, gy = b.y - (h.y - b.y) / d * 18;
            const double e = std::hypot(gx - c.x, gy - c.y), cut = ((gx - c.x) * (h.x - b.x) + (gy - c.y) * (h.y - b.y)) / std::max(1e-9, e * d);
            const double hard = (1.05 - cut) * 1000 + d + e * 0.5;
            if (cut < 0.3 || e < 14 || hard >= least) continue;
            Look(gx, gy);
            if (ps::g.play->Now().aimBall != i) continue;       // something is in the way
            least = hard; best = {gx, gy};
        }
    }
    return least < 1e9 ? best : any;
}
static void TestRealGame() {
    printf("whole games through the window's messages\n");
    int results = 0, shots = 0, lines = 0, views = 0;
    double least = 1000;
    bool have[8] = {};
    for (uint32_t seed = 1; seed <= 6; ++seed) {
        ps::Close(); ps::g_tuning = Tuning(); ps::g_tuning.pocketPerMille = seed == 4 ? 700 : seed == 5 ? 1400 : 1000; ps::g_shotClock = seed == 2; g_scale = seed % 3 ? 1 : 1.35;
        ps::Open(seed * 977);
        const auto once = [&](int i, const char* name) {
            if (!std::exchange(have[i], true)) { Shot(name); CheckBalls(name); }
            g_haveArt = true;
        };
        g_haveArt = true; Paint();
        const int until = shots + 60;
        for (int steps = 0; steps < 20000 && shots < until && ps::g.front != ps::Front::Result; ++steps) {
            const View v = ps::g.play->Now();
            if (v.phase == Phase::Placing) {
                const double x = 160 + (steps * 97) % 480, y = 200 + (steps * 61) % 220;
                Look(x, y); if (ps::g.play->Now().placeOk) { if (v.game.breaking) once(7, "r7_break_place"); else once(5, "r5_placing"); }
                Send(WM_LBUTTONDOWN, MK_LBUTTON, At(x, y)); Send(WM_LBUTTONUP, 0, At(x, y));
                Pass(0.02);
            } else if (v.phase == Phase::Aiming) {
                const Point to = v.game.breaking ? v.balls[1].at : Easiest(), c = v.balls[0].at;
                const double d = std::max(1.0, std::hypot(to.x - c.x, to.y - c.y)), ux = (to.x - c.x) / d, uy = (to.y - c.y) / d;
                for (int turn = 0; turn < 24; ++turn) {         // the line all around, then the shot
                    const double a = turn * ps::kPi / 12 + shots;
                    Look(c.x + std::cos(a) * 60, c.y + std::sin(a) * 60);
                    least = std::min(least, Room(ps::g.play->Now(), ps::g.play->Now().aimBall)); ++lines;
                }
                Look(to.x, to.y);
                least = std::min(least, Room(ps::g.play->Now(), ps::g.play->Now().aimBall));
                if (v.game.breaking) once(0, "r0_break");
                else if (v.game.color[0] && v.potted.size() >= 4) { Pass(5); once(1, "r1_aim"); }
                const double pull = 150 * (v.game.breaking ? 1 : 0.55 + 0.05 * (shots % 6));
                Send(WM_LBUTTONDOWN, MK_LBUTTON, At(to.x, to.y));
                Send(WM_MOUSEMOVE, MK_LBUTTON, At(to.x - ux * pull, to.y - uy * pull));
                CHECK(ps::g.play->Now().pulling);
                if (v.potted.size() >= 6) once(2, "r2_pull");
                Send(WM_LBUTTONUP, 0, At(to.x - ux * pull, to.y - uy * pull));
                CHECK(ps::g.play->Now().phase == Phase::Rolling);
                Pass(0.05);
                if (v.game.breaking && !have[3]) { Pass(0.75); once(3, "r3_rolling"); }
                ++shots;
            } else {
                const size_t potted = v.potted.size();
                Pass(steps % 3 ? 0.05 : 0.3);   // some with a hitch
                g_haveArt = true; Paint(); CheckBalls("rolling"); ++views;
                if (ps::g.play->Now().potted.size() > potted && ps::g.play->Now().phase == Phase::Rolling && v.game.color[0]) once(4, "r4_potted");
            }
            if (steps % 16 == 0) { Paint(); CheckPicture("game"); CheckBalls("game"); }
        }
        if (ps::g.front == ps::Front::Result) { ++results; g_clock += 1; Paint(); CheckPicture("result"); once(6, "r6_result"); CHECK(ps::g.wins[0] + ps::g.wins[1] == 1); }
        CHECK(ps::IsOpen());
    }
    g_scale = 1;
    CHECK(shots > 50 && results > 0);
    CHECK(least > -0.05);               // the line ends at the first ball it meets
    for (int i = 0; i < 8; ++i) CHECK(have[i]);
    printf("  %d shots, %d of 6 games finished, %d lines, the nearest ball beside one %.3f px clear, balls checked in %d pictures\n", shots, results, lines, least, views);
}

#include "pool_screen_online.h"
#include "pool_screen_between.h"

static void LoadWidths(const char* path) {
    static const int guess[] = {7, 8, 9, 13, 18, 18, 11, 11, 11, 11, 11, 11, 11, 11, 11};
    for (int f = 0; f < 15; ++f) for (int& w : g_widths[f]) w = guess[f];
    FILE* f = nullptr;
    if (!path || fopen_s(&f, path, "r") || !f) return;
    int font, c, w;
    while (fscanf_s(f, "%d %d %d", &font, &c, &w) == 3) if (font >= 0 && font < 15 && c >= 0 && c < 128) g_widths[font][c] = w;
    fclose(f);
    g_real = true;
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);   // never open a window
    if (argc > 1) g_out = argv[1];
    LoadWidths(argc > 2 ? argv[2] : nullptr);
    ps::g_time = [] { return g_clock; };
    ps::g_ctrl = [] { return false; }; // never sample the user's keyboard, even when testing F8
    TestRoom(); TestPictures(); TestInput(); TestFineInput(); TestLeaving(); TestResult(); TestTuning(); TestClock(); TestSounds(); TestRolling(); TestSkippedPictures(); TestHoles(); TestErrors(); TestOnline(); TestBetween(); TestRealGame();
    for (const pool::art::Kind k : {pool::art::Kind::Font, pool::art::Kind::Width, pool::art::Kind::Box, pool::art::Kind::Click}) CHECK(pool::art::g_steps[(int)k] > 0);
    ps::Close(); ps::g_shotClock = false;
    printf("%d checks passed, %d failed\n", g_passed, g_failed);
    return g_failed ? 1 : 0;
}
