// Offline test for smooth.cpp: the game's own main loop, tick, objects and collisions, with made-up
// drawing and a made-up clock. It never opens the game or a window.
//
//   test_smooth <memory image>                       with a made-up moving object
//   test_smooth <memory image> <base.dat> <level>... and real shots: each must be the same, bit for
//                                                    bit, with 100 pictures a second and with more
#define main trace_test_main
#include "test_duel_trace.cpp"
#undef main
#include "../src/smooth.cpp"

namespace sm = pvp::smooth;

namespace {
double g_time = 5e6;                            // in microseconds
std::mt19937 g_chance(1);
double Chance() { return g_chance() / 4294967296.0; }
int64_t FakeClock() { return static_cast<int64_t>(g_time); }
DWORD WINAPI FakeMilliseconds() { return static_cast<DWORD>(g_time / 1000); }
void WINAPI FakeSleep(DWORD ms) { g_time = std::floor(g_time / 1000 + ms) * 1000 + 1000 * Chance(); }   // up to 1 ms late
void FakeWait(double t) { if (t > g_time) g_time = t + 30 * Chance(); }

struct Shown { double time; void* object; float x, y; bool ball; };
struct Load {                                   // in microseconds, and how often
    double tick = 500, picture = 1500, hitch = 0;
    double show = 0;                            // showing it takes this long
    double refresh = 0;                         // or until the display begins its next one
} g_load;
uint8_t g_deleteLater[16];
double g_stepFrom = 0, g_oldInput = 0;          // the longest that a tick came after the step began
std::vector<Shown> g_shown;
std::vector<double> g_pictureTimes;
World* g_w = nullptr;
bool g_allDirty = false;                        // as game.cpp has it while we draw over the menu
bool g_done = false, g_dirty = false, g_record = false, g_badDraw = false;
int g_marks = 0;
void* g_probe = nullptr;                        // without a level: moved by the test

void __fastcall MarkDirty(void*, void*, void* child) { g_dirty = g_dirty || child == g_w->B(); ++g_marks; }
void __fastcall NopFloat(void*, void*, float) {}

void (*g_inTick)() = nullptr;                  // what the player does then
bool __fastcall OneFrame(void* app, void*) {    // DoUpdateFrames
    g_oldInput = std::max(g_oldInput, g_time - g_stepFrom);
    g_time += g_load.tick * (0.5 + Chance()) + (Chance() < g_load.hitch ? 35000 * Chance() : 0);
    ++At<int>(app, 0x484);
    if (g_probe) {
        At<float>(g_probe, 0x134) += 7.25f;
        At<float>(g_probe, 0x138) -= 3.5f;
    } else if (At<int>(g_w->L(), 4) == Shot) {
        g_w->OneTick();
        if (!At<uint32_t>(g_w->B(), 0x1A4) || At<int>(g_w->L(), 8) == 2999) {
            At<int>(g_w->L(), 4) = 3;
            g_w->OneTick();
            g_done = true;
        }
    }
    g_dirty = true;
    if (g_inTick) g_inTick();
    sm::Tick();
    return true;
}

// As the real ones do first, bricks bring their outline up to date when they are drawn.
template <uint32_t Address> void __fastcall FakeDraw(void* o, void*, void* graphics) {
    const uint32_t vt = At<uint32_t>(o, 0);
    if (vt == sm::kPolyVt || vt == sm::kBrickVt) Call(0x47D880, o);
    const size_t place = sm::PlaceOf(o);
    if (g_record && place && Address != sm::kTextDraw)
        g_shown.push_back({g_time, o, At<float>(o, place) + At<float>(graphics, 8), At<float>(o, place + 4) + At<float>(graphics, 0xC),
                           vt == sm::kBallVt && At<int>(o, 0x10) != 3});
}
float g_zoomSeen = 0;
bool __fastcall FakeZoom(void* board, void*, void*) { g_zoomSeen = At<float>(board, 0xF8); return false; }

void __fastcall FakeBeforeFlip(void*, void*, void*, int) {}
void __fastcall FakeShow(void*, void*, void*) {
    g_time += g_load.show / 4;
    if (sm::g_installed) reinterpret_cast<void(__thiscall*)(void*, void*, int)>(sm::kBeforeFlip)(nullptr, nullptr, 1);
    g_time += g_load.show * 3 / 4;
    if (g_load.refresh) g_time = (std::floor(g_time / g_load.refresh) + 1) * g_load.refresh;
}

void __fastcall DrawPicture(void* app, void*) { // DrawDirtyStuff
    At<uint8_t>(app, 0x45A) = 0;
    if (!std::exchange(g_dirty, false) && !g_allDirty) return;
    ++At<int>(app, 0x480);
    g_pictureTimes.push_back(g_time);
    // What Direct3D may leave behind. The extra pictures leave something else, which must not show.
    static int lastTick = -1;
    sm::SetControlX87(std::exchange(lastTick, At<int>(app, 0x484)) == lastTick ? 0xC7F : 0x7F);
    alignas(8) uint8_t graphics[0x80] = {};
    graphics[0x4C] = 1;
    At<float>(graphics, 8) = 0.1f;
    const std::vector<uint8_t> before(graphics, graphics + sizeof graphics);
    reinterpret_cast<bool(__thiscall*)(void*, void*)>(sm::kZoom)(g_w->B(), graphics);
    reinterpret_cast<List*>(&g_w->board[0x190])->All();
    for (void* o : g_w->All()) {
        const uint32_t vt = At<uint32_t>(o, 0);
        const uint32_t fn = vt == sm::kBallVt ? sm::kBallDraw : vt == sm::kHoleVt ? sm::kHoleDraw :
                            vt == sm::kBrickVt ? sm::kBrickDraw : vt == sm::kPolyVt ? sm::kPolyDraw : 0;
        if (!fn) continue;
        if (!sm::g_installed) {                 // the real ones need the game's pictures
            if (vt == sm::kPolyVt || vt == sm::kBrickVt) Call(0x47D880, o);
            continue;
        }
        Call(fn, o, static_cast<void*>(graphics));
        Call(sm::kTextDraw, o, static_cast<void*>(graphics));
        g_badDraw = g_badDraw || memcmp(before.data(), graphics, sizeof graphics) != 0;
    }
    g_time += g_load.picture * (0.7 + 0.6 * Chance());
    if (sm::g_installed) reinterpret_cast<void(__thiscall*)(void*, void*)>(sm::kShow)(app, nullptr);
    else FakeShow(app, nullptr, nullptr);
}

void* g_appVtable[0x200 / 4];
void SetUp(World& w) {
    g_w = &w;
    void* app = w.app.data();
    for (void*& f : g_appVtable) f = reinterpret_cast<void*>(&Nothing);
    g_appVtable[0x24 / 4] = reinterpret_cast<void*>(&OneFrame);
    g_appVtable[0x28 / 4] = reinterpret_cast<void*>(&NopFloat);
    g_appVtable[0x16C / 4] = reinterpret_cast<void*>(&DrawPicture);
    // The game's own MarkDirty tells the parent, which is made up.
    static void* parentVtable[0x80 / 4];
    static void* parent = parentVtable;
    parentVtable[0x40 / 4] = reinterpret_cast<void*>(&MarkDirty);
    At<void*>(w.B(), 0x14) = &parent;
    At<void*>(app, 0) = g_appVtable;
    At<uint32_t>(w.B(), 0) = sm::kBoardVt;
    At<int>(app, 0x454) = 10;
    At<double>(app, 0x490) = 1;
    At<uint8_t>(app, 0x344) = At<uint8_t>(app, 0x4F9) = At<uint8_t>(app, 0x4FA) = At<uint8_t>(app, 0x4FB) = 1;
    At<float>(w.B(), 0xF8) = 1;
    g_done = false;
    g_shown.clear();
    g_pictureTimes.clear();
}
void Step(World& w) {                           // what the game's UpdateAppStep does around it
    int& state = At<int>(w.app.data(), 0x488);
    if (state == 3 || state == 0) state = 1;
    g_time += 5;                                // the game may go round without a pause
    g_stepFrom = g_time;
    Call<bool>(sm::kProcess, w.app.data(), 1);
}

template <uint32_t A> void UseFakeDraw() { sm::Shift<A>::original = &FakeDraw<A>; }
void Start(int rate) {
    std::string error;
    auto* deletes = reinterpret_cast<uint8_t*>(sm::kDeleteLater);
    std::vector<uint8_t> made(deletes, deletes + 16);
    memcpy(deletes, g_deleteLater, 16);         // as it was, or it would rightly be refused
    CHECK(sm::Install(rate, sm::kShowGame, error) && sm::g_installed && error.empty());
    memcpy(deletes, made.data(), 16);
    UseFakeDraw<sm::kBallGlow>(); UseFakeDraw<sm::kPolyGlow>(); UseFakeDraw<sm::kBrickGlow>(); UseFakeDraw<sm::kBallDraw>();
    UseFakeDraw<sm::kPolyDraw>(); UseFakeDraw<sm::kBrickDraw>(); UseFakeDraw<sm::kHoleDraw>(); UseFakeDraw<sm::kTextDraw>();
    sm::oZoom = &FakeZoom;
    sm::oShow = &FakeShow;
    sm::oBeforeFlip = &FakeBeforeFlip;
}

void TestRate() {
    int r = 7;
    CHECK(sm::ParseRate("", r) && r == 0);
    CHECK(sm::ParseRate("0", r) && r == 0);
    CHECK(sm::ParseRate("screen", r) && r == sm::kScreenRate);
    CHECK(sm::ParseRate("Screen", r) && r == sm::kScreenRate);
    CHECK(sm::ParseRate("240", r) && r == 240);
    CHECK(sm::ParseRate("100", r) && r == sm::kOnlyMeasure);
    CHECK(sm::ParseRate("max", r) && r == sm::kUncapped && sm::ParseRate("timer", r) && r == sm::kOnlyTimer);
    CHECK(sm::ParseShow("", r) && r == sm::kShowGame && sm::ParseShow("game", r) && r == sm::kShowGame);
    CHECK(sm::ParseShow("nolock", r) && r == sm::kShowNoLock && sm::ParseShow("Copy", r) && r == sm::kShowCopy);
    CHECK(sm::ParseShow("auto", r) && r == sm::kShowAuto && !sm::ParseShow("fast", r) && r == sm::kShowGame);
    for (const char* bad : {"99", "501", "-1", "240x", "fast", "99999999999999", "2 40"}) CHECK(!sm::ParseRate(bad, r) && r == 0);
}

void TestInstallSmooth(const std::vector<uint8_t>& good) {
    auto* image = reinterpret_cast<uint8_t*>(kImageBase);
    std::string error;
    CHECK(sm::Install(0, 0, error) && !sm::g_installed && memcmp(image, good.data(), kImageSize) == 0);
    for (const sm::Signature& s : sm::kSignatures) {        // other code: hands off
        uint8_t& code = image[s.address - kImageBase + 9];
        code ^= 1;
        error.clear();
        CHECK(!sm::Install(240, 0, error) && Has(error, Format("%X", s.address).c_str()) && !sm::g_installed);
        code ^= 1;
        CHECK(memcmp(image, good.data(), kImageSize) == 0);
    }
    CHECK(sm::Install(240, 0, error) && sm::g_installed);
    for (const sm::Hook& h : sm::kHooks) CHECK(image[h.target - kImageBase] == 0xE9);
    sm::Uninstall();
    CHECK(memcmp(image, good.data(), kImageSize) == 0);
}

// How evenly a thing moved from picture to picture: the largest difference between where it was
// shown and where a steady movement would have it, in pixels.
double Unevenness(const std::vector<Shown>& s, size_t from) {
    const Shown &a = s[from], &b = s.back();
    double worst = 0;
    for (size_t i = from; i < s.size(); ++i)
        worst = std::max(worst, std::fabs(a.x + (b.x - a.x) * (s[i].time - a.time) / (b.time - a.time) - s[i].x));
    return worst;
}

// One ball at a steady 725 pixels a second.
void TestBeat() {
    static uint8_t ball[0x200];
    const auto run = [&](int rate, double seconds) {
        memset(ball, 0, sizeof ball);
        At<uint32_t>(ball, 0) = sm::kBallVt;
        At<int>(ball, 0x10) = 2;
        auto w = std::make_unique<World>(std::vector<void*>());
        reinterpret_cast<List*>(&w->board[0x190])->Add(ball);
        SetUp(*w);
        g_probe = ball;
        g_record = true;
        if (rate) Start(rate);
        g_oldInput = 0;
        const double end = g_time + seconds * 1e6;
        while (g_time < end) Step(*w);
        g_record = false;
        g_probe = nullptr;
        return w;
    };
    g_load = Load();
    for (int rate : {120, 144, 165, 240, 360}) {
        auto w = run(rate, 5);
        const int ticks = At<int>(w->app.data(), 0x484), pictures = At<int>(w->app.data(), 0x480);
        CHECK(ticks >= 498 && ticks <= 501);
        CHECK(pictures > rate * 5 * 0.93 && pictures <= rate * 5 + 5);
        const double off = Unevenness(g_shown, g_shown.size() / 4);
        double same = 0;
        for (size_t i = 1; i < g_shown.size(); ++i) same += g_shown[i].x == g_shown[i - 1].x;
        printf("%d a second wanted: %.1f pictures, %.1f ticks, at most %.2f pixels off an even movement, %d pictures the same as before\n",
               rate, pictures / 5.0, ticks / 5.0, off, int(same));
        CHECK(off < 1.5 && same < 5);           // 7.25 would be a whole tick
        // It is never drawn where it has not been yet, and at most a little over a tick late.
        CHECK(g_shown.back().x <= At<float>(ball, 0x134) && g_shown.back().x > At<float>(ball, 0x134) - 2.2 * 7.25);
        CHECK(!g_badDraw && g_marks > 0);
        CHECK(g_oldInput < 100);                // the mouse was read just before each tick, not before the pause
        sm::Uninstall();
    }
    // In full screen, showing a picture can take long. That must not cost the extra ones, only
    // make ticks a little late; none may get lost.
    struct { double show, refresh; int wanted, least, most; } slow[] = {
        {500, 1e6 / 240, 240, 190, 242}, {7000, 0, 240, 108, 125}, {500, 1e6 / 120, 240, 105, 121}, {500, 1e6 / 144, 144, 125, 145},
        {12000, 0, 240, 68, 80}};
    for (const auto& c : slow) {
        g_load.show = c.show;
        g_load.refresh = c.refresh;
        auto w = run(c.wanted, 5);
        const int ticks = At<int>(w->app.data(), 0x484), pictures = At<int>(w->app.data(), 0x480);
        const double off = Unevenness(g_shown, g_shown.size() / 4);
        const std::string report = sm::Report();
        printf("showing takes %.1f ms, display %.0f Hz: %.1f pictures, %.1f ticks, at most %.2f pixels off\n  %s\n",
               c.show / 1000, c.refresh ? 1e6 / c.refresh : 0, pictures / 5.0, ticks / 5.0, off, report.c_str());
        CHECK(ticks >= 497 && ticks <= 501);
        CHECK(pictures >= c.least * 5 && pictures <= c.most * 5);
        CHECK(off < 7.25);
        CHECK(Has(report, "extra pictures: ") && Has(report, " drawn, ") && Has(report, "window, by the clock"));
        CHECK(Has(report, "THE OPTION GIVES (ALMOST) NO MORE PICTURES: no time is left") == (c.show >= 7000));
        sm::Uninstall();
    }
    g_load = Load();
    {   // The log: the game by itself, and with an obstacle.
        auto w = run(sm::kOnlyMeasure, 5);
        const int ticks = At<int>(w->app.data(), 0x484), pictures = At<int>(w->app.data(), 0x480);
        const std::string report = sm::Report();
        printf("only measured: %s\n", report.c_str());
        CHECK(pictures <= ticks && Has(report, "extra pictures: 0 tried, 0 drawn, 0 shown") && Has(report, "only measured") && !Has(report, "THE OPTION"));
        CHECK(sm::g_stats.ticks == 0 && !*sm::Problem() && sm::Report().empty());
        CHECK(!Has(report, "longest sleep of the game 0.0"));
        w->app[0x5C8] = 1;
        sm::Uninstall();
        CHECK(sm::Report().empty());
        Start(240);
        g_probe = ball;
        for (const double end = g_time + 2e6; g_time < end;) Step(*w);
        g_probe = nullptr;
        CHECK(Has(sm::Report(), "\nTHE OPTION GIVES (ALMOST) NO MORE PICTURES: the game waits for the display") && *sm::Problem());
        w->app[0x5C8] = 0;                      // nothing moves: that is no fault
        for (const double end = g_time + 2e6; g_time < end;) Step(*w);
        sm::Report();
        g_dirty = false;
        for (const double end = g_time + 2e6; g_time < end;) Step(*w);
        sm::Uninstall();
    }
    {   // Uncapped: as many as there is time for, up to 1000, and still 100 ticks.
        g_load.picture = 300;
        g_load.show = 1600;
        auto w = run(sm::kUncapped, 5);
        int ticks = At<int>(w->app.data(), 0x484), pictures = At<int>(w->app.data(), 0x480);
        std::string report = sm::Report();
        printf("uncapped, 1.9 ms each: %.1f pictures, %.1f ticks, at most %.2f pixels off\n  %s\n", pictures / 5.0, ticks / 5.0,
               Unevenness(g_shown, g_shown.size() / 4), report.c_str());
        CHECK(ticks >= 498 && ticks <= 501 && pictures > 400 * 5 && !Has(report, "THE OPTION"));
        sm::Uninstall();
        g_load.show = 100;
        w = run(sm::kUncapped, 5);
        ticks = At<int>(w->app.data(), 0x484), pictures = At<int>(w->app.data(), 0x480);
        printf("uncapped, 0.4 ms each: %.1f pictures, %.1f ticks\n", pictures / 5.0, ticks / 5.0);
        CHECK(ticks >= 498 && ticks <= 501 && pictures > 900 * 5 && pictures <= 1000 * 5 + 5);
        sm::Uninstall();
        g_load = Load();
        w = run(sm::kOnlyTimer, 5);             // one picture for each tick, and no sleep of the game
        ticks = At<int>(w->app.data(), 0x484), pictures = At<int>(w->app.data(), 0x480);
        report = sm::Report();
        CHECK(ticks >= 498 && ticks <= 501 && pictures <= ticks && pictures >= ticks - 1 && !*sm::Problem());
        CHECK(Has(report, "longest sleep of the game 0.0") && Has(report, "0 tried") && !Has(report, "THE OPTION"));
        CHECK(g_oldInput < 100);
        sm::Uninstall();
    }
    {   // The player turns it off and on: that comes from inside a tick, which the hooked code itself began.
        g_load = Load();
        auto w = run(240, 0.3);
        static int s_tick, s_off, s_on, s_pictures; static bool s_clean; static std::vector<uint8_t> s_plain;
        s_tick = s_off = s_on = s_pictures = 0; s_clean = true; s_plain.clear();
        static int* s_drawn; s_drawn = &At<int>(w->app.data(), 0x480);
        g_probe = ball;
        g_inTick = [] {
            if (++s_tick % 37) return;
            const auto code = [] { std::vector<uint8_t> all; for (const sm::Hook& h : sm::kHooks) all.insert(all.end(), reinterpret_cast<uint8_t*>(h.target), reinterpret_cast<uint8_t*>(h.target) + 8); return all; };
            (sm::g_installed ? s_on : s_off) += *s_drawn - s_pictures; s_pictures = *s_drawn;
            if (!sm::g_installed) { Start(240); return; }
            sm::Uninstall();
            if (s_plain.empty()) s_plain = code();
            s_clean = s_clean && !sm::g_installed && !sm::Rate() && code() == s_plain && s_plain[0] != 0xE9;
        };
        s_pictures = *s_drawn;
        const int ticks = At<int>(w->app.data(), 0x484);
        const double from = g_time, x = At<float>(ball, 0x134);
        while (s_tick < 37 * 40) Step(*w);
        g_inTick = nullptr; g_probe = nullptr;
        const int done = At<int>(w->app.data(), 0x484) - ticks;
        printf("switched 40 times during a tick: %d ticks in %.2f s, %d pictures while on, %d while off\n", done, (g_time - from) / 1e6, s_on, s_off);
        CHECK(s_clean && done == s_tick && std::fabs((g_time - from) / 1e4 - done) < 0.02 * done);       // the pace of the game stays
        CHECK(s_on > 37 * 20 * 1.8 && s_off <= 37 * 20 + 20 && At<float>(ball, 0x134) > x);
        sm::Uninstall();
    }
    // Everything that must stop it, one at a time.
    const auto extra = [&](auto change) {
        auto w = run(240, 0.3);
        change(*w);
        g_probe = ball;
        for (int i = 0; i < 20; ++i) Step(*w);
        const int ticks = At<int>(w->app.data(), 0x484), pictures = At<int>(w->app.data(), 0x480);
        const double end = g_time + 1e6;
        while (g_time < end) Step(*w);
        g_probe = nullptr;
        sm::Uninstall();
        return At<int>(w->app.data(), 0x480) - pictures > At<int>(w->app.data(), 0x484) - ticks + 5;
    };
    CHECK(extra([](World&) {}));
    const auto fullScreen = [](World& w) {
        w.app[0x344] = 0;
        w.app[0x5B8] = w.app[0x5C8] = w.app[0x5C9] = 1;
        At<int>(w.app.data(), 0x5B4) = 100;
    };
    CHECK(extra([&](World& w) { fullScreen(w); w.app[0x5B9] = 1; }));       // full screen, by the clock
    CHECK(!extra([&](World& w) { fullScreen(w); w.app[0x5B9] = 1; At<int>(w.app.data(), 0x5B4) = 60; }));
    {   // The game itself decides that the display is too fast to go by.
        auto w = run(240, 0.3);
        fullScreen(*w);
        CHECK(!w->app[0x5B9] && *sm::Obstacle(w->app.data()));
        g_probe = ball;
        const int before = At<int>(w->app.data(), 0x484);
        while (!w->app[0x5B9] && At<int>(w->app.data(), 0x484) < before + 1000) Step(*w);
        CHECK(w->app[0x5B9] && !*sm::Obstacle(w->app.data()));
        printf("full screen: goes by the clock after %d ticks\n", At<int>(w->app.data(), 0x484) - before);
        g_probe = nullptr;
        sm::Uninstall();
    }
    CHECK(!extra([](World& w) { w.app[0x4CF] = 1; }));                      // minimized
    CHECK(!extra([](World& w) { w.app[0x5C8] = 1; }));                      // a window that waits for the display
    CHECK(!extra([](World& w) { w.app[0x4FA] = 0; }));                      // loading
    CHECK(!extra([](World& w) { At<int>(w.B(), 0x10C) = 5; }));             // shaking
    CHECK(!extra([](World& w) { reinterpret_cast<List*>(&w.board[0x190])->Clear(); }));     // nothing moves
    CHECK(!extra([](World& w) { At<uint32_t>(w.B(), 0) = 0x5D76D4; }));     // not a board
    CHECK(!extra([](World& w) { At<void*>(w.app.data(), 0x7B8) = nullptr; }));              // no board
    // The pool table: over the main menu, so no board, and all of it is drawn anew in each picture. As many as in
    // a level, or the game's own 100 if nobody says that it is there. The mouse is read right before each tick.
    static bool s_table;
    for (int rate : {240, int(sm::kUncapped)}) for (const bool known : {false, true}) {
        s_table = known; sm::SetTable([] { return s_table; }); g_allDirty = true;
        auto w = run(rate, 0.3);
        fullScreen(*w);
        w->app[0x5B9] = 1;
        At<void*>(w->app.data(), 0x7B8) = nullptr;
        g_probe = ball;
        for (int i = 0; i < 20; ++i) Step(*w);
        CHECK(sm::BetweenTicks() == known);
        sm::Restart();
        g_oldInput = 0;
        const int ticks = At<int>(w->app.data(), 0x484), pictures = At<int>(w->app.data(), 0x480);
        for (const double end = g_time + 5e6; g_time < end;) Step(*w);
        const int newTicks = At<int>(w->app.data(), 0x484) - ticks, newPictures = At<int>(w->app.data(), 0x480) - pictures;
        printf("pool table: %d pictures in %d ticks\n", newPictures, newTicks);
        CHECK(newTicks >= 498 && newTicks <= 501 && !*sm::Problem());
        if (known) {
            CHECK(rate < 0 ? newPictures > 1500 : newPictures > 1160 && newPictures <= 1205);
            w->app[0x4CF] = 1; CHECK(!sm::BetweenTicks()); w->app[0x4CF] = 0;       // minimized
            s_table = false; CHECK(!sm::BetweenTicks());
        } else CHECK(std::abs(newPictures - newTicks) <= 1 && !sm::g_stats.tried && Has(sm::Report(), ("none in " + std::to_string(newTicks) + " ticks: no board").c_str()));
        CHECK(g_oldInput < 100);
        g_probe = nullptr;
        g_allDirty = false;
        sm::SetTable(nullptr);
        sm::Uninstall();
    }
}

void TestPlaces() {
    const float v[3] = {10, 4, 1};
    CHECK(sm::Between(v, 1, 3, 0) == 10 && sm::Between(v, 1, 3, 1) == 4 && sm::Between(v, 1, 3, 2) == 1);
    CHECK(sm::Between(v, 1, 3, 0.5) == 7 && sm::Between(v, 1, 3, 9) == 1 && sm::Between(v, 1, 3, -1) == 10);
    CHECK(sm::Between(v, 1, 2, 1.5) == 4 && sm::Between(v, 1, 1, 1.5) == 10);
    static uint8_t ball[0x200];
    memset(ball, 0, sizeof ball);
    At<uint32_t>(ball, 0) = sm::kBallVt;
    World w({});
    reinterpret_cast<List*>(&w.board[0x190])->Add(ball);
    SetUp(w);
    sm::Forget();
    sm::Look(w.B());
    CHECK(sm::g_tracks.size() == 1 && sm::g_tracks[0].known == 1 && !sm::g_moving);
    At<float>(ball, 0x134) = 5;
    sm::Look(w.B());
    CHECK(sm::g_tracks[0].known == 2 && sm::g_moving);
    At<float>(ball, 0x134) = 500;                           // a jump starts again
    sm::Look(w.B());
    CHECK(sm::g_tracks[0].known == 1);
    At<uint32_t>(ball, 0x134) = 0x7FC00000;                 // not a number
    sm::Look(w.B());
    CHECK(sm::g_tracks[0].known == 1);
    ball[0x140] = 1;                                        // in the cannon
    sm::Look(w.B());
    CHECK(sm::g_tracks.empty());
    ball[0x140] = 0;
    At<int>(ball, 0x10) = 3;                                // a peg: another field
    sm::Look(w.B());
    CHECK(sm::g_tracks.size() == 1 && sm::g_tracks[0].field == 0xEC && sm::g_tracks[0].known == 1);
    At<float>(w.B(), 0xF8) = 1.1f;                          // the camera
    sm::Look(w.B());
    CHECK(sm::g_moving && sm::g_camera.known == 3);
    At<float>(w.B(), 0xF8) = 2;
    sm::Look(w.B());
    CHECK(sm::g_camera.known == 1);
    sm::Forget();
}

// The camera and the drawing calls by themselves, half a tick back.
void TestHooks() {
    static uint8_t ball[0x200];
    memset(ball, 0, sizeof ball);
    At<uint32_t>(ball, 0) = sm::kBallVt;
    World w({});
    reinterpret_cast<List*>(&w.board[0x190])->Add(ball);
    SetUp(w);
    Start(240);
    sm::Look(w.B());
    At<float>(w.B(), 0xF8) = 1.1f;
    At<float>(ball, 0x134) = 8;
    sm::Look(w.B());
    const std::vector<uint8_t> board = w.board, was(ball, ball + sizeof ball);
    alignas(8) uint8_t graphics[0x80] = {};
    const auto draw = [&](bool timed, bool screen) {
        graphics[0x4C] = screen;
        sm::g_drawing = timed;
        sm::g_back = 0.5;
        g_shown.clear();
        g_record = true;
        reinterpret_cast<bool(__thiscall*)(void*, void*)>(sm::kZoom)(w.B(), graphics);
        Call(sm::kBallDraw, ball, static_cast<void*>(graphics));
        g_record = sm::g_drawing = false;
        return g_shown.size() == 1 ? g_shown[0].x : -1.f;
    };
    CHECK(draw(true, true) == 4 && std::fabs(g_zoomSeen - 1.05f) < 1e-5f);
    CHECK(draw(true, false) == 8);              // into a picture that is kept: where it really is
    CHECK(draw(false, true) == 8 && g_zoomSeen == 1.1f);    // a picture that we did not time
    CHECK(w.board == board && memcmp(ball, was.data(), sizeof ball) == 0);
    CHECK(At<float>(graphics, 8) == 0 && At<float>(graphics, 0xC) == 0);
    sm::Uninstall();
}

// The game's own code that shows a picture in full screen, with a made-up display.
std::string g_calls;
uint8_t g_draws[8], g_back[8], g_screen[8];     // the three surfaces
const char* NameOf(void* s) { return s == g_draws ? "drawn" : s == g_back ? "back" : s == g_screen ? "screen" : "?"; }
long __stdcall FakeLock(void* s, void*, void*, uint32_t flags, void*) { g_calls += Format("lock %s %x;", NameOf(s), flags); return 0; }
long __stdcall FakeUnlock(void* s, void*) { g_calls += Format("unlock %s;", NameOf(s)); return 0; }
long __stdcall FakeBlt(void* s, void*, void* from, void*, uint32_t flags, void*) { g_calls += Format("copy %s to %s %x;", NameOf(from), NameOf(s), flags); return 0; }
long __stdcall FakeFlip(void* s, void*, uint32_t flags) { g_calls += Format("flip %s %x;", NameOf(s), flags); return 0; }
BOOL WINAPI FakeToScreen(HWND, POINT*) { return TRUE; }
void __fastcall GoodShow(void*, void*, void*) {}
void __fastcall FailedShow(void*, void*, void*) { *reinterpret_cast<uint8_t*>(sm::kShowFailed) = 1; }
int g_scenes = 0;
long __stdcall FakeEndScene(void*) { ++g_scenes; return 0; }

void TestShowing(const std::vector<uint8_t>& good) {
    static void* table[0x90 / 4];
    table[0x14 / 4] = reinterpret_cast<void*>(&FakeBlt);
    table[0x2C / 4] = reinterpret_cast<void*>(&FakeFlip);
    table[0x64 / 4] = reinterpret_cast<void*>(&FakeLock);
    table[0x80 / 4] = reinterpret_cast<void*>(&FakeUnlock);
    for (uint8_t* s : {g_draws, g_back, g_screen}) At<void*>(s, 0) = table;
    *reinterpret_cast<void**>(0x5D209C) = reinterpret_cast<void*>(&EnterCriticalSection);
    *reinterpret_cast<void**>(0x5D20A0) = reinterpret_cast<void*>(&LeaveCriticalSection);
    *reinterpret_cast<void**>(0x5D22BC) = reinterpret_cast<void*>(&FakeToScreen);
    *reinterpret_cast<void**>(0x5D233C) = reinterpret_cast<void*>(&FakeToScreen);       // GetWindowPlacement
    *reinterpret_cast<void**>(0x5D22D4) = reinterpret_cast<void*>(&OffsetRect);
    static uint8_t display[0xE00], threeD[0x100], device[8];
    static void* deviceTable[0x40 / 4];
    deviceTable[0x18 / 4] = reinterpret_cast<void*>(&FakeEndScene);
    At<void*>(device, 0) = deviceTable;
    At<void*>(threeD, 0x20) = device;
    InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(display + 0x3C));
    World w({});
    SetUp(w);
    void* app = w.app.data();
    At<void*>(app, 0x36C) = display;
    At<uint8_t>(app, 0x369) = 1;
    At<void*>(display, 0x2C) = app;
    At<void*>(display, 0x30) = threeD;
    At<void*>(display, 0x60) = g_screen;
    At<void*>(display, 0x64) = g_back;
    At<void*>(display, 0x68) = g_draws;
    display[0xCDC] = display[0x38] = 1;
    memset(reinterpret_cast<void*>(0x64A57C), 0, 0x18);     // the text of the last 3D error: none
    *reinterpret_cast<int*>(0x64A590) = 15;
    *reinterpret_cast<uint16_t*>(sm::kNoPictures) = 0;
    const auto show = [&] {
        g_calls.clear();
        g_scenes = 0;
        threeD[0x3C] = 1;                       // in a scene
        reinterpret_cast<void(__thiscall*)(void*, void*)>(sm::kShow)(app, nullptr);
        CHECK(g_scenes == 1 && !w.app[0x368]);
        return g_calls;
    };
    const std::string own = "lock drawn 11;unlock drawn;copy drawn to back 1000000;flip screen 1;";
    CHECK(show() == own);                       // the game by itself
    const struct { int way; std::string calls; } ways[] = {
        {sm::kShowGame, own}, {sm::kShowNoLock, "copy drawn to back 1000000;flip screen 1;"}, {sm::kShowCopy, "copy drawn to screen 1000000;"},
        {sm::kShowAuto, "copy drawn to back 1000000;flip screen 1;"}};
    for (const auto& way : ways) {
        std::string error;
        uint8_t made[16];
        memcpy(made, reinterpret_cast<void*>(sm::kDeleteLater), 16);
        memcpy(reinterpret_cast<void*>(sm::kDeleteLater), g_deleteLater, 16);
        CHECK(sm::Install(240, way.way, error));
        memcpy(reinterpret_cast<void*>(sm::kDeleteLater), made, 16);
        CHECK(show() == own);                   // nothing changes before the first tick
        sm::Tick();
        // The bars beside the picture are only filled on the game's way, so that comes first.
        const auto barsFirst = [&] {
            for (int i = 0; i < 3 && way.way == sm::kShowCopy; ++i) CHECK(show() == own);
            for (int i = 0; i < 3; ++i) CHECK(show() == way.calls);
        };
        CHECK(sm::g_lockIsOurs);
        barsFirst();
        w.app[0x4FB] = 0;                       // still loading: the game's way
        CHECK(show() == own);
        w.app[0x4FB] = 1;
        barsFirst();
        w.app[0x4CF] = 1;                       // minimized: also the game's way
        CHECK(show() == own);
        w.app[0x4CF] = 0;
        barsFirst();
        w.app[0x4CF] = 1;                       // minimized without any picture
        sm::Tick();
        w.app[0x4CF] = 0;
        barsFirst();
        *reinterpret_cast<uint8_t*>(sm::kShowFailed) = 1;   // the display was lost
        sm::hShow(app, nullptr, nullptr);
        *reinterpret_cast<uint8_t*>(sm::kShowFailed) = 0;
        barsFirst();
        static uint8_t other[8];                // and made anew
        At<void*>(other, 0) = table;
        At<void*>(display, 0x60) = other;
        sm::hShow(app, nullptr, nullptr);
        At<void*>(display, 0x60) = g_screen;
        barsFirst();
        display[0xCDC] = 0;                     // no display. The game tries again after a second, so not here
        *reinterpret_cast<DWORD*>(0x6874A8) = FakeMilliseconds();
        g_calls.clear();
        reinterpret_cast<void(__thiscall*)(void*, void*)>(sm::kShow)(app, nullptr);
        CHECK(g_calls.empty());
        display[0xCDC] = 1;
        *reinterpret_cast<uint8_t*>(sm::kShowFailed) = 0;
        sm::Uninstall();
        CHECK(!sm::g_lockIsOurs && show() == own);
        CHECK(memcmp(reinterpret_cast<void*>(sm::kShow), &good[sm::kShow - kImageBase], 16) == 0 &&
              memcmp(reinterpret_cast<void*>(sm::kLock), &good[sm::kLock - kImageBase], 16) == 0);
    }
    // A way that this display refuses: back to the game's. After some good pictures a failure is Alt+Tab.
    for (int shown : {0, 20}) {
        Start(240);
        sm::Tick();
        sm::g_show = sm::g_way = sm::kShowCopy;
        for (int i = 0; i < shown + 3; ++i) sm::hShow(app, nullptr, nullptr);       // 3 the game's way
        if (!shown) CHECK(sm::g_flips == 0);
        sm::oShow = &FailedShow;
        sm::hShow(app, nullptr, nullptr);
        CHECK(sm::g_way == (shown ? sm::kShowCopy : sm::kShowGame) && !w.app[0x368]);
        CHECK(sm::TakeRefused() == !shown && !sm::TakeRefused());
        const auto original = sm::oShow;
        const auto fail = [&](int good) {       // a new display, some good pictures, then none
            *reinterpret_cast<uint8_t*>(sm::kShowFailed) = 0;
            sm::oShow = &GoodShow;
            for (int i = 0; i < good + 3; ++i) sm::hShow(app, nullptr, nullptr);
            sm::oShow = original;
            for (int i = 0; i < 5; ++i) sm::hShow(app, nullptr, nullptr);       // one failure, however often it is tried
        };
        if (shown) {
            fail(3); fail(50); fail(3);         // works again in between
            CHECK(sm::g_way == sm::kShowCopy && !sm::TakeRefused());
            fail(3);                            // the third in a row
            CHECK(sm::g_way == sm::kShowGame && sm::TakeRefused());
        }
        *reinterpret_cast<uint8_t*>(sm::kShowFailed) = 0;
        sm::Uninstall();
    }
    At<void*>(app, 0x36C) = nullptr;
}

// "Uncap Framerate": the rate of the display that Peggle is on, exactly, and again after a change.
double g_hz = 0;
int g_reads = 0;
double FakeRate(HMONITOR) { ++g_reads; return g_hz; }
void TestScreenRate() {
    printf("this PC's display: %.3f Hz\n", sm::RateOf(MonitorFromWindow(nullptr, MONITOR_DEFAULTTOPRIMARY)));
    static uint8_t ball[0x200];
    memset(ball, 0, sizeof ball);
    At<uint32_t>(ball, 0) = sm::kBallVt;
    At<int>(ball, 0x10) = 2;
    World w({});
    reinterpret_cast<List*>(&w.board[0x190])->Add(ball);
    SetUp(w);
    const auto readRate = std::exchange(sm::ReadRate, &FakeRate);
    g_load = Load();
    g_hz = 143.98;
    g_probe = ball;
    g_reads = 0;
    Start(sm::kScreenRate);
    const auto pictures = [&](double seconds, int& ticks) {
        const int t = At<int>(w.app.data(), 0x484), p = At<int>(w.app.data(), 0x480);
        for (const double end = g_time + seconds * 1e6; g_time < end;) { Step(w); }
        ticks = At<int>(w.app.data(), 0x484) - t;
        return (At<int>(w.app.data(), 0x480) - p) / seconds;
    };
    const auto settle = [&] { for (int i = 0; i < 60; ++i) sm::Tick(); };
    settle();
    CHECK(g_reads == 1 && std::fabs(sm::g_period - 1e6 / 143.98) < 1e-6 && sm::Rate() == 144 && sm::ScreenRate() == 144);
    int ticks = 0;
    double n = pictures(20, ticks);
    printf("a display of 143.98 Hz: %.2f pictures, %d ticks in 20 s\n", n, ticks);
    CHECK(n > 134 && n < 144.1 && ticks >= 1997 && ticks <= 2002);
    for (double hz : {239.76, 165.0, 60.0, 59.94, 100.0, 120.0}) {          // onto another display
        g_hz = hz;
        sm::g_monitor = reinterpret_cast<HMONITOR>(1);
        settle();
        n = pictures(5, ticks);
        printf("then %.2f Hz: %.1f pictures, %d ticks in 5 s\n", hz, n, ticks);
        CHECK(ticks >= 498 && ticks <= 501);
        if (hz > 100) CHECK(n > hz * 0.93 && n < hz + 1 && !sm::SlowScreen());
        else CHECK(n < 101 && sm::SlowScreen() && !Has(sm::Report(), "THE OPTION"));      // the game's own way, and that is no fault
    }
    g_hz = 75;                                                              // the same display with another mode
    sm::LookAgain();
    sm::Tick();
    CHECK(sm::ScreenRate() == 75 && sm::SlowScreen());
    g_hz = 0;                                                               // it does not say
    sm::LookAgain();
    sm::Tick();
    CHECK(sm::SlowScreen() && sm::ScreenRate() == 0);
    sm::Uninstall();
    g_probe = nullptr;
    sm::ReadRate = readRate;
}

// The same shot with the game's own pictures and with more.
void TestShots(const std::vector<char>& base, const std::vector<char>& file, const char* name) {
    std::string error;
    CreateDirectoryW(kFolder, nullptr);
    CHECK(Install(kFolder, error) && g_installed);
    int files = 0, extra = 0, shots = 0;
    const auto shot = [&](float angle, int rate, unsigned luck) {
        sm::SetControlX87(0x27F);               // before loading: it rounds too
        std::vector<void*> v = ReadObjects(base), more = ReadObjects(file);
        v.insert(v.end(), more.begin(), more.end());
        Call(0x4FB640, reinterpret_cast<void*>(kRng), 4711u);
        reinterpret_cast<uint32_t(__cdecl*)()>(0x4FCE50)();
        World w(v);
        SetUp(w);
        g_chance.seed(luck);
        w.Fire(angle);
        if (rate) Start(rate);
        for (int i = 0; i < 100000 && !g_done; ++i) Step(w);
        CHECK(g_done);
        const int pictures = At<int>(w.app.data(), 0x480), ticks = At<int>(w.app.data(), 0x484);
        if (rate) { extra += pictures - ticks; sm::Uninstall(); }
        sm::SetControlX87(0x27F);
        ++files;
    };
    for (float angle : {3.6f, 4.2f, 4.9f, 5.6f}) {
        const int first = files + 1;
        Recording a, b;
        g_load = Load();
        shot(angle, 0, 1);
        CHECK(ReadRecording(File(first).c_str(), a) && a.frames.size() > 30);
        const Load loads[] = {{500, 1500, 0}, {900, 2500, 0.03, 500, 1e6 / 240}, {2000, 7000, 0.01}};
        for (int rate : {144, 240, int(sm::kUncapped)}) for (const Load& l : loads) {
            g_load = l;
            shot(angle, rate, 100 + files);
            CHECK(ReadRecording(File(files).c_str(), b));
            const Report r = Compare(a, b);
            CHECK(r.code == 0);
            if (r.code) printf("%s", r.text.c_str());
            shots += r.code == 0;
        }
    }
    CHECK(extra > 0 && !g_badDraw);
    printf("%-16s %d shots the same with %d extra pictures\n", name, shots, extra);
    Uninstall();
    Clean();
}

// With the real clock: what Windows' timers make of it, on this PC and at this priority.
void TestRealTime() {
    static uint8_t ball[0x200];
    At<uint32_t>(ball, 0) = sm::kBallVt;
    At<int>(ball, 0x10) = 2;
    World w({});
    reinterpret_cast<List*>(&w.board[0x190])->Add(ball);
    SetUp(w);
    timeBeginPeriod(1);                         // as the game does
    pvp::meter::g_clock = pvp::meter::Clock;
    sm::g_gameClock = timeGetTime;
    sm::WaitUntil = sm::ReallyWait;
    *reinterpret_cast<void**>(0x5D23E8) = reinterpret_cast<void*>(&timeGetTime);
    *reinterpret_cast<void**>(0x5D20D8) = reinterpret_cast<void*>(&Sleep);
    g_probe = ball;
    Start(240);
    std::vector<double> gaps;
    double last = 0;
    int seen = 0;
    const double begin = static_cast<double>(pvp::meter::Clock());
    while (pvp::meter::Clock() < begin + 2e6) {
        Step(w);
        const int pictures = At<int>(w.app.data(), 0x480);
        if (pictures == std::exchange(seen, pictures)) continue;
        const double now = static_cast<double>(pvp::meter::Clock());
        if (last) gaps.push_back((now - last) / 1000);
        last = now;
    }
    const int ticks = At<int>(w.app.data(), 0x484);
    std::sort(gaps.begin(), gaps.end());
    if (!gaps.empty())
        printf("real clock, 240 wanted: %.1f pictures and %.1f ticks a second, between pictures %.2f ms (99%%: %.2f, longest %.2f)\n",
               seen / 2.0, ticks / 2.0, gaps[gaps.size() / 2], gaps[gaps.size() * 99 / 100], gaps.back());
    CHECK(ticks <= 202);                        // never more; fewer only if this PC is busy
    CHECK(seen > ticks);
    g_probe = nullptr;
    sm::Uninstall();
    timeEndPeriod(1);
}
} // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (argc > 1 && !GetEnvironmentVariableW(L"PVP_TEST_CHILD", nullptr, 0)) return RunWithReservedImage();
    AddVectoredExceptionHandler(1, [](EXCEPTION_POINTERS* what) -> LONG {      // says where before it ends
        if (what->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION) {
            printf("crash at %p, address %08lx, last calls: %s\n", what->ExceptionRecord->ExceptionAddress,
                   static_cast<unsigned long>(what->ExceptionRecord->ExceptionInformation[1]), g_calls.c_str());
            const auto* stack = reinterpret_cast<const uint32_t*>(what->ContextRecord->Esp);
            for (int i = 0; i < 24; ++i) printf("%08x ", stack[i]);
            puts("");
        }
        return EXCEPTION_CONTINUE_SEARCH;
    });
    TestRate();
    if (argc > 1) {
        const std::vector<char> image = ReadAll(argv[1]);
        if (image.size() < kImageSize) { puts("The memory image could not be read."); return 2; }
        const std::vector<uint8_t> good(image.begin(), image.begin() + kImageSize);
        if (!VirtualAlloc(reinterpret_cast<void*>(kImageBase), kImageSize, MEM_COMMIT, PAGE_EXECUTE_READWRITE)) return 3;
        memcpy(reinterpret_cast<void*>(kImageBase), good.data(), kImageSize);
        Clean();
        TestInstallSmooth(good);
        Redirect(0x59C159, &GameNew);
        Redirect(0x59BB00, &GameDelete);
        *reinterpret_cast<void**>(0x5D20E0) = reinterpret_cast<void*>(&Inc);
        *reinterpret_cast<void**>(0x5D20DC) = reinterpret_cast<void*>(&Dec);
        *reinterpret_cast<void**>(0x5D23E8) = reinterpret_cast<void*>(&FakeMilliseconds);
        *reinterpret_cast<void**>(0x5D20D8) = reinterpret_cast<void*>(&FakeSleep);
        Redirect(0x523C70, &Tuned);
        Redirect(0x523CD0, &TunedFloat);
        *reinterpret_cast<void**>(0x650A6C) = nullptr;
        *reinterpret_cast<uint8_t*>(0x650A60) = 1;          // no pictures
        Redirect(0x4704A0, &Touched);
        Redirect(0x40FED0, &BallLost);
        memcpy(g_deleteLater, reinterpret_cast<void*>(sm::kDeleteLater), 16);
        Redirect(sm::kDeleteLater, &Nothing);                       // deletes old windows
        pvp::meter::g_clock = FakeClock;
        sm::g_gameClock = FakeMilliseconds;
        sm::WaitUntil = FakeWait;
        TestPlaces();
        TestHooks();
        TestShowing(good);
        TestBeat();
        TestScreenRate();
        for (int i = 3; i < argc; ++i) TestShots(ReadAll(argv[2]), ReadAll(argv[i]), argv[i] + std::string(argv[i]).find_last_of("/\\") + 1);
        if (argc < 4) puts("skipped: no level files given, so no real shots");
        TestRealTime();
        Clean();
    } else {
        puts("skipped: no memory image given");
    }
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
