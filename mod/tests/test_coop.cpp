// Offline test for coop.cpp, in the same way as test_game.cpp: the hooks and the
// game's own turn, ball tube and peg set functions run for real on a saved copy
// of the game's memory, with fake objects. It never opens the game.
//
//   test_coop <memory image>     Without an image the test is skipped.
//
// Link with /BASE:0x20000000 /DYNAMICBASE:NO /FIXED so that 0x400000 stays free.
#include "../src/coop.cpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

using namespace pvp;
using namespace pvp::game;
using namespace pvp::game::coop;

constexpr uint32_t kImageBase = 0x400000, kImageSize = 0x2F1000;

static int g_failed = 0, g_checks = 0;
#define CHECK(x) (++g_checks, (x) ? void() : (++g_failed, void(printf("FAILED line %d: %s\n", __LINE__, #x))))

static bool g_ours = true, g_can = true;
namespace pvp { namespace game {
bool IsMatchLogic(void*) { return g_ours; }
bool CanModifyBoard() { return g_can; }
}}

// ---- replacements for what the tested functions call
static std::string g_log;
static int g_message = -1;
static void __fastcall Skip(void*, void*) {}
static void __fastcall Skip1(void*, void*, int) {}
static void __fastcall BallsMessage(void* logic, void*) { g_message = At<int>(logic, 0x17C); }
static void __fastcall LevelDone(void*, void*) { g_log += 'D'; }
static void __fastcall NextTurn(void*, void*) { g_log += 'T'; }
static int __cdecl Tuning(int, const char*, int value) { return value; }
static float __cdecl TuningF(int, const char*, float value) { return value; }
static void __fastcall Sound(void*, void*, int, int, int, int, int, int) { g_log += 's'; }
static int __cdecl BallHeight() { return 20; }
static void* __cdecl GameNew(size_t n) { return malloc(n); }
static void __cdecl GameDelete(void* p) { free(p); }
static LONG WINAPI Inc(LONG volatile* p) { return InterlockedIncrement(p); }
static LONG WINAPI Dec(LONG volatile* p) { return InterlockedDecrement(p); }
template <class F> static void Redirect(uint32_t from, F* to) {
    auto* p = reinterpret_cast<uint8_t*>(from);
    p[0] = 0xE9;
    *reinterpret_cast<int32_t*>(p + 1) = static_cast<int32_t>(reinterpret_cast<intptr_t>(to) - (from + 5));
}

struct World {
    std::vector<uint8_t> app = std::vector<uint8_t>(0x900), board = std::vector<uint8_t>(0x200),
                         logic = std::vector<uint8_t>(0x400), tube = std::vector<uint8_t>(0x200),
                         other = std::vector<uint8_t>(0x400), pegs, infos, nodes;
    int count;
    void* L() { return logic.data(); }
    void* T() { return tube.data(); }
    void* Peg(int i) { return pegs.data() + i * 0x150; }
    void* Info(int i) { return infos.data() + i * 0x40; }

    explicit World(int n, int orange) : pegs(n * 0x150), infos(n * 0x40), nodes((n + 1) * 12), count(n) {
        At<void*>(app.data(), 0x7B8) = board.data();
        At<void*>(board.data(), 0x154) = L();
        At<void*>(board.data(), 0x14C) = T();
        for (int at : {0x138, 0xBC, 0x158}) At<void*>(board.data(), at) = other.data();
        At<void*>(L(), 0x104) = board.data();
        At<void*>(T(), 8) = board.data();
        At<uint8_t>(T(), 0x160) = 1;
        for (int set : {0x358, 0x364}) {
            void* head = calloc(1, 0x14);
            At<void*>(head, 0) = At<void*>(head, 4) = At<void*>(head, 8) = head;
            At<uint8_t>(head, 0x10) = At<uint8_t>(head, 0x11) = 1;
            At<void*>(L(), set + 4) = head;
        }
        for (int i = 0; i <= n; ++i) At<void*>(&nodes[i * 12], 0) = &nodes[(i + 1) % (n + 1) * 12];
        for (int i = 0; i < n; ++i) {
            At<int>(Info(i), 0x10) = i < orange ? kOrange : 1;
            At<LONG>(Peg(i), 4) = 1;
            At<uint8_t>(Peg(i), 0x24) = At<uint8_t>(Peg(i), 0x25) = 1;
            At<void*>(Peg(i), 0xD0) = Info(i);
            At<void*>(&nodes[(i + 1) * 12], 8) = Peg(i);
            void* where[3];
            void* peg = Peg(i);
            Call<void*>(0x41D610, static_cast<uint8_t*>(L()) + (i < orange ? 0x358 : 0x364), static_cast<void*>(where), &peg);
        }
        At<void*>(L(), 0x344) = nodes.data();
        At<int>(L(), 4) = PreShot;
        *reinterpret_cast<void**>(kAppPtr) = app.data();
        Balls(10, 9);
        g_log.clear();
    }
    int& Counter() { return At<int>(L(), 0x17C); }
    int InTube() { return static_cast<int>(At<uint8_t*>(T(), 0x16C) - At<uint8_t*>(T(), 0x168)) / 8; }
    void Balls(int counter, int tubeBalls) { Counter() = counter; Call(kTubeSet, T(), tubeBalls); }
    int Left(int set) { return At<int>(L(), set + 8); }
};

static void TestInstall(const std::vector<uint8_t>& good) {
    auto* image = reinterpret_cast<uint8_t*>(kImageBase);
    std::string error;
    image[kTubeSet - kImageBase + 9] ^= 1;
    CHECK(!InstallCoop(error) && error.find("457870") != std::string::npos);
    image[kTubeSet - kImageBase + 9] ^= 1;
    CHECK(memcmp(image, good.data(), good.size()) == 0);        // nothing was hooked
    SetCoop(true);
    CHECK(!g_on);                                               // refused without the hooks
    CHECK(MH_CreateHook(reinterpret_cast<void*>(kIncNumBalls), reinterpret_cast<void*>(&Skip), nullptr) == MH_OK);
    CHECK(!InstallCoop(error));                                 // the second hook fails: the first is undone
    CHECK(MH_RemoveHook(reinterpret_cast<void*>(kIncNumBalls)) == MH_OK);
    CHECK(memcmp(image, good.data(), good.size()) == 0);
    CHECK(InstallCoop(error) && InstallCoop(error));
    CHECK(image[kFinishTurn - kImageBase] == 0xE9 && image[kIncNumBalls - kImageBase] == 0xE9);
}

static void TestTurn() {
    World w(4, 1);
    const auto turn = [&](int balls) { w.Counter() = balls; g_log.clear(); g_message = -1; Call(kFinishTurn, w.L(), 1); return g_log; };
    SetCoop(false);
    CHECK(turn(0) == "D" && turn(1) == "T" && g_message == 1);  // the game itself: no balls ends the level
    SetCoop(true);
    CHECK(turn(0) == "T" && w.Counter() == 0 && g_message >= 4); // ours: next turn, no "last ball" message
    CHECK(turn(3) == "T" && w.Counter() == 3 && g_message == 3);
    g_ours = false; CHECK(turn(0) == "D"); g_ours = true;       // the player's own game
}

static void TestFreeBalls() {
    World w(4, 1);
    SetCoop(true);
    Call(kIncNumBalls, w.L(), -1, 0, 1);
    CHECK(w.Counter() == 9 && TakeFreeBalls() == 0);            // a shot
    Call(kIncNumBalls, w.L(), 1, 0, 0);                         // a free ball that drops in
    CHECK(w.Counter() == 10 && w.InTube() == 10 && TakeFreeBalls() == 1 && TakeFreeBalls() == 0);
    Call(kIncNumBalls, w.L(), 1, 60, 1);                        // from the bucket, on its way
    CHECK(w.Counter() == 11 && w.InTube() == 10 && At<int>(w.T(), 0x60) == 60 && TakeFreeBalls() == 1);
    At<uint8_t>(w.L(), 0xF5) = 1; Call(kIncNumBalls, w.L(), 1, 0, 0); CHECK(TakeFreeBalls() == 0);
    At<uint8_t>(w.L(), 0xF5) = 0;
    g_ours = false; Call(kIncNumBalls, w.L(), 1, 0, 0); CHECK(TakeFreeBalls() == 0); g_ours = true;
    Call(kIncNumBalls, w.L(), 1, 0, 0);
    SetCoop(true); CHECK(TakeFreeBalls() == 0);                 // a new level starts from nothing
}

static void TestSharedBalls() {
    World w(4, 1);
    SetCoop(true);
    CHECK(SetSharedBalls(12) && w.Counter() == 12 && w.InTube() == 11 && g_log == "s"); // they drop in, one is in the cannon
    CHECK(SetSharedBalls(11) && w.Counter() == 11 && w.InTube() == 10);
    CHECK(At<uint8_t>(w.T(), 0x160) == 1);
    At<int>(w.L(), 4) = Shot;                                   // now none is in the cannon
    CHECK(SetSharedBalls(9) && w.InTube() == 9);
    for (int n = 0; n <= kMaxBalls; ++n) CHECK(SetSharedBalls(n) && w.Counter() == n && w.InTube() == n);
    CHECK(SetSharedBalls(99) && w.Counter() == kMaxBalls);
    At<int>(w.L(), 4) = PreShot;
    for (int n : {1, 0, 1, 0, 5, 0}) CHECK(SetSharedBalls(n) && w.Counter() == n && w.InTube() == std::max(0, n - 1));
    // A bucket ball still on its way, and the partner shoots: it must not be added twice.
    SetSharedBalls(5); At<uint8_t>(w.T(), 0x160) = 1;
    Call(kIncNumBalls, w.L(), 1, 60, 1);
    CHECK(SetSharedBalls(5) && w.InTube() == 4 && At<int>(w.T(), 0x60) == 0);
    // While the next ball rolls into the cannon.
    At<uint8_t>(w.T(), 0x160) = 0; At<int>(w.T(), 0x58) = 7;
    CHECK(SetSharedBalls(4) && w.InTube() == 3 && At<uint8_t>(w.T(), 0x160) == 1 && At<int>(w.T(), 0x58) == 7);
    for (int state : {0, 4, 5, 7, 8}) { At<int>(w.L(), 4) = state; CHECK(!SetSharedBalls(2) && w.Counter() == 4); }
    At<int>(w.L(), 4) = Shot;
    At<uint8_t>(w.L(), 0xF6) = 1; CHECK(!SetSharedBalls(2)); At<uint8_t>(w.L(), 0xF6) = 0;
    g_ours = false; CHECK(!SetSharedBalls(2)); g_ours = true;
    SetCoop(false); CHECK(!SetSharedBalls(2) && w.Counter() == 4);
}

static void TestClearPegs() {
    World w(50, 10);
    SetCoop(true);
    CHECK(w.Left(0x358) == 10 && w.Left(0x364) == 40);
    const LONG refs = At<LONG>(w.Peg(3), 4);
    CHECK(ClearPegs({3, 20, 49, 3, 700}) == 3);
    CHECK(w.Left(0x358) == 9 && w.Left(0x364) == 38);
    for (int i : {3, 20, 49}) {
        CHECK(At<uint8_t>(w.Info(i), 0x14) == 1 && At<uint8_t>(w.Peg(i), 0x24) == 0 && At<uint8_t>(w.Peg(i), 0x25) == 1);
        CHECK(At<int>(w.Peg(i), 0xC8) == kFadeTicks && At<int>(w.Info(i), 0x20) == 1);
        CHECK(At<LONG>(w.Peg(i), 4) == refs - 1);               // only the set lets go of it
    }
    CHECK(At<uint8_t>(w.Info(4), 0x14) == 0 && At<uint8_t>(w.Peg(4), 0x24) == 1);
    CHECK(ClearPegs({3, 20}) == 0 && w.Left(0x358) == 9);       // already gone
    g_can = false; CHECK(ClearPegs({5}) == 0); g_can = true;
    g_ours = false; CHECK(ClearPegs({5}) == 0); g_ours = true;
    std::vector<uint16_t> all;
    for (uint16_t i = 0; i < 50; ++i) all.push_back(i);
    CHECK(ClearPegs(all) == 47 && w.Left(0x358) == 0 && w.Left(0x364) == 0);
    SetCoop(false); CHECK(ClearPegs({5}) == 0);
}

// Real Ball objects from the game's own constructor, in a list like the board's.
static void TestReadBalls() {
    World w(4, 1);
    SetCoop(true);
    std::vector<BallAt> out(3);
    CHECK(!ReadBalls(out) && out.empty());                      // no list
    std::vector<std::vector<uint8_t>> balls(20, std::vector<uint8_t>(0x190));
    std::vector<uint8_t> list(21 * 0xC);
    const auto link = [&](int n) {
        for (int i = 0; i <= n; ++i) {
            At<void*>(&list[i * 0xC], 0) = &list[(i + 1) % (n + 1) * 0xC];
            At<void*>(&list[i * 0xC], 4) = &list[(i + n) % (n + 1) * 0xC];
            At<void*>(&list[i * 0xC], 8) = i ? balls[i - 1].data() : nullptr;
        }
        At<void*>(w.board.data(), 0x1A0) = list.data();
        At<int>(w.board.data(), 0x1A4) = n;
    };
    for (size_t i = 0; i < balls.size(); ++i) {
        void* ball = balls[i].data();
        Call<void*>(0x480DE0, ball, 0);
        CHECK(At<int>(ball, 0x10) == 2 && At<uint8_t>(ball, 0x25) && !At<uint8_t>(ball, 0x18C)); // a visible ball
        CHECK(At<float>(ball, 0x13C) == 6);                     // its radius
        Call(0x474E60, ball, 10.5f + i, 20.25f + i);            // Ball::SetPosition
        float at[2] = {};
        Call(kBallPosition, ball, static_cast<void*>(at));
        CHECK(at[0] == At<float>(ball, 0xEC) && at[1] == At<float>(ball, 0xF0) && at[0] == 10.5f + i);
    }
    link(0); CHECK(ReadBalls(out) && out.empty());
    link(1); CHECK(ReadBalls(out) && out.size() == 1 && out[0].x == 10.5f && out[0].y == 20.25f);
    link(3);
    const auto before = balls;
    const auto boardBefore = w.board, logicBefore = w.logic, listBefore = list;
    CHECK(ReadBalls(out) && out.size() == 3 && out[2].x == 12.5f);
    CHECK(out[0].id != out[1].id && out[1].id != out[2].id && out[0].id != out[2].id);
    CHECK(balls == before && w.board == boardBefore && w.logic == logicBefore && list == listBefore);   // only reads
    At<uint8_t>(balls[1].data(), 0x25) = 0;
    CHECK(ReadBalls(out) && out.size() == 2 && out[1].x == 12.5f);
    At<uint8_t>(balls[1].data(), 0x25) = 1; At<uint8_t>(balls[0].data(), 0x18C) = 1;
    CHECK(ReadBalls(out) && out.size() == 2);
    At<uint8_t>(balls[0].data(), 0x18C) = 0; At<uint32_t>(balls[0].data(), 0xEC) = 0x7FC00000;  // NaN
    CHECK(ReadBalls(out) && out.size() == 2);
    link(20); CHECK(ReadBalls(out) && out.size() == kMaxFlying);
    link(3); At<int>(w.board.data(), 0x1A4) = 1000; CHECK(ReadBalls(out) && out.size() == 2);   // never goes round twice
    At<int>(w.board.data(), 0x1A4) = -1; CHECK(!ReadBalls(out)); link(3);
    CHECK(BoardShowing());
    At<uint8_t>(w.board.data(), 0xC2) = 1; CHECK(!BoardShowing()); At<uint8_t>(w.board.data(), 0xC2) = 0;
    At<uint8_t>(w.L(), 0xF5) = 1; CHECK(!ReadBalls(out) && !BoardShowing()); At<uint8_t>(w.L(), 0xF5) = 0;
    g_ours = false; CHECK(!ReadBalls(out) && !BoardShowing()); g_ours = true;
    SetCoop(false); CHECK(!ReadBalls(out) && !BoardShowing());
    // The board draws its balls at this place on the screen.
    const auto* rect = reinterpret_cast<const uint8_t*>(0x423C32);
    CHECK(At<int>(const_cast<uint8_t*>(rect), 1) == kBoardLeft && At<int>(const_cast<uint8_t*>(rect), 12) == kBoardTop);
    CHECK(At<int>(const_cast<uint8_t*>(rect), 17) == int(kBoardWidth) && At<int>(const_cast<uint8_t*>(rect), 28) == int(kBoardHeight));
    At<void*>(*reinterpret_cast<uint8_t**>(kAppPtr), 0x7B8) = nullptr;
    CHECK(!ReadBalls(out) && !BoardShowing());                  // no level at all
}

// The game's address is taken early in a new process, so ask Windows for it before
// anything else runs: start this program again, paused.
static int RunWithReservedImage() {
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

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);   // never open a window
    if (argc < 2) { puts("skipped: no memory image given"); return 0; }
    if (!GetEnvironmentVariableW(L"PVP_TEST_CHILD", nullptr, 0)) return RunWithReservedImage();
    std::ifstream file(argv[1], std::ios::binary);
    std::vector<uint8_t> good((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (good.size() < kImageSize) { puts("The memory image could not be read."); return 2; }
    good.resize(kImageSize);
    void* at = VirtualAlloc(reinterpret_cast<void*>(kImageBase), kImageSize, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (!at) { printf("Address 0x400000 could not be used (%lu).\n", GetLastError()); return 3; }
    memcpy(at, good.data(), kImageSize);
    if (MH_Initialize() != MH_OK) return 3;                         // game::Install does this in the mod
    TestInstall(good);

    // The snapshot's heap and imports belong to another process.
    Redirect(0x59C159, &GameNew);
    Redirect(0x59BB00, &GameDelete);
    *reinterpret_cast<void**>(0x5D20E0) = reinterpret_cast<void*>(&Inc);
    *reinterpret_cast<void**>(0x5D20DC) = reinterpret_cast<void*>(&Dec);
    Redirect(0x523C70, &Tuning);
    Redirect(0x523CD0, &TuningF);
    Redirect(0x458F30, &Sound);
    Redirect(0x436720, &BallHeight);
    Redirect(0x469F30, &BallsMessage);
    Redirect(0x46A9C0, &LevelDone);
    Redirect(0x44B5B0, &NextTurn);
    for (uint32_t f : {0x461560, 0x448370}) Redirect(f, &Skip);
    for (uint32_t f : {0x432B30, 0x43E320, 0x46A370}) Redirect(f, &Skip1);
    TestTurn();
    TestFreeBalls();
    TestSharedBalls();
    TestClearPegs();
    TestReadBalls();
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
