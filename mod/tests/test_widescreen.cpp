// Offline test for widescreen.cpp: whole screens by the game's own code, on surfaces that no window shows.
//   test_widescreen <memory image>
// To look at the result, with the player's own art and the wide pictures (they stay out of the project):
//   test_widescreen <memory image> draw <art.bin> <fonts.txt> <wide pictures or -> <larger pictures or -> <base.dat> <level.dat> <scenes.txt> <out>
#include "bigsurface_scene.h"
#include "letters.h"
#include "scene_lines.h"

#include <functional>
#include <sstream>
#include <wincodec.h>
#undef near                 // the pool table uses these words
#undef far
#include "../src/pool/pool_screen.cpp"

namespace big = pvp::bigsurface;
namespace pics = pvp::bigpictures;
namespace wide = pvp::widescreen;
using scene::Rig;

namespace {
template <class F> void* Address(F* f) { return reinterpret_cast<void*>(f); }

void* __fastcall NoLevel(void*, void*, void*) { return nullptr; }
void* __cdecl NoName(void* out, void*, int) { memset(out, 0, 0x1C); At<uint32_t>(out, 0x18) = 15; return out; }

// The game's way of writing a number asks Windows for the language; here it is always 12,345.
void* __cdecl Number(void* out, int n) {
    std::string t = std::to_string(n);
    for (int i = int(t.size()) - 3; i > int(n < 0); i -= 3) t.insert(size_t(i), ",");
    NoName(out, nullptr, 0);
    memcpy(static_cast<uint8_t*>(out) + 4, t.c_str(), t.size() + 1);
    At<uint32_t>(out, 0x14) = uint32_t(t.size());
    return out;
}

struct Out { char* at; int left; };
// What the game's sprintf does the work with; its own needs what Windows gave the game at its start.
int __cdecl Print(Out* to, const char* format, void*, va_list list) {
    char text[1024];
    const int n = vsnprintf(text, sizeof text, format, list);
    for (int i = 0; i < n && to->left-- > 0; ++i) *to->at++ = text[i];
    return n;
}

// The panels around the board: the object of the game that has them, made by the game's own code.
struct Panels {
    std::vector<uint8_t> self = std::vector<uint8_t>(0x400), button[2] = {std::vector<uint8_t>(0x200), std::vector<uint8_t>(0x200)};
    void* table[0x100 / 4] = {};
    std::vector<float> tube;
    static void __fastcall DrawButton(void* b, void*, void* to) { if (void* p = At<void*>(b, 0x1F0)) { const int from[4] = {0, 0, 66, 66}; scene::Part(to, p, 0, 0, from); } }
    void Make(World& w) {
        const struct { uint32_t at; void* to; } without[] = {{0x442FF0, Address(&NoLevel)}, {0x4BCF30, Address(&NoName)}, {0x432920, Address(&scene::No1)}};
        uint8_t saved[3][5];
        for (int i = 0; i < 3; ++i) { memcpy(saved[i], reinterpret_cast<void*>(without[i].at), 5); Redirect(without[i].at, static_cast<uint8_t*>(without[i].to)); }
        Call(0x4515A0, self.data(), w.B());
        Call(0x4439B0, self.data());
        for (int i = 0; i < 3; ++i) memcpy(reinterpret_cast<void*>(without[i].at), saved[i], 5);
        for (void*& f : table) f = reinterpret_cast<void*>(&Nothing);
        table[0x68 / 4] = reinterpret_cast<void*>(&DrawButton);
        const int place[2][2] = {{7, 534}, {735, 536}};
        for (int i = 0; i < 2; ++i) {
            At<void*>(button[i].data(), 0) = table;
            At<int>(button[i].data(), 0x30) = place[i][0]; At<int>(button[i].data(), 0x34) = place[i][1];
            At<int>(button[i].data(), 0x38) = At<int>(button[i].data(), 0x3C) = 58;
            At<void*>(button[i].data(), 0x14) = w.B();
            At<void*>(w.B(), 0x168 + 4 * i) = button[i].data();
        }
        for (int i = 0; i < 8; ++i) { tube.push_back(430.0f - 20 * i); tube.push_back(0); }
        At<void*>(self.data(), 0x168) = tube.data();
        At<void*>(self.data(), 0x16C) = tube.data() + tube.size();
        At<int>(self.data(), 0x64) = 300000; At<int>(self.data(), 0x94) = 24350; At<int>(self.data(), 0x48) = 90000;
        At<int>(self.data(), 0xF0) = 0;
        At<void*>(w.B(), 0x14C) = self.data();
        At<int>(w.B(), 0xB4) = 2;
    }
};

// One of the game's widgets, as far as widescreen.cpp looks at it, and what it draws.
struct Widget {
    alignas(8) uint8_t self[0xA0] = {};
    std::vector<std::string> lines;
    std::vector<std::unique_ptr<Widget>> in;
};
void __fastcall MenuLines(void* widget, void*, void* to) { PaintLines(to, reinterpret_cast<Widget*>(widget)->lines); }
void __fastcall DrawLines(void* widget, void*, void*, void* to) {
    Widget& w = *reinterpret_cast<Widget*>(widget);
    if (At<uint32_t>(widget, 0) == wide::kMainMenu) wide::hDrawMenu(widget, nullptr, to); else PaintLines(to, w.lines);
    for (const auto& i : w.in) Call(wide::kDrawWidget, i.get(), nullptr, to);
}
// "S table": a screen of the game with that table of functions. "B x y w h" ... "E": a button on it.
std::unique_ptr<Widget> Screen(const char* path) {
    auto screen = std::make_unique<Widget>();
    Widget* now = screen.get();
    At<uint32_t>(screen.get(), 0) = 1;
    for (const std::string& line : LinesOf(path)) {
        if (line[0] == 'S') At<uint32_t>(screen.get(), 0) = strtoul(line.c_str() + 2, nullptr, 16);
        else if (line[0] == 'B') {
            screen->in.push_back(std::make_unique<Widget>());
            now = screen->in.back().get();
            At<uint32_t>(now, 0) = 1;
            At<void*>(now, 0x14) = screen.get();
            sscanf_s(line.c_str(), "B %d %d %d %d", &At<int>(now, 0x30), &At<int>(now, 0x34), &At<int>(now, 0x38), &At<int>(now, 0x3C));
        } else if (line[0] == 'E') now = screen.get();
        else now->lines.push_back(line);
    }
    return screen;
}

#include "menu_preview.h"
#include "ui_gallery.h"

bool Draw(Rig& rig, World& w) { return rig.Picture([&](void* to) { rig.PaintBoard(w, to); }); }

// ------------------------------------------------------------- the checks
using Image = std::vector<uint32_t>;
int Off(uint32_t a, uint32_t b) { int worst = 0; for (int s = 0; s < 24; s += 8) worst = std::max(worst, std::abs(int(a >> s & 255) - int(b >> s & 255))); return worst; }
struct Shot {
    Image at; int w = 0, h = 0; float scale = 1, left = 0, top = 0;
    uint32_t operator()(float x, float y) const { return at[size_t((y + 0.5f) * scale + top) * w + size_t((x + 0.5f) * scale + left)]; }   // by the game's own numbers
};
Shot Take(Rig& rig) {
    uint8_t* const d = rig.dd.data();
    Shot s;
    s.w = At<int>(d, 0xA0); s.h = At<int>(d, 0xA4);
    s.left = float(At<int>(d, 0xB0)); s.top = float(At<int>(d, 0xB4)); s.scale = float(At<int>(d, 0xB8)) / 800;
    s.at = rig.Shown({0, 0, s.w, s.h});
    return s;
}
bool SavePng(const std::wstring& path, const Image& t, int w, int h) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IWICImagingFactory* wic = nullptr; IWICStream* stream = nullptr; IWICBitmapEncoder* png = nullptr; IWICBitmapFrameEncode* f = nullptr;
    WICPixelFormatGUID kind = GUID_WICPixelFormat32bppBGRA;
    return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) && SUCCEEDED(wic->CreateStream(&stream)) &&
           SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) && SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &png)) &&
           SUCCEEDED(png->Initialize(stream, WICBitmapEncoderNoCache)) && SUCCEEDED(png->CreateNewFrame(&f, nullptr)) && SUCCEEDED(f->Initialize(nullptr)) &&
           SUCCEEDED(f->SetSize(w, h)) && SUCCEEDED(f->SetPixelFormat(&kind)) && SUCCEEDED(f->WritePixels(h, w * 4, w * h * 4, reinterpret_cast<BYTE*>(const_cast<uint32_t*>(t.data())))) &&
           SUCCEEDED(f->Commit()) && SUCCEEDED(png->Commit()) && (f->Release(), png->Release(), stream->Release(), wic->Release(), true);
}
// A wide picture of the right kind for a picture of the game: its own at double size, `side` beside it.
Image Wide(const Image& little, int w, int h, int beside, uint32_t side) {
    Image out(size_t(2 * w + 2 * beside) * 2 * h, side);
    for (int y = 0; y < 2 * h; ++y) for (int x = 0; x < 2 * w; ++x) out[size_t(y) * (2 * w + 2 * beside) + beside + x] = little[size_t(y / 2) * w + x / 2];
    return out;
}

void Tell(const char* what, const Shot& a, const Shot& b) {        // where two pictures differ
    int n = 0, l = 1 << 20, r = -1, t = 1 << 20, u = -1, most = 0;
    if (a.at.size() != b.at.size()) { printf("  %s: other sizes\n", what); return; }
    for (int y = 0; y < a.h; ++y) for (int x = 0; x < a.w; ++x) if (const int d = Off(a.at[size_t(y) * a.w + x], b.at[size_t(y) * a.w + x])) {
        ++n; l = std::min(l, x); r = std::max(r, x); t = std::min(t, y); u = std::max(u, y); most = std::max(most, d);
    }
    if (n) printf("  %s: %d pixels differ, by %d at most, within %d,%d to %d,%d\n", what, n, most, l, t, r, u);
}
bool Same(const char* what, const Shot& a, const Shot& b) { Tell(what, a, b); return a.at == b.at; }

constexpr uint32_t kLeftPanel = 0x200, kRightPanel = 0x201, kTopPanel = 0x202, kLowPanel = 0x203;
void __fastcall SimplePanels(void*, void*, void* to) { scene::Cell(to, kLeftPanel, 0, 0, 0); scene::Cell(to, kRightPanel, 0, 712, 0); scene::Cell(to, kTopPanel, 0, 88, 0); scene::Cell(to, kLowPanel, 0, 88, 586); }
Image Plain(int w, int h, uint32_t color) { return Image(size_t(w) * h, color); }
constexpr uint32_t kBlue = 0xFF2040C0, kRed = 0xFFC03020, kGreen = 0xFF20A040, kGrey = 0xFF808080, kSide = 0xFFE0D010;
Image g_ground;
const wchar_t kFiles[] = L"wide_test";

void Pictures() {
    g_ground.resize(646 * 543);
    for (int y = 0; y < 543; ++y) for (int x = 0; x < 646; ++x) g_ground[size_t(y) * 646 + x] = 0xFF000000 | (100 + x / 8) << 16 | (90 + y / 8) << 8 | 120;
    scene::Put(scene::kBackground, 646, 543, 1, 1, g_ground.data(), "levels/testlevel");
    scene::Put(kLeftPanel, 88, 600, 1, 1, Plain(88, 600, kBlue).data());
    scene::Put(kRightPanel, 88, 600, 1, 1, Plain(88, 600, kRed).data());
    scene::Put(kTopPanel, 624, 74, 1, 1, Plain(624, 74, kGreen).data());
    scene::Put(kLowPanel, 624, 14, 1, 1, Plain(624, 14, kGrey).data());
    CreateDirectoryW(kFiles, nullptr);
    CHECK(SavePng(std::wstring(kFiles) + L"\\01-1_testlevel.png", Wide(g_ground, 646, 543, 319, kSide), 1930, 1086));
}

bool Start(Rig& rig, const std::wstring& folder, bool on = true, bool classic = false) {
    std::string error;
    big::g.wanted = {};
    CHECK(rig.MakeDisplay() && big::Uninstall());
    wide::Uninstall();
    const bool ok = wide::Install(folder, error) && big::Install({big::kAsShown, big::kAsShown}, L"", error);
    if (!error.empty()) puts(error.c_str());
    wide::oDrawPanels = &SimplePanels; wide::oDrawBalls = &scene::No1; wide::oDrawBanner = &scene::No3;     // the real ones need more of the game
    wide::Want(on, classic);
    return ok && rig.MakeDisplay();
}

void TestSizes() {
    CHECK(wide::Extent(1, 0) == 64 && wide::Extent(62, 0) == 64 && wide::Extent(63, 0) == 128);
    CHECK(wide::Extent(254, 0) == 256 && wide::Extent(255, 0) == 512 && wide::Extent(2, 256) == 256);
    std::string error;
    CHECK(wide::Install(L"nothing here", error));
    wide::Want(true);
    const struct { int w, h, screen, beside; } sizes[] = {{1440, 1080, 1920, 240}, {1920, 1440, 2560, 320}, {2880, 2160, 3840, 480}, {1600, 1200, 1920, 160}, {1920, 1440, 3440, 320},
        {1440, 1080, 2560, 240}, {1024, 768, 1024, 0}, {1280, 960, 1280, 0}, {1024, 768, 1366, 170}, {800, 600, 840, 0}, {0, 0, 1920, 0}};
    for (const auto& s : sizes) CHECK(wide::Beside(s.w, s.h, s.screen) == s.beside);
    wide::Want(false);
    CHECK(!wide::Beside(1440, 1080, 1920));
    wide::Uninstall();
    // Nothing is left in the game's code, and another Peggle is left alone.
    for (const auto& s : wide::kSignatures) CHECK(!memcmp(reinterpret_cast<void*>(s.address), s.bytes, wide::kSignatureSize));
    uint8_t& byte = *reinterpret_cast<uint8_t*>(wide::kPlaceMouse + 3);
    byte ^= 1;
    error.clear();
    CHECK(!wide::Install(L"", error) && !error.empty() && !wide::Wanted());
    byte ^= 1;
}

void TestTileBorders(Rig& rig) {
    constexpr int w = 577, h = 564;
    wide::Texels source(size_t(w) * h);
    for (unsigned i = 0; i < source.size(); ++i) source[i] = 0xFF000000 | i;
    wide::Sheet sheet;
    if (!wide::Make(rig.draw, source, w, h, sheet)) { CHECK(!"test tiles"); return; }
    CHECK(sheet.tiles.size() == 4);
    for (const auto& tile : sheet.tiles) {
        wide::Texels copy(size_t(tile.tw) * tile.th);
        CHECK(pics::Read(tile.texture, tile.tw, tile.th, copy.data(), tile.tw));
        bool same = true;
        for (int y = 0; y < tile.th; ++y) for (int x = 0; x < tile.tw; ++x) {
            const int sx = std::clamp(tile.x + x - 1, 0, w - 1), sy = std::clamp(tile.y + y - 1, 0, h - 1);
            same = same && copy[size_t(y) * tile.tw + x] == source[size_t(sy) * w + sx];
        }
        CHECK(same);
    }
    wide::Free(sheet);
}

void TestLevel(Rig& rig, World& w) {
    rig.Prepare(w);
    *reinterpret_cast<void**>(0x687394) = rig.app.data();
    // Installed but off: the same picture to the bit as without it.
    std::string error;
    big::g.wanted = {};
    CHECK(rig.MakeDisplay() && big::Uninstall() && big::Install({big::kAsShown, big::kAsShown}, L"", error) && rig.MakeDisplay());
    const int panels = std::exchange(scene::stubs[4].to, reinterpret_cast<void*>(&SimplePanels)) != nullptr;
    CHECK(panels && Draw(rig, w));
    const Shot without = Take(rig);
    CHECK(Start(rig, kFiles, false) && Draw(rig, w));
    const Shot off = Take(rig);
    CHECK(off.at == without.at && big::Now().w == 1440);
    CHECK(wide::g.entries.empty() && !wide::g.waiting);
    // Both meters, the picture and the score bars stay inside the original 4:3
    // rectangle. A file being present should make no difference in this style.
    Shot frame;
    for (const wchar_t* folder : {L"nothing here", kFiles}) {
        CHECK(Start(rig, folder, true, true) && Draw(rig, w));
        wide::Wait();
        CHECK(wide::g.entries.empty() && !wide::g.primed && !wide::Now().read && !wide::Now().blurred);
        CHECK(big::Now().w == 1920 && big::Now().classic && wide::g_beside == 0 && wide::g.frame.tiles.size() == 2);
        const Shot next = Take(rig);
        if (!frame.at.empty()) CHECK(Same("classic with and without files", frame, next));
        frame = next;
        int changed = 0;
        for (int y = 0; y < frame.h; ++y) for (int x = 240; x < 1680; ++x)
            changed += Off(frame.at[size_t(y) * frame.w + x], off.at[size_t(y) * off.w + x]) > 0;
        printf("  classic frame: %d changed pixels inside the 1440x1080 picture\n", changed);
        CHECK(!changed);
        for (float x : {-132.0f, -70.0f, -1.0f, 800.0f, 870.0f, 932.0f})
            for (float y : {1.0f, 150.0f, 300.0f, 500.0f, 598.0f}) CHECK(Off(next(x, y), 0) > 12);
    }
    // Both styles have exactly the same screen size. Switching must still
    // request a display change and load (or drop) the right textures.
    for (bool classic : {false, true, false, true}) {
        wide::Want(true, classic);
        rig.app[0x4FB] = rig.app[0x4CE] = 1;
        CHECK(!Call<bool>(big::kShow, rig.dd.data(), nullptr) && big::g.asks == 1);
        rig.app[0x4FB] = rig.app[0x4CE] = 0;
        CHECK(rig.MakeDisplay() && Draw(rig, w));
        wide::Wait();
        CHECK(Draw(rig, w) && big::Now().classic == classic && wide::g.frame.tiles.empty() != classic);
        CHECK(classic ? Same("classic again", frame, Take(rig)) : Off(Take(rig)(-30, 300), kSide) < 5);
    }
    // On, before the file is read: calm sides from the game's picture, never black, never old.
    CHECK(Start(rig, L"nothing here") && Draw(rig, w));
    printf("%s%s", big::News().c_str(), wide::News().c_str());
    const Shot plain = Take(rig);
    CHECK(big::Now().w == 1920 && big::Now().h == 1080);
    for (float y : {120.0f, 300.0f, 560.0f}) for (float x : {-40.0f, 20.0f, 60.0f, 740.0f, 800.0f, 840.0f}) {
        const uint32_t c = plain(x, y);
        CHECK((c >> 16 & 255) > 20 && (c >> 16 & 255) < 110 && Off(c, kBlue) > 20 && Off(c, kRed) > 20);
    }
    // With the file.
    CHECK(Start(rig, kFiles) && Draw(rig, w));
    wide::Wait();
    CHECK(Draw(rig, w) && Draw(rig, w));
    printf("%s", wide::News().c_str());
    const Shot on = Take(rig);
    CHECK(wide::Now().read == 1 && !wide::Now().refused);
    for (float y : {120.0f, 300.0f, 560.0f}) for (float x : {-30.0f, 20.0f, 760.0f, 830.0f}) CHECK(Off(on(x, y), kSide) < 5);     // as in the file
    // The panels are at the edges, whole; the score bars in between have grown; the board is where it was, in front of the file's own middle.
    const float m = 400.0f / 3;
    for (float y : {20.0f, 90.0f, 300.0f, 595.0f}) {
        CHECK(!Off(on(4 - m, y), kBlue) && !Off(on(84 - m, y), kBlue) && !Off(on(716 + m, y), kRed) && !Off(on(796 + m, y), kRed));
    }
    for (float x = 92 - m; x < 708 + m; x += 9) CHECK(!Off(on(x, 30), kGreen) && !Off(on(x, 596), kGrey));
    double different = 0;
    const int x0 = int(on.left + 90 * on.scale), x1 = int(on.left + 710 * on.scale);
    for (int y = int(76 * on.scale); y < int(584 * on.scale); ++y) for (int x = x0; x < x1; ++x) different += Off(on.at[size_t(y) * on.w + x], off.at[size_t(y) * off.w + x]);
    different /= (x1 - x0) * int(508 * on.scale);
    printf("  the board is %.2f of 255 from the game's own on average\n", different);
    CHECK(different > 0 && different < 4);
    // And the same again gives the same.
    CHECK(Draw(rig, w) && Take(rig).at == on.at);
    // Zoomed and moved by the game (the last peg): the sides go with the picture. A dark layer over the 800 covers all.
    CHECK(rig.Picture([&](void* to) { rig.PaintBoard(w, to); pvp::game::FillRect(to, 0, 0, 800, 600, 0x80000000); }));
    const Shot dark = Take(rig);
    for (float x : {4 - m, 20.0f, 400.0f, 760.0f, 796 + m}) CHECK(Off(dark(x, 300), 0) < 3 + Off(on(x, 300), 0) / 2);
    // What the mod draws goes along where it asks for that, and else stays in the middle.
    CHECK(rig.Picture([&](void* to) {
        { const wide::Along left(wide::WithLeft); pvp::game::FillRect(to, 3, 4, 70, 40, 0xFFFFFFFF); }
        { const wide::Along right(wide::WithRight); pvp::game::FillRect(to, 727, 4, 70, 40, 0xFFFFFFFF); }
        pvp::game::FillRect(to, 300, 4, 200, 40, 0xFFFFFFFF);
    }));
    const Shot ours = Take(rig);
    for (float x : {5 - m, 70 - m, 730 + m, 795 + m, 302.0f, 498.0f}) CHECK(Off(ours(x, 20), 0xFFFFFF) < 3);
    for (float x : {5.0f, 70.0f, 730.0f, 795.0f}) CHECK(!Off(ours(x, 20), 0));
    // The device is as the game left it.
    D3DVIEWPORT7 v = {};
    CHECK(SUCCEEDED(rig.Device()->GetViewport(&v)) && v.dwWidth == 800 && v.dwHeight == 600);
    // Turned off while it runs: the game is asked for a new display, and then it is as before.
    wide::Want(false);
    uint8_t* app = rig.app.data();
    app[0x4FB] = app[0x4CE] = 1;
    big::g.asks = 0; big::g.lastAsk = GetTickCount() - 100000;
    CHECK(!Call<bool>(big::kShow, rig.dd.data(), nullptr) && big::News().find("asking the game") != std::string::npos);
    app[0x4FB] = app[0x4CE] = 0;
    CHECK(rig.MakeDisplay() && Draw(rig, w) && Same("off again", Take(rig), off));
    // Twenty new displays leave nothing behind.
    wide::Want(true);
    DDSCAPS2 kind = {DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM};
    DWORD total = 0, first = 0, last = 0;
    for (int i = 0; i < 21; ++i) {
        CHECK(rig.MakeDisplay() && Draw(rig, w));
        wide::Wait();
        CHECK(Draw(rig, w));
        if (!i) rig.draw->GetAvailableVidMem(&kind, &total, &first);
    }
    CHECK(Same("the twentieth display", Take(rig), on));
    rig.draw->GetAvailableVidMem(&kind, &total, &last);
    CHECK(first < last + (32u << 20) && wide::g.entries.size() < 4);
}

// The mod usually arrives with the original display already drawing the logos.
// The first loading and menu pictures must not need a fade when read ahead.
void TestStartup(Rig& rig) {
    constexpr uint32_t loading = 0x211, menu = 0x212, frame = 0x213;
    scene::Put(loading, 800, 432, 1, 1, Plain(800, 432, kBlue).data(), "images/loading/loaderback");
    scene::Put(menu, 560, 428, 1, 1, Plain(560, 428, kBlue).data(), "images/mainmenu/background");
    scene::Put(frame, 5, 5, 1, 1, Plain(5, 5, kGreen).data(), "images/screenframeleft");
    const std::wstring loader = std::wstring(kFiles) + L"\\00-1_loading-screen.png", sky = std::wstring(kFiles) + L"\\00-2_main-menu.png";
    CHECK(SavePng(loader, Wide(Plain(776, 576, kBlue), 776, 576, 248, kSide), 2048, 1152));
    CHECK(SavePng(sky, Wide(Plain(541, 525, kBlue), 541, 525, 392, kRed), 1866, 1050));
    CHECK(Start(rig, kFiles, false));
    big::g.wanted = {};
    CHECK(rig.MakeDisplay());
    big::g.wanted = {big::kAsShown, big::kAsShown};
    uint8_t* const app = rig.app.data();
    At<void*>(app, 0x7C8) = rig.window.data();
    const auto logo = [&] { return rig.Picture([](void* to) { pvp::game::FillRect(to, 200, 200, 400, 200, kBlue); }); };
    app[0x4CE] = app[0x4F9] = app[0x4FA] = 1;
    At<void*>(app, 0x320) = rig.window.data();
    CHECK(logo() && !wide::g.primed && !wide::g.waiting && !big::g.asks);    // wide off
    app[0x4FA] = 0;
    wide::Want(true);
    CHECK(rig.SetScreen(1440, 1080));
    CHECK(logo() && !wide::g.primed && !wide::g.waiting && !big::g.asks);    // no space for side pictures
    CHECK(rig.SetScreen(1920, 1080));
    CHECK(logo() && !big::Active() && !big::g.asks);         // until the game can safely rebuild
    CHECK(wide::g.primed && wide::g.waiting == 2);
    CHECK(logo() && wide::g.waiting == 2);                  // no duplicate reads
    wide::Wait();
    CHECK(wide::g.firstLoading.picture.id && wide::g.firstMenu.picture.id);
    CHECK(!wide::Now().read && !wide::Now().refused);       // neither used before validation
    app[0x4FA] = 1;                                        // worker finished before the main tick
    for (int field : {0x341, 0x4CF, 0x511, 0x4CE, 0x4F9}) {
        app[field] ^= 1;
        CHECK(logo() && !big::g.asks);                     // closing, minimized, replay, inactive or invalid
        app[field] ^= 1;
    }
    At<void*>(app, 0x320) = nullptr;
    CHECK(logo() && !big::g.asks);
    At<void*>(app, 0x320) = rig.window.data();
    CHECK(!logo() && big::g.asks == 1);                    // first eligible frame
    CHECK(rig.MakeDisplay() && big::Now().w == 1920);
    At<void*>(app, 0x320) = nullptr;
    app[0x4CE] = app[0x4F9] = app[0x4FA] = 0;
    wide::g.screen = 0x606E84;
    CHECK(rig.Picture([&](void* to) { scene::Cell(to, loading, 0, 0, 0); scene::Cell(to, frame, 0, 0, 0); }));
    CHECK(!wide::Now().blurred && wide::Now().read == 1 && Off(Take(rig)(-70, 120), kSide) < 5);
    At<void*>(app, 0x7C8) = nullptr;
    const auto enter = [&] {
        wide::g.screen = wide::kMainMenu;
        return rig.Picture([&](void* to) {
            wide::Set<bool> in(wide::g.mainMenu, true);
            scene::Cell(to, menu, 0, 15, 11);
            pvp::game::FillRect(to, 580, 80, 32, 32, kGreen);    // stands in for the sunrise
            scene::Cell(to, frame, 0, 0, 0);
        });
    };
    CHECK(enter());
    const Shot first = Take(rig);
    CHECK(!wide::Now().blurred && wide::Now().read == 2 && !wide::g.waiting);
    CHECK(Off(first(-70, 120), kRed) < 5 && Off(first(590, 90), kGreen) < 5);
    wide::Wait();
    CHECK(enter() && Same("the first menu picture", first, Take(rig)));

    // If the menu arrives before the file, the foreground should still use the
    // hill mask during the fade. Neither sky nor blur should cover the sunrise.
    for (auto& item : wide::g.entries) if (item.second.kind == wide::Menu) {
        item.second.showedFallback = true;
        item.second.ready = GetTickCount() - wide::kFadeMs / 2;
    }
    CHECK(enter() && Off(Take(rig)(590, 90), kGreen) < 5);
    CHECK(Start(rig, kFiles));
    // Loading first, without a previous display. The loading picture is claimed
    // while the job is still pending, and a mismatched menu must be rejected.
    CHECK(SavePng(sky, Wide(Plain(541, 525, kGreen), 541, 525, 392, kRed), 1866, 1050));
    CHECK(rig.Picture([&](void* to) { scene::Cell(to, loading, 0, 0, 0); }));
    wide::Wait();
    CHECK(wide::Now().read == 1 && !wide::Now().refused);
    CHECK(enter() && wide::Now().read == 1 && wide::Now().refused == 1);
    CHECK(wide::News().find("main-menu is not used: the file shows something else") != std::string::npos);
    CHECK(Off(Take(rig)(590, 90), kGreen) < 5);
    DeleteFileW(loader.c_str());
    DeleteFileW(sky.c_str());
}

// Missing, damaged and wrong files: a word in the log and the calm sides.
void TestFiles(Rig& rig, World& w) {
    const std::wstring path = std::wstring(kFiles) + L"\\01-1_testlevel.png";
    std::vector<char> good = ReadAll("wide_test/01-1_testlevel.png");
    Image other = Wide(Image(646 * 543, 0xFF10FF10), 646, 543, 319, kSide);
    for (int kind = 0; kind < 6; ++kind) {
        if (kind == 0) std::ofstream(path, std::ios::binary | std::ios::trunc);
        if (kind == 1) std::ofstream(path, std::ios::binary | std::ios::trunc).write(good.data(), good.size() / 2);
        if (kind == 2) std::ofstream(path, std::ios::binary | std::ios::trunc) << "This is no picture.";
        if (kind == 3) CHECK(SavePng(path, other, 1930, 1086));
        if (kind == 4) CHECK(SavePng(path, Image(1920 * 1080, kSide), 1920, 1080));
        CHECK(Start(rig, kFiles));
        if (kind == 5) DeleteFileW(path.c_str());       // gone after the folder was looked at
        wide::News();
        CHECK(Draw(rig, w));
        wide::Wait();
        CHECK(Draw(rig, w) && wide::Now().refused == 1 && !wide::Now().read);
        const std::string news = wide::News();
        printf("  %s", news.c_str());
        CHECK(news.find("testlevel is not used") != std::string::npos);
        const Shot s = Take(rig);
        CHECK(Off(s(20, 300), kSide) > 60 && Off(s(20, 300), 0) > 20);
    }
    std::ofstream(path, std::ios::binary | std::ios::trunc).write(good.data(), good.size());
}

void TestDisplays(Rig& rig, World& w) {
    const struct { int w, h; bool wide; } displays[] = {{1920, 1200, true}, {1680, 1050, true}, {3440, 1440, true}, {2560, 1440, true}, {3840, 2160, true}, {1366, 768, true}, {1280, 720, true},
                                                        {1600, 1200, false}, {1280, 1024, false}, {1024, 768, false}};
    for (const auto& d : displays) {
        if (!rig.SetScreen(d.w, d.h)) { printf("  %dx%d: no such surface here\n", d.w, d.h); continue; }
        CHECK(Start(rig, kFiles) && Draw(rig, w));
        wide::Wait();
        CHECK(Draw(rig, w) && Draw(rig, w));
        const Shot s = Take(rig);
        const big::Size now = big::Now();
        const float shown = float(At<int>(rig.dd.data(), 0xB8)), m = float(wide::Beside(int(shown), At<int>(rig.dd.data(), 0xBC), d.w)) / s.scale;
        printf("  %dx%d: drawn at %dx%d, %.1f of the game's pixels more on each side\n", d.w, d.h, now.w, now.h, m);
        CHECK((m > 0) == d.wide && m <= wide::kMostMargin + 0.6f);
        CHECK(Off(s(400, 30), kGreen) < 3 && Off(s(10 - m, 300), kBlue) < 3 && Off(s(790 + m, 300), kRed) < 3 && Off(s(82 - m, 300), kBlue) < 3 && Off(s(718 + m, 300), kRed) < 3);
        if (m > 60) CHECK(Off(s(20, 300), kSide) < 6 && Off(s(780, 300), kSide) < 6);
        if (d.w * 9 > d.h * 16 + 200) CHECK(!(s.at[size_t(d.h / 2) * d.w + 10] & 0xFFFFFF) && !(s.at[size_t(d.h / 2) * d.w + d.w - 10] & 0xFFFFFF));       // never wider than 16:9
        wide::Want(true, true);
        CHECK(rig.MakeDisplay() && Draw(rig, w) && wide::g_beside == 0);
        const Shot classic = Take(rig);
        CHECK(big::Now().classic == d.wide && wide::g.frame.tiles.empty() != d.wide);
        CHECK(Off(classic(10, 300), kBlue) < 3 && Off(classic(785, 300), kRed) < 3);
        if (d.wide) CHECK(Off(classic(-m / 2, 300), 0) > 12 && Off(classic(800 + m / 2, 300), 0) > 12);
    }
    CHECK(rig.SetScreen(1920, 1080));
}

// Where a thing of the game is on the screen, there the mouse must find it.
void TestMouse(Rig& rig) {
    CHECK(Start(rig, L"nothing here"));
    uint8_t* const app = rig.app.data();
    static uint8_t manager[0x200];
    At<void*>(app, 0x320) = manager;
    *reinterpret_cast<void**>(0x687394) = app;
    const int m = 133;
    const auto place = [&](int shownX, int shownY, int shownW, int shownH) {
        const int v[] = {0, 0, 800, 600, shownX, shownY, 0, shownW, shownH};     // BC C0 C4 C8 CC D0 -- D4 D8
        memcpy(manager + 0xBC, v, 24);
        At<int>(manager, 0xD4) = shownW; At<int>(manager, 0xD8) = shownH;
    };
    const auto at = [&](double x, double y, double scale, double left) {        // x, y: the game's place on the wide picture
        int px = int(std::lround((x + 0.5) * scale + left)), py = int(std::lround((y + 0.5) * scale));
        Call(wide::kPlaceMouse, manager, &px, &py);
        return POINT{px, py};
    };
    const auto near_ = [](POINT p, int x, int y) { return std::abs(p.x - x) <= 1 && std::abs(p.y - y) <= 1; };
    const struct { int w, h, left; } shown[] = {{1440, 1080, 240}, {1920, 1440, 320}, {2880, 2160, 480}};
    for (const auto& s : shown) {
        place(s.left, 0, s.w, s.h);
        const double k = s.w / 800.0;
        wide::g.screen = wide::kBoard;
        for (int x = 1; x < 70; x += 3) for (int y : {130, 540, 590}) CHECK(near_(at(x - m, y, k, s.left), x, y));       // the Menu button, the ball tube
        for (int x = 731; x < 799; x += 3) CHECK(near_(at(x + m, 560, k, s.left), x, 560));                              // Instant Replay
        for (int x = 85; x < 716; x += 9) CHECK(near_(at(x, 300, k, s.left), x, 300));                                  // the board
        for (int x : {-50, 0, 40, 70, 760, 845}) { const POINT p = at(x, 560, k, s.left); CHECK(p.x >= 78 && p.x <= 722); }    // beside the board: none of the buttons
        // Aiming goes by the true place, also beside the board.
        for (int x : {-50, 40, 300, 760, 845}) { const POINT p = at(x, 300, k, s.left); At<int>(manager, 0xE0) = p.x; CHECK(std::abs(reinterpret_cast<int(__cdecl*)()>(wide::kAimX)() - reinterpret_cast<int(__cdecl*)(int)>(0x407840)(x)) <= 1); }
        wide::g.screen = wide::kMainMenu;
        for (int y : {60, 200, 350, 500}) for (int x = 590; x < 790; x += 11) CHECK(near_(at(x + m, y, k, s.left), x, y));
        for (int x : {10, 40, 70}) CHECK(near_(at(x - m, 570, k, s.left), x, 570));
        for (int x : {200, 300, 400, 500}) CHECK(near_(at(x, 570, k, s.left), x, 570));
        for (int x : {600, 660}) CHECK(at(x, 200, k, s.left).x < 555);       // where the green buttons were there is only the picture
        CHECK(at(30, 570, k, s.left).x > 80);
        wide::g.screen = wide::kHelp;
        CHECK(near_(at(760 + m, 580, k, s.left), 760, 580) && near_(at(300, 300, k, s.left), 300, 300) && at(760, 580, k, s.left).x <= 700);
        for (uint32_t screen : {wide::kSelect, wide::kTrophies, wide::kAdventure}) {
            wide::g.screen = screen;         // these controls all stay in the middle
            for (int x : {40, 300, 760}) CHECK(near_(at(x, 580, k, s.left), x, 580));
        }
        wide::g.screen = wide::kBoard;
        At<int>(app, 0x32C) = 1;            // a window of the game is open: it is in the middle, whatever is behind it
        for (int x : {30, 200, 400, 600, 770}) CHECK(near_(at(x, 300, k, s.left), x, 300));
        At<int>(app, 0x32C) = 0;
        wide::Want(true);
    }
    wide::Want(true, true);
    CHECK(rig.MakeDisplay() && wide::g_beside == 0);
    for (const auto& s : shown) {
        place(s.left, 0, s.w, s.h);
        for (uint32_t screen : {wide::kBoard, wide::kMainMenu, wide::kHelp}) {
            wide::g.screen = screen;
            for (int x : {-60, 20, 40, 400, 742, 780, 860}) CHECK(near_(at(x, 560, s.w / 800.0, s.left), x, 560));
        }
    }
    // Off: as the game has it.
    wide::Want(false);
    CHECK(rig.MakeDisplay());
    wide::g.screen = wide::kBoard;
    place(240, 0, 1440, 1080);
    for (int x : {-60, 20, 400, 780, 860}) CHECK(near_(at(x, 560, 1.8, 240), x, 560));
    At<void*>(app, 0x320) = nullptr;
}

// A shot is the same to the bit, with it and without it.
void TestShots(Rig& rig, const std::function<std::unique_ptr<World>()>& start) {
    std::vector<uint32_t> path[4];
    double spent[4] = {};
    for (int look = 0; look < 4; ++look) {
        CHECK(Start(rig, kFiles, look >= 2, look == 3));
        if (!look) { big::g.wanted = {}; CHECK(rig.MakeDisplay()); }        // all of it Peggle's own
        CHECK(big::Now().w == (look == 0 ? 0 : look == 1 ? 1440 : 1920));
        const uint16_t rounding = 0x27F;
        __asm fldcw rounding
        Call(0x4FB640, reinterpret_cast<void*>(kRng), 4711u);
        reinterpret_cast<uint32_t(__cdecl*)()>(0x4FCE50)();
        auto w = start();
        rig.Prepare(*w);
        for (int i = 0; i < 400; ++i) {
            w->OneTick();
            path[look].push_back(State(*w));
            path[look].push_back(X87());
            *reinterpret_cast<void**>(0x687394) = rig.app.data();
            if (!(i % 4)) { const double from = Micros(); Draw(rig, *w); spent[look] += Micros() - from; }
            if (i == 8) wide::Wait();
            *reinterpret_cast<void**>(0x687394) = w->app.data();
        }
    }
    const bool identical = path[0] == path[1] && path[0] == path[2] && path[0] == path[3];
    CHECK(identical);
    printf("  400 ticks: %s; one picture %.2f ms at 800x600, %.2f at 1440x1080, %.2f wide, %.2f classic\n", identical ? "the same to the bit" : "DIFFERENT",
           spent[0] / 100000, spent[1] / 100000, spent[2] / 100000, spent[3] / 100000);
}

std::string Beside(std::string path) { return path.replace(path.rfind('.'), std::string::npos, ".bin"); }    // the letters' sheets

bool UseTestFontWidths() {
    // All the test fonts share a vtable. The mod verifies this slot before
    // measuring a label. Redirect the verified address in the test process
    // to the supplied glyph advances, so it never guesses 11 pixels a letter.
    auto* font = static_cast<letters::Letters*>(pvp::game::FontFor(pvp::game::TextSize::Button));
    if (!font) { puts("Missing button font."); return false; }
    Redirect(pvp::game::kStringWidth, &letters::FontWidth);
    font->vtable[0x1C / 4] = reinterpret_cast<void*>(pvp::game::kStringWidth);
    CHECK(pvp::game::TextWidth("WWW") != pvp::game::TextWidth("III"));
    return true;
}

#include "side_panels.h"
#include "readability.h"

int Look(Rig& rig, int argc, char** argv) {
    if (argc < 11 || !scene::LoadArt(argv[3]) || !scene::LoadArt(Beside(argv[4]).c_str()) || !letters::LoadLetters(argv[4])) { puts("the art could not be read"); return 2; }
    if (!UseTestFontWidths()) return 2;
    std::vector<void*> objects = ReadObjects(ReadAll(argv[7])), more = ReadObjects(ReadAll(argv[8]));
    objects.insert(objects.end(), more.begin(), more.end());
    World w(objects);
    scene::Deal(w, 7, 2);
    w.Fire(4.4f);
    for (int i = 0; i < 90; ++i) w.OneTick();
    rig.Prepare(w);
    static Panels panels;
    *reinterpret_cast<void**>(0x687394) = rig.app.data();
    Redirect(0x517E50, reinterpret_cast<uint8_t*>(&Number));
    Redirect(0x5AD640, reinterpret_cast<uint8_t*>(&Print));
    panels.Make(w);
    std::string error;
    const std::string folder = argv[5], sharp = argv[6];
    const bool classic = !strcmp(argv[2], "classic");
    CHECK(wide::Install(std::wstring(folder.begin(), folder.end()), error));
    wide::Want(true, classic);
    if (classic) CHECK(wide::g.files.empty() && sharp == "-");
    wide::oDrawBanner = &scene::No3;            // needs more of the game than there is here
    CHECK(big::Install({big::kAsShown, big::kAsShown}, sharp == "-" ? L"" : std::wstring(sharp.begin(), sharp.end()), error));
    const auto save = [&](const std::string& name) { scene::Save(std::string(argv[10]) + "/" + name + ".bmp", rig.Shown({0, 0, 1920, 1080}), 1920, 1080); };
    CHECK(pool::art::Install(error));
    pool::art::SetLarger(&big::Active);
    wide::oDrawWidget = &DrawLines;
    wide::oDrawMenu = &MenuLines;
    // Start with the loading screen. The very first menu picture catches changes
    // hidden by the file waits, e.g. a blurred sky in front of the sunrise.
    char only[16] = {};
    GetEnvironmentVariableA("PVP_DRAW", only, DWORD(sizeof only));
    const bool uiOnly = !strcmp(only, "ui");
    auto screens = LinesOf(argv[9]);
    std::stable_partition(screens.begin(), screens.end(), [](const std::string& s) { return s.find("loading.txt") != std::string::npos; });
    if ((uiOnly || classic) && !screens.empty() && screens.front().find("loading.txt") != std::string::npos) {
        // Join an existing display during the logos. Let file reads finish
        // between frames. The worker has signalled, the main tick has not.
        const auto screen = Screen(screens.front().c_str());
        uint8_t* app = rig.app.data();
        At<void*>(app, 0x7C8) = screen.get();
        At<void*>(app, 0x320) = rig.window.data();
        app[0x4CE] = app[0x4F9] = 1;
        big::g.wanted = {};
        CHECK(rig.MakeDisplay());
        big::g.wanted = {big::kAsShown, big::kAsShown};
        CHECK(rig.Picture([](void*) {}));
        wide::Wait();
        app[0x4FA] = 1;
        if (!rig.Picture([](void*) {})) CHECK(rig.MakeDisplay());
        CHECK(rig.Picture([&](void* to) { Call(wide::kDrawWidget, screen.get(), nullptr, to); }));
        save("loading_ready");
        app[0x4CE] = app[0x4F9] = app[0x4FA] = 0;
        At<void*>(app, 0x7C8) = nullptr;
        At<void*>(app, 0x320) = nullptr;
    }
    if (!big::Active()) CHECK(rig.MakeDisplay());
    if (!strcmp(only, "readability")) {
        ReadabilityGallery(rig, w, save);
        return g_failed ? 1 : 0;
    }
    if (!strcmp(only, "panels")) {
        SidePanelGallery(rig, argv[10]);
        return g_failed ? 1 : 0;
    }
    CHECK(Draw(rig, w));
    pics::Wait();
    wide::Wait();
    CHECK(Draw(rig, w));
    save("level");
    for (const std::string& path : screens) {
        const auto screen = Screen(path.c_str());
        const auto draw = [&] { CHECK(rig.Picture([&](void* to) { Call(wide::kDrawWidget, screen.get(), nullptr, to); })); };
        const std::string name = path.substr(path.find_last_of("/\\") + 1, path.rfind('.') - path.find_last_of("/\\") - 1);
        draw();
        if (name == "mainmenu") save("mainmenu_first");
        pics::Wait(); wide::Wait(); draw(); draw();
        save(name);
        if (name == "mainmenu") {
            auto* title = *reinterpret_cast<letters::Letters**>(0x64FFD4);
            MenuPreview preview(Screen(path.c_str()), *title);
            for (bool over : {false, true}) {
                const auto button = [&] { return rig.Picture([&](void* to) { preview.Paint(to, over); }); };
                CHECK(button());
                pics::Wait(); wide::Wait();
                CHECK(button());
                save(over ? "menu_button_hover" : "menu_button");
            }
            UiGallery(rig, preview, w, save);
        }
    }
    if (classic) CHECK(!wide::g.primed && !wide::g.waiting && !wide::Now().read && !wide::Now().blurred && wide::g.frame.tiles.size() == 2);
    if (uiOnly && !classic) return g_failed ? 1 : 0;
    // Every level of the player's own copy that the art has, without board and panels: is its file taken?
    if (!classic) for (const auto& a : scene::art) if (a.second.name.compare(0, 7, "levels/") == 0 && a.first >= 0x1000 && a.first < 0x2000) {
        const auto draw = [&] { CHECK(rig.Picture([&](void* to) {
            wide::Set<int> inside(wide::g.board, 1);
            scene::Cell(to, a.first, 0, a.second.w == 800 ? 0 : 77, a.second.w == 800 ? 0 : 52);
            { wide::Set<bool> due(wide::g.sidesDue, true); wide::Set<int> panels_(wide::g.panels, 1); scene::Cell(to, 0x6503F8, 0, 99, 591); }
        })); };
        const int read = wide::Now().read;
        draw(); wide::Wait(); draw(); draw();
        printf("%s %s\n", a.second.name.c_str(), wide::Now().read > read ? "taken" : "NOT TAKEN");
        save("level_" + a.second.name.substr(7));
    }
    static uint32_t menu[0x100] = {0x5FA4FC};          // the table is only there over the main menu
    At<void*>(rig.app.data(), 0x7CC) = menu;
    // Freeze the pulse around the cue ball and the banner for side-by-side comparisons.
    static double tableTime = 1000;
    pool::screen::g_time = [] { return tableTime; };
    pool::screen::Open(7);
    tableTime += 0.3;
    const auto under = Screen(LinesOf(argv[9]).front().c_str());    // the main menu is behind the table, as in the game
    for (int i = 0; i < 3; ++i) CHECK(rig.Picture([&](void* to) { Call(wide::kDrawWidget, under.get(), nullptr, to); pool::screen::Draw(to); }));
    save("pool");
    CHECK(rig.Picture([&](void* to) {           // the 8 as it rolls: to the right, down, and across
        pool::screen::Draw(to);
        for (int row = 0; row < 3; ++row) {
            pool::screen::Turned t; pool::BallView b; b.in = true; b.heading = {row == 1 ? 0.0 : row ? 0.8 : 1.0, row ? row == 1 ? 1.0 : 0.6 : 0.0};
            for (int i = 0; i < 12; ++i) { b.rolled = i * 5.2; pool::screen::Roll(t, b); pool::screen::Ball(to, 8, 160 + 42 * i, 230 + 60 * row, 18, &t); }
        }
    }));
    save("eight");
    CHECK(rig.Picture([&](void* to) {           // the cue beyond both ends of the game's picture
        pool::screen::Draw(to);
        pool::screen::DrawCue(to, {120, 250}, -0.4, 20, 1); pool::screen::DrawCue(to, {680, 350}, 3.5, 20, 1);
        pvp::game::DrawText(to, 330, 300, "Keep playing", 0xFFFFFFFF, pvp::game::TextSize::Button);
    }));
    save("cue");
    // The room has very different space at the sides in 16:10 and 4:3.
    // Exercise display changes during a drawn table, including the plain
    // 800x600 device without either of the mod's picture features.
    for (const auto& size : {big::Size{1680, 1050}, big::Size{800, 600}}) {
        if (!rig.SetScreen(size.w, size.h)) { CHECK(!"pool test surface unavailable"); continue; }
        const bool ordinary = size.w == 800;
        if (ordinary) big::g.wanted = {};
        CHECK(rig.MakeDisplay() && big::Active() != ordinary);
        const auto table = [&] { CHECK(rig.Picture([&](void* to) {
            Call(wide::kDrawWidget, under.get(), nullptr, to);
            pool::screen::Draw(to);
        })); };
        table(); pics::Wait(); wide::Wait(); table();
        CHECK(pool::screen::Showing() && !pool::screen::g_failed);
        CHECK((wide::g_beside > 0) == (!ordinary && !classic));
        scene::Save(std::string(argv[10]) + (ordinary ? "/pool_4x3.bmp" : "/pool_16x10.bmp"),
                    rig.Shown({0, 0, size.w, size.h}), size.w, size.h);
    }
    printf("%s%s", big::News().c_str(), wide::News().c_str());
    return g_failed ? 1 : 0;
}
} // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);   // never open a window
    if (argc > 1 && !GetEnvironmentVariableW(L"PVP_TEST_CHILD", nullptr, 0)) return RunWithReservedImage();
    if (argc < 2) { printf("skipped: no memory image given\n%d checks, %d failed\n", g_checks, g_failed); return g_failed ? 1 : 0; }
    if (!scene::StartGame(argv[1])) { puts("The memory image could not be read."); return 2; }
    static Rig rig;                     // static: the game's pictures point into it to the end
    if (!rig.Start()) { printf("skipped: no Direct3D 7 without a window here\n%d checks, %d failed\n", g_checks, g_failed); return g_failed ? 1 : 0; }
    if (argc > 2 && (!strcmp(argv[2], "draw") || !strcmp(argv[2], "classic"))) return Look(rig, argc, argv);
    scene::MadeUpArt();
    Pictures();
    const auto board = [] {
        const std::vector<void*> none;
        auto w = std::make_unique<World>(none);
        scene::Deal(*w, 7, 0, false);
        w->Fire(4.4f);
        return w;
    };
    TestSizes();
    {
        auto w = board();
        for (int i = 0; i < 40; ++i) w->OneTick();
        TestLevel(rig, *w);
        TestTileBorders(rig);
        TestFiles(rig, *w);
        TestDisplays(rig, *w);
    }
    TestScoreReadability();
    TestSidePanels(rig);
    TestStartup(rig);
    TestMouse(rig);
    TestShots(rig, board);
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
