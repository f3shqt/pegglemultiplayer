// Offline test for loading.cpp. It runs the game's own LoadingScreen::Update from a saved copy of
// the game's memory (see test_game.cpp) on a fake screen, with and without the change, and
// compares the tick at which the button to continue appears.
//
//   test_loading <memory image>     Without an image the test is skipped.
#include "../src/loading.cpp"

#include <fstream>
#include <functional>
#include <iterator>
#include <vector>

using namespace pvp::loading;

namespace {
constexpr uint32_t kBase = 0x400000, kSize = 0x2F1000;
int g_failed = 0, g_checks = 0;
#define CHECK(x) (++g_checks, (x) ? void() : (++g_failed, void(printf("FAILED line %d: %s\n", __LINE__, #x))))

// ---- what the game's function calls
int __cdecl Tuned(int, const char*, int normal) { return normal; }
float __cdecl TunedFloat(int, const char*, float normal) { return normal; }
void __fastcall WidgetUpdate(void* w, void*) { ++At<int>(w, 0x28); }
int g_music = 0;
void __fastcall StartMusic(void* w, void*) { ++g_music; At<uint8_t>(At<void*>(w, 0x8C), 0x779) = 0; }
void __fastcall ResetClock(void*, void*, int) {}
bool __fastcall Dirty(void*, void*) { return false; }
void __fastcall MarkDirty(void*, void*) {}
void __fastcall Stars(void*, void*) {}
int g_shown = 0;
void __fastcall SetVisible(void*, void*, int on) { g_shown += on; }

template <class F> void Redirect(uint32_t from, F* to) {
    auto* p = reinterpret_cast<uint8_t*>(from);
    p[0] = 0xE9;
    *reinterpret_cast<int32_t*>(p + 1) = static_cast<int32_t>(reinterpret_cast<intptr_t>(to) - (from + 5));
}

std::vector<std::string> g_lines;
void Collect(const char* text) { g_lines.push_back(text); }
bool Logged(const char* part) {
    int n = 0;
    for (const std::string& s : g_lines) n += s.find(part) != std::string::npos;
    return n == 1;
}

struct Result { int button = 0, screenAt = 0; float before = 0; bool early = false; };

// One loading screen. The files are loaded after `loaded` ticks, the mod gets in after `modIn`.
Result Run(bool partner, int loaded, int modIn, bool fast, bool makersTest = false) {
    std::vector<uint8_t> app(0x900), screen(0x200), button(0x200);
    void* vtable[0x100 / 4] = {};
    void* buttonTable[0x100 / 4] = {};
    vtable[0x44 / 4] = reinterpret_cast<void*>(&MarkDirty);
    buttonTable[0x7C / 4] = reinterpret_cast<void*>(&SetVisible);
    void* s = screen.data();
    At<void*>(s, 0) = vtable;
    At<void*>(s, 0x8C) = app.data();
    At<void*>(s, 0x90) = button.data();
    At<void*>(button.data(), 0) = buttonTable;
    At<uint8_t>(s, 0xE8) = partner;
    At<uint8_t>(s, 0xC4) = makersTest;
    At<int>(app.data(), 0x508) = 380;
    At<uint8_t>(app.data(), 0x779) = 1;     // the music has not been started
    g_shown = g_music = 0;
    g_lines.clear();
    Uninstall();
    Result r;
    std::string error;
    for (int i = 1; i <= 3000 && !g_shown; ++i) {
        if (i == modIn) CHECK(Install(fast, Collect, error));
        const bool done = i > loaded;
        At<int>(app.data(), 0x50C) = done ? 380 : 380 * i / (loaded + 1);
        At<uint8_t>(app.data(), 0x4FA) = At<uint8_t>(app.data(), 0x4FB) = done;
        // As the game calls it, through the class's table.
        (*reinterpret_cast<UpdateFn*>(kUpdateSlot))(s, nullptr);
        if (g_shown && !done) r.early = true;
        r.button = i;
        r.screenAt = At<int>(s, 0x28);
    }
    CHECK(g_shown == 1);
    CHECK(g_music == 1);
    CHECK(At<float>(s, 0x94) >= 1.0f);
    CHECK(!r.early);
    // It must stay well behaved until the click.
    for (int i = 0; i < 1500; ++i) (*reinterpret_cast<UpdateFn*>(kUpdateSlot))(s, nullptr);
    CHECK(g_shown == 1);
    CHECK(At<int>(s, 0xAC) == 3);           // the logo has dropped and come to rest
    Uninstall();
    CHECK(*reinterpret_cast<uint32_t*>(kUpdateSlot) == kUpdate);
    return r;
}

void TestRefusals(const std::vector<char>& good) {
    std::string error;
    const auto at = [&](uint32_t a) { return reinterpret_cast<uint8_t*>(a); };
    for (uint32_t a : {kUpdate, kUpdate + 0x200, kUpdateEnd - 1, 0x5DFEE8u, 0x60D0E4u}) {
        at(a)[0] ^= 1;
        error.clear();
        CHECK(!Install(true, Collect, error));
        CHECK(!error.empty());
        CHECK(*reinterpret_cast<uint32_t*>(kUpdateSlot) == kUpdate);
        at(a)[0] ^= 1;
    }
    *reinterpret_cast<uint32_t*>(kUpdateSlot) = 0x12345678;     // someone else was first
    CHECK(!Install(true, Collect, error));
    CHECK(*reinterpret_cast<uint32_t*>(kUpdateSlot) == 0x12345678);
    *reinterpret_cast<uint32_t*>(kUpdateSlot) = kUpdate;
    CHECK(memcmp(good.data(), at(kBase), kSize) == 0);

    // Nothing but the one entry in the table changes, and it changes back.
    CHECK(Install(true, Collect, error));
    int changed = 0;
    for (uint32_t i = 0; i < kSize; ++i)
        if (static_cast<uint8_t>(good[i]) != at(kBase)[i]) { ++changed; CHECK(kBase + i >= kUpdateSlot && kBase + i < kUpdateSlot + 4); }
    CHECK(changed > 0);
    Uninstall();
    CHECK(memcmp(good.data(), at(kBase), kSize) == 0);
}

void TestTimes() {
    for (const bool partner : {true, false}) {
        const Result own = Run(partner, 200, 1, false);
        printf("partner logo %d, loaded after 2.0 s: button after %.2f s at Peggle's speed", partner, own.button / 100.0);
        CHECK(own.button >= 1240 && own.button <= 1260);        // the 12.5 seconds
        CHECK(Logged("mod in") && Logged("all 380 files") && Logged("loading finished"));
        const Result fast = Run(partner, 200, 1, true);
        printf(", %.2f s with the change\n", fast.button / 100.0);
        CHECK(fast.button > 200 && fast.button < 300);
        CHECK(Logged("mod in") && Logged("ready for the click"));

        CHECK(Run(partner, 20, 1, true).button < 130);          // everything was there at once
        CHECK(Run(partner, 200, 400, true).button < 500);       // the mod came late
        CHECK(Run(partner, 200, 1100, true).button < 1150);
        const int slow = Run(partner, 2000, 1, true).button;    // slower than the logos and the bar
        CHECK(slow > 2000 && slow < 2100);
        CHECK(slow <= Run(partner, 2000, 1, false).button);
        CHECK(Run(partner, 200, 1, true, true).button >= 1240); // not ours to touch
        for (int loaded = 0; loaded < 1400; loaded += 37) {
            const Result r = Run(partner, loaded, 100, true);
            CHECK(r.button > loaded && r.button <= Run(partner, loaded, 100, false).button);
        }
    }
}

// Reserves the game's address in a copy of this program before Windows puts anything there.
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
        const bool reserved = VirtualAllocEx(pi.hProcess, reinterpret_cast<void*>(kBase), kSize, MEM_RESERVE, PAGE_EXECUTE_READWRITE) != nullptr;
        if (reserved) {
            ResumeThread(pi.hThread);
            WaitForSingleObject(pi.hProcess, INFINITE);
            GetExitCodeProcess(pi.hProcess, &code);
        } else {
            TerminateProcess(pi.hProcess, code);                // our own paused copy
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        if (reserved) return static_cast<int>(code);
    }
    puts("Address 0x400000 could not be reserved.");
    return 3;
}
} // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);   // never open a window
    if (argc < 2) { puts("skipped: no memory image given"); return 0; }
    if (!GetEnvironmentVariableW(L"PVP_TEST_CHILD", nullptr, 0)) return RunWithReservedImage();
    std::ifstream file(argv[1], std::ios::binary);
    const std::vector<char> image((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (image.size() < kSize) { puts("The memory image could not be read."); return 2; }
    std::string error;
    CHECK(!Install(true, Collect, error));                      // no game there yet
    if (!VirtualAlloc(reinterpret_cast<void*>(kBase), kSize, MEM_COMMIT, PAGE_EXECUTE_READWRITE)) return 3;
    memcpy(reinterpret_cast<void*>(kBase), image.data(), kSize);
    TestRefusals(image);
    Redirect(0x523C70, &Tuned);
    Redirect(0x523CD0, &TunedFloat);
    Redirect(0x53E330, &WidgetUpdate);
    Redirect(0x4A71F0, &StartMusic);
    Redirect(0x529030, &ResetClock);
    Redirect(0x52AC60, &Dirty);
    Redirect(0x4B3B90, &Stars);                                 // the effect when the logo lands
    *reinterpret_cast<int*>(0x650020) = -1;                     // no sounds
    *reinterpret_cast<int*>(0x6504A0) = -1;
    TestTimes();
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
