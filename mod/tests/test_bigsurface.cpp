// Offline test for bigsurface.cpp and bigpictures.cpp: the game's own code makes the device, draws
// a board and copies it to the "screen", on real surfaces that no window shows.
//   test_bigsurface <memory image> [<base.dat> <level.dat>]     Without an image, or without a card
//       that can, most is skipped. Without a level there is only a ball on the board.
// To look at the result, with the player's own art (it stays out of the project):
//   test_bigsurface <memory image> draw <art> <pictures or -> <out> <base.dat> <level.dat> <angle> <ticks> [scene.txt]...
#include "bigsurface_scene.h"
#include "scene_lines.h"

#include <functional>
#include <map>
#include <new>

namespace big = pvp::bigsurface;
namespace pics = pvp::bigpictures;
using scene::Rig;

namespace {
bool Near(double a, double b) { return std::fabs(a - b) < 1e-3; }

double Apart(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b, int* far_ = nullptr) {
    double sum = 0;
    int n = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        int worst = 0;
        for (int k = 0; k < 24; k += 8) worst = std::max(worst, std::abs(int(a[i] >> k & 255) - int(b[i] >> k & 255)));
        sum += worst;
        n += worst > 48;
    }
    if (far_) *far_ = n;
    return sum / a.size();
}

void TestSettings() {
    big::Size s;
    CHECK(big::Parse("", s) && !s.w);
    CHECK(big::Parse("0", s) && !s.w);
    CHECK(big::Parse("OFF", s) && !s.w);
    CHECK(big::Parse("screen", s) && s.w == big::kAsShown);
    CHECK(big::Parse("1440x1080", s) && s.w == 1440 && s.h == 1080);
    for (const char* bad : {"1440", "1440x", "x1080", "1440x1080x", "799x600", "9999x9999", "yes"}) CHECK(!big::Parse(bad, s) && !s.w);
}

void TestShapes() {
    using big::Vertex;
    const big::Factor f = {1.8f, 1.8f};
    // Neighbours stay neighbours: the right edge of one is the left edge of the next, to the bit.
    for (int x = 0; x < 800; ++x) CHECK(big::PlaceX(float(x) - 0.5f, f) == big::PlaceX(float(x - 7) - 0.5f + 7.0f, f));
    CHECK(big::PlaceX(-0.5f, f) == -0.5f && std::fabs(big::PlaceX(799.5f, f) - 1439.5f) < 1e-3);
    // A letter in the middle of its font: the rim is held at the first and last texel.
    Vertex v[4] = {{10, 10, 0, 1, ~0u, 0, 0.25f, 0.25f}, {10, 30, 0, 1, ~0u, 0, 0.25f, 0.5f}, {30, 10, 0, 1, ~0u, 0, 0.5f, 0.25f}, {30, 30, 0, 1, ~0u, 0, 0.5f, 0.5f}};
    Vertex grid[16];
    WORD index[54];
    int corners = 0, indices = 0;
    CHECK(big::HoldEdges(v, 64, 64, grid, corners, index, indices) && corners == 16 && indices == 54);
    float least = 1, most = 0;
    for (int i = 0; i < corners; ++i) { least = std::min(least, grid[i].u); most = std::max(most, grid[i].u); }
    CHECK(Near(least, 0.25 + 0.5 / 64) && Near(most, 0.5 - 0.5 / 64));
    CHECK(grid[0].x == 10 && grid[15].x == 30 && grid[15].y == 30);
    for (int i = 0; i < corners; ++i) CHECK(grid[i].color == ~0u && !grid[i].specular);
    // Give each corner different diffuse and specular components. The
    // glyph fast path must never flatten a real gradient.
    v[1].color = 0x10203040;
    v[2].specular = 0xAABBCCDD;
    CHECK(big::HoldEdges(v, 64, 64, grid, corners, index, indices));
    CHECK(grid[12].color == v[1].color && grid[3].specular == v[2].specular);
    CHECK(grid[5].color != v[0].color && grid[5].specular != v[0].specular);
    v[1].color = ~0u;
    v[2].specular = 0;
    // A whole picture needs nothing, a turned one is left alone.
    Vertex whole[4] = {v[0], v[1], v[2], v[3]};
    for (Vertex& p : whole) { p.u = p.u == 0.25f ? 0.f : 1.f; p.v = p.v == 0.25f ? 0.f : 1.f; }
    CHECK(!big::HoldEdges(whole, 64, 64, grid, corners, index, indices));
    v[1].x += 1;
    CHECK(!big::HoldEdges(v, 64, 64, grid, corners, index, indices));
    // A line of the game: ten pixels and the half one at its end. As wide as one of its pixels.
    std::vector<Vertex> out;
    Vertex line[3] = {{10, 5, 0, 1, ~0u, 0, 0, 0}, {20, 5, 0, 1, ~0u, 0, 0, 0}, {20.5f, 5, 0, 1, ~0u, 0, 0, 0}};
    big::WidenLines(D3DPT_LINESTRIP, line, 3, f, out);
    CHECK(out.size() == 6);
    float x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
    for (const Vertex& p : out) { x0 = std::min(x0, p.x); x1 = std::max(x1, p.x); y0 = std::min(y0, p.y); y1 = std::max(y1, p.y); }
    CHECK(Near(x0, 10 * 1.8 - 0.5) && Near(x1, 21 * 1.8 - 0.5) && Near(y0, 5 * 1.8 - 0.5) && Near(y1, 6 * 1.8 - 0.5));
    Vertex bend[3] = {{0, 0, 0, 1, 0x80FFFFFF, 0, 0, 0}, {10, 0, 0, 1, 0x80FFFFFF, 0, 0, 0}, {20, 0, 0, 1, 0x80FFFFFF, 0, 0, 0}};
    big::WidenLines(D3DPT_LINESTRIP, bend, 3, f, out);
    CHECK(out.size() == 12 && Near(out[2].x, out[6].x));        // see-through: the joint is not drawn twice
    big::WidenLines(D3DPT_LINELIST, line, 2, f, out);
    CHECK(out.size() == 6);
    big::WidenLines(D3DPT_LINESTRIP, line + 1, 1, f, out);
    CHECK(out.size() == 6);                                     // a point
    // Clear texels take their neighbours' color and stay clear.
    pics::Texels t = {0, 0, 0, 0, 0xFF102030, 0, 0, 0, 0};
    CHECK(pics::SpreadEdges(t, 3, 3) == 8 && t[0] == 0x102030 && t[4] == 0xFF102030 && !pics::SpreadEdges(t, 3, 3));
    const pics::Texels same(36, 0xFF102030), other(36, 0xFFA02030);
    CHECK(pics::Difference(pics::Texels(9, 0xFF102030), 3, 3, same, 2) == 0 && pics::Difference(pics::Texels(9, 0xFF102030), 3, 3, other, 2) > 100);
}

// Simulate an allocation failure after both readers have produced some
// pixels. Even the failure result needs the right id and file name.
void TestReadFailure() {
    const std::string name(128, 'p');
    pics::Request sharp{{11, name, 1, 1, {0xFF112233}}, {}};
    sharp.Read([](const auto&, auto& result) {
        result.large.resize(4);
        throw std::bad_alloc{};
    });
    CHECK(sharp.result.id == 11 && sharp.result.name == name && sharp.result.problem);
    CHECK(!sharp.job.little.capacity() && !sharp.result.large.capacity());
    pvp::widescreen::Request wide{{17, name, pvp::widescreen::Level, L"example", 1, 1, {0xFF445566}}, {}};
    wide.Read([](const auto&, auto& result) {
        result.left.resize(4);
        result.sample.resize(4);
        throw std::bad_alloc{};
    });
    CHECK(wide.result.id == 17 && wide.result.name == name && wide.result.problem);
    CHECK(!wide.job.little.capacity() && !wide.result.left.capacity() && !wide.result.sample.capacity());
}

void TestPadding(Rig& rig) {
    // The source is two pixels wide on rows of three. A final piece extends
    // both rows and columns with the last visible texel, including alpha.
    const uint32_t src[] = {0xFF112233, 0x40112233, 0, 0x80445566, 0xFF778899, 0};
    IDirectDrawSurface7* result = pics::Make(rig.draw, 64, 64, src, 3, 2, 2);
    if (!result) { CHECK(!"small test texture"); return; }
    pics::Texels out(64 * 64);
    CHECK(pics::Read(result, 64, 64, out.data(), 64));
    result->Release();
    bool same = true;
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x)
        same = same && out[y * 64 + x] == src[(y ? 3 : 0) + (x ? 1 : 0)];
    CHECK(same);
}

// Direct3D that refuses the first devices it is asked for.
struct Refusing : IDirect3D7 {
    IDirect3D7* real; int refuse; int asked = 0;
    Refusing(IDirect3D7* r, int n) : real(r), refuse(n) {}
    HRESULT __stdcall QueryInterface(REFIID id, void** p) override { return real->QueryInterface(id, p); }
    ULONG __stdcall AddRef() override { return 2; }
    ULONG __stdcall Release() override { return 1; }
    HRESULT __stdcall EnumDevices(LPD3DENUMDEVICESCALLBACK7 f, LPVOID p) override { return real->EnumDevices(f, p); }
    HRESULT __stdcall CreateDevice(REFCLSID id, LPDIRECTDRAWSURFACE7 s, LPDIRECT3DDEVICE7* d) override { return ++asked <= refuse ? DDERR_OUTOFVIDEOMEMORY : real->CreateDevice(id, s, d); }
    HRESULT __stdcall CreateVertexBuffer(LPD3DVERTEXBUFFERDESC a, LPDIRECT3DVERTEXBUFFER7* b, DWORD c) override { return real->CreateVertexBuffer(a, b, c); }
    HRESULT __stdcall EnumZBufferFormats(REFCLSID a, LPD3DENUMPIXELFORMATSCALLBACK b, LPVOID c) override { return real->EnumZBufferFormats(a, b, c); }
    HRESULT __stdcall EvictManagedTextures() override { return real->EvictManagedTextures(); }
};

std::vector<uint32_t> Paint(Rig& rig, World& w) {
    CHECK(rig.Picture([&](void* graphics) { rig.PaintBoard(w, graphics); }));
    return rig.Shown();
}
void TestDrawing(Rig& rig, World& w) {
    auto& g = big::g;
    void* const d3 = rig.d3d.data();
    CHECK(rig.MakeDisplay());
    const auto little = Paint(rig, w);
    std::string error;
    // Off: nothing is hooked.
    std::vector<uint8_t> before(reinterpret_cast<uint8_t*>(0x4C0000), reinterpret_cast<uint8_t*>(0x4F0000));
    CHECK(big::Install(big::Size(), L"", error) && !memcmp(before.data(), reinterpret_cast<void*>(0x4C0000), before.size()));
    // On: the display that is there goes on as it is, the next one is larger.
    CHECK(big::Install({big::kAsShown, big::kAsShown}, L"", error));
    if (!error.empty()) puts(error.c_str());
    CHECK(!big::Active() && Apart(little, Paint(rig, w)) == 0);
    CHECK(rig.MakeDisplay());
    CHECK(big::Active() && big::Now().w == 1440 && big::Now().h == 1080 && big::DrawSurface(rig.dd.data()) != rig.ownFlat);
    std::string news = big::News();
    printf("%s", news.c_str());
    CHECK(news.find("1440x1080 instead of 800x600") != std::string::npos);
    const uint16_t x87 = X87();
    const unsigned sse = _mm_getcsr() & 0xFFC0;
    const auto large = Paint(rig, w);
    CHECK(X87() == x87 && (_mm_getcsr() & 0xFFC0) == sse);
    int far_ = 0;
    const double apart = Apart(little, large, &far_);
    printf("  mean difference from the small surface: %.2f of 255; more than 48 at %.2f%% of the pixels\n", apart, far_ * 100.0 / little.size());
    CHECK(apart > 0 && apart < 3 && far_ < int(little.size() / 40));
    const big::Counts& c = g.device->counts;
    printf("  %d rectangles, %d held, %d lines, %d others; %d edges made better\n", c.rectangles, c.held, c.lines, c.others, pics::Now().edges);
    CHECK(c.pictures == 1 && c.rectangles > 10 && c.held > 0 && !c.strange && !c.unmoved && !c.foreign && !c.refused && !c.unknownTexture && pics::Now().edges > 0);
    // The game's display is as it was: only the call itself knew the other size.
    CHECK(At<void*>(rig.dd.data(), 0x68) == rig.ownFlat && At<int>(rig.dd.data(), 0x7C) == 800 && At<int>(rig.dd.data(), 0x80) == 600);
    D3DVIEWPORT7 v = {};
    CHECK(SUCCEEDED(rig.Device()->GetViewport(&v)) && v.dwWidth == 800 && v.dwHeight == 600);
    // The same again gives the same.
    CHECK(Apart(large, Paint(rig, w)) == 0);
    // In a window the game's own size, and back.
    At<uint8_t>(rig.dd.data(), 0xCE4) = 1;
    CHECK(rig.MakeDisplay() && !big::Active() && !big::Now().w && big::News().find("in a window") != std::string::npos);
    // Without a border (borderless.h) as in full screen: as large as the picture there.
    big::SetWindowPicture([](int& w, int& h) { w = 1440; h = 1080; return true; });
    CHECK(rig.MakeDisplay() && big::Active() && big::Now().w == 1440 && big::Now().h == 1080 && Apart(large, Paint(rig, w)) == 0);
    big::SetWindowPicture([](int&, int&) { return false; });
    CHECK(rig.MakeDisplay() && !big::Active());
    big::SetWindowPicture(nullptr);
    At<uint8_t>(rig.dd.data(), 0xCE4) = 0;
    CHECK(rig.MakeDisplay() && big::Active() && Apart(large, Paint(rig, w)) == 0);
    // Alt+Tab: twenty new displays leave nothing behind.
    DDSCAPS2 kind = {DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM};
    DWORD total = 0, first = 0, last = 0;
    rig.draw->GetAvailableVidMem(&kind, &total, &first);
    for (int i = 0; i < 20; ++i) CHECK(rig.MakeDisplay() && big::Active());
    rig.draw->GetAvailableVidMem(&kind, &total, &last);
    CHECK(Apart(large, Paint(rig, w)) == 0 && first < last + (32u << 20));
    // A size that this card refuses: the largest that fits, or the game's own, but always a picture.
    g.wanted = {4096, 3072};
    big::News();
    CHECK(rig.MakeDisplay());
    news = big::News();
    printf("%s", news.c_str());
    CHECK(Apart(little, Paint(rig, w)) < 3);
    g.gaveUp = false; g.wanted = {big::kAsShown, big::kAsShown};
    // No device on any larger surface: the game gets its own back.
    for (int refuse : {1, 2}) {
        g.wanted = {}; CHECK(rig.MakeDisplay()); g.wanted = {big::kAsShown, big::kAsShown}; g.gaveUp = false;
        auto*& direct3d = At<IDirect3D7*>(d3, 0x1C);
        Refusing no(direct3d, refuse);
        direct3d = &no;
        big::Enlarge(d3);
        direct3d = no.real;
        CHECK(!big::Active() && g.gaveUp && (rig.Device() != nullptr) == (refuse == 1));
        if (refuse == 1) CHECK(Apart(little, Paint(rig, w)) == 0);
    }
    printf("%s", big::News().c_str());
    g.gaveUp = false;
    CHECK(rig.MakeDisplay() && big::Active());
}

void TestAsking(Rig& rig, World& w) {
    auto& g = big::g;
    uint8_t* app = rig.app.data();
    *reinterpret_cast<void**>(0x687394) = app;
    // Installed after the game has made its display: it is asked for a new one, once it could make it.
    g.wanted = {}; CHECK(rig.MakeDisplay() && !big::Active()); g.wanted = {big::kAsShown, big::kAsShown}; g.asks = 0;
    const auto show = [&] { *reinterpret_cast<void**>(0x687394) = app; return Call<bool>(big::kShow, rig.dd.data(), nullptr); };
    CHECK(show() && !g.asks);                                   // still loading
    app[0x4FB] = 1; app[0x4CE] = 1;
    CHECK(!show() && g.asks == 1 && big::News().find("asking the game") != std::string::npos);
    CHECK(show());                                              // not at once again
    for (int i = 2; i <= 3; ++i) { g.lastAsk -= 10000; CHECK(!show() && g.asks == i); }
    g.lastAsk -= 10000;
    CHECK(show() && g.asks == 3);                               // never more than three times
    CHECK(rig.MakeDisplay() && big::Active() && show());
    // Switched off while it runs: once more, then nothing is left in the game's code.
    CHECK(!big::Uninstall() && !show() && rig.MakeDisplay() && !big::Active());
    CHECK(big::Uninstall() && *reinterpret_cast<uint8_t*>(big::kShow) == 0x55 && *reinterpret_cast<uint8_t*>(big::kMake3D) == 0x55 &&
          *reinterpret_cast<uint8_t*>(pics::kFill) == 0x55 && *reinterpret_cast<uint8_t*>(pics::kDrop) == 0x55);
    app[0x4FB] = app[0x4CE] = 0;
    CHECK(rig.MakeDisplay());
    Paint(rig, w);
}

// The same shot tick by tick, with a picture drawn after each: little, large, large with files.
void TestShots(Rig& rig, const std::function<std::unique_ptr<World>()>& start) {
    auto& g = big::g;
    std::vector<uint32_t> path[3];             // the small surface twice: what differs there is the test's own
    std::string error;
    for (int look = 0; look < 3; ++look) {
        if (look == 2) CHECK(big::Install({1440, 1080}, L"", error));
        CHECK(rig.MakeDisplay() && big::Active() == (look == 2));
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
            if (!(i % 4)) rig.Picture([&](void* graphics) { rig.PaintBoard(*w, graphics); });
            *reinterpret_cast<void**>(0x687394) = w->app.data();
        }
    }
    CHECK(path[0] == path[1] && path[0] == path[2]);
    size_t first = 0;
    while (first < path[0].size() && path[0][first] == path[2][first]) ++first;
    printf("  400 ticks: %s\n", first == path[0].size() ? "the same to the bit" : ("different from tick " + std::to_string(first / 2)).c_str());
    double t[2];
    auto w = start();
    rig.Prepare(*w);
    for (int look = 1; look >= 0; --look) {
        if (!look) { big::Uninstall(); g.wanted = {}; CHECK(rig.MakeDisplay()); big::Uninstall(); }
        *reinterpret_cast<void**>(0x687394) = rig.app.data();
        for (int i = 0; i < 5; ++i) rig.Picture([&](void* graphics) { rig.PaintBoard(*w, graphics); });
        const double from = Micros();
        for (int i = 0; i < 200; ++i) rig.Picture([&](void* graphics) { rig.PaintBoard(*w, graphics); });
        t[look] = (Micros() - from) / 200000;
    }
    printf("  one picture with its copy: %.2f ms little, %.2f ms large\n", t[0], t[1]);
    CHECK(t[1] < 1000.0 / 240 + 2);
}

// ------------------------------------------------------------- to look at
int Look(Rig& rig, int argc, char** argv) {
    if (argc < 10 || !scene::LoadArt(argv[3])) { puts("the art could not be read"); return 2; }
    scene::frame = true;
    std::vector<void*> objects = ReadObjects(ReadAll(argv[6])), more = ReadObjects(ReadAll(argv[7]));
    objects.insert(objects.end(), more.begin(), more.end());
    World w(objects);
    scene::Deal(w, 7, 2);
    w.Fire(float(atof(argv[8])));
    for (int i = 0; i < atoi(argv[9]); ++i) w.OneTick();
    rig.Prepare(w);
    std::string error;
    pool::art::SetStep([](const char* s) { puts(s); });
    CHECK(pool::art::Install(error));
    pool::art::SetLarger(&big::Active);
    const std::string folder = argv[4];
    const char* looks[] = {"small", "large", "files"};
    for (int look = 0; look < 3; ++look) {
        if (look == 2 && folder == "-") break;
        big::g.wanted = {};
        if (look) CHECK(rig.MakeDisplay() && big::Uninstall());
        if (look) CHECK(big::Install({big::kAsShown, big::kAsShown}, look == 2 ? std::wstring(folder.begin(), folder.end()) : L"", error));
        CHECK(rig.MakeDisplay());
        for (int i = 9; i < argc; ++i) {
            const auto paint = [&](void* to) { if (i == 9) rig.PaintBoard(w, to); else PaintScene(to, argv[i]); };
            CHECK(rig.Picture(paint));
            if (look == 2) { pics::Wait(); CHECK(rig.Picture(paint)); }
            std::string name = i == 9 ? "level" : argv[i];
            name = name.substr(name.find_last_of("/\\") + 1);
            scene::Save(argv[5] + ("/" + name.substr(0, name.rfind('.'))) + "_" + looks[look] + ".bmp", rig.Shown(), 1440, 1080);
        }
        if (big::g.device) big::TellCounts(*big::g.device);
        printf("%s:\n%s", looks[look], big::News().c_str());
    }
    return g_failed ? 1 : 0;
}

} // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);   // never open a window
    if (argc > 1 && !GetEnvironmentVariableW(L"PVP_TEST_CHILD", nullptr, 0)) return RunWithReservedImage();
    TestSettings();
    TestShapes();
    TestReadFailure();
    if (argc < 2) { printf("skipped: no memory image given\n%d checks, %d failed\n", g_checks, g_failed); return g_failed ? 1 : 0; }
    if (!scene::StartGame(argv[1])) { puts("The memory image could not be read."); return 2; }
    static Rig rig;                     // static: the game's pictures point into it to the end
    if (!rig.Start()) { printf("skipped: no Direct3D 7 without a window here\n%d checks, %d failed\n", g_checks, g_failed); return g_failed ? 1 : 0; }
    if (argc > 2 && !strcmp(argv[2], "draw")) return Look(rig, argc, argv);
    scene::MadeUpArt();
    const auto board = [&] {
        std::vector<void*> objects;
        for (int i = 2; i < std::min(argc, 4); ++i) { const auto more = ReadObjects(ReadAll(argv[i])); objects.insert(objects.end(), more.begin(), more.end()); }
        auto w = std::make_unique<World>(objects);
        scene::Deal(*w, 7, 0, false);
        w->Fire(4.4f);
        for (int i = 0; i < 20; ++i) w->OneTick();
        return w;
    };
    auto w = board();
    rig.Prepare(*w);
    TestDrawing(rig, *w);
    TestPadding(rig);
    TestAsking(rig, *w);
    TestShots(rig, board);
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
