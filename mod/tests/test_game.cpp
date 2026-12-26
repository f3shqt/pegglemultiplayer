// Offline test for game.cpp. It never opens the game: it places a saved copy of
// the game's memory (popcapgame1.exe 1.01, 0x2F1000 bytes from 0x400000) at the
// game's own address in this process, installs the hooks there, and drives them
// with fake objects. The game's own smart pointer, random and text functions run
// for real; anything bigger is replaced with a stub. test_duel_game plays whole Duels.
//
//   test_game <memory image>     Without an image the test is skipped.
//
// Link with /BASE:0x20000000 /DYNAMICBASE:NO /FIXED so that 0x400000 stays free.
#include "../src/game.cpp"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <numeric>

using namespace pvp;
using namespace pvp::game;

namespace {
int g_failed = 0, g_checks = 0;
#define CHECK(x) (++g_checks, (x) ? void() : (++g_failed, void(printf("FAILED line %d: %s\n", __LINE__, #x))))

std::string g_log;      // one letter per event or stubbed original
void Log(char c) { g_log += c; }
std::string TakeLog() { return std::exchange(g_log, std::string()); }

// ---- fake objects
void __fastcall PegRefresh(void*, void*, int) {}
void __fastcall PegGetPos(void* peg, void*, float* out) { out[0] = At<float>(peg, 0x140); out[1] = At<float>(peg, 0x144); }
void* g_pegVtable[0x80 / 4];

struct World {
    std::vector<uint8_t> app = std::vector<uint8_t>(0x900), board = std::vector<uint8_t>(0x200),
                         logic = std::vector<uint8_t>(0x400), player = std::vector<uint8_t>(0x100);
    std::vector<uint8_t> dialogs = std::vector<uint8_t>(0x10);
    std::vector<std::vector<uint8_t>> pegs, infos, nodes;
    void* L() { return logic.data(); }
    void* B() { return board.data(); }
    void* A() { return app.data(); }

    // reversed: allocate peg addresses in the opposite order to the list
    World(int count, bool reversed) {
        At<void*>(A(), 0x7B8) = B();
        At<void*>(A(), 0x878) = player.data();
        At<uint8_t>(A(), 0x4D2) = 1;
        At<void*>(A(), 0x328) = dialogs.data();
        At<void*>(B(), 0xB0) = A();
        At<int>(B(), 0xB4) = 2;
        At<void*>(B(), 0x154) = L();
        At<void*>(L(), 0x104) = B();
        // One block, so that the address order is known.
        pegs.emplace_back(count * 0x150);
        infos.resize(count);
        nodes.resize(count + 1);
        for (auto& n : nodes) n.resize(12);
        for (int i = 0; i < count; ++i) {
            infos[i].resize(0x40);
            At<int>(infos[i].data(), 0x10) = Blue;
            At<uint8_t>(infos[i].data(), 0x15) = 1;
            void* peg = pegs[0].data() + (reversed ? count - 1 - i : i) * 0x150;
            At<void**>(peg, 0) = g_pegVtable;
            At<LONG>(peg, 4) = 1;
            At<uint8_t>(peg, 0x24) = At<uint8_t>(peg, 0x25) = 1;
            At<void*>(peg, 0xD0) = infos[i].data();
            At<float>(peg, 0x140) = 50.0f + 60 * (i % 12);
            At<float>(peg, 0x144) = 150.0f + 40 * (i / 12);
            At<void*>(nodes[i + 1].data(), 8) = peg;
        }
        for (int i = 0; i <= count; ++i)
            At<void*>(nodes[i].data(), 0) = nodes[(i + 1) % (count + 1)].data();
        At<void*>(L(), 0x344) = nodes[0].data();
        At<int>(L(), 0x348) = count;
        At<int>(L(), 0x17C) = 6;
        for (int name : {0x18C, 0x1A8}) At<uint32_t>(L(), name + 0x18) = 15;   // two empty strings
        At<int>(L(), 4) = PreShot;
        *reinterpret_cast<void**>(kAppPtr) = A();
    }
    void* Peg(int i) { return At<void*>(nodes[i + 1].data(), 8); }
    int Type(int i) { return At<int>(infos[i].data(), 0x10); }
    std::string Types() {
        std::string s;
        for (size_t i = 0; i < infos.size(); ++i) s += static_cast<char>('0' + Type(static_cast<int>(i)));
        return s;
    }
};
World* g_world = nullptr;

// ---- stubs for the originals behind the hooks
int __fastcall SBeginShot(void* l, void*, int) { Log('b'); At<int>(l, 4) = 2; return 0; }
void __fastcall SBeginTurn2(void* l, void*) { At<int>(l, 4) = At<uint8_t>(l, 0xF5) ? 0 : PreShot; }
void __fastcall SDoLevelDone(void* l, void*) { Log('d'); At<int>(l, 4) = LevelDone; }
void __fastcall SUpdateLevelDone(void*, void*) { Log('u'); }
void __fastcall SFiring(void* l, void*) { if (At<uint8_t>(l, 0xED)) { Log('f'); At<uint8_t>(l, 0xED) = 0; } }
void __fastcall STutorial(void*, void*, int) { Log('t'); }
void __fastcall SButton(void*, void*, int id) { Log(static_cast<char>('0' + id)); }
void __fastcall SFrame(void*, void*) {}
void __fastcall SLost(void*, void*) { Log('l'); }
void __fastcall SGot(void*, void*) { Log('g'); }
void __fastcall SPicker(void*, void*) { Log('c'); }
int __fastcall SProgress(void*, void*) { return 1; }
bool __fastcall SNewest(void*, void*) { return true; }
int g_character = -1;
void __fastcall SCharacters(void* b, void*, int) { g_character = At<int>(At<void*>(At<void*>(b, 0xB0), 0x878), 0x40); }
void __fastcall SReset(void* b, void*) { At<uint8_t>(b, 0x120) = 1; At<uint8_t>(b, 0x11F) = 0; Log('r'); }
uint32_t g_orangeRandom = 0;
void __fastcall SPickOrange(void* l, void*) {
    // Stands in for the real choice, which only depends on the generator.
    g_orangeRandom = reinterpret_cast<uint32_t(__cdecl*)()>(0x4FCE50)();
    static_cast<void>(l);
}
void __fastcall SOldPick(void*, void*) { Log('o'); }
void __fastcall SChar(void*, void*, int c) { Log(static_cast<char>(c)); }
void __fastcall SInitLevel(void* l, void*, int, int, int keep) {
    if (keep) return;
    At<int>(l, 4) = 8;
    hPickOrange(l, nullptr);
    hPickPurple(l, nullptr);
    hPickGreen(l, nullptr);
}

// ---- replacements for functions the mod calls
void __fastcall ShowBoard(void* app, void*, int, int reset) {
    Log('S');
    At<void*>(app, 0x7B8) = g_world->B();
    if (reset) hBoardReset(g_world->B(), nullptr);
}
void __fastcall ToMenu(void* app, void*) { Log('M'); At<void*>(app, 0x7B8) = nullptr; }
void* __cdecl GameNew(size_t n) { return malloc(n); }
void __cdecl GameDelete(void* p) { free(p); }
void Redirect(uint32_t from, void* to) {
    auto* p = reinterpret_cast<uint8_t*>(from);
    p[0] = 0xE9;
    *reinterpret_cast<int32_t*>(p + 1) = static_cast<int32_t>(reinterpret_cast<intptr_t>(to) - (from + 5));
}

Events TestEvents() {
    Events e;
    e.onFrame = [] { throw 1; };            // must not escape
    return e;
}

uint32_t g_draws = 0, g_drawSeed = 0;
DuelRules TestRules() {
    DuelRules r;
    r.character = {3, 5};
    r.names = {"Ann", "Ben"};
    r.ready = [] { CHECK(DuelLoading()); Log('L'); };
    r.turn = [] { CHECK(!DuelLoading()); Log('T'); };
    r.again = [] { Log('G'); };
    r.over = [] { Log('E'); throw 1; };     // must not escape
    r.firing = [](void* logic) { CHECK(logic == g_world->L()); Log('i'); };
    r.shot = [] { Log('B'); };
    r.draw = [](uint32_t what) { return g_drawSeed ^ 0x9E3779B9u * (++g_draws * 8 + what); };
    r.frame = [] {};
    r.closed = [] { Log('A'); };
    return r;
}

LONG WINAPI Inc(LONG volatile* p) { return InterlockedIncrement(p); }
LONG WINAPI Dec(LONG volatile* p) { return InterlockedDecrement(p); }

void UseStubs() {
    oBeginShot = SBeginShot; oBeginTurn2 = SBeginTurn2; oDoLevelDone = SDoLevelDone;
    oUpdateLevelDone = SUpdateLevelDone; oUpdateFiring = SFiring; oTutorial = STutorial;
    oBoardButton = SButton; oBoardChar = SChar; oUpdateFrames = SFrame; oLostFocus = SLost; oGotFocus = SGot;
    oCharacterPicker = SPicker; oProgress = SProgress; oIsNewestLevel = SNewest;
    oChooseCharacters = SCharacters; oBoardReset = SReset; oInitLevel = SInitLevel;
    oPickOrange = SPickOrange; oPickPurple = SOldPick; oPickGreen = SOldPick;
}

// Hooks are called at the game's address, so the patched code runs too.
void NextTurn(World& w) { At<int>(w.L(), 4) = 6; Call(kBeginTurn2, w.L()); }

void Load(World& w, uint32_t seed) {
    g_world = &w;
    LevelRef ref;
    ref.stage = 1; ref.level = 2; ref.seed = g_drawSeed = seed;
    g_draws = 0;
    CHECK(StartDuel(ref, TestRules()) && DuelBoard() == w.B());
    Call(kInitLevel, w.L(), 1, 0, 0);
    NextTurn(w);
}

// ---- tests
void TestCheckImage(const std::vector<uint8_t>& good) {
    std::string error;
    CHECK(CheckImage(good.data(), error));
    CHECK(sizeof kSignatures / sizeof *kSignatures == 51);
    for (const Hook& h : g_hooks) {
        bool listed = false;
        for (const Signature& s : kSignatures) listed |= s.address == h.target;
        CHECK(listed);
    }
    std::vector<uint8_t> bad = good;
    bad[kEndShot - kImageBase + 6] ^= 1;
    CHECK(!CheckImage(bad.data(), error) && error.find("470A50") != std::string::npos);
    bad = good;
    bad[kEndShot - kImageBase] = 0xE9;       // hooked by another mod
    bad[kEndShot - kImageBase + 1] ^= 0x55;
    CHECK(CheckImage(bad.data(), error));
    bad = good;
    bad[0xF0 + 8] ^= 1;
    CHECK(!CheckImage(bad.data(), error) && error == "This is not Peggle Deluxe 1.01.");
}

void TestInstall(const std::vector<uint8_t>& good) {
    auto* image = reinterpret_cast<uint8_t*>(kImageBase);
    std::string error;
    image[kTutorial - kImageBase + 1] ^= 1;
    CHECK(!Install(TestEvents(), error) && !error.empty());
    image[kTutorial - kImageBase + 1] ^= 1;
    CHECK(memcmp(image, good.data(), good.size()) == 0);    // nothing was hooked

    CHECK(Install(TestEvents(), error));
    for (const Hook& h : g_hooks) CHECK(image[h.target - kImageBase] == 0xE9 && *h.original);
    Uninstall();
    Uninstall();
    CHECK(memcmp(image, good.data(), good.size()) == 0);    // all restored
    CHECK(Install(TestEvents(), error));                    // and again
}

// The game's own function that shows the picture (4DED10), full screen 1920x1080 with bars, with a
// made-up display. The surface is told where to fill; a real one would write there.
struct Shown { RECT copied; std::vector<RECT> bars; };
Shown g_shown;
POINT g_origin;
void __fastcall NoSection0(void*, void*) {}
BOOL __stdcall FakeOrigin(HWND, POINT* p) { *p = g_origin; return TRUE; }
void __stdcall NoSection(void*) {}
long __stdcall FakeLock(void*, RECT*, void*, DWORD, HANDLE) { return 0; }
long __stdcall FakeUnlock(void*, RECT*) { return 0; }
long __stdcall FakeBlt(void*, RECT* to, void*, RECT*, DWORD, void*) { g_shown.copied = *to; return 0; }
long __stdcall FakeFlip(void*, void*, DWORD) { return 0; }
void __fastcall FakeFill(void*, void*, const int* r, const void*) { g_shown.bars.push_back({r[0], r[1], r[0] + r[2], r[1] + r[3]}); }
void __fastcall NoScreenImage(void*, void*, void*, int) {}

Shown ShowPicture(int x, int y, bool barsOn = true, bool window = false) {
    static void* surface[64]; static void* fill[64];
    surface[0x14 / 4] = reinterpret_cast<void*>(&FakeBlt);
    surface[0x2C / 4] = reinterpret_cast<void*>(&FakeFlip);
    surface[0x64 / 4] = reinterpret_cast<void*>(&FakeLock);
    surface[0x80 / 4] = reinterpret_cast<void*>(&FakeUnlock);
    fill[0x94 / 4] = reinterpret_cast<void*>(&FakeFill);
    static void* s = surface; static void* f = fill;
    static uint8_t app[0x1000], dd[0x1000];
    memset(app, 0, sizeof app); memset(dd, 0, sizeof dd);
    At<uint8_t>(app, 0x369) = 1; At<void*>(app, 0x36C) = dd;
    At<void*>(dd, 0x2C) = app; At<uint8_t>(dd, 0xCDC) = 1; At<uint8_t>(dd, 0x38) = 1;
    At<uint8_t>(dd, 0x9C) = barsOn; At<uint8_t>(dd, 0xCE4) = window;
    At<int>(dd, 0xA0) = 1920; At<int>(dd, 0xA4) = 1080;
    At<int>(dd, 0xB0) = 240; At<int>(dd, 0xB8) = 1440; At<int>(dd, 0xBC) = 1080;
    for (int o : {0x60, 0x64, 0x68}) At<void*>(dd, o) = &s;
    At<void*>(dd, 0xCEC) = &f;
    void* was = *reinterpret_cast<void**>(kAppPtr);
    *reinterpret_cast<void**>(kAppPtr) = app;
    g_shown = {}; g_origin = {x, y};
    if (!window) Call<bool>(0x4DED10, dd, static_cast<void*>(nullptr));
    else { POINT p{}; (**reinterpret_cast<BOOL(__stdcall***)(HWND, POINT*)>(kShowPlace + 2))(nullptr, &p); g_shown.copied.left = p.x; }
    *reinterpret_cast<void**>(kAppPtr) = was;
    return g_shown;
}

void TestShowPicture() {
    // Not hooked by the mod: only what the test cannot have.
    *reinterpret_cast<void**>(0x5D209C) = *reinterpret_cast<void**>(0x5D20A0) = reinterpret_cast<void*>(&NoSection);
    *reinterpret_cast<void**>(kClientToScreen) = reinterpret_cast<void*>(&FakeOrigin);
    *reinterpret_cast<void**>(0x5D22D4) = reinterpret_cast<void*>(&OffsetRect);
    Redirect(0x4DCAD0, reinterpret_cast<void*>(&NoSection0));
    Redirect(0x4DDA40, reinterpret_cast<void*>(&NoScreenImage));
    const auto same = [](const RECT& a, RECT b) { return EqualRect(&a, &b) != 0; };
    const RECT left = {0, 0, 240, 1080}, right = {1680, 0, 1920, 1080}, middle = {240, 0, 1680, 1080};

    CHECK(SetShowPlace(false) && !SetShowPlace(false));     // the game alone
    Shown v = ShowPicture(-32000, -32000);
    CHECK(v.bars.size() == 1 && v.bars[0].left == -30320 && v.bars[0].right - v.bars[0].left == 0x7DF0);    // as in the crash of version 103
    v = ShowPicture(0, 0);
    CHECK(v.bars.size() == 2 && same(v.bars[0], left) && same(v.bars[1], right) && same(v.copied, middle));

    CHECK(SetShowPlace(true));
    for (const int x : {0, -32000, -30001, -1920, -241, 241, 1920, 32000}) {
        v = ShowPicture(x, x);
        CHECK(v.bars.size() == 2 && same(v.bars[0], left) && same(v.bars[1], right) && same(v.copied, middle));
    }
    v = ShowPicture(-32000, -32000, false);                 // no bars: nothing is written there, the copy just fails
    CHECK(v.bars.empty() && v.copied.left == -31760);
    CHECK(ShowPicture(300, 200, true, true).copied.left == 300);    // a window may be anywhere
}

void TestPegs() {
    World a(100, false), b(100, true);
    Load(a, 77);
    CHECK(TakeLog() == "SrL");
    const uint32_t orangeA = g_orangeRandom;
    const std::string first = a.Types();
    CHECK(std::count(first.begin(), first.end(), '3') == 1);
    CHECK(std::count(first.begin(), first.end(), '4') == 1);
    CHECK(At<uint8_t>(a.B(), 0x120) == 0 && At<uint8_t>(a.B(), 0x11F) == 1);
    uint8_t rngBefore[kRngSize];
    memcpy(rngBefore, reinterpret_cast<void*>(kRng), kRngSize);
    std::vector<std::string> turnsA{first}, turnsB;
    for (int i = 0; i < 5; ++i) { Call(kPickPurple, a.L()); turnsA.push_back(a.Types()); }

    Load(b, 77);
    TakeLog();
    CHECK(g_orangeRandom == orangeA);
    CHECK(memcmp(rngBefore, reinterpret_cast<void*>(kRng), kRngSize) == 0); // game's luck untouched
    turnsB.push_back(b.Types());
    for (int i = 0; i < 5; ++i) { Call(kPickPurple, b.L()); turnsB.push_back(b.Types()); }
    CHECK(turnsA == turnsB);                // same pegs although the addresses are reversed
    CHECK(turnsA[1] != turnsA[0]);
    for (const std::string& t : turnsA) CHECK(std::count(t.begin(), t.end(), '3') == 1);
    // References: ours when made, and for purple the game's own pointer.
    for (int i = 0; i < 100; ++i) CHECK(At<LONG>(b.Peg(i), 4) == (b.Peg(i) == At<void*>(b.L(), 0x170) ? 2 : 1));
    for (int i = 0; i < 100; ++i) {
        float at[2];
        Position(b.Peg(i), at);
        CHECK(b.Type(i) != Green || at[1] < 370);
    }

    World c(100, false);
    Load(c, 78);
    CHECK(c.Types() != first && g_orangeRandom != orangeA);
    TakeLog();
}

void TestTurns() {
    World w(60, false);
    Load(w, 1);
    TakeLog();
    Call<int>(kBeginShot, w.L(), 0);
    CHECK(TakeLog() == "Bb");               // told before the game sets the shot up
    NextTurn(w);
    CHECK(TakeLog() == "T");

    // Replays are silent.
    At<uint8_t>(w.L(), 0xF5) = 1;
    Call<int>(kBeginShot, w.L(), 0);
    Call(kBeginTurn2, w.L());
    Call(kDoLevelDone, w.L());
    CHECK(TakeLog() == "bd");
    At<uint8_t>(w.L(), 0xF5) = 0;

    // The end: not the game's, which writes to the profile, and its dialog is held.
    Call(kDoLevelDone, w.L());
    CHECK(TakeLog() == "E" && StateOf(w.L()) == LevelDone);
    Call(kUpdateLevelDone, w.L());
    CHECK(TakeLog().empty());
}

void TestOurBoard() {
    World w(60, false);
    At<int>(w.player.data(), 0x40) = 7;
    Load(w, 3);
    CHECK(At<int>(w.A(), 0x760) == kDuel && At<int>(w.A(), 0x764) == 1 && At<int>(w.A(), 0x768) == 2 && InLevel());
    TakeLog();
    Call(kChooseCharacters, w.B(), 0);
    CHECK(g_character == 3 && At<int>(w.player.data(), 0x40) == 7);
    CHECK(!strcmp(&At<char>(w.L(), 0x190), "Ann") && !strcmp(&At<char>(w.L(), 0x1AC), "Ben"));
    CHECK(Call<int>(kProgress, w.A()) == 54 && !Call<bool>(kIsNewestLevel, w.A()));
    Call(kTutorial, w.L(), -1);
    Call(kCharacterPicker, w.L());
    CHECK(StateOf(w.L()) == CharacterDialog);
    At<int>(w.L(), 4) = PreShot;
    Call(kBoardButton, w.board.data() + 0x88, 1);           // Instant Replay
    CHECK(TakeLog().empty());
    Call(kBoardButton, w.board.data() + 0x88, 0);           // the menu still works
    CHECK(TakeLog() == "0");
    for (char c : std::string("kathy ")) Call(kBoardChar, w.B(), static_cast<int>(c));
    CHECK(TakeLog().empty());                               // no cheat words, and no pause

    At<uint8_t>(w.L(), 0xED) = 1;
    Call(kUpdateFiring, w.L());
    CHECK(TakeLog() == "if");                               // duel_game.cpp decides first

    Call(kLostFocus, w.A());
    Call(kGotFocus, w.A());
    CHECK(TakeLog().empty() && At<uint8_t>(w.A(), 0x799) == 1);
    Call(kGotFocus, w.A());
    CHECK(TakeLog() == "g");

    Call(kBoardReset, w.B());               // restarted by the player
    CHECK(TakeLog() == "r" && At<uint8_t>(w.B(), 0x120) == 0 && At<uint8_t>(w.B(), 0x11F) == 1);
    At<void*>(w.A(), 0x7B8) = nullptr;      // left by the player
    Call(kUpdateFrames, w.A());
    Call(kUpdateFrames, w.A());
    CHECK(TakeLog() == "A" && !InLevel() && !DuelBoard());

    At<void*>(w.A(), 0x7CC) = &w;           // on the main menu
    Load(w, 5);
    TakeLog();
    LeaveLevel();
    CHECK(!DuelBoard());
    Call(kUpdateFrames, w.A());
    CHECK(TakeLog() == "M");                // our own doing is not told
    LeaveLevel();
    CHECK(TakeLog().empty());

    LevelRef bad;
    bad.stage = 11;
    CHECK(!StartDuel(bad, TestRules()));
    DuelRules nameless = TestRules();
    nameless.names[1].clear();
    CHECK(!StartDuel(LevelRef(), nameless));
    {   // the Replays tip is open: wait, and leave it alone
        std::vector<uint8_t> node(0x18);
        At<int>(node.data(), 0xC) = 0xE;
        void* head = At<void*>(w.A(), 0x328);
        void* first = At<void*>(head, 0);
        At<void*>(head, 0) = node.data();
        At<int>(w.A(), 0x32C) = 1;
        CHECK(!StartDuel(LevelRef(), TestRules()));
        CHECK(TakeLog().empty() && At<int>(w.A(), 0x32C) == 1);
        At<int>(w.A(), 0x32C) = 0;
        At<void*>(head, 0) = first;
    }
    At<void*>(w.A(), 0x7CC) = nullptr;
    CHECK(!StartDuel(LevelRef(), TestRules()));             // still loading
}

// On any other board every hook passes straight through.
void TestOrdinaryGame() {
    World w(60, false);
    g_world = &w;
    const std::vector<uint8_t> before = w.logic;
    Call(kInitLevel, w.L(), 1, 0, 0);
    CHECK(TakeLog() == "oo");
    CHECK(Call<int>(kProgress, w.A()) == 1 && Call<bool>(kIsNewestLevel, w.A()));
    Call(kTutorial, w.L(), 0);
    Call(kCharacterPicker, w.L());
    Call(kLostFocus, w.A());
    Call(kGotFocus, w.A());
    Call(kBoardButton, w.board.data() + 0x88, 1);
    Call(kBoardReset, w.B());
    Call(kDoLevelDone, w.L());
    Call(kUpdateLevelDone, w.L());
    At<uint8_t>(w.L(), 0xED) = 1;
    Call(kUpdateFiring, w.L());
    Call(kBoardChar, w.B(), static_cast<int>('k'));
    CHECK(TakeLog() == "tclg1rdufk");
    CHECK(At<uint8_t>(w.B(), 0x120) == 1 && At<uint8_t>(w.B(), 0x11F) == 0);
    Call(kChooseCharacters, w.B(), 0);
    CHECK(g_character == 0 && At<int>(w.player.data(), 0x40) == 0);
}

// The game's DrawString hands our string to the font.
std::string g_drawn; int g_textX, g_textY;
void __fastcall FontDraw(void*, void*, void*, int x, int y, const GString* s, const int* color, void*) {
    g_drawn.assign(s->capacity >= 16 ? s->outside : s->inside, s->size);
    g_textX = x; g_textY = y;
    CHECK(color[0] == 0x11 && color[1] == 0x22 && color[2] == 0x33 && color[3] == 0x80);
}
void TestText() {
    void* vtable[16] = {};
    vtable[0x28 / 4] = reinterpret_cast<void*>(&FontDraw);
    struct { void* vt; int ascent; } font = {vtable, 14};
    alignas(8) uint8_t graphics[0x80] = {};
    DrawText(graphics, 1, 2, "early", 0x80112233);  // font not loaded yet
    CHECK(g_drawn.empty());
    *reinterpret_cast<void**>(kFont) = &font;
    DrawText(graphics, 5, 6, "short", 0x80112233);
    CHECK(g_drawn == "short" && g_textX == 5 && g_textY == 20);
    DrawText(graphics, 5, 6, "exactly16chars!!", 0x80112233);
    CHECK(g_drawn == "exactly16chars!!");
    DrawText(graphics, 5, 6, "a longer text with | and \\ and \xC3\xA9", 0x80112233);
    CHECK(g_drawn == "a longer text with ! and / and ??");
}

void TestLevelNames() {
    World w(1, false);
    *reinterpret_cast<void**>(kAppPtr) = w.A();
    std::vector<uint8_t> list(0x20), stage(0x70), info(0x50);
    std::vector<void*> stages(kStages, stage.data()), levels(kStageLevels, info.data());
    CHECK(HasPlayer()); At<void*>(w.A(), 0x878) = nullptr; CHECK(!HasPlayer());
    CHECK(LevelName(2, 3).empty());                 // no list yet
    At<void*>(w.A(), 0x858) = list.data();
    CHECK(LevelName(2, 3).empty());
    At<void**>(list.data(), 0x10) = stages.data(); At<void**>(list.data(), 0x14) = stages.data() + kStages;
    At<void**>(stage.data(), 0x5C) = levels.data(); At<void**>(stage.data(), 0x60) = levels.data() + kStageLevels;
    CHECK(LevelName(2, 3).empty());                 // not a level
    At<uint32_t>(info.data(), 0) = kLevelInfoVtable; At<int>(info.data(), 0xC) = 3; At<int>(info.data(), 0x10) = 2;
    memcpy(&At<char>(info.data(), 0x34), "Short name", 10);
    At<uint32_t>(info.data(), 0x44) = 10; At<uint32_t>(info.data(), 0x48) = 15;
    CHECK(LevelName(2, 3) == "Short name");
    CHECK(LevelName(2, 4).empty() && LevelName(3, 3).empty());      // the level says it is another one
    CHECK(LevelName(-1, 0).empty() && LevelName(11, 0).empty() && LevelName(0, 5).empty() && LevelName(0, -1).empty());
    At<const char*>(info.data(), 0x34) = "A name longer than sixteen";
    At<uint32_t>(info.data(), 0x44) = 26; At<uint32_t>(info.data(), 0x48) = 31;
    CHECK(LevelName(2, 3) == "A name longer than sixteen");
    At<uint32_t>(info.data(), 0x44) = 32; CHECK(LevelName(2, 3).empty());   // not a string
    At<uint32_t>(info.data(), 0x44) = 4000; At<uint32_t>(info.data(), 0x48) = 5000; CHECK(LevelName(2, 3).empty());
    At<uint32_t>(info.data(), 0x44) = 26; At<uint32_t>(info.data(), 0x48) = 31;
    At<void**>(list.data(), 0x14) = stages.data() + 3; CHECK(LevelName(2, 3).empty());      // another number of stages
}

int __fastcall FontCharWidth(void*, void*, int c, int) { return (c & 255) == 'i' ? 4 : 10; }
int g_buttonStyle = -1;
void __cdecl ButtonColors(int style) { g_buttonStyle = style; }
void TestFonts() {
    void* vtable[16] = {};
    vtable[0x28 / 4] = reinterpret_cast<void*>(&FontDraw);
    vtable[0x24 / 4] = reinterpret_cast<void*>(&FontCharWidth);
    struct { void* vt; int ascent; } medium = {vtable, 14}, button = {vtable, 19};
    alignas(8) uint8_t graphics[0x80] = {};
    *reinterpret_cast<void**>(kFont) = &medium;
    // A font of another kind: guess, never call an unknown routine.
    CHECK(TextWidth("four") == 44 && TextWidth("") == 0);
    vtable[0x1C / 4] = reinterpret_cast<void*>(kStringWidth);   // the game's own routine
    CHECK(TextWidth("fits") == 34 && TextWidth(std::string(40, 'i')) == 160);

    // Not loaded: the medium font stands in, and the button font's data stays alone.
    void** global = reinterpret_cast<void**>(0x650308);
    *global = nullptr;
    Redirect(kButtonColors, reinterpret_cast<void*>(&ButtonColors));
    DrawText(graphics, 5, 6, "Host", 0x80112233, TextSize::ButtonOver);
    CHECK(g_drawn == "Host" && g_textY == 20 && g_buttonStyle == -1);
    *global = &button;
    DrawText(graphics, 5, 6, "Join", 0x80112233, TextSize::ButtonOver);
    CHECK(g_drawn == "Join" && g_textY == 25 && g_buttonStyle == 4);
    DrawText(graphics, 5, 6, "On", 0x80112233, TextSize::ToggleOn);
    CHECK(g_buttonStyle == 0x10);
    g_buttonStyle = -1;
    DrawText(graphics, 5, 6, "x", 0x80112233);
    CHECK(g_buttonStyle == -1);
    *global = nullptr;
}

struct ArtCall { char how; void* image; GRect from, to; int colorize, r, a; };
std::vector<ArtCall> g_art;
void LogArt(char how, void* g, void* image, const GRect& from, const GRect& to) {
    g_art.push_back({how, image, from, to, At<uint8_t>(g, 0x48), At<int>(g, 0x30), At<int>(g, 0x3C)});
}
void __fastcall ImagePart(void* g, void*, void* image, int x, int y, const GRect* from) {
    LogArt('p', g, image, *from, {x, y, 0, 0});
}
void __fastcall ImageScaled(void* g, void*, void* image, const GRect* to, const GRect* from) {
    LogArt('s', g, image, *from, *to);
}
void __fastcall ImageBox(void* g, void*, const GRect* from, const GRect* to, void* image) {
    LogArt('b', g, image, *from, *to);
}
void TestArt() {
    Redirect(kDrawImagePart, reinterpret_cast<void*>(&ImagePart));
    Redirect(kDrawImageScaled, reinterpret_cast<void*>(&ImageScaled));
    Redirect(kDrawImageBox, reinterpret_cast<void*>(&ImageBox));
    alignas(8) uint8_t g[0x80] = {};
    const auto image = [](int w, int h) {
        std::vector<uint8_t> i(0x40);
        At<int>(i.data(), 0x24) = w; At<int>(i.data(), 0x28) = h;
        return i;
    };
    const auto same = [](const GRect& a, const GRect& b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; };
    std::vector<uint8_t> dialog = image(246, 249), button = image(171, 102), peg = image(20, 160), blind = image(20, 160);

    // Nothing loaded: no picture, no call.
    for (const Picture& p : kPictures) *reinterpret_cast<void**>(p.global) = nullptr;
    *reinterpret_cast<void**>(kColorBlindPegs) = nullptr;
    for (int i = 0; i <= static_cast<int>(Art::Ball); ++i) CHECK(!DrawArt(g, static_cast<Art>(i), 0, 0, 0, 200, 200));
    CHECK(g_art.empty());

    *reinterpret_cast<void**>(0x650108) = dialog.data();
    CHECK(DrawArt(g, Art::Dialog, 0, 10, 20, 460, 344));
    CHECK(g_art.size() == 1 && g_art[0].how == 'b' && g_art[0].image == dialog.data() && g_art[0].colorize == 0);
    CHECK(same(g_art[0].from, {0, 0, 246, 249}) && same(g_art[0].to, {10, 20, 460, 344}));
    CHECK(!DrawArt(g, Art::Dialog, 0, 10, 20, 163, 344) && !DrawArt(g, Art::Dialog, 0, 10, 20, 460, 165));
    CHECK(!DrawArt(g, Art::Dialog, 1, 10, 20, 460, 344) && !DrawArt(nullptr, Art::Dialog, 0, 10, 20, 460, 344));
    At<int>(dialog.data(), 0x24) = 300;                 // another picture than the one we know
    CHECK(!DrawArt(g, Art::Dialog, 0, 10, 20, 460, 344) && g_art.size() == 1);

    *reinterpret_cast<void**>(0x64FF88) = button.data();
    CHECK(DrawArt(g, Art::Button, 2, 0, 0, 114, 34, 0x5AFFFFFF));
    CHECK(same(g_art.back().from, {0, 68, 171, 34}) && g_art.back().colorize == 1 && g_art.back().r == 255 && g_art.back().a == 0x5A);
    CHECK(At<uint8_t>(g, 0x48) == 0);                   // coloring is off again
    CHECK(!DrawArt(g, Art::Button, 3, 0, 0, 114, 34) && !DrawArt(g, Art::Button, -1, 0, 0, 114, 34));
    CHECK(!DrawArt(g, Art::Button, 0, 0, 0, 113, 34) && !DrawArt(g, Art::Button, 0, 0, 0, 114, 40));

    *reinterpret_cast<void**>(0x650550) = peg.data();
    *reinterpret_cast<void**>(kColorBlindPegs) = blind.data();
    const uint8_t setting = *reinterpret_cast<uint8_t*>(kColorBlind);
    *reinterpret_cast<uint8_t*>(kColorBlind) = 0;
    CHECK(DrawArt(g, Art::Peg, 1, 5, 6, 20, 20) && g_art.back().how == 'p' && g_art.back().image == peg.data());
    CHECK(same(g_art.back().from, {0, 20, 20, 20}) && g_art.back().to.x == 5 && g_art.back().to.y == 6);
    *reinterpret_cast<uint8_t*>(kColorBlind) = 1;
    CHECK(DrawArt(g, Art::Peg, 3, 5, 6, 14, 14) && g_art.back().how == 's' && g_art.back().image == blind.data());
    CHECK(same(g_art.back().to, {5, 6, 14, 14}) && same(g_art.back().from, {0, 60, 20, 20}));
    *reinterpret_cast<uint8_t*>(kColorBlind) = setting;
    for (const Picture& p : kPictures) *reinterpret_cast<void**>(p.global) = nullptr;
}

int g_sample = -1;
void __fastcall PlaySample(void* app, void*, int id) { CHECK(app == App()); g_sample = id; }
void TestMouseAndSound() {
    World w(10, false);
    Load(w, 3);
    uint8_t widgets[0x100] = {};
    At<void*>(w.A(), 0x320) = widgets;
    int x = 0, y = 0;
    CHECK(!MouseToScreen(5, 5, x, y));                  // not set up yet
    At<GRect>(widgets, 0xBC) = {0, 0, 800, 600};
    At<GRect>(widgets, 0xCC) = {0, 0, 800, 600};        // plain window
    CHECK(MouseToScreen(123, 456, x, y) && x == 123 && y == 456);
    At<GRect>(widgets, 0xCC) = {240, 0, 1440, 1080};    // borderless 1080p
    CHECK(MouseToScreen(240, 0, x, y) && x == 0 && y == 0);
    CHECK(MouseToScreen(960, 540, x, y) && x == 400 && y == 300);
    CHECK(MouseToScreen(100, 540, x, y) && x < 0);      // on a side bar
    At<void*>(w.A(), 0x320) = nullptr;
    CHECK(!MouseToScreen(5, 5, x, y));

    Redirect(kPlaySample, reinterpret_cast<void*>(&PlaySample));
    int& id = *reinterpret_cast<int*>(kClickSound);
    id = 0; PlayClick(); CHECK(g_sample == -1);         // sounds not loaded
    id = 21; PlayClick(); CHECK(g_sample == 21);

    CHECK(!FeverShowing());
    At<uint8_t>(w.L(), 0xF6) = 1;
    CHECK(FeverShowing());
    At<int>(w.L(), 4) = LevelDone;
    CHECK(!FeverShowing());
    TakeLog();
}

// The main menu's Duel button. The game's own drawing and click routines are stubs, so
// that the test sees exactly what reaches them.
int g_duelDraws = 0, g_clickedId = -1;
void* g_clickedOn = nullptr;
void __fastcall OwnDraw(void*, void*, void* g) { ++g_duelDraws; At<int>(g, 0x30) = 7; }
void __fastcall OwnDepress(void* listener, void*, int id) { g_clickedOn = listener; g_clickedId = id; }
struct Letter { std::string text; int x, y, r, g, b, a, clipTop, clipBottom; float scaleY, originY; };
std::vector<Letter> g_letters;
void __fastcall LetterDraw(void*, void*, void* g, int x, int y, const GString* s, const int* c, void*) {
    const GRect clip = At<GRect>(g, 0x20);
    g_letters.push_back({std::string(s->capacity >= 16 ? s->outside : s->inside, s->size), x, y, c[0], c[1], c[2], c[3], clip.y, clip.y + clip.h, At<float>(g, 0x14), At<float>(g, 0x1C)});
}

std::string g_installError;
void TestMenuButtonInstall(const std::vector<uint8_t>& good) {
    auto* image = reinterpret_cast<uint8_t*>(kImageBase);
    std::string error;
    // Any byte that differs: nothing is hooked, Duel stays Peggle's.
    for (const Signature& s : kMenuSignatures) {
        uint8_t& byte = image[s.address - kImageBase + 9];
        byte ^= 1; error.clear();
        CHECK(!InstallMenuButton(error) && !error.empty());
        byte ^= 1;
        CHECK(memcmp(image, good.data(), good.size()) == 0);
    }
    CHECK(InstallMenuButton(error));
    for (const Hook& h : g_menuHooks) CHECK(image[h.target - kImageBase] == 0xE9 && *h.original && h.enabled);
    UninstallMenuButton();
    CHECK(memcmp(image, good.data(), good.size()) == 0);
}

void TestMenuButton() {
    std::string error;
    CHECK(InstallMenuButton(error));
    // Stand-ins for what the trampolines would run.
    const auto realDraw = std::exchange(oDrawButton, &OwnDraw);
    const auto realDepress = std::exchange(oMenuDepress, &OwnDepress);
    Redirect(kDrawImageScaled, reinterpret_cast<void*>(&ImageScaled));

    alignas(8) uint8_t app[0x900] = {}, menu[0x140] = {}, duel[0x160] = {}, other[0x160] = {}, g[0x80] = {};
    std::vector<uint8_t> picture(0x40), another(0x40), panel(0x40);
    At<int>(panel.data(), 0x24) = 264; At<int>(panel.data(), 0x28) = 600;
    At<int>(picture.data(), 0x24) = 199; At<int>(picture.data(), 0x28) = 230;
    At<int>(another.data(), 0x24) = 199; At<int>(another.data(), 0x28) = 230;
    void* vtable[16] = {};
    vtable[0x28 / 4] = reinterpret_cast<void*>(&LetterDraw);
    struct { void* vt; int ascent; } font = {vtable, 35};
    void* const before = App();
    void* const oldPicture = *reinterpret_cast<void**>(kDuelPicture);
    void* const oldFont = *reinterpret_cast<void**>(kDuelFont);
    void* const oldPanel = *reinterpret_cast<void**>(kMenuPanel);
    *reinterpret_cast<void**>(kMenuPanel) = panel.data();
    *reinterpret_cast<void**>(kAppPtr) = app;
    *reinterpret_cast<void**>(kDuelPicture) = picture.data();
    *reinterpret_cast<void**>(kDuelFont) = &font;
    At<void*>(app, 0x7CC) = menu;
    At<uint32_t>(menu, 0) = kMainMenuVtable;
    At<int>(menu, 0x38) = 800; At<int>(menu, 0x3C) = 600;
    At<void*>(menu, 0x9C) = duel;
    for (uint8_t* b : {duel, other}) {  // as read from the running game
        At<void*>(b, 0x14) = menu;
        At<GRect>(b, 0x30) = {577, 314, 199, 115};
        At<GRect>(b, 0xC0) = {0, 0, 1, 0};
        At<GRect>(b, 0xD0) = At<GRect>(b, 0xE0) = {0, 0, 199, 115};
        At<uint8_t>(b, 0x148) = At<uint8_t>(b, 0x159) = 1;
    }
    At<void*>(duel, 0x120) = picture.data(); At<void*>(other, 0x120) = another.data();
    void* const listener = menu + 0x88;

    // Through the hooked addresses, as the game calls them.
    const auto press = [&](void* on, int id) {
        g_clickedId = -1; g_clickedOn = nullptr;
        Call(kMenuDepress, on, id);
        return g_clickedId == id && g_clickedOn == on;      // did it reach Peggle?
    };
    At<float>(g, 0xC) = 314;
    At<float>(g, 0x10) = At<float>(g, 0x14) = 1;
    At<float>(g, 0x1C) = 100;
    At<GRect>(g, 0x20) = {10, 20, 700, 500};
    At<int>(g, 0x30) = 1; At<int>(g, 0x3C) = 4;
    std::vector<uint8_t> asFound;
    const auto draw = [&](void* button) {
        g_art.clear(); g_letters.clear(); g_duelDraws = 0;
        asFound.assign(g, g + sizeof g);
        Call(kDrawButton, button, static_cast<void*>(g));
    };

    // The word was never changed: Duel is Peggle's, and so is our menu entry.
    CHECK(press(listener, 2) && !TakeMenuClick() && !CanOpenDuel());

    // Other buttons, and this one while something is missing, draw as always.
    draw(other); CHECK(g_duelDraws == 1 && g_art.empty() && g_letters.empty() && !g_duelRenamed);
    *reinterpret_cast<void**>(kDuelFont) = nullptr;
    draw(duel); CHECK(g_duelDraws == 1 && g_art.empty() && !g_duelRenamed);
    *reinterpret_cast<void**>(kDuelFont) = &font;
    At<int>(picture.data(), 0x28) = 115;
    draw(duel); CHECK(g_duelDraws == 1 && g_art.empty() && !g_duelRenamed);
    At<int>(picture.data(), 0x28) = 230;
    for (uint32_t flag : {0x101, 0x56}) {
        At<uint8_t>(duel, flag) = 1; draw(duel); At<uint8_t>(duel, flag) = 0;
        CHECK(g_duelDraws == 1 && g_art.empty() && g_letters.empty());
    }
    // Not this menu's button, no panel, or a normal look of its own: also Peggle's.
    const auto left = [&](uint8_t* base, uint32_t offset, int value) {
        const int old = At<int>(base, offset);
        At<int>(base, offset) = value; draw(duel); At<int>(base, offset) = old;
        return g_duelDraws == 1 && g_art.empty() && g_letters.empty() && !g_duelRenamed;
    };
    CHECK(left(menu, 0x9C, 0) && left(menu, 0, 0x5FA000) && left(duel, 0x14, 0) && left(duel, 0xCC, 115));
    CHECK(left(panel.data(), 0x24, 200) && left(duel, 0x30, 700) && left(duel, 0x30, 500) && left(duel, 0x34, 500));
    *reinterpret_cast<void**>(kMenuPanel) = nullptr;
    draw(duel); CHECK(g_duelDraws == 1 && g_art.empty() && !g_duelRenamed);
    *reinterpret_cast<void**>(kMenuPanel) = panel.data();
    CHECK(press(listener, 2) && !TakeMenuClick());

    // An overlay before the first visible frame cannot enable multiplayer.
    // OwnDraw changes the pen, so check restoration even when no label was drawn.
    const auto wasCovered = widescreen::g_menuCovered;
    widescreen::g_menuCovered = [] { return true; };
    draw(duel);
    CHECK(g_duelDraws == 1 && g_art.empty() && g_letters.empty() && !g_duelRenamed);
    CHECK(!memcmp(g, asFound.data(), sizeof g) && !CanOpenDuel());
    CHECK(press(listener, 2) && !TakeMenuClick());
    widescreen::g_menuCovered = [] { return false; };

    // The normal look: the game draws nothing but the panel, whose word is covered and written.
    const auto word = [&] {
        std::string s;
        for (size_t i = g_letters.size() - 11; i < g_letters.size(); ++i) s += g_letters[i].text;
        return s;
    };
    const auto rows = [&](const std::vector<uint8_t>& from, int y) {
        return std::all_of(g_art.begin(), g_art.end(), [&](const ArtCall& c) { return c.image == from.data() && c.from.y == y; });
    };
    draw(duel);
    CHECK(g_duelDraws == 1 && g_duelRenamed && word() == "MULTIPLAYeR");
    CHECK(g_art.size() == 46 && rows(panel, 314 + 32) && g_art[0].a == 255);
    CHECK(g_art[0].from.x == 41 + 58 && g_art[1].from.x == 41 + 152);  // the glass beside the word
    CHECK(memcmp(g, asFound.data(), sizeof g) == 0);               // clip, color, font, modes as found
    int right = 0;
    for (const ArtCall& c : g_art) {
        CHECK(c.to.x >= 60 && c.to.x + c.to.w <= 152 && c.to.y == 32 && c.to.h == 54);
        right = std::max(right, c.to.x + c.to.w);
    }
    CHECK(right == 152);
    for (const Letter& l : g_letters) {
        CHECK(l.x >= 14 && l.x <= 165 && l.y >= 68 && l.y <= 82);
        CHECK(std::abs(l.scaleY * 19 - 29) < 0.001f && l.originY == 314 + l.y - 31);
    }
    CHECK(g_letters[11 * (24 + 8)].clipTop == 314 + 44 && g_letters.back().clipBottom == 314 + 73);
    const Letter& last = g_letters.back();                          // clipped into the button's own clip
    CHECK(last.clipTop >= 20 && last.clipBottom <= 520 && last.clipBottom > last.clipTop);
    const size_t calls = g_letters.size();
    CHECK(calls == 11u * (24 + 8 + 19));

    // Covering an already visible label keeps its click state. The first
    // frame after leaving, even during a hover fade, must draw it again.
    widescreen::g_menuCovered = [] { return true; };
    draw(duel);
    CHECK(g_duelDraws == 1 && g_art.empty() && g_letters.empty() && g_duelRenamed);
    CHECK(!memcmp(g, asFound.data(), sizeof g) && CanOpenDuel());
    widescreen::g_menuCovered = wasCovered;

    // Lighting up: the panel, then the button's picture as strong as the game draws it. Then hover, then pressed.
    At<double>(duel, 0x108) = 0.5; draw(duel);
    CHECK(g_art.size() == 92 && g_art[0].image == panel.data() && g_art[0].from.y == 346 && g_art[0].a == 255);
    CHECK(g_art[46].image == picture.data() && g_art[46].from.x == 58 && g_art[46].from.y == 32);
    for (size_t i = 46; i < 92; i += 2) {                           // together exactly as strong as the button
        const double both = 1 - (1 - g_art[i].a / 255.0) * (1 - g_art[i + 1].a / 255.0);
        CHECK(std::abs(both - 127 / 255.0) < 0.01);
    }
    CHECK(word() == "MULTIPLAYeR" && g_letters.back().a == 255 && g_letters.size() == calls);
    At<double>(duel, 0x108) = 1; draw(duel); CHECK(g_art.size() == 46 && rows(picture, 32));
    At<double>(duel, 0x108) = 0; At<uint8_t>(duel, 0x59) = 1; draw(duel); CHECK(g_art.size() == 46 && rows(picture, 32));
    At<uint8_t>(duel, 0x58) = 1; draw(duel); CHECK(g_art.size() == 46 && rows(picture, 32));
    At<int>(duel, 0xE4) = 115; draw(duel); CHECK(g_art.size() == 46 && rows(picture, 147));   // the bright half
    At<int>(duel, 0xE4) = 0;
    At<int>(g, 0x44) = 1; draw(duel);                              // the pass that adds light
    CHECK(g_art.size() == 46 + 46 && word() == "MULTIPLAYeR" && At<int>(g, 0x44) == 1);
    At<int>(g, 0x44) = 0; At<uint8_t>(duel, 0x58) = At<uint8_t>(duel, 0x59) = 0;

    // Only that click is ours. Every other id goes through, as does id 2 from another screen.
    CHECK(!press(listener, 2) && g_clickedId == -1 && TakeMenuClick() && !TakeMenuClick());
    for (int id = -1; id <= 12; ++id) if (id != 2) CHECK(press(listener, id) && !TakeMenuClick());
    CHECK(press(other, 2) && !TakeMenuClick());

    // Anything else on screen, or another kind of menu: Peggle's.
    const auto passes = [&](uint8_t* base, uint32_t offset, int value) {
        const int old = At<int>(base, offset);
        At<int>(base, offset) = value;
        const bool theirs = press(listener, 2) && !TakeMenuClick() && !CanOpenDuel();
        At<int>(base, offset) = old;
        return theirs && !press(listener, 2) && TakeMenuClick();
    };
    for (uint32_t screen : {0x7B8, 0x7BC, 0x7C0, 0x7C4, 0x7C8, 0x7D0, 0x7D4, 0x7D8}) CHECK(passes(app, screen, 1)); // 7B8: a level
    CHECK(passes(app, 0x32C, 1) && passes(menu, 0, 0x5FA000) && passes(app, 0x7CC, 0));

    // Peggle's own Duel, from our menu: the original routine, not our detour.
    CHECK(CanOpenDuel());
    const auto closed = [&](uint32_t offset, int value) {
        At<int>(menu, offset) = value;
        g_clickedId = -1; OpenDuel();
        const bool no = !CanOpenDuel() && g_clickedId == -1;
        At<int>(menu, offset) = 0;
        return no && CanOpenDuel();
    };
    CHECK(closed(0x30, 640) && closed(0x34, -1) && closed(0xC4, 10) && closed(0xEC, 5)); // sliding, certificate
    g_clickedId = -1; OpenDuel();
    CHECK(g_clickedId == 2 && g_clickedOn == listener && !TakeMenuClick());

    *reinterpret_cast<void**>(kAppPtr) = nullptr;                  // still loading
    CHECK(press(listener, 2) && !CanOpenDuel());
    *reinterpret_cast<void**>(kAppPtr) = app;
    CHECK(!press(listener, 2));                                   // a click pending when the mod stops
    UninstallMenuButton();
    UninstallMenuButton();
    CHECK(!CanOpenDuel() && !TakeMenuClick());
    for (const Hook& h : g_menuHooks) CHECK(!h.enabled);
    // Pass through even if a later hook still calls both our functions.
    g_art.clear(); g_letters.clear(); g_duelDraws = 0;
    hDrawButton(duel, nullptr, g);
    CHECK(g_duelDraws == 1 && g_art.empty() && g_letters.empty() && !g_duelRenamed);
    hMenuDepress(listener, nullptr, 2);
    CHECK(g_clickedId == 2 && g_clickedOn == listener && !TakeMenuClick());
    *reinterpret_cast<void**>(kAppPtr) = before;
    *reinterpret_cast<void**>(kDuelPicture) = oldPicture;
    *reinterpret_cast<void**>(kDuelFont) = oldFont;
    *reinterpret_cast<void**>(kMenuPanel) = oldPanel;
    oDrawButton = realDraw; oMenuDepress = realDepress;
}
// Heaps and system files often land on 0x400000 while a process starts. So start
// this program again, paused, and reserve the addresses before anything else can.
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
} // namespace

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

    TestCheckImage(good);
    TestInstall(good);
    Uninstall();
    TestMenuButtonInstall(good);
    CHECK(Install(TestEvents(), g_installError));

    // The snapshot's heap and imports belong to another process.
    Redirect(0x59C159, reinterpret_cast<void*>(&GameNew));
    Redirect(0x59BB00, reinterpret_cast<void*>(&GameDelete));
    *reinterpret_cast<void**>(0x5D20E0) = reinterpret_cast<void*>(&Inc);
    *reinterpret_cast<void**>(0x5D20DC) = reinterpret_cast<void*>(&Dec);
    Redirect(kShowBoard, reinterpret_cast<void*>(&ShowBoard));
    Redirect(kDoToMenu, reinterpret_cast<void*>(&ToMenu));
    *reinterpret_cast<void**>(kFont) = nullptr;
    for (void*& f : g_pegVtable) f = nullptr;
    g_pegVtable[0x50 / 4] = reinterpret_cast<void*>(&PegRefresh);
    g_pegVtable[0x74 / 4] = reinterpret_cast<void*>(&PegGetPos);
    UseStubs();

    TestShowPicture();
    TestPegs();
    TestTurns();
    TestOurBoard();
    TestOrdinaryGame();
    TestText();
    TestLevelNames();
    TestFonts();
    TestArt();
    TestMouseAndSound();
    TestMenuButton();
    Uninstall();
    for (const Hook& h : g_menuHooks) CHECK(!h.enabled && memcmp(reinterpret_cast<void*>(h.target), good.data() + (h.target - kImageBase), 5) == 0);
    for (const Hook& h : g_hooks) CHECK(!h.enabled && memcmp(reinterpret_cast<void*>(h.target), good.data() + (h.target - kImageBase), 5) == 0);
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
