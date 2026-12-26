// Offline test for pool_art.cpp, with a copy of the game's memory as in test_game.cpp. The
// game's own drawing functions run; only what would reach the screen or the speakers is
// replaced with something that takes notes.
//   test_pool_art <memory image>     Without an image the test is skipped.
#include "../src/pool/pool_art.cpp"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

using namespace pool::art;
namespace {
int g_failed = 0, g_checks = 0;
#define CHECK(x) (++g_checks, (x) ? void() : (++g_failed, void(printf("FAILED line %d: %s\n", __LINE__, #x))))
constexpr uint32_t kImageBase = 0x400000, kImageSize = 0x2F1000;

// The same executable again, with the game's addresses set aside before anything else can take them.
int RunWithReservedImage() {
    wchar_t self[MAX_PATH * 4];
    GetModuleFileNameW(nullptr, self, MAX_PATH * 4);
    for (int attempt = 0; attempt < 20; ++attempt) {
        STARTUPINFOW si = {sizeof si};
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
        si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
        PROCESS_INFORMATION pi;
        std::wstring line = GetCommandLineW();
        SetEnvironmentVariableW(L"PVP_TEST_CHILD", L"1");
        if (!CreateProcessW(self, &line[0], nullptr, nullptr, TRUE,
                            CREATE_SUSPENDED | (GetConsoleWindow() ? 0 : CREATE_NO_WINDOW), nullptr, nullptr, &si, &pi)) break;
        DWORD code = 3;
        const bool reserved = VirtualAllocEx(pi.hProcess, reinterpret_cast<void*>(kImageBase), kImageSize,
                                             MEM_RESERVE, PAGE_EXECUTE_READWRITE) != nullptr;
        if (reserved) {
            ResumeThread(pi.hThread);
            WaitForSingleObject(pi.hProcess, INFINITE);
            GetExitCodeProcess(pi.hProcess, &code);
        } else {
            TerminateProcess(pi.hProcess, code);    // our own paused copy
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        if (reserved) return static_cast<int>(code);
    }
    puts("Address 0x400000 could not be reserved.");
    return 3;
}

bool Same(double a, double b) { return std::fabs(a - b) < 1e-4; }
bool Same(const GRect& a, const GRect& b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; }
void* Function(void* f) { return f; }

// ------------------------------------------------------------- where pictures end up
struct Drawn { char how; void* image; float m[9]; GRect from; GColor color; int mode; bool smooth; double x, y; };
std::vector<Drawn> g_drawn;
void __fastcall BltMatrix(void*, void*, void* image, float x, float y, const float* m, const GRect*, const GColor* color, int mode, const GRect* from, bool smooth) {
    Drawn d = {'m', image, {}, *from, *color, mode, smooth, x, y};
    memcpy(d.m, m, sizeof d.m);
    g_drawn.push_back(d);
}
void __fastcall ImagePart(void* g, void*, void* image, int x, int y, const GRect* from) {
    const GColor c = At<uint8_t>(g, 0x48) ? At<GColor>(g, 0x30) : GColor{255, 255, 255, 255};
    g_drawn.push_back({'p', image, {}, *from, c, At<int>(g, 0x44), false, static_cast<double>(x), static_cast<double>(y)});
}
void Redirect(uint32_t from, void* to) {
    uint8_t* code = reinterpret_cast<uint8_t*>(from);
    code[0] = 0xE9;
    *reinterpret_cast<int32_t*>(code + 1) = static_cast<int32_t>(static_cast<uint8_t*>(to) - (code + 5));
}

void TestCode(const std::vector<uint8_t>& good) {
    std::string error;
    Place at;
    uint8_t g[0x80] = {};
    CHECK(!Has(Pic::Peg) && !Draw(g, Pic::Peg, 0, 0, 0) && !DrawAt(g, Pic::Peg, 0, at) && !Play(Sound::Hit, 1));   // not installed
    CHECK(CheckCode(error) && error.empty());
    for (const Signature& s : kSignatures) {
        uint8_t* code = reinterpret_cast<uint8_t*>(s.address);
        code[9] ^= 1; error.clear(); CHECK(!CheckCode(error) && !error.empty()); code[9] ^= 1;
        code[0] = 0xE9; code[1] ^= 0x55; CHECK(CheckCode(error));                   // hooked by someone else
        memcpy(code, good.data() + (s.address - kImageBase), 16);
    }
    for (const Slot& s : kSlots) {
        uint32_t& entry = *reinterpret_cast<uint32_t*>(s.vtable + s.offset);
        ++entry; CHECK(!Install(error) && !Has(Pic::Peg)); --entry;
    }
    CHECK(Install(error));
}

// The first version crashed Peggle here: its sky was one of the loading screen's pictures. That
// screen deletes them when it closes, the globals stay, and the size in the freed memory was still right.
std::vector<std::string> g_steps;
constexpr size_t kPeg = static_cast<size_t>(Pic::Peg);
void TestLoadingScreen() {
    const auto word = [](uint32_t a) { return *reinterpret_cast<const uint32_t*>(a); };
    // Its destructor hands the name of the group "Load" to DeleteResources, slot 18 of the resource manager.
    CHECK(word(0x4A6E9E) == 0x606E84 && word(0x4A6EC0) == 0x5D72F0 && !strcmp(reinterpret_cast<const char*>(0x5D72F0), "Load"));
    CHECK(*reinterpret_cast<const uint8_t*>(0x4A6EE9) == 0x18 && word(0x61186C + 0x18) == 0x516CC0);
    // The function that fills the globals of that group: mov [global], eax.
    std::vector<uint32_t> deleted;
    for (uint32_t a = 0x4183D0; a < 0x4188FB; ++a)
        if (*reinterpret_cast<const uint8_t*>(a) == 0xA3 && word(a + 1) >= 0x64F000 && word(a + 1) < 0x651000) deleted.push_back(word(a + 1));
    CHECK(deleted.size() == 13 && deleted[0] == 0x6503A4);
    for (const uint32_t d : deleted) {
        for (const Info& i : kInfo) CHECK(i.global != d);
        for (const uint32_t s : kSounds) CHECK(s != d);
        CHECK(kColorBlindPegs != d && kColorBlindBricks != d);
    }
}

void TestPictures() {
    // Each must be there and have the size we know.
    std::vector<std::vector<uint8_t>> images;
    for (const Info& i : kInfo) {
        CHECK(i.w % i.columns == 0 && i.h % i.rows == 0);
        images.emplace_back(0x60);
        At<uint32_t>(images.back().data(), 0) = kDDImageVtable;
        At<int>(images.back().data(), 0x24) = i.w; At<int>(images.back().data(), 0x28) = i.h;
        *reinterpret_cast<void**>(i.global) = nullptr;
    }
    for (int p = 0; p < static_cast<int>(Pic::Count); ++p) CHECK(!Has(static_cast<Pic>(p)));
    for (size_t i = 0; i < images.size(); ++i) *reinterpret_cast<void**>(kInfo[i].global) = images[i].data();
    *reinterpret_cast<uint8_t*>(kColorBlind) = 0;
    for (int p = 0; p < static_cast<int>(Pic::Count); ++p) CHECK(Has(static_cast<Pic>(p)));
    // The game replaces the pegs from its file with a sheet of its own, 16 x B0: push B0, push 16.
    CHECK(kInfo[kPeg].w == *reinterpret_cast<const uint8_t*>(0x41C69F) && kInfo[kPeg].h == *reinterpret_cast<const int*>(0x41C69A));
    CHECK(*reinterpret_cast<const uint8_t*>(0x41C699) == 0x68 && *reinterpret_cast<const uint8_t*>(0x41C69E) == 0x6A);
    static std::vector<std::string> refused;
    SetStep([](const char* t) { refused.push_back(t); });
    for (bool& r : g_refused) r = false;
    At<int>(images[kPeg].data(), 0x24) = 20; CHECK(!Has(Pic::Peg) && !Has(Pic::Peg)); At<int>(images[kPeg].data(), 0x24) = 22;
    CHECK(refused.size() == 1 && refused[0] == "pool: picture 2 (650550) refused: 20x176 instead of 22x176");
    *reinterpret_cast<void**>(kInfo[0].global) = nullptr; CHECK(!Has(Pic::Disc12)); *reinterpret_cast<void**>(kInfo[0].global) = images[0].data();
    CHECK(refused.size() == 2 && refused[1] == "pool: picture 0 (65036C) refused: not loaded");
    CHECK(!Has(Pic::Count));
    // Deleted, but its memory not used again yet. Drawing it would jump into a text.
    uint8_t none[0x80] = {};
    At<uint32_t>(images[kPeg].data(), 0) = 0x60DE14; CHECK(!Has(Pic::Peg) && !Draw(none, Pic::Peg, 0, 0, 0) && !DrawAt(none, Pic::Peg, 0, Place()));
    At<uint32_t>(images[kPeg].data(), 0) = kMemoryImageVtable; CHECK(Has(Pic::Peg));
    At<uint32_t>(images[kPeg].data(), 0) = kDDImageVtable;

    alignas(16) uint8_t g[0x80] = {}, target[0x40] = {};
    void* slots[0x80 / 4] = {};
    slots[0x34 / 4] = Function(reinterpret_cast<void*>(&BltMatrix));
    At<void*>(target, 0) = slots;
    At<void*>(g, 4) = target;                           // where it draws to
    At<GRect>(g, 0x1C) = {0, 0, 800, 600};
    Place at;
    at.x = 100.25; at.y = 50.5; at.sx = 2; at.sy = 3; at.angle = 0.5; at.tint = 0x80102030; at.add = true;
    SetStep([](const char* s) { g_steps.push_back(std::to_string(g_drawn.size()) + " " + s); });
    CHECK(DrawAt(g, Pic::Peg, 5, at) && g_drawn.size() == 1);
    CHECK(DrawAt(g, Pic::Peg, 5, at) && g_steps.size() == 1 && g_steps[0] == "0 pool: first picture, turned or scaled, 2 (650550)");     // once, and before it
    g_drawn.pop_back();
    if (g_drawn.empty()) { puts("the game's matrix drawing was not reached"); return; }
    const Drawn d = g_drawn[0];
    CHECK(d.image == images[kPeg].data() && Same(d.from, {0, 110, 22, 22}) && d.mode == 1 && d.smooth);
    CHECK(Same(d.x, 100.25) && Same(d.y, 50.5));
    CHECK(d.color.r == 0x10 && d.color.g == 0x20 && d.color.b == 0x30 && d.color.a == 0x80);
    CHECK(At<uint8_t>(g, 0x48) == 0 && At<int>(g, 0x44) == 0 && At<uint8_t>(g, 0x4B) == 0);     // all as before
    // The game's own matrix times a point, as its drawing code uses it: clockwise on the screen.
    const auto times = [&](float x, float y) {
        float in[2] = {x, y}, out[2] = {0, 0};
        Call<void*>(0x4FAEA0, const_cast<float*>(d.m), static_cast<float*>(out), static_cast<const float*>(in));
        return std::pair<double, double>(out[0], out[1]);
    };
    const auto right = times(10, 0), down = times(0, 10);
    CHECK(Same(right.first, 20 * std::cos(0.5)) && Same(right.second, 20 * std::sin(0.5)));
    CHECK(Same(down.first, -30 * std::sin(0.5)) && Same(down.second, 30 * std::cos(0.5)));
    // Without a tint the game's own white.
    at.tint = 0xFFFFFFFF; at.add = false;
    CHECK(DrawAt(g, Pic::Sparkle, 13, at, {4, 5, 6, 7}) && Same(g_drawn.back().from, {264, 5, 6, 7}) && g_drawn.back().color.a == 255 && g_drawn.back().color.r == 255 && g_drawn.back().mode == 0);
    const auto& bricks = images[static_cast<size_t>(Pic::Brick)];
    CHECK(DrawAt(g, Pic::Brick, 7, at) && g_drawn.back().image == bricks.data() && Same(g_drawn.back().from, {0, 140, 32, 20}));
    auto symbols = bricks;
    *reinterpret_cast<void**>(kColorBlindBricks) = symbols.data();
    *reinterpret_cast<uint8_t*>(kColorBlind) = 1;
    CHECK(DrawAt(g, Pic::Brick, 2, at) && g_drawn.back().image == symbols.data() && Same(g_drawn.back().from, {0, 40, 32, 20}));
    *reinterpret_cast<uint8_t*>(kColorBlind) = 0;
    *reinterpret_cast<void**>(kColorBlindBricks) = nullptr;
    // Refused, with nothing drawn.
    const size_t n = g_drawn.size();
    CHECK(!DrawAt(g, Pic::Sparkle, 14, at) && !DrawAt(g, Pic::Sparkle, -1, at) && !DrawAt(nullptr, Pic::Peg, 0, at));
    CHECK(!DrawAt(g, Pic::Peg, 0, at, {17, 0, 6, 5}) && !DrawAt(g, Pic::Peg, 0, at, {0, 0, 5, 0}) && !DrawAt(g, Pic::Peg, 0, at, {-1, 0, 5, 5}));
    for (int bad = 0; bad < 4; ++bad) {
        Place b = at;
        if (bad == 0) b.x = NAN; else if (bad == 1) b.sx = 0; else if (bad == 2) b.y = 1e9; else b.sy = INFINITY;
        CHECK(!DrawAt(g, Pic::Peg, 0, b));
    }
    CHECK(g_drawn.size() == n);

    Redirect(kDrawImagePart, Function(reinterpret_cast<void*>(&ImagePart)));
    CHECK(Draw(g, Pic::FrameBottomLeft, 2, 7, 8) && Same(g_drawn.back().from, {198, 0, 99, 101}) && g_drawn.back().x == 7 && g_drawn.back().y == 8 && g_drawn.back().color.a == 255);
    CHECK(Draw(g, Pic::Meter, 0, 1, 2, 0x40FF0000, true, 461) && Same(g_drawn.back().from, {0, 0, 86, 461}) && g_drawn.back().color.a == 0x40 && g_drawn.back().mode == 1);
    CHECK(!Draw(g, Pic::Meter, 1, 1, 2) && !Draw(nullptr, Pic::Meter, 0, 1, 2) && At<uint8_t>(g, 0x48) == 0 && At<int>(g, 0x44) == 0);
}

// ------------------------------------------------------------- sounds
std::string g_heard;
double g_volume, g_pitch;
int g_pan, g_id;
uint32_t g_playArgs;
void* g_sound = nullptr;
void* __fastcall GetSound(void*, void*, int id) { g_id = id; return g_sound; }
void __fastcall Pitch(void*, void*, double p) { g_heard += 'h'; g_pitch = p; }
void __fastcall Volume(void*, void*, double v) { g_heard += 'v'; g_volume = v; }
void __fastcall SetPan(void*, void*, int p) { g_heard += 'p'; g_pan = p; }
bool __fastcall PlayIt(void*, void*, bool loop, bool release) { g_heard += 'P'; g_playArgs = (loop ? 2u : 0u) + (release ? 1u : 0u); return true; }

void TestSounds() {
    for (const uint32_t s : kSounds) { const int id = *reinterpret_cast<int*>(s); CHECK(id > 0 && id < kMostSounds); }
    alignas(8) uint8_t app[0x900] = {}, manager[0x40] = {}, sound[0x40] = {};
    void* const old = *reinterpret_cast<void**>(kAppPtr);
    *reinterpret_cast<void**>(kAppPtr) = nullptr; CHECK(!Play(Sound::Hit, 1));
    *reinterpret_cast<void**>(kAppPtr) = app; CHECK(!Play(Sound::Hit, 1));          // no sound yet
    At<void*>(app, 0x4B4) = manager; CHECK(!Play(Sound::Hit, 1));                    // a manager of another kind
    At<uint32_t>(manager, 0) = kSoundManagerVtable;
    Redirect(kGetSoundInstance, Function(reinterpret_cast<void*>(&GetSound)));
    Redirect(kAdjustPitch, Function(reinterpret_cast<void*>(&Pitch)));
    Redirect(kSetVolume, Function(reinterpret_cast<void*>(&Volume)));
    Redirect(kSetPan, Function(reinterpret_cast<void*>(&SetPan)));
    Redirect(kPlay, Function(reinterpret_cast<void*>(&PlayIt)));
    CHECK(!Play(Sound::Hit, 1) && g_heard.empty());                                  // all channels are in use
    g_sound = sound; CHECK(!Play(Sound::Hit, 1) && g_heard.empty());
    At<uint32_t>(sound, 0) = kSoundVtable;
    CHECK(Play(Sound::Hit, 0.5, -0.25, -3) && g_heard == "vphP" && Same(g_volume, 0.5) && g_pan == -250 && Same(g_pitch, -3) && g_playArgs == 1);
    CHECK(g_id == *reinterpret_cast<int*>(kSounds[0]));
    g_heard.clear(); CHECK(Play(Sound::Applause, 9, 5) && g_heard == "vpP" && Same(g_volume, 1) && g_pan == 1000);
    CHECK(!Play(Sound::Hit, 0) && !Play(Sound::Hit, NAN) && !Play(Sound::Hit, 1, NAN) && !Play(Sound::Count, 1));
    int& id = *reinterpret_cast<int*>(kSounds[0]);
    const int was = id;
    for (const int bad : {-1, 0, 256, 70000}) { id = bad; CHECK(!Play(Sound::Hit, 1)); }
    id = was;
    Uninstall(); CHECK(!Play(Sound::Hit, 1) && !Has(Pic::Peg));
    *reinterpret_cast<void**>(kAppPtr) = old;
}
} // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);   // never open a window
    if (argc < 2) { puts("skipped: no memory image given"); return 0; }
    if (!GetEnvironmentVariableW(L"PVP_TEST_CHILD", nullptr, 0)) return RunWithReservedImage();
    std::ifstream file(argv[1], std::ios::binary);
    std::vector<uint8_t> good((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (good.size() < kImageSize) { puts("The memory image could not be read."); return 2; }
    void* at = VirtualAlloc(reinterpret_cast<void*>(kImageBase), kImageSize, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (!at) { printf("Address 0x400000 could not be used (%lu).\n", GetLastError()); return 3; }
    memcpy(at, good.data(), kImageSize);
    TestCode(good);
    TestLoadingScreen();
    TestPictures();
    TestSounds();
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
