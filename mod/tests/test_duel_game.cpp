// Offline test for duel_game.cpp and the Duel part of game.cpp. Like test_game.cpp it never
// opens the game but places a saved copy of its memory at the game's own address. The pegs,
// the cannon and the ball are made by the game's own code, and its own Save and Load work on
// them. What moves, draws or plays sounds is replaced with a stub.
//
//   test_duel_game <memory image> [--play-only]     Without an image the test is skipped.
//
// Link with /BASE:0x20000000 /DYNAMICBASE:NO /FIXED so that 0x400000 stays free.
#include "../src/duel_game.cpp"
#include "../src/game.cpp"
#include "../src/duel_solo.h"

#include <cstdio>
#include <xmmintrin.h>
#include <fstream>
#include <iterator>
#include <memory>

using namespace pvp::duel;
namespace game = pvp::game;

namespace {
int g_failed = 0, g_checks = 0;
#define CHECK(x) (++g_checks, (x) ? void() : (++g_failed, void(printf("FAILED line %d: %s\n", __LINE__, #x))))

#include "duel_board_fixture.h"

// The sound of a burning ball, as the game asks for it: a new one, is it playing, play.
int g_sounds = 0;
struct Sound { void** calls; bool playing; };
bool __fastcall SoundOn(Sound* s, void*) { return s->playing; }
bool __fastcall SoundPlay(Sound* s, void*, int, int) { return s->playing = true; }
void* __fastcall NewSound(void*, void*, int) {
    static void* calls[16];
    calls[0x24 / 4] = reinterpret_cast<void*>(&SoundOn);
    calls[0x1C / 4] = reinterpret_cast<void*>(&SoundPlay);
    ++g_sounds;
    return new Sound{calls, false};
}
int g_wrongMode = 0;                    // the next loads end in another mode
std::string g_log;

void __fastcall Nop0(void*, void*) {}
int g_scoresShown = 0;
std::string g_tube;                     // what was put into the ball column
void __fastcall FillsTube(void*, void*, int n) { g_tube += "=" + std::to_string(n); }
void __fastcall DropsIntoTube(void*, void*, int n) { g_tube += "+" + std::to_string(n); }
void __fastcall ShowsScores(void*, void*) { ++g_scoresShown; }
void __fastcall Nop1(void*, void*, int) {}
void __fastcall Nop2(void*, void*, int, int) {}
void __cdecl GameDelete(void*) {}
int __cdecl TuneInt(int, const char*, int v) { return v; }
float __cdecl TuneFloat(int, const char*, float v) { return v; }
LONG WINAPI Inc(LONG volatile* p) { return InterlockedIncrement(p); }
LONG WINAPI Dec(LONG volatile* p) { return InterlockedDecrement(p); }
void __fastcall AfterLoad(void* b, void*) { if (g_wrongMode-- > 0) Mem<int>(b, 0xB4) = 2; }

// ---- stubs for the originals behind the hooks
int g_seen[3], g_starter = -1;
void __fastcall SCharacters(void* b, void*, int) {
    for (int i = 0; i < 2; ++i) {
        g_seen[i] = Mem<int>(g_player, 0x40 + 4 * i);
        Mem<int>(Mem<void*>(b, 0x154), 0x184 + 4 * i) = g_seen[i];
        Global<int>(0x649004 + 4 * i) = g_seen[i];
    }
    g_seen[2] = Mem<uint8_t>(g_player, 0x4C);
}
void __fastcall SReset(void* b, void*) {
    Mem<int>(b, 0xB4) = Mem<int>(g_app, 0x760);
    Mem<uint8_t>(b, 0x120) = 1;
    Mem<uint8_t>(b, 0x11F) = 0;
}
void __fastcall SInitLevel(void* l, void*, int, int, int) {
    g_starter = 1 - Global<int>(0x649C30);
    CHECK(Global<int>(0x650A3C) == 1);
    Mem<int>(l, 4) = 8;
    Mem<uint8_t>(l, 0x124) = Mem<int>(Mem<void*>(l, 0x104), 0xB4) == 3;
    Mem<int>(l, 0x128) = g_starter;
    Mem<int>(l, 0x17C) = Mem<int>(l, 0x180) = 6;
    Mem<int>(l, 0x174) = Mem<int>(l, 0x178) = 0;
    Mem<int>(l, 0x24) = 1;
    Mem<int>(l, 0x12C) = 100;
    Run(game::kPickPurple, l);
    Run(game::kPickGreen, l);
}
void __fastcall STurn(void* l, void*) { Mem<int>(l, 4) = PreShot; }
int g_orange = -1;                      // what the end of a shot heard: was there an orange peg?
void __fastcall SEndShot(void* l, void*) { g_orange = Mem<uint8_t>(l, 0x18); }
void __fastcall SOver(void* l, void*) { Mem<int>(l, 4) = 5; }
int __fastcall SShot(void* l, void*, int) { Mem<int>(l, 4) = Moving; g_log += 'b'; return 0; }
void __fastcall SFiring(void* l, void*) {           // the mouse has moved, and the countdown is over
    if (Mem<uint8_t>(l, 0x1F)) Mem<float>(l, 0xE0) = 4;
    if (Mem<int>(l, 4) == PreShot && Mem<uint8_t>(l, 0xEC)) {
        Mem<uint8_t>(l, 0xEC) = 0;
        Run<int>(game::kBeginShot, l, 0);
    }
}
std::vector<uint32_t> g_random;
int g_steps = 1;                        // in one frame
uint16_t g_word = 0;
unsigned g_sse = 0;                     // the SSE control word that the game's own code ran with
uint8_t g_seenMinimized = 9;
uint16_t ControlWord() {
    uint16_t w;
    __asm { fnstcw w }
    return w;
}
void __fastcall SStep(void* b, void*) { ++Mem<int>(b, 0x1C4); }
void __fastcall SUpdate(void* b, void*) {
    g_word = ControlWord();
    g_sse = _mm_getcsr() & 0xFFC0;
    const int extra = std::exchange(Mem<int>(b, 0x1D0), 0);
    const int n = Mem<uint8_t>(Mem<void*>(b, 0x16C), 0x59) ? 1 : g_steps;
    for (int i = 0; i < n + extra; ++i) {
        Run(kBeginStep, b);
        Run(game::kUpdateFiring, Mem<void*>(b, 0x154));
        if (Mem<int>(Mem<void*>(b, 0x154), 4) == Moving) g_random.push_back(reinterpret_cast<uint32_t(__cdecl*)()>(0x4FCE50)());
    }
}
void __fastcall SFrame(void* app, void*) {
    g_seenMinimized = Mem<uint8_t>(app, 0x4CF);
    if (B()) Run(kUpdateBoard, B());
}
bool __fastcall SMouseDown(void* l, void*, int, int, int button, int, int always) {
    g_log += always & 0xFF ? 'P' : 'p';
    CHECK(button == 1);
    ++Mem<int>(g_player, 0x54);
    Mem<uint8_t>(g_player, 0xEC) = 1;
    if (Mem<int>(l, 4) == PreShot && !Mem<int>(l, 0x138)) Mem<uint8_t>(l, 0xED) = 1;
    return true;
}
bool __fastcall SMouseUp(void*, void*, int, int, int, int always) { g_log += always & 0xFF ? 'R' : 'r'; return true; }
void __fastcall SPause(void*, void*, int) { g_log += 'z'; }
void __fastcall SResult(void*, void*) { g_log += 'w'; }
void __fastcall SReplay(void*, void*, int) { g_log += 'y'; }
void __fastcall SShutdown(void*, void*) { g_log += 'q'; }
void __fastcall SAims(void*, void*, int, int, int, int) { g_log += 'c'; }
void __fastcall SFlips(void*, void*) { g_log += 'f'; }
uint32_t Random() { return reinterpret_cast<uint32_t(__cdecl*)()>(0x4FCE50)(); }
std::vector<uint32_t> g_respawn;        // what a spooky ball draws when it comes back
void __fastcall SSpooky(void*, void*, void* ball) { CHECK(ball == g_none); for (int i = 0; i < 9; ++i) g_respawn.push_back(Random()); }
void __fastcall SButton(void*, void*, int id) { g_log += static_cast<char>('0' + id); }
void __fastcall SChar(void*, void*, int) { g_log += 'k'; }

void __fastcall ShowBoard(void* app, void*, int, int) {
    Mem<void*>(app, 0x7B8) = NewBoard();
    Run(game::kBoardReset, B());
    Run(game::kChooseCharacters, B(), 0);
}
void __fastcall ToMenu(void* app, void*) { Mem<void*>(app, 0x7B8) = nullptr; }

void UseStubs() {
    game::oChooseCharacters = SCharacters; game::oBoardReset = SReset; game::oInitLevel = SInitLevel;
    game::oBeginTurn2 = STurn; game::oEndShot = SEndShot; game::oDoLevelDone = SOver; game::oBeginShot = SShot; game::oUpdateFiring = SFiring;
    game::oUpdateFrames = SFrame; game::oBoardButton = SButton; game::oBoardChar = SChar;
    oUpdateBoard = SUpdate; oBeginStep = SStep; oMouseDown = SMouseDown; oMouseUp = SMouseUp; oPause = SPause;
    oShowResult = SResult; oOpenReplay = SReplay; oShutdown = SShutdown; oComputerAims = SAims; oComputerFlips = SFlips; oSpookyBack = SSpooky;
}

// ------------------------------------------------------------- what the driver reports
std::vector<std::string> g_loaded;
std::vector<Shot> g_fired;
std::vector<Input> g_inputs;
std::vector<Result> g_results;
std::vector<uint32_t> g_ticks;
std::vector<float> g_aims;
std::vector<std::string> g_notes;
int g_aborted = 0, g_closing = 0;
uint32_t g_turnNumber = 1;              // View::turn
void Forget() {
    g_loaded.clear(); g_fired.clear(); g_inputs.clear(); g_results.clear(); g_ticks.clear(); g_aims.clear();
    g_notes.clear();
    g_aborted = 0;
    g_random.clear();
    g_log.clear();
}
std::unique_ptr<IGame> g_game;

void Frame() { Run(game::kUpdateFrames, g_app); }
void Click() { Run<bool>(kMouseDown, L(), 400, 300, 1, 0, 0); }
void Begin() {                          // what the game does until the first turn
    Run(game::kInitLevel, L(), 1, 0, 0);
    Run(game::kBeginTurn2, L());
}
Rules g_setRules = NormalRules();       // of the next levels
Setup MySetup(int first = 1) {
    Setup s;
    s.rules = g_setRules;
    s.level.stage = 2; s.level.level = 1; s.level.seed = 1234;
    s.character = {0, 3};
    s.first = static_cast<uint8_t>(first);
    return s;
}
void Open(int first = 1) {
    CHECK(g_game->Start(MySetup(first), {"Ann", "Bob"}));
    Begin();
    g_game->LockInput(false);
    Frame();
    CHECK(g_loaded.size() == 1 && g_loaded[0].empty() && g_game->CanShoot());
    Forget();
}
// A turn ends: the other one is next, with other scores.
void EndShot(int points) {
    void* l = L();
    const int p = Mem<int>(l, 0x128);
    Mem<int>(l, 0x174 + 4 * p) += points;
    Mem<int>(l, 0x17C + 4 * p) -= 1;
    Mem<int>(l, 0x128) = 1 - p;
    Run(game::kPickPurple, l);
    Run(game::kBeginTurn2, l);
}
// The same with the game's own end of a turn (46E880). `caught`: a ball fell into the bucket.
void FinishTurn(bool caught, int points = 0, int change = 1) {
    void* l = L();
    const int p = Mem<int>(l, 0x128);
    Mem<int>(l, 0x174 + 4 * p) += points;
    Mem<int>(l, 0x17C + 4 * p) -= 1;
    Mem<uint8_t>(l, 0x19) = caught;
    Run(game::kFinishTurn, l, change);
}
State Saved() {
    State s;
    CHECK(g_game->Save(s));
    return s;
}

// ------------------------------------------------------------- tests
void TestInstall(const std::vector<uint8_t>& good) {
    std::string error;
    auto* code = reinterpret_cast<uint8_t*>(kPause);
    code[7] ^= 1;
    CHECK(!CreateGame(error) && error.find("4025C0") != std::string::npos);
    code[7] ^= 1;
    CHECK(memcmp(reinterpret_cast<void*>(0x401000), good.data() + 0x1000, 0x1000) == 0);
    g_game = CreateGame(error);
    CHECK(g_game);
    for (const Hook& h : kHooks) CHECK(*reinterpret_cast<uint8_t*>(h.target) == 0xE9);
    RemoveHooks();
    for (const Hook& h : kHooks)
        CHECK(memcmp(reinterpret_cast<void*>(h.target), good.data() + (h.target - 0x400000), 16) == 0);
    g_game = CreateGame(error);
    CHECK(g_game && !DuelOnScreen() && !g_game->CanShoot());
    std::set<uint32_t> targets;                     // one hook for each address
    for (const Hook& h : kHooks) CHECK(targets.insert(h.target).second);
    for (const game::Hook& h : game::g_hooks) CHECK(targets.insert(h.target).second);
}

void TestStart() {
    Mem<int>(g_player, 0x28) = 0;                   // nothing unlocked
    Mem<int>(g_player, 0x40) = 7;
    Mem<int>(g_player, 0x44) = 10;
    Mem<uint8_t>(g_player, 0x4C) = 1;               // the last Duel was against the computer
    Global<int>(0x649C30) = 5;
    Global<int>(0x650A3C) = 6;
    Global<int>(0x649004) = 8;
    const std::vector<uint8_t> before(g_player, g_player + sizeof g_player);

    Setup hu = MySetup();
    for (hu.character[1] = 0; hu.character[1] < kCharacters; ++hu.character[1]) {
        if (Playable(hu.character[1])) continue;
        g_loaded.clear();
        CHECK(g_game->Start(hu, {"Ann", "Bob"}) && g_loaded.size() == 1 && !g_loaded[0].empty() && !B());
    }
    Forget();
    Mem<void*>(g_app, 0x7CC) = nullptr;
    CHECK(!g_game->Start(MySetup(), {"Ann", "Bob"}) && !DuelOnScreen());    // still loading
    Mem<void*>(g_app, 0x7CC) = g_none;

    for (int first = 0; first < 2; ++first) {
        CHECK(g_game->Start(MySetup(first), {"Ann", "^1Bob"}) && DuelOnScreen());
        CHECK(g_seen[0] == 0 && g_seen[1] == 3 && g_seen[2] == 0);
        CHECK(Run<int>(game::kProgress, g_app) == game::kLastLevelProgress);    // locks do not matter
        Frame();
        CHECK(g_loaded.empty() && !g_game->CanShoot());
        Begin();
        CHECK(g_starter == first && Mem<uint8_t>(L(), 0x21) == 1);
        CHECK(Mem<uint8_t>(B(), 0x120) == 0 && Mem<uint8_t>(B(), 0x11F) == 1);
        Frame();
        CHECK(g_loaded.size() == 1 && g_loaded[0].empty() && g_game->CanShoot());
        CHECK(Global<int>(0x649C30) == 5 && Global<int>(0x650A3C) == 6 && Global<int>(0x649004) == 8);
        CHECK(std::equal(before.begin(), before.end(), g_player));
        State s = Saved();
        board::Info info;
        std::string why;
        CHECK(board::Reader(s.bytes.data(), s.bytes.size()).Read(info, why) && info.hash == s.hash);
        CHECK(info.names[0] == "Ann" && info.names[1] == "?1Bob" && info.level == "test" && info.player == first);
        CHECK(info.pegs.size() == 10);
        int green = 0, purple = 0;
        game::ForEachPeg(L(), [&](uint16_t, void*, void* peg) {
            green += Mem<int>(peg, 0x10) == 4;
            purple += Mem<int>(peg, 0x10) == 3;
        });
        CHECK(green == 1 && purple == 1);
        Forget();
    }
    Run(game::kBoardReset, B());                    // Restart in the game's own menu
    CHECK(Mem<uint8_t>(B(), 0x120) == 0);
    Begin();
    Frame();
    CHECK(g_loaded.size() == 1 && g_aborted == 0);
    g_game->Leave();
    CHECK(!DuelOnScreen() && !g_game->CanShoot());
    Frame();
    CHECK(g_aborted == 0);
    CHECK(std::equal(before.begin(), before.end(), g_player));
    Forget();
}

// A click while the ball still rolls into the cannon: Peggle drops it, the mod keeps it.
void TestEarlyClick() {
    CHECK(memcmp(reinterpret_cast<void*>(0x4729AF), "\x39\x9E\x38\x01\x00\x00\x0F\x85", 8) == 0);     // where it does
    Open();
    int& rolling = Mem<int>(L(), 0x138);
    rolling = 1;
    Mem<float>(L(), 0xE0) = 4.5f;
    Click();
    Mem<float>(L(), 0xE0) = 5;                      // the mouse goes on, and clicks again
    Click();
    for (int i = 0; i < 40; ++i) Frame();
    CHECK(g_fired.empty() && g_game->CanShoot());
    rolling = 0;
    Frame();
    CHECK(g_fired.size() == 1 && g_fired[0].angle == 4.5f && !g_game->CanShoot());
    for (int i = 0; i < 5; ++i) Frame();
    EndShot(100);
    g_game->LockInput(false);
    rolling = 0;
    for (int i = 0; i < 5; ++i) Frame();
    CHECK(g_fired.size() == 1);                     // the second one is not for later

    // Forgotten if the turn is taken away, and never kept while it is not ours.
    rolling = 1;
    Click();
    g_game->LockInput(true);
    Click();
    g_game->LockInput(false);
    rolling = 0;
    for (int i = 0; i < 5; ++i) Frame();
    CHECK(g_fired.size() == 1 && g_game->CanShoot());
    Click();                                        // the ball is in: as always
    Frame();
    CHECK(g_fired.size() == 2);
    EndShot(100);
    g_game->Leave();
    Forget();

    // Another go by the bucket: its ball rolls in too, and the player may be as quick as before.
    Open(0);
    Mem<float>(L(), 0xE0) = 4.5f;
    Click();
    Frame();
    for (int i = 0; i < 5; ++i) Frame();
    Click();                                        // during the shot: for nothing
    FinishTurn(true);
    CHECK(g_fired.size() == 1 && g_results.size() == 1 && g_results[0].again && Mem<int>(L(), 0x128) == 0);
    int& again = Mem<int>(L(), 0x138);
    again = 1;
    g_game->LockInput(true);                        // until the friend's board is still too
    Click();                                        // the cannon does not follow the mouse yet: for nothing
    Frame();
    g_game->LockInput(false);
    ++g_turnNumber;
    Mem<float>(L(), 0xE0) = 4.25f;
    Click();
    Mem<float>(L(), 0xE0) = 5;
    for (int i = 0; i < 40; ++i) Frame();
    CHECK(g_fired.size() == 1);
    again = 0;
    Frame();
    CHECK(g_fired.size() == 2 && g_fired[1].angle == 4.25f && Mem<int>(L(), 0x17C) == 6);
    for (int i = 0; i < 5; ++i) Frame();
    FinishTurn(false);
    CHECK(g_results.size() == 2 && !g_results[1].again && Mem<int>(L(), 0x128) == 1);
    g_turnNumber = 1;
    g_game->Leave();
    Forget();
}

void TestShots() {
    __asm { fninit }
    uint16_t control = 0x07F;                           // 24 bits, as Direct3D sets it
    __asm { fldcw control }
    Open();
    const std::vector<uint8_t> player(g_player, g_player + sizeof g_player);
    Mem<uint8_t>(L(), 0x1F) = 1;
    _mm_setcsr(0x7FC0);                             // and SSE that cuts off and takes denormals for zero, as another PC might have it
    Frame();                                        // SFiring turns the cannon to 4
    CHECK(g_aims.size() == 1 && g_aims[0] == 4);
    CHECK(g_word == 0x27F && ControlWord() == 0x07F);
    CHECK(g_sse == 0x1F80 && (_mm_getcsr() & 0xFFC0) == 0x7FC0);    // the game's sine and cosine go by this one
    _mm_setcsr(0x1F80);
    Mem<uint8_t>(L(), 0x1F) = 0;
    Mem<float>(L(), 0xE0) = 4.5f;
    const State board = Saved();
    Click();
    Frame();
    CHECK(g_fired.size() == 1 && g_fired[0].angle == 4.5f && g_fired[0].before.hash == board.hash);
    CHECK(!g_game->CanShoot() && Mem<uint8_t>(L(), 0xEC) == 1 && g_results.empty());
    const Shot shot = g_fired[0];
    Mem<uint8_t>(L(), 0x1F) = 1;                    // the mouse moves on
    g_random.clear();
    for (int i = 0; i < 35; ++i) Frame();
    CHECK(Mem<float>(L(), 0xE0) == 4.5f && g_log == "pb");
    CHECK(g_ticks.size() >= 3 && g_ticks[0] == 10 && g_ticks[1] == 20);
    const std::vector<uint32_t> mine = g_random;
    EndShot(500);
    CHECK(g_results.size() == 1 && g_results[0].score[1].points == 500 && g_results[0].score[1].balls == 5);
    CHECK(g_results[0].next == 0 && !g_results[0].over && !g_results[0].after.bytes.empty());
    const Result first = g_results[0];
    Frame();
    CHECK(g_results.size() == 1 && g_game->CanShoot());
    CHECK(std::equal(player.begin(), player.end(), g_player));
    Click();                                        // the other player's turn: not ours
    Frame();
    Frame();
    CHECK(g_fired.size() == 1 && Mem<uint8_t>(L(), 0xEC) == 0);

    // The same shot, shown on the other PC, stands where ours began and gets the same luck.
    Forget();
    g_game->LockInput(true);
    CHECK(Mem<uint8_t>(L(), 0x244) == 1 && Mem<uint8_t>(L(), 0x245) == 1);
    CHECK(g_game->Load(shot.before));
    CHECK(Mem<int>(L(), 0x128) == 1 && Mem<int>(L(), 0x178) == 0 && Saved().hash == shot.before.hash);
    CHECK(Mem<uint8_t>(L(), 0x244) == 1 && Mem<uint8_t>(L(), 0x245) == 1 && Mem<uint8_t>(B(), 0x120) == 0);
    CHECK(g_game->Load(shot.before));
    g_game->RunTo(12);
    CHECK(g_game->Fire(shot) && !g_game->Fire(shot) && !g_game->Load(shot.before));
    g_steps = 8;                                    // fast forward must not outrun the limit
    g_random.clear();
    for (int i = 0; i < 30; ++i) Frame();
    CHECK(Step(B()) == 12 && g_ticks.empty() && g_fired.empty());
    g_game->RunTo(100);
    for (int i = 0; i < 3; ++i) Frame();
    CHECK(Step(B()) == 12 + 3 * 4);                 // far behind: faster
    for (int i = 0; i < 200; ++i) Frame();
    CHECK(Step(B()) == 100);
    CHECK(g_random.size() >= mine.size() && std::equal(mine.begin(), mine.end(), g_random.begin()));
    g_game->RunTo(kNoLimit);
    Frame();
    CHECK(Step(B()) == 108);
    g_steps = 1;
    EndShot(500);
    CHECK(g_results.size() == 1 && g_results[0].after.hash == first.after.hash);
    CHECK(std::equal(player.begin(), player.end(), g_player));

    // The last shot: no board after it. If it went differently here, the board gets the shooter's score.
    Forget();
    CHECK(g_game->Fire(shot));
    Frame();
    const int own = Mem<int>(L(), 0x178) += 777;    // the planted difference
    g_game->ShowScores({Score{5, 0}, Score{5, 0}}); // not while the ball is in play
    CHECK(Mem<int>(L(), 0x178) == own);
    Run(game::kDoLevelDone, L());
    CHECK(g_results.size() == 1 && g_results[0].score[1].points == own);
    g_scoresShown = 0;
    g_game->ShowScores({Score{1200, 0}, Score{3400, 2}});
    CHECK(Mem<int>(L(), 0x174) == 1200 && Mem<int>(L(), 0x178) == 3400 && Mem<int>(B(), 0xE0) == 1200);
    CHECK(Mem<int>(L(), 0x17C) == 0 && Mem<int>(L(), 0x180) == 2 && g_scoresShown == 1 && Mem<int>(L(), 4) == 5);
    // A repair with a whole board must be possible too.
    CHECK(g_results.size() == 1 && g_results[0].over && g_results[0].winner == 1 && g_results[0].after.bytes.empty());
    CHECK(DuelOnScreen() && !g_game->CanShoot());
    CHECK(g_game->Load(first.after) && g_game->CanShoot() && Saved().hash == first.after.hash);

    // Out of range, not a number, and not our board.
    Shot bad = shot;
    for (float a : {NAN, INFINITY, 1e9f, 50.f, 4.5f + 6.2831853f, 1.57f}) { bad.angle = a; CHECK(!g_game->Fire(bad)); }
    __asm { fninit }

    // Slow motion that outlasts the shot: the result waits for its end, or gives up for good.
    for (const int wait : {7, 1000}) {
        Forget();
        CHECK(g_game->Load(shot.before) && g_game->Fire(shot));
        Frame();
        Mem<uint8_t>(B(), 0xC2) = 1;
        EndShot(500);
        CHECK(g_results.empty() && g_notes.size() == 1);
        for (int i = 0; i < wait; ++i) Frame();
        CHECK(g_results.empty() && g_aborted == (wait == 1000));
        Mem<uint8_t>(B(), 0xC2) = 0;
        Frame();
        CHECK(g_results.size() == (wait == 7 ? 1u : 0u) && g_notes.size() == 1 && g_game->CanShoot());
        if (wait == 7) CHECK(g_results[0].after.hash == first.after.hash && g_results[0].next == 0);
    }
    g_game->Leave();
    Forget();
}

// The bucket gives the ball back and another go, on both PCs alike.
void TestGoAgain() {
    Open(0);
    const auto balls = [](int p) { return Mem<int>(L(), 0x17C + 4 * p); };
    const auto shoot = [](bool caught, int points) {
        const int player = Mem<int>(L(), 0x128);
        g_game->LockInput(false);
        Click();
        Frame();
        CHECK(!g_fired.empty() && g_fired.back().before.hash);
        for (int i = 0; i < 5; ++i) Frame();
        const Shot shot = g_fired.back();
        const size_t n = g_results.size();
        FinishTurn(caught, points);
        CHECK(g_results.size() == n + 1);
        const Result mine = g_results.back();
        CHECK(mine.again == caught && !mine.over && mine.next == (caught ? player : 1 - player));
        g_game->LockInput(true);                    // and once more as the other PC shows it
        CHECK(g_game->Load(shot.before));
        g_game->RunTo(kNoLimit);
        CHECK(g_game->Fire(shot));
        for (int i = 0; i < 5; ++i) Frame();
        FinishTurn(caught, points);
        const Result theirs = g_results.back();
        CHECK(theirs.after.hash == mine.after.hash && theirs.next == mine.next && theirs.again == mine.again);
        CHECK(Mem<uint8_t>(L(), 0x19) == 0);        // for this shot only
        ++g_turnNumber;
        return mine;
    };
    g_turnNumber = 1;
    std::set<uint32_t> seeds;
    for (int i = 0; i < 12; ++i) {                  // more goes than there are balls
        shoot(true, 100);
        CHECK(Mem<int>(L(), 0x128) == 0 && balls(0) == 6 && balls(1) == 6);
        CHECK(seeds.insert(g.shotSeed).second);     // new luck each time, although no ball was used up
    }
    shoot(false, 50);
    CHECK(Mem<int>(L(), 0x128) == 1 && balls(0) == 5 && balls(1) == 6);
    shoot(true, 0);
    CHECK(Mem<int>(L(), 0x128) == 1 && balls(1) == 6);

    // The last ball of all comes back; without the bucket the game ends there.
    Mem<int>(L(), 0x17C) = 0;
    Mem<int>(L(), 0x180) = 1;
    shoot(true, 0);
    CHECK(Mem<int>(L(), 0x128) == 1 && balls(0) == 0 && balls(1) == 1 && Mem<int>(L(), 4) == PreShot);
    g_game->LockInput(false);
    Click();
    Frame();
    FinishTurn(false);
    CHECK(g_results.back().over && !g_results.back().again && g_results.back().score[1].balls == 0);
    CHECK(Mem<int>(L(), 4) == 5);

    // The last orange peg: the game goes to its end without passing here.
    Forget();
    g_game->Leave();
    Open(0);
    Click();
    Frame();
    Mem<uint8_t>(L(), 0x19) = 1;
    Run(game::kDoLevelDone, L());
    CHECK(g_results.size() == 1 && g_results[0].over && !g_results[0].again);
    g_game->Leave();
    Forget();

    // Lasting powers count each go: the game takes one off in every turn of that player.
    Open(0);
    Mem<int>(L(), 0x60) = 2;
    shoot(true, 0);
    CHECK(Mem<int>(L(), 0x60) == 1 && Mem<uint8_t>(L(), 0x69) == 1);
    shoot(true, 0);
    CHECK(Mem<int>(L(), 0x60) == 0);
    g_game->Leave();
    Forget();

    // The game's own Duel keeps its rules.
    Mem<int>(g_app, 0x760) = 3;
    ShowBoard(g_app, nullptr, 0, 1);
    Mem<uint8_t>(L(), 0x124) = 1;
    Mem<int>(L(), 0x17C) = Mem<int>(L(), 0x180) = 6;
    FinishTurn(true);
    CHECK(Mem<int>(L(), 0x128) == 1 && balls(0) == 5);
    ToMenu(g_app, nullptr);
    g_turnNumber = 1;
    Forget();
}

// Every setting that changes something in Peggle, with the game's own code where it matters.
int GreenPegs() {
    int n = 0;
    game::ForEachPeg(L(), [&](uint16_t, void*, void* peg) { n += Mem<int>(peg, 0x10) == 4; });
    return n;
}
void TestRules() {
    const auto with = [](Rule rule, int value) {
        g_setRules = NormalRules();
        for (int n = 0; n < kRules[rule].count; ++n) if (kRules[rule].options[n].value == value) g_setRules[rule] = uint8_t(n);
        CHECK(ValueOf(g_setRules, rule) == value);
    };
    const auto close = [] { g_game->Leave(); Forget(); g_setRules = NormalRules(); };

    // The normal ones leave a new board alone.
    g_tube.clear();
    g_scoresShown = 0;
    Open(0);
    const State normal = Saved();
    CHECK(g_tube.empty() && !g_scoresShown && Mem<int>(L(), 0x24) == 1 && GreenPegs() == 1);
    Mem<uint8_t>(L(), 0x18) = 0;
    Run(game::kEndShot, L());
    CHECK(g_orange == 0);
    close();

    for (int balls = 3; balls <= 15; ++balls) {
        with(Balls, balls);
        g_tube.clear();
        Open(0);
        CHECK(Mem<int>(L(), 0x17C) == balls && Mem<int>(L(), 0x180) == balls);
        CHECK(g_tube == (balls == 6 ? std::string() : "=0+" + std::to_string(balls)));
        const State s = Saved();                    // the check of a received board takes it too
        CHECK(g_game->Load(s) && Saved().hash == s.hash && (s.hash == normal.hash) == (balls == 6));
        close();
    }
    for (int i = 0; i < kRules[HeadStart].count; ++i) {
        g_setRules[HeadStart] = uint8_t(i);
        const Rules r = g_setRules;
        g_scoresShown = 0;
        Open(1);
        for (int p = 0; p < 2; ++p) CHECK(Mem<int>(L(), 0x174 + 4 * p) == HeadStartOf(r, p));
        CHECK(Mem<int>(B(), 0xE0) == HeadStartOf(r, 0) && g_scoresShown == (i > 0));
        const State s = Saved();
        CHECK(g_game->Load(s) && Saved().hash == s.hash);
        close();
    }
    // Green pegs: whoever hits one, the game shows the next until so many have been there.
    for (int greens = 0; greens <= 4; ++greens) {
        with(Greens, greens);
        Open(0);
        int seen = 0;
        for (int turn = 0; turn < 8; ++turn) {
            const int now = GreenPegs();
            CHECK(now == (seen < greens));
            seen += now;
            game::ForEachPeg(L(), [&](uint16_t, void*, void* peg) { if (Mem<int>(peg, 0x10) == 4) Mem<int>(peg, 0x10) = 1; });
            Mem<int>(L(), 0x17C) = Mem<int>(L(), 0x180) = 6;
            Mem<uint8_t>(L(), 0x1C) = static_cast<uint8_t>(now);    // it was hit
            FinishTurn(false);
        }
        CHECK(seen == greens);
        close();
    }
    for (int costs = 0; costs < 2; ++costs) for (int orange = 0; orange < 2; ++orange) {
        with(MissCosts, costs);
        Open(0);
        Mem<uint8_t>(L(), 0x18) = static_cast<uint8_t>(orange);
        Run(game::kEndShot, L());
        CHECK(g_orange == (orange || !costs));
        close();
    }
    // The game sets the bucket's speed anew before each turn, by its own code.
    for (int speed : {0, 400, 160}) {
        with(BucketSpeed, speed);
        Open(0);
        for (int turn = 0; turn < 4; ++turn) {
            FinishTurn(turn == 1);
            CHECK(Mem<int>(L(), 0x134) == (speed ? speed : 260));
        }
        close();
    }
    with(GoAgain, 0);
    Open(0);
    Click();
    for (int i = 0; i < 5; ++i) Frame();
    FinishTurn(true);
    CHECK(Mem<int>(L(), 0x128) == 1 && Mem<int>(L(), 0x17C) == 5 && g_results.size() == 1 && !g_results[0].again);
    close();

    // The time is up: the player's own shot, where the cannon points. Nothing at any other moment.
    CHECK(!B());
    g_game->FireNow();                              // no board at all
    Open(1);
    Mem<float>(L(), 0xE0) = 4.25f;
    g_game->LockInput(true);
    g_game->FireNow();
    Frame();
    CHECK(g_fired.empty() && g_game->CanShoot());
    g_game->LockInput(false);
    Mem<int>(L(), 0x138) = 1;                       // the ball still rolls in: the match asks again
    g_game->FireNow();
    Frame();
    CHECK(g_fired.empty() && g_game->CanShoot());
    Click();                                        // and a click in the last moment counts once
    Mem<int>(L(), 0x138) = 0;
    const State before = Saved();
    g_game->FireNow();
    Frame();
    CHECK(g_fired.size() == 1 && g_fired[0].angle == 4.25f && g_fired[0].before.hash == before.hash && !g_game->CanShoot());
    g_game->FireNow();                              // the ball is in play
    Frame();
    CHECK(g_fired.size() == 1);
    EndShot(500);
    Frame();
    g_game->FireNow();                              // the friend's turn: input is not locked yet
    Frame();
    CHECK(g_fired.size() == 1 && g_results.size() == 1 && g_game->CanShoot());
    const Result mine = g_results[0];
    const Shot shot = g_fired[0];
    g_game->LockInput(true);
    CHECK(g_game->Load(shot.before));               // the friend's PC shows the same
    g_game->RunTo(kNoLimit);
    CHECK(g_game->Fire(shot));
    Frame();
    EndShot(500);
    CHECK(g_results.size() == 2 && g_results[1].after.hash == mine.after.hash);
    close();

    // The game's own Duel after one with other settings.
    g_setRules = {0, 0, 0, 1, 1, 1, 2, 1, 4};
    Open(0);
    close();
    Mem<int>(g_app, 0x760) = 3;
    ShowBoard(g_app, nullptr, 0, 1);
    g_tube.clear();
    const int runs = std::exchange(Global<int>(0x650A3C), 1);       // what SInitLevel looks for
    Run(game::kInitLevel, L(), 1, 0, 0);
    Global<int>(0x650A3C) = runs;
    Mem<int>(L(), 0x134) = 260;
    Run(game::kBeginTurn2, L());
    CHECK(Mem<int>(L(), 0x17C) == 6 && Mem<int>(L(), 0x24) == 1 && Mem<int>(L(), 0x174) == 0);     // its green peg is Peggle's own choice
    Mem<uint8_t>(L(), 0x18) = 0;
    Run(game::kEndShot, L());
    CHECK(g_orange == 0 && g_tube.empty() && Mem<int>(L(), 0x134) == 260);
    ToMenu(g_app, nullptr);
    Forget();
}

void TestInputs() {
    Open();
    Click();
    Frame();
    for (int i = 0; i < 5; ++i) Frame();
    Click();                                        // no flippers: nothing to report
    CHECK(g_inputs.empty());
    Mem<int>(L(), 0x1E8) = 3;
    const int clicks = Mem<int>(g_player, 0x54);
    Click();
    Run<bool>(kMouseUp, L(), 0, 0, 1, 0);
    CHECK(g_inputs.size() == 2 && g_inputs[0].kind == Press && g_inputs[1].kind == Release);
    CHECK(g_inputs[0].tick == Step(B()) && !g_ticks.empty() && g_ticks.back() == g_inputs[0].tick);
    Run<bool>(kMouseDown, L(), 0, 0, 1, 1, 1);      // the game's own press
    CHECK(g_inputs.size() == 2 && Mem<int>(g_player, 0x54) == clicks && Mem<uint8_t>(g_player, 0xEC) == 0);
    const Shot shot = g_fired[0];
    const std::vector<Input> inputs = g_inputs;
    EndShot(1);
    g_game->LockInput(true);
    CHECK(g_game->Load(shot.before));
    g_game->RunTo(kNoLimit);
    CHECK(g_game->Fire(shot));
    for (const Input& i : inputs) g_game->Play(i);
    Input odd;
    odd.kind = 9;
    g_game->Play(odd);
    g_inputs.clear();
    g_log.clear();
    while (Step(B()) < inputs[0].tick) { CHECK(g_log.find('P') == std::string::npos); Frame(); }
    Frame();
    CHECK(g_log == "bPR" && g_inputs.empty() && Mem<int>(g_player, 0x54) == clicks);
    Click();
    CHECK(g_log == "bPR" && g_inputs.empty());      // the watcher's click goes nowhere
    g_game->Leave();
    Forget();
}

// Every character that the lobby offers can open a level. Renfield's ball comes back the same way on
// both PCs, although their effects have drawn other numbers in that step.
void TestCharacters() {
    for (const uint8_t a : kPlayable) {
        Setup s = MySetup(0);
        s.character = {a, kPlayable[std::size(kPlayable) - 1]};
        CHECK(g_game->Start(s, {"Ann", "Bob"}));
        Begin();
        g_game->LockInput(false);
        Frame();
        CHECK(g_loaded.size() == 1 && g_loaded[0].empty() && g_seen[0] == a && g_game->CanShoot());
        g_game->Leave();
        Forget();
    }
    Open();
    const auto back = [](uint32_t step, int effects) {
        while (Step(B()) < step) Frame();
        for (int i = 0; i < effects; ++i) Random();
        g_respawn.clear();
        Run(kSpookyBack, L(), static_cast<void*>(g_none));
        return g_respawn;
    };
    g_respawn.clear();
    Click();
    Frame();
    const Shot shot = g_fired[0];
    const std::vector<uint32_t> mine = back(8, 3);
    EndShot(10);
    g_game->LockInput(true);
    CHECK(g_game->Load(shot.before));
    g_game->RunTo(kNoLimit);
    CHECK(g_game->Fire(shot));
    Frame();
    const std::vector<uint32_t> theirs = back(8, 700), later = back(9, 0);
    CHECK(mine.size() == 9 && theirs == mine && later != mine);
    EndShot(10);
    // Without a shot of ours the game's numbers go on as they are.
    reinterpret_cast<void(__cdecl*)(uint32_t)>(kSeed)(5);
    const uint32_t next = Random();
    reinterpret_cast<void(__cdecl*)(uint32_t)>(kSeed)(5);
    g_respawn.clear();
    Run(kSpookyBack, L(), static_cast<void*>(g_none));
    CHECK(g_respawn[0] == next);
    g_game->Leave();
    Forget();
}

void TestNotNow() {
    const auto all = [] {
        g_log.clear();
        Run(kPause, B(), 1);
        Run(kShowResult, B());
        Run(kOpenReplay, g_app, 0);
        Run(kComputerAims, g_app, 0, 0, 0, 0);
        Run(kComputerFlips, L());
        for (int id : {1, 2}) Run(game::kBoardButton, &Mem<char>(B(), 0x88), id);
        Run(game::kBoardChar, B(), static_cast<int>(' '));
        return g_log;
    };
    CHECK(g_game->Start(MySetup(), {"Ann", "Bob"}));
    Run(game::kInitLevel, L(), 1, 0, 0);
    g_log.clear();
    Run(game::kBoardButton, &Mem<char>(B(), 0x88), 0);
    CHECK(g_log.empty());                           // no options while it loads
    Run(game::kBeginTurn2, L());
    Mem<uint8_t>(g_app, 0x4CF) = 1;
    Frame();
    CHECK(all() == "2" && g_seenMinimized == 0 && Mem<uint8_t>(g_app, 0x4CF) == 1);
    Mem<uint8_t>(g_app, 0x4CF) = 0;

    // Closing the game is reported once, before it closes, and only when it really does.
    Mem<uint8_t>(g_app, 0x341) = 1;
    Run(kShutdown, g_app);
    CHECK(g_aborted == 0 && g_closing == 0);
    g_log.clear();
    Mem<uint8_t>(g_app, 0x341) = 0;
    Run(kShutdown, g_app);
    Run(kShutdown, g_app);
    CHECK(g_aborted == 1 && g_closing == 2 && g_log.substr(g_log.find('c'), 2) == "cq");
    Forget();

    Open();                                         // the player leaves
    ToMenu(g_app, nullptr);
    Frame();
    Frame();
    CHECK(g_aborted == 1 && !DuelOnScreen());
    Forget();

    // An ordinary Duel of the game itself keeps everything.
    Mem<int>(g_app, 0x760) = 3;
    ShowBoard(g_app, nullptr, 0, 1);
    CHECK(g_seen[0] == 7 && g_seen[2] == 1 && Mem<uint8_t>(B(), 0x120) == 1 && !DuelOnScreen());
    Mem<uint8_t>(g_app, 0x4CF) = 1;
    uint16_t control = 0x07F;
    __asm { fldcw control }
    _mm_setcsr(0x7FC0);
    Frame();
    CHECK(g_word == 0x07F && g_sse == 0x7FC0);      // its precision and its rounding too
    _mm_setcsr(0x1F80);
    __asm { fninit }
    CHECK(g_seenMinimized == 1 && all() == "zwycf12k");
    Mem<uint8_t>(g_app, 0x4CF) = 0;
    const int clicks = Mem<int>(g_player, 0x54);
    Click();
    CHECK(Mem<int>(g_player, 0x54) == clicks + 1);
    Mem<int>(g_player, 0x54) = clicks;
    Mem<uint8_t>(g_player, 0xEC) = 0;
    State s;
    CHECK(!g_game->CanShoot() && !g_game->Save(s) && g_loaded.empty() && g_fired.empty());
    ToMenu(g_app, nullptr);
    Forget();
}

// Lord Cinderbottom's next ball burns: only in the cannon, and the game's own Save and Load keep it.
void TestFireball() {
    static void* calls[16];
    static void** sounds = calls;
    calls[0x20 / 4] = reinterpret_cast<void*>(&NewSound);
    Mem<void*>(g_app, 0x4B4) = &sounds;
    Open();
    int& stopped = Mem<int>(Mem<void*>(B(), 0x158), 0x38);
    const State plain = Saved();
    void* gun = Mem<void*>(B(), 0xBC);
    Mem<uint8_t>(Mem<void*>(gun, 0x1C0), 0x161) = 1;
    const State burning = Saved();
    CHECK(burning.hash != plain.hash && burning.bytes.size() == plain.bytes.size());
    CHECK(g_game->Load(plain) && !Mem<uint8_t>(Mem<void*>(Mem<void*>(B(), 0xBC), 0x1C0), 0x161));
    CHECK(g_game->Load(burning) && Mem<uint8_t>(Mem<void*>(Mem<void*>(B(), 0xBC), 0x1C0), 0x161) == 1);
    CHECK(Saved().hash == burning.hash);
    CHECK(g_sounds == 1 && stopped == 0);
    CHECK(g_game->Load(burning) && g_sounds == 2 && stopped == 1);  // one plays, the old one ends
    Click();
    Frame();
    CHECK(g_fired.size() == 1 && g_fired[0].before.hash == burning.hash && g_notes.empty());
    for (int i = 0; i < 5; ++i) Frame();
    EndShot(100);
    CHECK(g_results.size() == 1);
    CHECK(g_game->Load(plain) && stopped == g_sounds);

    // A round peg that burns is still refused. The first peg in Level() is
    // round. Check that it is really exercised, even if its size changes.
    void* first = nullptr;
    game::ForEachPeg(L(), [&](uint16_t id, void* peg, void*) { if (id == 0) first = peg; });
    CHECK(first && !g.own.pegs.empty() && g.own.pegs.front() == 5);
    if (first && !g.own.pegs.empty() && g.own.pegs.front() == 5) {
        Mem<uint8_t>(first, 0x161) = 1;
        std::vector<uint8_t> bytes;
        std::string why;
        board::Info info;
        CHECK(SaveBytes(B(), bytes) && !board::Reader(bytes.data(), bytes.size()).Read(info, why) && why.find("burning") != std::string::npos);
        // A failed local save must not leave raw bytes next to the previous
        // board's offsets, or Load could use those two together for rollback.
        State incomplete = plain;
        CHECK(!g_game->Save(incomplete) && incomplete.bytes.empty() && !incomplete.hash);
        Mem<uint8_t>(first, 0x161) = 0;
        CHECK(g_game->Load(plain) && Saved().hash == plain.hash);
    }
    g_game->Leave();
    Forget();
}

void TestHostile() {
    Open();
    g_game->LockInput(true);
    const State good = Saved();
    Mem<int>(L(), 0x174) = 700;
    const State other = Saved();
    CHECK(g_game->Load(good) && Saved().bytes.size() == good.bytes.size() && Saved().hash == good.hash);
    const std::vector<uint8_t> start = Saved().bytes;

    State s = other;
    s.hash ^= 1;
    CHECK(!g_game->Load(s) && !g_game->Load(State()));
    s = other;
    s.bytes.resize(kMaxState + 1);
    CHECK(!g_game->Load(s));
    CHECK(Saved().bytes == start);

    // The game itself ends up in another mode: the old board has to come back.
    g_wrongMode = 1;
    CHECK(!g_game->Load(other));
    g_wrongMode = 0;
    CHECK(g_game->CanShoot() && Mem<int>(B(), 0xB4) == 3 && Saved().hash == good.hash);

    // Damaged boards with a matching hash. What the check lets through, the game must be able to load.
    uint32_t dice = 99;
    const auto roll = [&](size_t n) { dice = dice * 1664525 + 1013904223; return (dice >> 8) % n; };
    int refused = 0, loaded = 0;
    for (int i = 0; i < 1500; ++i) {
        s = other;
        const size_t at = roll(s.bytes.size() - 4);
        const int32_t odd[] = {0, 1, 2, 3, 4, 50, -1, 100000, INT_MAX, INT_MIN, 0x7F800000, 0x7FC00000};
        switch (roll(4)) {
        case 0: s.bytes[at] ^= 1 << roll(8); break;
        case 1: memcpy(&s.bytes[at], &odd[roll(12)], 4); break;
        case 2: s.bytes.resize(at); break;
        default: s.bytes.insert(s.bytes.begin() + at, 1 + roll(5), uint8_t(roll(3))); break;
        }
        board::Info info;
        std::string why;
        if (board::Reader(s.bytes.data(), s.bytes.size()).Read(info, why)) s.hash = info.hash;
        const bool ok = g_game->Load(s);
        ++(ok ? loaded : refused);
        if (Saved().hash != (ok ? s.hash : good.hash)) { CHECK(!"the board is neither the old nor the new one"); break; }
        if (ok) CHECK(g_game->Load(good));
    }
    CHECK(refused > 1000 && loaded > 20);
    printf("damaged boards: %d refused, %d loaded\n", refused, loaded);

    // Slow motion, for which C2 is off in some steps. With speed 0 it would never end.
    std::vector<uint8_t> plain, slow;
    std::string why;
    board::Info info;
    CHECK(SaveBytes(B(), plain));
    Mem<uint8_t>(B(), 0xC1) = 1;
    CHECK(!g_game->CanShoot() && SaveBytes(B(), slow));
    CHECK(!board::Reader(slow.data(), slow.size()).Read(info, why) && why.find("slow motion") != std::string::npos);
    Mem<uint8_t>(B(), 0xC1) = 0;
    s = good;
    for (size_t i = 0; i < s.bytes.size() && i < slow.size(); ++i)      // looks may differ too, but come later
        if (plain[i] != slow[i]) { s.bytes[i] = slow[i]; break; }
    CHECK(s.bytes != good.bytes);
    g_notes.clear();
    CHECK(!g_game->Load(s) && g_notes.size() == 1 && g_notes[0].find("slow motion") != std::string::npos);
    CHECK(g_game->CanShoot() && Saved().hash == good.hash);

    // Every angle of the practice bot (tests/duel_bot.cpp) is one that the game would take.
    float lowest = 9, highest = 0;
    for (int i = -2000; i <= 2000; ++i) {
        const float angle = 4.712389f + float(i) / 1000;
        float& aim = Mem<float>(L(), 0xE0);
        const float old = aim;
        Call(kSetAim, L(), angle);
        const float used = std::exchange(aim, old);
        if (std::fabs(used - angle) < 0.001f) { lowest = std::min(lowest, angle); highest = std::max(highest, angle); }
    }
    CHECK(lowest <= 4.712389f - 1.1f && highest >= 4.712389f + 1.1f);

    // Another game's board, sound in itself.
    g_game->Leave();
    CHECK(g_game->Start(MySetup(), {"Ann", "Eve"}));
    Begin();
    Frame();
    CHECK(g_game->CanShoot() && !g_game->Load(good));
    g_game->Leave();
    Forget();
}

// The panel shows who holds the level's record on this PC. That name goes nowhere else.
void TestRecordHolder() {
    const auto holder = [] {
        char* s = &Mem<char>(Mem<void*>(B(), 0x14C), 0x70);
        const char* text = Mem<unsigned>(s, 0x18) < 16 ? s + 4 : Mem<char*>(s, 4);
        return std::string(text, Mem<unsigned>(s, 0x14));
    };
    const auto has = [](const State& s, const std::string& what) {
        return std::search(s.bytes.begin(), s.bytes.end(), what.begin(), what.end(),
                           [](uint8_t a, char b) { return a == static_cast<uint8_t>(b); }) != s.bytes.end();
    };
    Open();
    const State none = Saved();
    for (const std::string name : {std::string("Zo\xEB"), std::string("Zo\xEB with quite a long name")}) {
        Text(&Mem<char>(Mem<void*>(B(), 0x14C), 0x70), name.c_str());
        const State s = Saved();
        CHECK(s.hash == none.hash && s.bytes.size() == none.bytes.size() && !has(s, "Zo") && holder() == name);
        State full;                                 // it is this text that would have been sent
        CHECK(SaveBytes(B(), full.bytes) && has(full, name));

        // Their board has no name in it, or another one from an odd sender. Ours stays.
        CHECK(g_game->Load(none) && holder() == name);
        full.hash = none.hash;
        const size_t at = std::search(full.bytes.begin(), full.bytes.end(), name.begin(), name.end(),
                                      [](uint8_t a, char b) { return a == static_cast<uint8_t>(b); }) - full.bytes.begin();
        full.bytes[at] = 'Q';
        CHECK(g_game->Load(full) && holder() == name);
        g_wrongMode = 1;                            // back to our own after a failure
        CHECK(!g_game->Load(none) && holder() == name);
        g_wrongMode = 0;
    }
    const std::string name = holder();
    Click();
    Frame();
    CHECK(g_fired.size() == 1 && !has(g_fired[0].before, "Zo") && holder() == name);
    Frame();
    EndShot(500);
    CHECK(g_results.size() == 1 && !has(g_results[0].after, "Zo") && holder() == name);
    g_game->Leave();
    Forget();
}

// The one-PC test of duel_solo.h: every shot twice, and it must notice a difference.
std::string g_said;
void TestSolo() {
    const GameEvents before = g_events;
    SetEvents(solo::Events([](const std::string& s) { g_said += s + "|"; }));
    const auto until = [](auto done) { for (int i = 0; i < 400 && !done(); ++i) Frame(), solo::Frame(*g_game); };
    until([] { return DuelOnScreen(); });
    CHECK(DuelOnScreen());
    Begin();
    for (int shot = 0; shot < 3; ++shot) {
        until([] { return solo::g.phase == solo::State::Mine && !Blocked(L()); });
        const int player = Mem<int>(L(), 0x128);
        CHECK(player == shot % 2);
        Click();
        for (int pass = 0; pass < 2; ++pass) {
            until([] { return Mem<int>(L(), 4) == Moving; });
            CHECK(Mem<int>(L(), 4) == Moving && Mem<int>(L(), 0x128) == player);
            EndShot(100 + (shot == 2 ? pass : 0));
            if (pass == 0) CHECK(g.locked && Mem<uint8_t>(L(), 0x244) && Mem<uint8_t>(L(), 0x245));     // at once
        }
        until([] { return solo::g.phase == solo::State::Mine; });
    }
    CHECK(solo::g.shots == 3 && solo::g.different == 1);
    CHECK(g_said.find("solo: shot 2 SAME, points 100:100, balls 5:5") != std::string::npos);
    CHECK(g_said.find("solo: shot 3 DIFFERENT, points 200:100") != std::string::npos);
    SetEvents(before);
    g_game->Leave();
    Forget();
}

constexpr uint32_t kImage = 0x400000, kSize = 0x2F1000;

// The address must be reserved before anything else in the process can take it.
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
        const bool reserved = VirtualAllocEx(pi.hProcess, reinterpret_cast<void*>(kImage), kSize,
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

LONG CALLBACK OnCrash(EXCEPTION_POINTERS* e) {
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    printf("CRASH at %08lX\n", e->ContextRecord->Eip);
    const auto* stack = reinterpret_cast<const DWORD*>(e->ContextRecord->Esp);
    for (int i = 0, n = 0; i < 400 && n < 12; ++i)
        if (stack[i] > 0x401000 && stack[i] < 0x5D1000) { printf(" %08lX", stack[i]); ++n; }
    puts("");
    TerminateProcess(GetCurrentProcess(), 9);
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);   // never open a window
    if (argc < 2) { puts("skipped: no memory image given"); return 0; }
    if (!GetEnvironmentVariableW(L"PVP_TEST_CHILD", nullptr, 0)) return RunWithReservedImage();
    std::ifstream file(argv[1], std::ios::binary);
    std::vector<uint8_t> good((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (good.size() < kSize) { puts("The memory image could not be read."); return 2; }
    good.resize(kSize);
    void* at = VirtualAlloc(reinterpret_cast<void*>(kImage), kSize, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (!at) { printf("Address 0x400000 could not be used (%lu).\n", GetLastError()); return 3; }
    memcpy(at, good.data(), kSize);
    AddVectoredExceptionHandler(1, OnCrash);

    std::string error;
    CHECK(game::Install(game::Events(), error));
    GameEvents ev;
    ev.loaded = [](bool ok, const std::string& why) { CHECK(ok == why.empty()); g_loaded.push_back(why); };
    ev.aimed = [](float a) { g_aims.push_back(a); };
    ev.fired = [](const Shot& s) { g_fired.push_back(s); };
    ev.ticked = [](uint32_t t) { g_ticks.push_back(t); };
    ev.input = [](const Input& i) { g_inputs.push_back(i); };
    ev.settled = [](const Result& r) { g_results.push_back(r); throw 1; };      // must not escape
    ev.aborted = [] { ++g_aborted; };
    ev.closing = [] { ++g_closing; g_log += 'c'; };
    ev.note = [](const std::string& s) { g_notes.push_back(s); };
    ev.turn = [] { return g_turnNumber; };
    SetEvents(ev);
    TestInstall(good);

    // The snapshot's heap and imports belong to another process.
    Redirect(0x59C159, reinterpret_cast<void*>(&GameNew));
    Redirect(0x59BB00, reinterpret_cast<void*>(&GameDelete));
    Redirect(0x523C70, reinterpret_cast<void*>(&TuneInt));
    Redirect(0x523CD0, reinterpret_cast<void*>(&TuneFloat));
    Global<void*>(0x5D20E0) = reinterpret_cast<void*>(&Inc);
    Global<void*>(0x5D20DC) = reinterpret_cast<void*>(&Dec);
    Global<void*>(0x650A6C) = nullptr;
    Global<uint8_t>(0x650A60) = 1;
    Global<void*>(kAppPtr) = g_app;
    for (void*& f : g_none) f = reinterpret_cast<void*>(&Nop0);
    g_none[0x44 / 4] = reinterpret_cast<void*>(&AfterLoad);
    // Looks and sounds.
    for (uint32_t f : {0x446560u, 0x43E460u, 0x409920u, kDropBall}) Redirect(f, reinterpret_cast<void*>(&Nop0));
    Redirect(kShowScores, reinterpret_cast<void*>(&ShowsScores));
    for (uint32_t f : {0x469F30u, 0x448370u}) Redirect(f, reinterpret_cast<void*>(&Nop0));      // "Ann's Turn"
    for (uint32_t f : {0x529030u, 0x43ECE0u /* aims the Super Guide */, kShowCharacter}) Redirect(f, reinterpret_cast<void*>(&Nop1));
    Redirect(kFillTube, reinterpret_cast<void*>(&FillsTube));
    Redirect(game::kDropIntoTube, reinterpret_cast<void*>(&DropsIntoTube));
    Redirect(game::kPegEffect, reinterpret_cast<void*>(&Nop1));
    Redirect(game::kShowBoard, reinterpret_cast<void*>(&ShowBoard));
    Redirect(game::kDoToMenu, reinterpret_cast<void*>(&ToMenu));
    static void* object = g_none;
    Mem<void*>(g_app, 0x374) = Mem<void*>(g_app, 0x7BC) = &object;
    Mem<void*>(g_app, 0x328) = g_dialogs;
    Mem<void*>(g_app, 0x878) = g_player;
    Mem<void*>(g_app, 0x7CC) = g_none;
    Mem<uint8_t>(g_app, 0x4D2) = 1;
    UseStubs();

#ifdef OTHER_TESTS
    OTHER_TESTS(argc, argv);
#else
    TestStart();
    TestEarlyClick();
    TestShots();
    TestGoAgain();
    TestRules();
    TestInputs();
    TestCharacters();
    TestNotNow();
    TestFireball();
    if (argc < 3 || std::strcmp(argv[2], "--play-only")) TestHostile();
    TestRecordHolder();
    TestSolo();
#endif
    RemoveHooks();
    game::Uninstall();
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
