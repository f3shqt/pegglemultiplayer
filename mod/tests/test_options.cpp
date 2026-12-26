// Offline test for options.cpp: the game's own code makes Peggle's Options window, places it and draws
// it, with the game's pictures and letters. Nothing appears on the display (bigsurface_scene.h).
//   test_options <memory image> draw <art.bin> <fonts.bin> <fonts.txt> <menu.txt> <base.dat> <level.dat> <out>
#include "bigsurface_scene.h"
#include "letters.h"
#include "scene_lines.h"
#include "../src/options.cpp"
namespace opt = pvp::options;
namespace big = pvp::bigsurface;

namespace {
using scene::Rig;
using namespace letters;

std::vector<void*> Widgets(void* dialog) {
    std::vector<void*> all;
    for (size_t o : {0x94, 0x98, 0x180, 0x184, 0x188, 0x18C, 0x190, 0x194, 0x198, 0x19C, 0x1A8, 0x1AC, 0x1B0}) if (void* w = At<void*>(dialog, o)) all.push_back(w);
    if (opt::Dialog* d = opt::Find(dialog)) for (void* w : d->box) all.push_back(w);
    return all;
}
void DrawDialog(void* to, void* dialog) {
    std::vector<void*> all = Widgets(dialog);
    all.insert(all.begin(), dialog);
    for (void* w : all) if (At<uint8_t>(w, 0x54)) {
        alignas(8) uint8_t own[0x80];
        memcpy(own, to, sizeof own);
        Call(0x4CD190, own, At<int>(w, 0x30), At<int>(w, 0x34));        // Translate
        reinterpret_cast<void(__thiscall*)(void*, void*)>((*static_cast<uint32_t**>(w))[0x68 / 4])(w, own);
    }
}
void* Open(bool inLevel) {              // as 40C210, without the sound and the sliding in
    void* self = calloc(1, 0x1BC);
    Call<void*>(opt::kMake, self, int(inLevel));
    reinterpret_cast<void(__cdecl*)(void*, int, int, int)>(0x40BC20)(self, 440, 0, -1);
    return self;
}
int g_fullNow = 0;
void SetAll(const std::vector<opt::Switch>& all) {
    opt::Switch now[opt::Count];
    std::copy(all.begin(), all.end(), now);
    opt::Set(now, g_fullNow != 0);
}
void Tell(void* dialog, const char* what) {
    printf("%s: window %d,%d %dx%d\n", what, At<int>(dialog, 0x30), At<int>(dialog, 0x34), At<int>(dialog, 0x38), At<int>(dialog, 0x3C));
    for (void* w : Widgets(dialog)) printf("   %s %d,%d %dx%d\n", At<uint8_t>(w, 0x54) ? "shown " : "hidden", At<int>(w, 0x30), At<int>(w, 0x34), At<int>(w, 0x38), At<int>(w, 0x3C));
}

void UseApp(Rig& rig, int mode, void* board) {
    uint8_t* app = rig.app.data();
    *reinterpret_cast<void**>(0x687394) = *reinterpret_cast<void**>(0x6873AC) = app;
    At<uint32_t>(app, 0) = 0x5D7CBC;
    At<int>(app, 0x760) = mode;
    At<void*>(app, 0x7B8) = board;
    At<uint8_t>(app, 0x343) = 0;
}

// Letters and pictures of the right size without the game's art, for the layout.
void PlainLetters() {
    static void* vtable[] = {&FontEnd, &FontAscent, &FontPad, &FontDescent, &FontHeight, &FontLine, &FontSpacing, &FontWidth, &FontChar, &FontCharKern, &FontDraw, &FontCopy};
    const struct { uint32_t id; int w, h, rows; } pictures[] = {{0x64FEE4, 171, 136, 1}, {0x64FF88, 171, 102, 1}, {0x650108, 246, 249, 1},
        {0x65037C, 152, 22, 1}, {0x650478, 111, 70, 2}, {0x650490, 120, 81, 1}};
    for (const auto& p : pictures) scene::Put(p.id, p.w, p.h, 1, p.rows, nullptr);
    const struct { uint32_t id; int ascent, pad, line, high; } fonts[] = {{0x650308, 19, 4, 0, 20}, {0x64FFD4, 35, 5, 0, 31}, {0x650178, 18, 0, -2, 21},
        {0x64FF4C, 11, 0, 0, 13}, {0x650174, 14, 5, 0, 15}, {0x64FFFC, 14, 5, 0, 16}, {0x64FEE8, 10, 5, 0, 12}, {0x6503EC, 10, 5, 0, 13}};
    for (const auto& f : fonts) {
        const uint32_t id = f.id;
        Letters* font = new Letters{vtable, f.ascent, f.pad, f.line, f.high, static_cast<uint8_t*>(calloc(1, 0x200))};
        void** head = static_cast<void**>(calloc(1, Letters::kNode));
        At<void*>(font->active, 0x164) = head[0] = head;
        *reinterpret_cast<void**>(id) = font;
    }
}

void* g_dialog = nullptr;
int g_switched = -1, g_askedThen = -2;
void* __fastcall GetDialog(void*, void*, int) { return g_dialog; }
void __fastcall SwitchMode(void*, void*, uint32_t windowed, uint32_t, uint32_t) { g_switched = windowed & 255; g_askedThen = opt::g.asked[opt::Borderless]; }
void __fastcall KillDialog(void*, void*, int) {}
void __fastcall Nothing1(void*, void*, uint32_t) {}
bool __fastcall False1(void*, void*, uint32_t) { return false; }

int g_calls[64];
void __fastcall Counted3(void*, void*, void*) { ++g_calls[3]; }
void __fastcall Counted4(void*, void*, void*) { ++g_calls[4]; }
void __fastcall Counted11(void*, void*, void*) { ++g_calls[11]; }

void TestRefusal(const std::vector<uint8_t>& good) {
    std::string error;
    for (const opt::Part& p : opt::kParts) for (uint32_t at : {p.from, p.from + p.size / 2, p.from + p.size - 1}) {
        uint8_t& byte = *reinterpret_cast<uint8_t*>(at);
        byte ^= 1;
        error.clear();
        CHECK(!opt::Install(error) && !error.empty() && !opt::Installed());
        byte ^= 1;
        CHECK(memcmp(reinterpret_cast<void*>(p.from), &good[p.from - kImageBase], p.size) == 0);     // and nothing was touched
    }
    for (const opt::Hook& h : opt::kHooks) {    // every hooked routine is one of those compared
        bool in = false;
        for (const opt::Part& p : opt::kParts) in = in || (h.target >= p.from && h.target < p.from + p.size);
        CHECK(in);
    }
}

void TestWindow(Rig& rig, World& w) {
    std::string error;
    CHECK(opt::Install(error));
    const auto tick = [](void* box) { return At<uint8_t>(box, 0x90) != 0; };
    const auto click = [](void* box) { opt::Virtual(box, 0xD4, 0, 0, 1, 0); };     // as the game's checkbox takes a click
    for (int mode : {0, 1, 2, 3, 4, 5, 6}) {
        UseApp(rig, mode, mode ? w.B() : nullptr);
        SetAll({{false}, {true}, {true}, {true}, {true}, {true}});
        void* self = Open(mode != 0);
        const int x = At<int>(self, 0x30), y = At<int>(self, 0x34), wide = At<int>(self, 0x38), high = At<int>(self, 0x3C);
        printf("mode %d: %d,%d %dx%d\n", mode, x, y, wide, high);
        CHECK(x >= 0 && y >= 0 && x + wide <= 800 && y + high <= 600);
        std::vector<void*> shown;
        for (void* v : Widgets(self)) if (At<uint8_t>(v, 0x54)) shown.push_back(v);
        opt::Dialog* d = opt::Find(self);
        CHECK(d && shown.size() > 8);
        if (!d) return;
        void* const lowest = d->box[opt::Count - 1];
        const int rowsEnd = At<int>(lowest, 0x34) + At<int>(lowest, 0x3C);
        for (size_t i = 0; i < shown.size(); ++i) {
            const int* a = &At<int>(shown[i], 0x30);
            CHECK(a[0] >= x && a[1] >= y && a[0] + a[2] <= x + wide && a[1] + a[3] <= y + high);
            for (size_t k = 0; k < i; ++k) {
                const int* b = &At<int>(shown[k], 0x30);
                const bool over = a[0] < b[0] + b[2] && b[0] < a[0] + a[2] && a[1] < b[1] + b[3] && b[1] < a[1] + a[3];
                if (over) printf("  overlap: %d,%d %dx%d and %d,%d %dx%d\n", a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3]);
                CHECK(!over);
            }
            const bool ours = std::find(std::begin(d->box), std::end(d->box), shown[i]) != std::end(d->box);
            if (!ours && a[1] > At<int>(d->box[0], 0x34)) CHECK(a[1] >= rowsEnd + opt::kHelpHeight);     // room for the help
        }
        CHECK(!tick(d->box[0]) && tick(d->box[1]) && tick(d->box[2]) && tick(d->box[3]) && tick(d->box[4]) && tick(d->box[opt::ClassicFrame]));
        opt::Call(opt::kEnd, self);
        CHECK(!opt::Find(self));
    }

    UseApp(rig, 0, nullptr);
    static uint32_t table[0x180 / 4];
    memcpy(table, reinterpret_cast<void*>(0x5D7CBC), sizeof table);
    table[0x124 / 4] = uint32_t(&GetDialog); table[0x110 / 4] = uint32_t(&SwitchMode); table[0x134 / 4] = uint32_t(&KillDialog);
    At<void*>(rig.app.data(), 0) = table;
    const uint32_t stubs[] = {0x52A7B0, 0x405C30, 0x529030, 0x41C810};
    uint8_t saved[4][5];
    for (int i = 0; i < 4; ++i) {
        memcpy(saved[i], reinterpret_cast<void*>(stubs[i]), 5);
        Redirect(stubs[i], i == 3 ? reinterpret_cast<void*>(&False1) : reinterpret_cast<void*>(&Nothing1));
    }
    void* self = nullptr;
    opt::Dialog* d = nullptr;
    void* full = nullptr;
    // Fullscreen, and which way: borderless is a window for Peggle.
    const auto open = [&](bool fullScreen, bool borderless) {
        for (int& a : opt::g.asked) a = -1;
        opt::g.askedFull = -1;
        At<uint8_t>(rig.app.data(), 0x343) = !(fullScreen && !borderless);
        g_fullNow = fullScreen;
        SetAll({{borderless}, {false}, {false}, {true}, {false}});
        g_dialog = self = Open(false);
        d = opt::Find(self);
        full = opt::FullscreenBox(self);
        CHECK(tick(full) == fullScreen && tick(d->box[0]) == borderless);
        g_switched = -1;
    };
    const auto close = [&](int peggleFull, int askedFull, int asked) {
        const bool ticked = tick(full);
        opt::Call(opt::kClose, rig.app.data(), 1, 0);
        CHECK(g_switched == !peggleFull && g_askedThen == asked);       // known before Peggle changes the window
        CHECK(tick(full) == ticked);                                    // it may still be seen
        CHECK(opt::TakeFullscreen() == askedFull && opt::Take(opt::Borderless) == asked && opt::Take(opt::Borderless) == -1);
        opt::Call(opt::kEnd, self);
    };
    open(true, true); close(0, -1, -1);                                 // no click, nothing asked for, and borderless stays
    open(true, false); close(1, -1, -1);
    open(false, true); click(full); CHECK(tick(full) && tick(d->box[0]) && opt::TakeFullscreen() == -1);
    SetAll({{true}, {false}, {false}, {true}, {false}}); CHECK(tick(full)); close(0, 1, 1);          // window to borderless
    open(true, true); click(full); CHECK(!tick(full) && tick(d->box[0])); close(0, 0, 1);            // and back
    open(true, true); click(d->box[0]); CHECK(tick(full) && !tick(d->box[0])); close(1, 1, 0);       // to Peggle's own
    open(true, false); click(d->box[0]); CHECK(tick(full) && tick(d->box[0])); close(0, 1, 1);
    open(false, true); click(d->box[0]); CHECK(!tick(full) && !tick(d->box[0])); close(0, 0, 0);     // only for the next time
    open(false, true); g_fullNow = 1;                                   // Alt+Enter while it is open
    SetAll({{true}, {false}, {false}, {true}, {false}}); CHECK(tick(full) && tick(d->box[0])); close(0, -1, -1);

    open(true, false);
    click(d->box[1]); CHECK(tick(d->box[1]) && opt::Take(opt::Sharper) == 1);       // these at once
    SetAll({{false}, {true}, {false}, {true}, {false}}); CHECK(tick(d->box[1]));
    click(d->box[1]); CHECK(opt::Take(opt::Sharper) == 0);
    click(d->box[2]); CHECK(opt::Take(opt::Uncap) == 1);
    click(d->box[3]); CHECK(opt::Take(opt::Signal) == 0);
    click(d->box[4]); CHECK(opt::Take(opt::Widescreen) == 1);
    click(d->box[opt::ClassicFrame]); CHECK(opt::Take(opt::ClassicFrame) == 1 && opt::Take(opt::ClassicFrame) == -1);
    click(d->box[opt::ClassicFrame]); CHECK(opt::Take(opt::ClassicFrame) == 0);
    SetAll({{false, "no"}, {false, "The picture files are not there."}, {false}, {false}, {false}});
    click(d->box[1]); CHECK(!tick(d->box[1]) && opt::Take(opt::Sharper) == -1);
    CHECK(opt::Help(opt::Sharper, opt::g.now[1]) == "The picture files are not there.");
    click(d->box[0]); CHECK(!tick(d->box[0]) && tick(full));
    CHECK(opt::Help(opt::Uncap, {}) == "Matches your monitor's refresh rate." && opt::Help(opt::Uncap, {true, "", "Two."}) == "Matches your monitor's refresh rate. Two.");
    const double still = At<double>(self, 0x150);
    At<double>(self, 0x150) = 5;                                        // it is sliding: clicks do not count
    click(d->box[2]); CHECK(!tick(d->box[2]) && opt::Take(opt::Uncap) == -1);
    At<double>(self, 0x150) = still;
    close(1, -1, -1);

    // Into the widget manager and out of it again, and the hooks out of the game.
    open(true, false);
    static void* calls[64];
    for (void*& c : calls) c = reinterpret_cast<void*>(&Counted3);
    calls[4] = reinterpret_cast<void*>(&Counted4); calls[11] = reinterpret_cast<void*>(&Counted11);
    std::vector<uint8_t> manager(0x200);
    At<void*>(manager.data(), 0) = calls;
    At<void*>(self, 0x10) = manager.data();
    const auto count = [&](uint32_t address, int slot) { g_calls[slot] = 0; if (address == opt::kToFront) opt::Call(address, self); else opt::Call(address, self, static_cast<void*>(manager.data())); return g_calls[slot]; };
    const int in = count(opt::kAdded, 3), front = count(opt::kToFront, 11), out = count(opt::kRemoved, 4);
    opt::Call(opt::kEnd, self);
    opt::Uninstall();
    g_dialog = self = Open(false);
    At<void*>(self, 0x10) = manager.data();
    CHECK(in == count(opt::kAdded, 3) + opt::Count && front == count(opt::kToFront, 11) + opt::Count && out == count(opt::kRemoved, 4) + opt::Count);
    CHECK(At<int>(self, 0x3C) == 374);
    opt::Call(opt::kEnd, self);
    for (int i = 0; i < 4; ++i) memcpy(reinterpret_cast<void*>(stubs[i]), saved[i], 5);
}

int Look(Rig& rig, char** argv, bool classic) {
    if (!scene::LoadArt(argv[3]) || !scene::LoadArt(argv[4]) || !LoadLetters(argv[5])) { puts("the art could not be read"); return 2; }
    scene::frame = true;
    std::vector<void*> objects = ReadObjects(ReadAll(argv[7])), more = ReadObjects(ReadAll(argv[8]));
    objects.insert(objects.end(), more.begin(), more.end());
    World w(objects);
    scene::Deal(w, 7, 2);
    w.Fire(4.4f);
    for (int i = 0; i < 90; ++i) w.OneTick();
    rig.Prepare(w);
    TestWindow(rig, w);                 // with the real letters
    std::string error;
    if (classic) {
        const std::string folder = argv[10];
        CHECK(opt::Install(error));       // as in the DLL, before the text hook
        CHECK(pvp::widescreen::Install(std::wstring(folder.begin(), folder.end()), error));
        pvp::widescreen::Want(true, true);
        // Stubs skips functions that already have a widescreen hook.
        pvp::widescreen::oDrawPanels = &scene::DrawFrame;
        pvp::widescreen::oDrawBalls = &scene::No1;
        pvp::widescreen::oDrawBanner = &scene::No3;
    }
    for (int size = classic ? 1 : 0; size < 2; ++size) {
        if (size) CHECK(big::Install({big::kAsShown, big::kAsShown}, L"", error));
        CHECK(rig.MakeDisplay());
        if (classic) CHECK(big::Now().classic && pvp::widescreen::g.files.empty());
        for (int ours = classic ? 1 : 0; ours < 2; ++ours) {
            if (ours) CHECK(opt::Install(error)); else opt::Uninstall();
            for (int level = 0; level < 5; level += level ? 3 : 1) {        // menu, adventure, challenge
                uint8_t* app = rig.app.data();
                UseApp(rig, level, level ? w.B() : nullptr);
                SetAll({{false}, {!classic}, {true}, {true}, {true}, {classic}});
                void* dialog = Open(level != 0);
                const std::string name = std::string(level > 1 ? "challenge" : level ? "pause" : "menu") + (ours ? "_ours" : "_before") + (size ? "_1440" : "_800");
                if (!size) Tell(dialog, name.c_str());
                if (opt::Dialog* d = opt::Find(dialog)) At<uint8_t>(d->box[opt::ClassicFrame], opt::kMouseOver) = 1;     // the mouse is on it
                CHECK(rig.Picture([&](void* to) {
                    if (level) rig.PaintBoard(w, to); else PaintScene(to, argv[6]);
                    *reinterpret_cast<void**>(0x687394) = app;
                    DrawDialog(to, dialog);
                }));
                if (classic) {
                    const std::string place = level > 1 ? "challenge" : level ? "pause" : "menu";
                    scene::Save(std::string(argv[9]) + "/options_" + place + ".bmp", rig.Shown({0, 0, 1920, 1080}), 1920, 1080);
                } else scene::Save(std::string(argv[9]) + "/" + name + ".bmp", rig.Shown(), 1440, 1080);
            }
        }
    }
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
} // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (argc > 1 && !GetEnvironmentVariableW(L"PVP_TEST_CHILD", nullptr, 0)) return RunWithReservedImage();
    if (argc < 2 || !scene::StartGame(argv[1])) { puts("skipped: no memory image given"); return 0; }
    static Rig rig;
    if (!rig.Start()) { puts("skipped: no Direct3D 7 without a window here"); return 0; }
    if (argc > 9) return Look(rig, argv, argc > 10 && !strcmp(argv[2], "classic"));
    const std::vector<char> image = ReadAll(argv[1]);
    const std::vector<uint8_t> good(image.begin(), image.end());
    scene::MadeUpArt();
    PlainLetters();
    static World w({});
    rig.Prepare(w);
    TestRefusal(good);
    // Options verifies the game's text writer. With Widescreen saved as on, the
    // second installation used to see our own hook and send Options to F8.
    std::string error;
    CHECK(pvp::widescreen::Install(L"", error));
    CHECK(!opt::Install(error) && error.find("4CCFD0") != std::string::npos);
    pvp::widescreen::Uninstall();
    CHECK(opt::Install(error));
    CHECK(pvp::widescreen::Install(L"", error) && opt::Installed());
    TestWindow(rig, w);
    pvp::widescreen::Uninstall();
    for (const opt::Part& p : opt::kParts) CHECK(memcmp(reinterpret_cast<void*>(p.from), &good[p.from - kImageBase], p.size) == 0);
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
