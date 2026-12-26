// Everything that touches Peggle Deluxe 1.01 (popcapgame1.exe) itself.
//
// Addresses are absolute: the game has no ASLR and always loads at 0x400000.
// Install() checks the bytes of every function used here before hooking any.
//
// "Owned" below means a board that StartDuel() created. Only owned boards get its
// rules and profile protection; every other board is left alone.
#define NOMINMAX
#include <windows.h>
#undef DrawText

#include <MinHook.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "duel_hooks.h"
#include "meter.h"
#include "pvp.h"
#include "widescreen.h"

namespace pvp {
namespace game {
namespace {

// ------------------------------------------------------------- raw access
template <class T> T& At(void* p, size_t offset) {
    return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + offset);
}
template <class R = void, class... A> R Call(uint32_t fn, void* self, A... a) {
    return reinterpret_cast<R(__thiscall*)(void*, A...)>(fn)(self, a...);
}
template <class R = void, class... A> R CallVirtual(void* self, size_t slot, A... a) {
    return reinterpret_cast<R(__thiscall*)(void*, A...)>((*static_cast<void***>(self))[slot / 4])(self, a...);
}

constexpr uint32_t kImageBase = 0x400000;
constexpr uint32_t kImageSize = 0x2F1000;
constexpr uint32_t kTimestamp = 0x469B8AA5;

// Globals.
constexpr uint32_t kAppPtr = 0x687394;
constexpr uint32_t kRng = 0x686840;         // MT19937: 624 words + index
constexpr size_t kRngSize = 0x9C4;
constexpr uint32_t kFont = 0x64FFFC;        // FONT_OVERLOAD12OUTLINE
constexpr uint32_t kColorBlind = 0x650A55;  // bool: use the pegs with symbols
constexpr uint32_t kClickSound = 0x6502C4;  // SOUND_BUTTON1
constexpr uint32_t kMainMenuVtable = 0x5FA4FC;
constexpr uint32_t kLevelInfoVtable = 0x5E0D4C;
constexpr uint32_t kDuelPicture = 0x650154; // IMAGE_MM_DUEL, used by that button only
constexpr uint32_t kMenuPanel = 0x650518;   // IMAGE_MM_RIGHT, with all four words painted on it
constexpr uint32_t kLastCharacters = 0x649004;  // int[2]: not drawn again by "random"
constexpr uint32_t kLastStarter = 0x649C30; // who began the last Duel, and how often in a row
constexpr uint32_t kStarterRuns = 0x650A3C;
constexpr uint32_t kDuelFont = 0x64FFA4;    // FONT_OVERLOAD24: the letters of that picture, without outline

// Hooked.
constexpr uint32_t kUpdateFrames = 0x42D2D0;
constexpr uint32_t kDrawScreen = 0x5484A0;
constexpr uint32_t kShowPlace = 0x4DEE58;   // in 4DED10, which shows the picture: call [ClientToScreen]
constexpr uint32_t kClientToScreen = 0x5D22BC;
constexpr uint32_t kFlushOverlays = 0x5482E0;
constexpr uint32_t kLostFocus = 0x408470;
constexpr uint32_t kGotFocus = 0x430680;
constexpr uint32_t kInitLevel = 0x45DDA0;
constexpr uint32_t kPickOrange = 0x457960;
constexpr uint32_t kPickPurple = 0x458110;
constexpr uint32_t kPickGreen = 0x457DC0;
constexpr uint32_t kProgress = 0x405BD0;
constexpr uint32_t kIsNewestLevel = 0x405C00;
constexpr uint32_t kCharacterPicker = 0x437360;
constexpr uint32_t kChooseCharacters = 0x40F400;
constexpr uint32_t kBoardReset = 0x42DA00;
constexpr uint32_t kBoardButton = 0x425F00;
constexpr uint32_t kBoardChar = 0x42DF70;
constexpr uint32_t kBeginTurn2 = 0x44B5B0;
constexpr uint32_t kBeginShot = 0x46AC70;
constexpr uint32_t kFinishTurn = 0x46E880;
constexpr uint32_t kEndShot = 0x470A50;
constexpr uint32_t kDoLevelDone = 0x46A9C0;
constexpr uint32_t kUpdateLevelDone = 0x46CE00;
constexpr uint32_t kUpdateFiring = 0x46D630;
constexpr uint32_t kTutorial = 0x46A370;

// Called.
constexpr uint32_t kShowBoard = 0x42F860;
constexpr uint32_t kDoToMenu = 0x42D7A0;
constexpr uint32_t kSetState = 0x436FB0;
constexpr uint32_t kFillTube = 0x457870;            // panel: (balls), at once
constexpr uint32_t kDropIntoTube = 0x45C860;        // panel: (balls), one after another
constexpr uint32_t kShowScores = 0x4482D0;          // panel
constexpr uint32_t kSetText = 0x40CEA0;
constexpr uint32_t kSeedRng = 0x4FB640;
constexpr uint32_t kAssignPegPtr = 0x476F70;
constexpr uint32_t kPegEffect = 0x476670;
constexpr uint32_t kSetPegType = 0x479870;
constexpr uint32_t kGraphicsCopy = 0x4DD1C0;
constexpr uint32_t kGraphicsDtor = 0x4DD310;
constexpr uint32_t kSetFont = 0x4CC9D0;
constexpr uint32_t kSetColor = 0x4CC9E0;
constexpr uint32_t kSetDrawMode = 0x4CCA20;
constexpr uint32_t kFillRect = 0x4D7470;
constexpr uint32_t kDrawString = 0x4CCFD0;
constexpr uint32_t kStringWidth = 0x4DC540;
constexpr uint32_t kButtonColors = 0x40B570;
constexpr uint32_t kSetColorize = 0x4CCA40;
constexpr uint32_t kDrawImagePart = 0x4D7810;
constexpr uint32_t kDrawImageScaled = 0x4D7B90;
constexpr uint32_t kDrawImageBox = 0x4DD3F0;
constexpr uint32_t kPlaySample = 0x52AA10;
constexpr uint32_t kMarkAllDirty = 0x541F50;
constexpr uint32_t kClipRect = 0x4D7D70;            // these three: see InstallMenuButton
constexpr uint32_t kMenuDepress = 0x4AFD20;
constexpr uint32_t kDrawButton = 0x5469E0;

// LogicMgr states.
enum State { PreShot = 1, LevelDone = 5, CharacterDialog = 9 };
// PegInfo types.
enum { Blue = 1, Orange = 2, Purple = 3, Green = 4 };

constexpr int kDuel = 3;
constexpr int kLastLevelProgress = 54;      // 11 stages of 5: everything is unlocked
constexpr int kLastLayer = 0x7FFFFFFF;

struct Signature { uint32_t address; const char* bytes; };
constexpr size_t kSignatureSize = 16;
const Signature kSignatures[] = {
    {kUpdateFrames, "\x56\x8B\xF1\xE8\xE8\x77\x0F\x00\x8B\x86\x84\x04\x00\x00\x99\xB9"},
    {kDrawScreen, "\x55\x8B\xEC\x6A\xFF\x68\x51\xE7\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kShowPlace, "\xFF\x15\xBC\x22\x5D\x00\x8B\x55\xA4\x8B\x45\xA0\x52\x50\x8D\x4D"},
    {kFlushOverlays, "\x55\x8B\xEC\x6A\xFF\x68\x08\xE7\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kLostFocus, "\x56\x8B\xF1\xE8\x08\x22\x12\x00\x8B\x86\xB8\x07\x00\x00\x85\xC0"},
    {kGotFocus, "\x56\x8B\xF1\xE8\xF8\x9F\x0F\x00\x83\xBE\xBC\x07\x00\x00\x00\x74"},
    {kInitLevel, "\x55\x8B\xEC\x6A\xFF\x68\x60\x21\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kPickOrange, "\x55\x8B\xEC\x6A\xFF\x68\x20\x1C\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kPickPurple, "\x55\x8B\xEC\x6A\xFF\x68\x78\x1C\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kPickGreen, "\x55\x8B\xEC\x6A\xFF\x68\x48\x1C\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kProgress, "\x8B\x89\x78\x08\x00\x00\x85\xC9\x75\x03\x33\xC0\xC3\xE9\xFE\xDB"},
    {kIsNewestLevel, "\x8B\xD1\x8B\x8A\x78\x08\x00\x00\x85\xC9\x75\x03\x32\xC0\xC3\x56"},
    {kCharacterPicker, "\x55\x8B\xEC\x51\x56\x8B\xF1\x80\xBE\x00\x01\x00\x00\x00\x8B\x8E"},
    {kChooseCharacters, "\x55\x8B\xEC\x6A\xFF\x68\xE0\xD3\x5B\x00\x64\xA1\x00\x00\x00\x00"},
    {kBoardReset, "\x53\x56\x8B\xF1\xE8\x17\x90\xFD\xFF\x8B\xCE\xE8\x00\x92\xFD\xFF"},
    {kBoardChar, "\x55\x8B\xEC\x8B\x45\x08\x53\x56\x8B\xF1\x8B\x8E\x40\x01\x00\x00"},
    {kBoardButton, "\x55\x8B\xEC\x56\x8B\xF1\x83\xBE\x80\x00\x00\x00\x00\x75\x71\x8B"},
    {kBeginTurn2, "\x53\x56\x8B\xF1\x33\xDB\x38\x9E\xF5\x00\x00\x00\x74\x09\x53\xE8"},
    {kBeginShot, "\x55\x8B\xEC\x83\xEC\x24\x53\x56\x8B\xF1\x57\x6A\x02\xC6\x86\xA8"},
    {kFinishTurn, "\x55\x8B\xEC\x83\xEC\x08\x53\x56\x8B\xF1\x8B\x86\x04\x01\x00\x00"},
    {kEndShot, "\x55\x8B\xEC\x6A\xFF\x68\x0B\x34\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kFillTube, "\x55\x8B\xEC\x51\x53\x56\x57\x8B\x7D\x08\x33\xC0\x8B\xD9\x50\x50"},
    {kDropIntoTube, "\x55\x8B\xEC\x83\xEC\x18\x56\x8D\xB1\x64\x01\x00\x00\xC6\x81\x60"},
    {kShowScores, "\x8B\x41\x08\x8B\x80\x54\x01\x00\x00\x8B\x90\x74\x01\x00\x00\x89"},
    {kDoLevelDone, "\x55\x8B\xEC\x6A\xFF\x68\x18\x6F\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kUpdateLevelDone, "\x55\x8B\xEC\x6A\xFF\x68\x18\x6F\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kUpdateFiring, "\x55\x8B\xEC\x6A\xFF\x68\xC8\x31\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kTutorial, "\x55\x8B\xEC\x6A\xFF\x68\x93\x2F\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kShowBoard, "\x55\x8B\xEC\x6A\xFF\x68\x8B\x70\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kDoToMenu, "\x56\x8B\xF1\x8B\x06\x8B\x90\x34\x01\x00\x00\x6A\x0D\xFF\xD2\x8B"},
    {kSetState, "\x55\x8B\xEC\x8B\x45\x08\x89\x41\x04\xC7\x41\x08\x00\x00\x00\x00"},
    {kSetText, "\x55\x8B\xEC\x53\x56\x8B\xF1\x8B\x4E\x18\x83\xF9\x10\x57\x8D\x5E"},
    {kSeedRng, "\x55\x8B\xEC\x8B\x45\x08\x85\xC0\x75\x05\xB8\x05\x11\x00\x00\x89"},
    {kAssignPegPtr, "\x55\x8B\xEC\x53\x56\x8B\xD9\x8B\x33\x57\x8B\x7D\x08\x3B\xF7\x74"},
    {kPegEffect, "\x55\x8B\xEC\x8B\x45\x08\xC7\x41\x20\x01\x00\x00\x00\x89\x41\x24"},
    {kSetPegType, "\x55\x8B\xEC\x8B\x81\xD0\x00\x00\x00\x85\xC0\x74\x0F\x8B\x55\x08"},
    {kGraphicsCopy, "\x55\x8B\xEC\x53\x56\x57\x8B\xF9\x8D\x77\x04\x33\xC0\x8D\x4E\x2C"},
    {kGraphicsDtor, "\xC7\x01\x5C\xDE\x60\x00\x83\xC1\x5C\xE9\x72\x1E\xF6\xFF\xCC\xCC"},
    {kSetFont, "\x55\x8B\xEC\x8B\x45\x08\x89\x41\x40\x5D\xC2\x04\x00\xCC\xCC\xCC"},
    {kSetColor, "\x55\x8B\xEC\x8B\x45\x08\x8B\x10\x89\x51\x30\x8B\x50\x04\x89\x51"},
    {kSetDrawMode, "\x55\x8B\xEC\x8B\x45\x08\x89\x41\x44\x5D\xC2\x04\x00\xCC\xCC\xCC"},
    {kFillRect, "\x55\x8B\xEC\x83\xEC\x20\x56\x8B\xF1\x83\x7E\x3C\x00\x74\x4E\xD9"},
    {kDrawString, "\x55\x8B\xEC\x8B\xC1\x83\x78\x40\x00\x74\x21\x8B\x48\x40\x8B\x11"},
    {kStringWidth, "\x55\x8B\xEC\x83\xEC\x0C\x53\x8B\x5D\x08\x8B\x43\x14\x56\x57\x8B"},
    {kButtonColors, "\x55\x8B\xEC\x6A\xFF\x68\x7E\xD2\x5B\x00\x64\xA1\x00\x00\x00\x00"},
    {kSetColorize, "\x55\x8B\xEC\x8A\x45\x08\x88\x41\x48\x5D\xC2\x04\x00\xCC\xCC\xCC"},
    {kDrawImagePart, "\x55\x8B\xEC\x83\xEC\x28\x53\x56\x57\x8B\x7D\x14\x8B\x57\x08\x8B"},
    {kDrawImageScaled, "\x55\x8B\xEC\x83\xEC\x10\x53\x56\x8B\xF1\xD9\x46\x08\x57\x8B\x7D"},
    {kDrawImageBox, "\x55\x8B\xEC\x6A\xFF\x68\xD1\x70\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kPlaySample, "\x55\x8B\xEC\x83\xB9\xB4\x04\x00\x00\x00\x74\x22\x8B\x89\xB4\x04"},
    {kMarkAllDirty, "\x53\x56\x8B\xF1\x8B\x06\x8B\x50\x44\x57\xFF\xD2\x8B\x46\x08\x8D"},
};

// ------------------------------------------------------------- mod state (main thread)
Events g_events;
bool g_starting = false;        // inside StartDuel's ShowBoard call
void* g_own = nullptr;          // Board* made by StartDuel, compared but never trusted
bool g_skippedLostFocus = false;
uint32_t g_seed = 0;
DuelRules g_rules;
bool g_duel = false;            // our board is there, with g_rules

void* g_loadingLogic = nullptr; // LogicMgr* between InitLevel and its first turn

bool g_drewOverlay = false;
unsigned g_drawCalls = 0;

// ------------------------------------------------------------- game objects
// Pointers are read again on every use: the game replaces them between levels.
void* App() { return *reinterpret_cast<void**>(kAppPtr); }
void* Board() {
    void* app = App();
    return app ? At<void*>(app, 0x7B8) : nullptr;
}
void* Logic() {
    void* board = Board();
    return board ? At<void*>(board, 0x154) : nullptr;
}
bool Owned(void* board) { return g_duel && board && (g_starting || board == g_own); }
bool OwnedLogic(void* logic) { return Owned(At<void*>(logic, 0x104)); }
bool Replaying(void* logic) { return At<uint8_t>(logic, 0xF5) != 0; }
int StateOf(void* logic) { return At<int>(logic, 4); }

// Position in this list is the peg id: it is in level-file order and cleared
// pegs stay in it. A cleared peg can come back (Flippers), so nothing here is
// remembered between calls. f(id, PhysObj*, PegInfo*)
template <class F> void ForEachPeg(void* logic, F f) {
    void* head = At<void*>(logic, 0x344);
    if (!head) return;
    uint16_t id = 0;
    for (void* n = At<void*>(head, 0); n != head; n = At<void*>(n, 0), ++id) {
        void* peg = At<void*>(n, 8);
        if (void* info = At<void*>(peg, 0xD0)) f(id, peg, info);
    }
}
bool Cleared(void* peg, void* info) { return At<uint8_t>(info, 0x14) || !At<uint8_t>(peg, 0x25); }
void Position(void* peg, float (&xy)[2]) { CallVirtual(peg, 0x74, &xy[0]); }

std::vector<void*> BluePegs(void* logic) {
    std::vector<void*> blue;
    ForEachPeg(logic, [&](uint16_t, void* peg, void* info) {
        if (At<int>(info, 0x10) == Blue && !Cleared(peg, info)) blue.push_back(peg);
    });
    return blue;
}

// std::shuffle and the distributions may differ between library versions; the
// engine itself may not, so pick with plain arithmetic.
void Shuffle(std::vector<void*>& v, std::mt19937& rng) {
    for (size_t i = v.size(); i > 1; --i) std::swap(v[i - 1], v[rng() % i]);
}

// The game would write these boards into the profile's statistics and the
// Quick Play save.
void ProtectProfile(void* board) {
    At<uint8_t>(board, 0x120) = 0;  // nothing to save when leaving
    At<uint8_t>(board, 0x11F) = 1;  // shot statistics already counted
}

// Our C++ exceptions must never unwind through the game's frames.
template <class F> void NoThrow(F f) noexcept {
    try { f(); } catch (...) {}
}
void Fire(void (*event)()) noexcept {
    if (event) NoThrow(event);
}

// ------------------------------------------------------------- hooks: frame and drawing
void(__fastcall* oUpdateFrames)(void*, void*);
void __fastcall hUpdateFrames(void* app, void*) {
    // A minimized game stands still. The other player of a Duel should not have to wait.
    uint8_t& minimized = At<uint8_t>(app, 0x4CF);
    const uint8_t was = Owned(Board()) ? std::exchange(minimized, uint8_t(0)) : uint8_t(0);
    meter::Time tick(meter::Tick);
    oUpdateFrames(app, nullptr);
    meter::Time ours(meter::Ours);
    if (was && !minimized) minimized = was;
    if (g_own && Board() != g_own) {    // the player left it
        g_own = nullptr;
        if (std::exchange(g_duel, false)) Fire(g_rules.closed);
    }
    if (g_own && g_duel) Fire(g_rules.frame);
    Fire(g_events.onFrame);
}

bool(__fastcall* oDrawScreen)(void*, void*);
bool __fastcall hDrawScreen(void* widgets, void*) {
    // Without changes on screen the game presents nothing. Redraw everything
    // while the overlay is up, and look every 100 ms whether it wants to be.
    static DWORD lastProbe = 0;
    if (g_events.onDraw) {
        const DWORD now = GetTickCount();
        void* app = App();
        const bool minimized = app && IsIconic(At<HWND>(app, 0x350));       // nobody would see it
        if (!minimized && (g_drewOverlay || now - lastProbe >= 100)) {
            lastProbe = now;
            Call(kMarkAllDirty, widgets);
        }
    }
    meter::Time drawing(meter::Drawing);
    const bool drew = oDrawScreen(widgets, nullptr);
    if (drew) meter::g_meter.Picture();
    else meter::g_meter.NothingNew();
    return drew;
}

// In full screen the game fills the bars beside its picture itself, from the picture's edge to the
// edge of the screen. It asks the window where the picture is, and a minimized one is at -32000: the
// bar then begins 30000 pixels to the left, and the game writes in front of the screen's memory. The
// window can get there at any time, another program moves it, so the answer itself is looked at.
bool PictureFits(int origin, int left, int width, int screen) {
    return origin > -30000 && origin + left >= 0 && origin + left + width <= screen;
}
BOOL __stdcall WindowPlace(HWND window, POINT* p) {
    const BOOL ok = (*reinterpret_cast<BOOL(__stdcall**)(HWND, POINT*)>(kClientToScreen))(window, p);
    void* app = App();
    void* dd = app ? At<void*>(app, 0x36C) : nullptr;
    if (!dd || At<uint8_t>(dd, 0xCE4) || !At<uint8_t>(dd, 0x9C)) return ok;     // in a window, or without bars
    if (!PictureFits(p->x, At<int>(dd, 0xB0), At<int>(dd, 0xB8), At<int>(dd, 0xA0))) *p = {0, 0};   // full screen begins there
    return ok;
}
const void* g_windowPlace = reinterpret_cast<const void*>(&WindowPlace);
bool SetShowPlace(bool ours) {
    const uint32_t mine = reinterpret_cast<uint32_t>(&g_windowPlace);
    const uint32_t from = ours ? kClientToScreen : mine, to = ours ? mine : kClientToScreen;
    auto* at = reinterpret_cast<uint8_t*>(kShowPlace);
    if (at[0] != 0xFF || at[1] != 0x15 || memcmp(at + 2, &from, 4) != 0) return false;
    DWORD was;
    if (!VirtualProtect(at + 2, 4, PAGE_EXECUTE_READWRITE, &was)) return false;
    memcpy(at + 2, &to, 4);
    VirtualProtect(at + 2, 4, was, &was);
    FlushInstructionCache(GetCurrentProcess(), at, 6);
    return true;
}

void(__fastcall* oFlushOverlays)(void*, void*, int);
void __fastcall hFlushOverlays(void* widgets, void*, int layer) {
    oFlushOverlays(widgets, nullptr, layer);
    void* current = At<void*>(widgets, 0x58);
    if (layer != kLastLayer || !current || !g_events.onDraw) return;
    meter::Time ours(meter::Ours);
    alignas(8) uint8_t copy[0x80] = {};     // Sexy::Graphics is 0x68 bytes
    Call<void*>(kGraphicsCopy, copy, static_cast<const void*>(current));
    Call(kSetDrawMode, copy, 0);
    const unsigned before = g_drawCalls;
    NoThrow([&] { g_events.onDraw(copy); });
    g_drewOverlay = g_drawCalls != before;
    Call(kGraphicsDtor, copy);
}

// ------------------------------------------------------------- hooks: focus
// Losing focus pauses the board. Ours must keep running, and the
// matching GotFocus must not undo a pause that an open dialog asked for.
void(__fastcall* oLostFocus)(void*, void*);
void __fastcall hLostFocus(void* app, void*) {
    if (Owned(Board())) { g_skippedLostFocus = true; return; }
    oLostFocus(app, nullptr);
}
void(__fastcall* oGotFocus)(void*, void*);
void __fastcall hGotFocus(void* app, void*) {
    const bool skipped = std::exchange(g_skippedLostFocus, false);
    if (skipped && !At<void*>(app, 0x7BC)) { At<uint8_t>(app, 0x799) = 1; return; }
    oGotFocus(app, nullptr);
}

// ------------------------------------------------------------- hooks: level setup
// The settings of a Duel, on a new board. The game has just given both players 6 balls and no points,
// and says how many green pegs come after the first (+24): one is hit before the next appears.
void ApplyRules(void* logic) {
    void* board = At<void*>(logic, 0x104);
    void* panel = At<void*>(board, 0x14C);
    At<int>(logic, 0x24) = g_rules.greens > 1 ? g_rules.greens - 1 : 0;
    if (g_rules.balls != At<int>(logic, 0x17C)) {
        At<int>(logic, 0x17C) = At<int>(logic, 0x180) = g_rules.balls;
        Call(kFillTube, panel, 0);
        Call(kDropIntoTube, panel, g_rules.balls);
    }
    if (g_rules.points[0] || g_rules.points[1]) {
        for (size_t p = 0; p < 2; ++p) At<int>(logic, 0x174 + 4 * p) = g_rules.points[p];
        At<int>(board, 0xE0) = g_rules.points[0];   // the board's own copy of player 1's
        Call(kShowScores, panel);
    }
}

void(__fastcall* oInitLevel)(void*, void*, int, int, int);
void __fastcall hInitLevel(void* logic, void*, int a, int b, int keepPegs) {
    const bool fresh = (keepPegs & 0xFF) == 0;
    if (fresh) g_loadingLogic = logic;
    if (!fresh || !OwnedLogic(logic)) return oInitLevel(logic, nullptr, a, b, keepPegs);
    // hPickOrange seeds the shared generator; give the game its own state back
    // afterwards so later luck (such as the coin flip) stays random.
    uint8_t saved[kRngSize];
    void* rng = reinterpret_cast<void*>(kRng);
    memcpy(saved, rng, kRngSize);
    int& last = *reinterpret_cast<int*>(kLastStarter);
    int& runs = *reinterpret_cast<int*>(kStarterRuns);
    const int lastBefore = last, runsBefore = runs;
    last = 1 - g_rules.first;               // nobody begins twice in a row, whatever the dice say
    runs = 1;
    oInitLevel(logic, nullptr, a, b, keepPegs);
    last = lastBefore;
    runs = runsBefore;
    At<uint8_t>(logic, 0x21) = 1;           // the rules have been shown: they would wait for a click
    ApplyRules(logic);
    memcpy(rng, saved, kRngSize);
}

void(__fastcall* oPickOrange)(void*, void*);
void __fastcall hPickOrange(void* logic, void*) {
    if (OwnedLogic(logic)) {
        Call(kSeedRng, reinterpret_cast<void*>(kRng), g_seed);
        if (const int oranges = g_rules.oranges ? g_rules.oranges() : 0) At<int>(logic, 0x130) = oranges;
    }
    oPickOrange(logic, nullptr);
}

// The game picks purple and green from a set sorted by memory address, which
// differs between PCs, so on our board pick them in level order instead.
void(__fastcall* oPickPurple)(void*, void*);
void __fastcall hPickPurple(void* logic, void*) {
    if (!OwnedLogic(logic)) return oPickPurple(logic, nullptr);
    NoThrow([&] {
        std::vector<void*> blue = BluePegs(logic);
        if (blue.empty()) return;
        void*& current = At<void*>(logic, 0x170);
        if (current) {
            void* info = At<void*>(current, 0xD0);
            if (info && At<int>(info, 0x10) == Purple && !At<uint8_t>(info, 0x14))
                Call(kSetPegType, current, static_cast<int>(Blue));
        }
        std::mt19937 rng(g_rules.draw(Purple));
        void* peg = blue[rng() % blue.size()];
        Call<void*>(kAssignPegPtr, &current, peg);
        Call(kSetPegType, peg, static_cast<int>(Purple));
        if (StateOf(logic) != 0) Call(kPegEffect, At<void*>(peg, 0xD0), 2);
    });
}

void(__fastcall* oPickGreen)(void*, void*);
void __fastcall hPickGreen(void* logic, void*) {
    if (!OwnedLogic(logic)) return oPickGreen(logic, nullptr);
    if (g_rules.greens < 1) return;
    NoThrow([&] {
        constexpr float kLowest = 370.0f;   // the game's own limit
        const std::vector<void*> blue = BluePegs(logic);
        bool there = false;                 // one at a time
        ForEachPeg(logic, [&](uint16_t, void* peg, void* info) {
            there |= At<int>(info, 0x10) == Green && !Cleared(peg, info);
        });
        if (there) return;
        std::vector<void*> pool;
        for (void* peg : blue) {
            float xy[2] = {0, 0};
            Position(peg, xy);
            if (xy[1] < kLowest) pool.push_back(peg);
        }
        if (pool.empty())
            for (void* peg : blue)
                if (At<uint8_t>(At<void*>(peg, 0xD0), 0x15)) pool.push_back(peg);
        std::mt19937 rng(g_rules.draw(Green));
        Shuffle(pool, rng);
        if (pool.empty()) return;
        Call(kSetPegType, pool[0], static_cast<int>(Green));
        if (StateOf(logic) != 0) Call(kPegEffect, At<void*>(pool[0], 0xD0), 2);
    });
}

// Which peg colors and tutorials appear depends on the player's progress.
int(__fastcall* oProgress)(void*, void*);
int __fastcall hProgress(void* app, void*) {
    return Owned(Board()) ? kLastLevelProgress : oProgress(app, nullptr);
}
bool(__fastcall* oIsNewestLevel)(void*, void*);
bool __fastcall hIsNewestLevel(void* app, void*) {
    return Owned(Board()) ? false : oIsNewestLevel(app, nullptr);
}

void(__fastcall* oCharacterPicker)(void*, void*);
void __fastcall hCharacterPicker(void* logic, void*) {
    if (!OwnedLogic(logic)) return oCharacterPicker(logic, nullptr);
    At<uint8_t>(logic, 0x100) = 0;          // what the game does without a dialog
    Call(kSetState, logic, static_cast<int>(CharacterDialog));
}

// Puts a value of the game back, however its function ends.
struct Restore {
    explicit Restore(int& v) : value(v), old(v) {}
    ~Restore() { value = old; }
    Restore(const Restore&) = delete;
    Restore& operator=(const Restore&) = delete;
    int& value;
    const int old;
};

// The game takes the characters, the names and the computer opponent from the player's profile.
void(__fastcall* oChooseCharacters)(void*, void*, int);
void __fastcall hChooseCharacters(void* board, void*, int again) {
    void* player = At<void*>(At<void*>(board, 0xB0), 0x878);
    if (!Owned(board) || !player) return oChooseCharacters(board, nullptr, again);
    int* const last = reinterpret_cast<int*>(kLastCharacters);
    const Restore one(At<int>(player, 0x40)), two(At<int>(player, 0x44)), computer(At<int>(player, 0x4C)),
                  lastOne(last[0]), lastTwo(last[1]);
    At<int>(player, 0x40) = g_rules.character[0];
    At<int>(player, 0x44) = g_rules.character[1];
    At<uint8_t>(player, 0x4C) = 0;
    oChooseCharacters(board, nullptr, again);
    void* logic = At<void*>(board, 0x154);
    for (size_t i = 0; i < 2; ++i) {
        const std::string& name = g_rules.names[i];
        Call(kSetText, &At<uint8_t>(logic, 0x18C + i * 0x1C), name.c_str(), name.size());
    }
}

void(__fastcall* oBoardReset)(void*, void*);
void __fastcall hBoardReset(void* board, void*) {
    const bool owned = Owned(board);
    oBoardReset(board, nullptr);
    if (owned) ProtectProfile(board);       // also restarted from the game's own menu: it says `ready` again
}

// ------------------------------------------------------------- hooks: playing
void(__fastcall* oBoardButton)(void*, void*, int);
void __fastcall hBoardButton(void* listener, void*, int id) {
    void* board = static_cast<uint8_t*>(listener) - 0x88;
    if (id == 1 && Owned(board)) return;    // Instant Replay, which also offers Undo
    if (id == 0 && Owned(board) && g_loadingLogic) return;  // the options would hold up the level
    oBoardButton(listener, nullptr, id);
}

void(__fastcall* oBoardChar)(void*, void*, int);
void __fastcall hBoardChar(void* board, void*, int c) {
    // The game listens for typed cheat words. One turns on Flippers and marks
    // the player's profile. Space would pause.
    if (Owned(board)) return;
    oBoardChar(board, nullptr, c);
}

void(__fastcall* oUpdateFiring)(void*, void*);
void __fastcall hUpdateFiring(void* logic, void*) {
    if (OwnedLogic(logic)) NoThrow([&] { g_rules.firing(logic); });
    oUpdateFiring(logic, nullptr);
}

int(__fastcall* oBeginShot)(void*, void*, int);
int __fastcall hBeginShot(void* logic, void*, int replayPoint) {
    if (!Replaying(logic) && OwnedLogic(logic)) Fire(g_rules.shot);
    return oBeginShot(logic, nullptr, replayPoint);
}

// The balls are gone. Without an orange peg (+18) the game now says "No Orange -25%", and takes the
// points soon after in UpdatePostShot. If that is not to be, it hears that there was one.
void(__fastcall* oEndShot)(void*, void*);
void __fastcall hEndShot(void* logic, void*) {
    if (OwnedLogic(logic) && !g_rules.missCosts) At<uint8_t>(logic, 0x18) = 1;
    // The Shot Extender (+F8) gives another ball first, and the shot ends a second time. Not in Fever (+F6).
    const bool more = At<uint8_t>(logic, 0xF8) && !At<uint8_t>(logic, 0xF6);
    if (OwnedLogic(logic) && !Replaying(logic) && !more) Fire(g_rules.ended);
    oEndShot(logic, nullptr);
}

// Duel's bucket gives only points. With this rule it also gives the ball back, and the game is told
// not to change players. The game says that it caught a ball (+19) once in each shot, and only if
// that shot has hit a peg. If the last orange peg is gone it never gets here: the Duel has ended.
void __fastcall hDoLevelDone(void* logic, void*);
void(__fastcall* oFinishTurn)(void*, void*, int);
void __fastcall hFinishTurn(void* logic, void*, int change) {
    if (OwnedLogic(logic) && g_rules.goAgain && (change & 0xFF) && !Replaying(logic) && At<uint8_t>(logic, 0x19)) {
        ++At<int>(logic, At<int>(logic, 0x128) == 1 ? 0x180 : 0x17C);
        change = 0;
        Fire(g_rules.again);
    } else if (OwnedLogic(logic) && !Replaying(logic) && g_rules.decided && g_rules.decided()) {
        hDoLevelDone(logic, nullptr);
        return;
    }
    oFinishTurn(logic, nullptr, change);
}

void(__fastcall* oBeginTurn2)(void*, void*);
void __fastcall hBeginTurn2(void* logic, void*) {
    // The game has just set the bucket's speed for this turn, which it then reaches step by step.
    if (OwnedLogic(logic) && g_rules.bucket) At<int>(logic, 0x134) = g_rules.bucket;
    oBeginTurn2(logic, nullptr);
    if (Replaying(logic) || StateOf(logic) != PreShot) return;
    const bool loading = g_loadingLogic == logic;
    if (OwnedLogic(logic)) Fire(loading ? g_rules.ready : g_rules.turn);
    if (loading) g_loadingLogic = nullptr;
}

void(__fastcall* oDoLevelDone)(void*, void*);
void __fastcall hDoLevelDone(void* logic, void*) {
    if (Replaying(logic) || !OwnedLogic(logic)) return oDoLevelDone(logic, nullptr);
    Call(kSetState, logic, static_cast<int>(LevelDone));    // the original also writes scores and statistics to the profile
    Fire(g_rules.over);
}

void(__fastcall* oUpdateLevelDone)(void*, void*);
void __fastcall hUpdateLevelDone(void* logic, void*) {
    if (!OwnedLogic(logic)) oUpdateLevelDone(logic, nullptr);   // else: no dialog, wait
}

void(__fastcall* oTutorial)(void*, void*, int);
void __fastcall hTutorial(void* logic, void*, int which) {
    if (!OwnedLogic(logic)) oTutorial(logic, nullptr, which);
}

// ------------------------------------------------------------- install
struct Hook { uint32_t target; void* detour; void** original; uint8_t patched[5]; bool enabled; };
#define PVP_HOOK(name) {k##name, reinterpret_cast<void*>(&h##name), reinterpret_cast<void**>(&o##name), {}, false}
Hook g_hooks[] = {
    PVP_HOOK(UpdateFrames), PVP_HOOK(DrawScreen), PVP_HOOK(FlushOverlays), PVP_HOOK(LostFocus),
    PVP_HOOK(GotFocus), PVP_HOOK(InitLevel), PVP_HOOK(PickOrange), PVP_HOOK(PickPurple),
    PVP_HOOK(PickGreen), PVP_HOOK(Progress), PVP_HOOK(IsNewestLevel), PVP_HOOK(CharacterPicker),
    PVP_HOOK(ChooseCharacters), PVP_HOOK(BoardReset), PVP_HOOK(BoardButton), PVP_HOOK(BoardChar), PVP_HOOK(BeginTurn2),
    PVP_HOOK(BeginShot), PVP_HOOK(FinishTurn), PVP_HOOK(EndShot), PVP_HOOK(DoLevelDone), PVP_HOOK(UpdateLevelDone),
    PVP_HOOK(UpdateFiring), PVP_HOOK(Tutorial),
};
#undef PVP_HOOK

void DisableHook(Hook& h) {
    // If someone hooked on top of us, restoring the bytes would cut them
    // off. Our function then stays as a harmless pass-through.
    if (h.enabled && memcmp(reinterpret_cast<void*>(h.target), h.patched, 5) == 0 &&
        MH_DisableHook(reinterpret_cast<void*>(h.target)) == MH_OK)
        h.enabled = false;
}

bool Matches(const Signature& s, const uint8_t* code) {
    // Another mod's hook replaces the first five bytes with a jump. That
    // is fine to share; the rest must still be the function we expect.
    const size_t skip = code[0] == 0xE9 ? 5 : 0;
    return memcmp(code + skip, s.bytes + skip, kSignatureSize - skip) == 0;
}

bool ImageIsMapped() {
    for (uint32_t a = kImageBase; a < kImageBase + kImageSize;) {
        MEMORY_BASIC_INFORMATION m;
        if (!VirtualQuery(reinterpret_cast<void*>(a), &m, sizeof m)) return false;
        if (m.State != MEM_COMMIT || (m.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
        a = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(m.BaseAddress) + m.RegionSize);
    }
    return true;
}

} // namespace

// Exposed for tests/test_game.cpp. `image` is the game as laid out in memory.
bool CheckImage(const uint8_t* image, std::string& error) {
    const auto u32 = [&](uint32_t offset) {
        uint32_t v;
        memcpy(&v, image + offset, 4);
        return v;
    };
    const uint32_t pe = u32(0x3C);
    if (image[0] != 'M' || image[1] != 'Z' || pe > 0x800 || u32(pe) != 0x4550 ||
        u32(pe + 8) != kTimestamp || u32(pe + 0x50) != kImageSize) {
        error = "This is not Peggle Deluxe 1.01.";
        return false;
    }
    for (const Signature& s : kSignatures) {
        if (!Matches(s, image + (s.address - kImageBase))) {
            char text[80];
            wsprintfA(text, "Peggle's code is different from version 1.01 (at %X).", s.address);
            error = text;
            return false;
        }
    }
    return true;
}

void Uninstall() {
    g_events = Events();
    g_drewOverlay = g_duel = false;
    for (Hook& h : g_hooks) DisableHook(h);
    SetShowPlace(false);
    UninstallMenuButton();
    // Trampolines are kept: the game may still be running inside one.
}

bool Install(const Events& ev, std::string& error) {
    if (!ImageIsMapped()) { error = "This program is not Peggle Deluxe."; return false; }
    if (!CheckImage(reinterpret_cast<const uint8_t*>(kImageBase), error)) return false;
    const MH_STATUS init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) {
        error = std::string("The hook library did not start: ") + MH_StatusToString(init);
        return false;
    }
    MH_STATUS status = MH_OK;
    for (Hook& h : g_hooks) {
        void* target = reinterpret_cast<void*>(h.target);
        status = MH_CreateHook(target, h.detour, h.original);
        if (status == MH_ERROR_ALREADY_CREATED) status = MH_OK;     // installed before
        if (status == MH_OK) status = MH_QueueEnableHook(target);
        if (status != MH_OK) break;
    }
    g_events = ev;                          // hooks may run before ApplyQueued returns
    if (status == MH_OK) status = MH_ApplyQueued();
    if (status != MH_OK) {
        g_events = Events();
        for (Hook& h : g_hooks) MH_DisableHook(reinterpret_cast<void*>(h.target));
        error = std::string("Peggle could not be hooked: ") + MH_StatusToString(status);
        return false;
    }
    for (Hook& h : g_hooks) {
        memcpy(h.patched, reinterpret_cast<void*>(h.target), 5);
        h.enabled = true;
    }
    SetShowPlace(true);
    return true;
}

// ------------------------------------------------------------- level and board
bool InLevel() {
    void* board = Board();
    void* logic = Logic();
    if (!logic || At<int>(logic, 0x348) <= 0) return false;
    const int mode = At<int>(board, 0xB4);
    return mode >= 1 && mode <= 4;          // not the editor or a replay
}

bool HasPlayer() { return App() && At<void*>(App(), 0x878); }

// Call from onFrame only: it destroys the current board.
bool StartDuel(const LevelRef& level, const DuelRules& rules) {
    if (rules.names[0].empty() || rules.names[1].empty()) return false;
    void* app = App();
    if (!app || level.stage < 0 || level.stage > 10 || level.level < 0 || level.level > 4) return false;
    if (!At<void*>(app, 0x878)) return false;               // no player profile yet
    // Still on the loading screen, or on a screen we do not know how to leave.
    if (!Board() && !At<void*>(app, 0x7CC) && !At<void*>(app, 0x7C8)) return false;
    // Close open dialogs the way the game does before changing screens.
    for (int i = 0; i < 16 && At<int>(app, 0x32C) > 0; ++i) {
        void* head = At<void*>(app, 0x328);
        const int id = At<int>(At<void*>(head, 0), 0xC);
        // The Replays tip runs its own loop, and its caller may open a replay
        // board over ours once it closes. The game waits for it too (4294F0).
        if (id == 0xE) return false;
        CallVirtual(app, 0x134, id);
    }
    if (At<int>(app, 0x32C) > 0) return false;

    g_seed = level.seed;
    g_own = nullptr;
    g_duel = true;
    g_rules = rules;
    At<int>(app, 0x760) = kDuel;
    At<int>(app, 0x764) = level.stage;
    At<int>(app, 0x768) = level.level;
    g_starting = true;
    Call(kShowBoard, app, 0, 1);
    g_starting = false;
    g_own = Board();
    if (!g_own) { g_duel = false; return false; }
    ProtectProfile(g_own);
    // The new board is not paused. If the window is in the background, the
    // next GotFocus has nothing to undo.
    g_skippedLostFocus = !At<uint8_t>(app, 0x4D2);
    return true;
}
void* DuelBoard() {
    void* board = g_duel ? g_own : nullptr;
    return board && board == Board() ? board : nullptr;
}
bool DuelLoading() { return g_loadingLogic != nullptr; }
void RunFrame() { Fire(g_events.onFrame); }

// The game keeps a list of stages (app+858: vector at +10), each with its levels (vector at
// +5C). A level knows its own place, which tells whether we read the right thing.
std::string LevelName(int stage, int level) {
    if (stage < 0 || stage >= kStages || level < 0 || level >= kStageLevels) return {};
    const auto item = [](void* owner, size_t vector, int count, int i) -> void* {
        void** const first = owner ? At<void**>(owner, vector) : nullptr;
        return first && At<void**>(owner, vector + 4) - first == count ? first[i] : nullptr;
    };
    void* app = App();
    void* info = item(item(app ? At<void*>(app, 0x858) : nullptr, 0x10, kStages, stage), 0x5C, kStageLevels, level);
    if (!info || At<uint32_t>(info, 0) != kLevelInfoVtable || At<int>(info, 0xC) != level || At<int>(info, 0x10) != stage)
        return {};
    const uint32_t size = At<uint32_t>(info, 0x44), capacity = At<uint32_t>(info, 0x48);    // std::string at +30
    if (size > 40 || size > capacity) return {};
    const char* text = capacity < 16 ? &At<char>(info, 0x34) : At<const char*>(info, 0x34);
    return text ? std::string(text, size) : std::string();
}

// Call from onFrame only.
void LeaveLevel() {
    void* board = Board();
    if (!board || board != g_own) return;
    g_own = nullptr;                        // our own doing, not an abort
    Call(kDoToMenu, App());
    if (Board() == board) g_own = board;
    else g_duel = false;
}

// ------------------------------------------------------------- drawing
namespace {
// The game's std::string (Visual C++ 2005). Ours has another layout.
struct GString {
    uint32_t unused;
    union { char inside[16]; const char* outside; };
    uint32_t size, capacity;
};
static_assert(sizeof(GString) == 0x1C, "must match the game's string");

struct GColor { int r, g, b, a; };
void SetColor(void* g, uint32_t argb) {
    const GColor c = {static_cast<int>(argb >> 16 & 255), static_cast<int>(argb >> 8 & 255),
                      static_cast<int>(argb & 255), static_cast<int>(argb >> 24)};
    Call(kSetColor, g, &c);                 // copies it
}

// Text the game can draw: its string type, without characters its fonts lack.
struct GameText {
    explicit GameText(const std::string& s) : text(s) {
        for (char& c : text) {
            if (c == '\\') c = '/';
            else if (c == '|') c = '!';
            else if (c < 32 || c > 126) c = '?';
        }
        string.size = static_cast<uint32_t>(text.size());
        if (string.size < sizeof string.inside) {
            memcpy(string.inside, text.data(), string.size);
            string.capacity = sizeof string.inside - 1;
        } else {
            string.outside = text.c_str();
            string.capacity = string.size;
        }
    }
    GameText(const GameText&) = delete;
    GameText& operator=(const GameText&) = delete;
    std::string text;
    GString string = {};
};

// In the order of TextSize. `style` picks the button font's colors.
struct FontInfo { uint32_t global; int style; };
const FontInfo kFonts[] = {
    {0x6503EC, -1},     // FONT_OVERLOAD10OUTLINE
    {kFont, -1},
    {0x650178, -1},     // FONT_PLAINOUTLINE
    {0x650330, -1},     // FONT_OVERLOAD16OUTLINE
    {0x6501D0, -1},     // FONT_OVERLOAD24OUTLINE
    {0x64FFD4, -1},     // FONT_OVERLOAD24GRAD1
    {0x650308, 3}, {0x650308, 4}, {0x650308, 5},            // FONT_BUTTON
    {0x650308, 0x0D}, {0x650308, 0x0F}, {0x650308, 0x10},
};
// The large buttons' font has a space that is hardly wider than the gap between two letters.
std::string Spaced(const std::string& s, TextSize size) {
    if (size != TextSize::Button && size != TextSize::ButtonOver && size != TextSize::ButtonDown) return s;
    std::string wide;
    for (const char c : s) wide.append(c == ' ' ? 2 : 1, c);
    return wide;
}
bool IsButtonFont(TextSize size) { return kFonts[static_cast<size_t>(size)].style >= 0; }
// Null until loading finishes; the medium font stands in for a missing one.
void* FontFor(TextSize size) {
    void* font = *reinterpret_cast<void**>(kFonts[static_cast<size_t>(size)].global);
    return font ? font : *reinterpret_cast<void**>(kFont);
}

struct GRect { int x, y, w, h; };
// In the order of Art.
struct Picture { uint32_t global; int w, h, rows; bool sliced; };
const Picture kPictures[] = {
    {0x650108, 246, 249, 1, true},      // IMAGE_DLG_DIALOGBOX
    {0x65014C, 60, 60, 1, true},        // IMAGE_DLG_BLUEFRAME
    {0x6500E4, 33, 33, 1, true},        // IMAGE_DLG_TEXTRECT
    {0x64FF88, 171, 102, 3, true},      // IMAGE_DLG_BUTTON3
    {0x650490, 120, 81, 3, true},       // IMAGE_DLG_BUTTON2
    {0x650550, 20, 160, 8, false},      // IMAGE_BALLPEG
    {0x64FFE8, 20, 20, 1, false},       // IMAGE_INT_BALL
};
constexpr uint32_t kColorBlindPegs = 0x650564;  // IMAGE_BALLPEGCB
} // namespace

void FillRect(void* g, int x, int y, int w, int h, uint32_t argb) {
    ++g_drawCalls;
    if (!g || w <= 0 || h <= 0) return;
    SetColor(g, argb);
    Call(kFillRect, g, x, y, w, h);
}

void DrawText(void* g, int x, int y, const std::string& s, uint32_t argb, TextSize size) {
    ++g_drawCalls;
    void* font = FontFor(size);
    if (!g || !font || s.empty()) return;
    const GameText text(Spaced(s, size));
    if (IsButtonFont(size) && font == *reinterpret_cast<void**>(kFonts[static_cast<size_t>(TextSize::Button)].global))
        reinterpret_cast<void(__cdecl*)(int)>(kButtonColors)(kFonts[static_cast<size_t>(size)].style);
    Call(kSetFont, g, font);
    SetColor(g, argb);
    Call(kDrawString, g, &text.string, x, y + At<int>(font, 4)); // baseline
}

int TextWidth(const std::string& s, TextSize size) {
    if (s.empty()) return 0;
    void* font = FontFor(size);
    // Only the measuring routine we have checked. Without it, guess wide.
    if (!font || (*static_cast<uint32_t**>(font))[0x1C / 4] != kStringWidth)
        return static_cast<int>(s.size()) * (size == TextSize::Title || size == TextSize::Huge ? 18 : 11);
    const GameText text(Spaced(s, size));
    return Call<int>(kStringWidth, font, &text.string);
}

bool DrawArt(void* g, Art art, int row, int x, int y, int w, int h, uint32_t tint) {
    const Picture& p = kPictures[static_cast<size_t>(art)];
    uint32_t global = p.global;
    if (art == Art::Peg && *reinterpret_cast<uint8_t*>(kColorBlind)) global = kColorBlindPegs;
    // Read again every time: the game may reload its pictures.
    void* image = *reinterpret_cast<void**>(global);
    if (!g || !image || At<int>(image, 0x24) != p.w || At<int>(image, 0x28) != p.h) return false;
    if (row < 0 || row >= p.rows || w <= 0 || h <= 0) return false;
    const int rowH = p.h / p.rows;
    // The game keeps the corners (a third each) and repeats the rest, so a target
    // smaller than two corners comes out wrong, and so does a button of another height.
    if (p.sliced && (w < p.w / 3 * 2 || h < rowH / 3 * 2 || (p.rows > 1 && h != rowH))) return false;

    ++g_drawCalls;
    const GRect from = {0, row * rowH, p.w, rowH}, to = {x, y, w, h};
    const bool tinted = tint != 0xFFFFFFFF;
    Call(kSetColorize, g, static_cast<int>(tinted)); // without it pictures ignore the color
    if (tinted) SetColor(g, tint);
    if (p.sliced) Call(kDrawImageBox, g, &from, &to, image);
    else if (w == p.w && h == rowH) Call(kDrawImagePart, g, image, x, y, &from);
    else Call(kDrawImageScaled, g, image, &to, &from);
    Call(kSetColorize, g, 0);
    return true;
}

void PlayClick() {
    const int id = *reinterpret_cast<int*>(kClickSound);
    if (App() && id > 0) Call(kPlaySample, App(), id);
}

// The same arithmetic as the game's own mouse mapping (53E3F0), which the display
// mod adjusts too. Only reads, so it is safe inside the window procedure.
namespace {
bool Shown(GRect& to, GRect& from) {
    void* widgets = App() ? At<void*>(App(), 0x320) : nullptr;
    if (!widgets) return false;
    to = At<GRect>(widgets, 0xBC); from = At<GRect>(widgets, 0xCC);
    return from.w > 0 && from.h > 0;
}
} // namespace

bool MouseToScreen(int clientX, int clientY, int& x, int& y) {
    GRect to, from;
    if (!Shown(to, from)) return false;
    x = MulDiv(clientX - from.x, to.w, from.w) + to.x;
    y = MulDiv(clientY - from.y, to.h, from.h) + to.y;
    return true;
}

bool MouseToScreen(int clientX, int clientY, double& x, double& y) {
    GRect to, from;
    if (!Shown(to, from)) return false;
    x = static_cast<double>(clientX - from.x) * to.w / from.w + to.x;
    y = static_cast<double>(clientY - from.y) * to.h / from.h + to.y;
    return true;
}

bool FeverShowing() {
    void* logic = Logic();
    return logic && Owned(Board()) && At<uint8_t>(logic, 0xF6) && StateOf(logic) != LevelDone;
}

// ------------------------------------------------------------- the main menu's Duel button
// The word is painted twice: on the menu's right panel, which is all there is to see
// while the button is not lit, and on the button's own picture, drawn over the panel
// when it is. So the button draws itself as always, and then we cover the word with
// the glass from either side of it, taken from whichever picture shows, and write our
// own. That keeps its place, its looks, its sound and the way it moves with the menu.
namespace {
const Signature kMenuSignatures[] = {
    {kClipRect, "\x55\x8B\xEC\x83\xEC\x20\x56\x8B\xF1\xD9\x46\x08\xDA\x45\x08\xE8"},
    {kMenuDepress, "\x55\x8B\xEC\x6A\xFF\x68\x18\x4B\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kDrawButton, "\x55\x8B\xEC\x6A\xFF\x68\xD4\xE5\x5C\x00\x64\xA1\x00\x00\x00\x00"},
};
constexpr int kDuelId = 2;
constexpr int kDuelW = 199, kDuelH = 115;           // one look; the picture has two, one above the other
constexpr int kPanelW = 264, kPanelH = 600;
constexpr GRect kWord = {60, 32, 92, 54};           // the old word and its glow
constexpr int kSlices = 23;                         // of the cover, for a smooth change from left to right
// Peggle writes its menu with this mix of capitals and small letters. The places
// bring the letters closer together than the font does, or the word would not fit.
constexpr char kNewWord[] = "MULTIPLAYeR";
constexpr int kLetterX[] = {21, 41, 58, 66, 82, 89, 104, 116, 128, 144, 158};
// The face on the font sheet is 19 pixels high. QUICK PLAY on the glass
// is 29. Scale the letters only in height and keep the same centre line.
constexpr int kInkH = 19, kLetterH = 29, kLetterTop = 44, kLetterY = kLetterTop + 31;
constexpr int kBands = kInkH;                      // one colour per row of the original face
struct WordColors { uint32_t top, bottom, outline, glow; };
constexpr WordColors kWordColors[2] = {{0xECF252, 0x82DE34, 0x08543A, 0x72CE36}, {0xFFFFEC, 0xC4FA3C, 0x0AA014, 0xECFF78}};

// Another mod may still call our hooks after teardown. In that case, both pass
// straight through. Installation can happen while the main menu is drawing.
std::atomic<bool> g_menuStopped{false};
bool g_duelRenamed = false; // drawn at least once, so the button says what a click does
bool g_menuClick = false;

// Peggle's main menu, if it is the screen the player is using.
void* MainMenu() {
    void* app = App();
    void* menu = app ? At<void*>(app, 0x7CC) : nullptr;
    if (!menu || At<uint32_t>(menu, 0) != kMainMenuVtable || At<int>(app, 0x32C) > 0) return nullptr; // 32C: open dialogs
    for (uint32_t screen = 0x7B8; screen <= 0x7D8; screen += 4)     // boards, level select, story...
        if (screen != 0x7CC && At<void*>(app, screen)) return nullptr;
    return menu;
}

uint32_t Mix(uint32_t a, uint32_t b, int part, int whole) {
    uint32_t c = 0;
    for (int s = 0; s < 24; s += 8)
        c |= static_cast<uint32_t>(((a >> s & 255) * (whole - part) + (b >> s & 255) * part) / whole) << s;
    return c;
}

struct Glass { void* picture; int x, y; };  // where the button's top left corner is in it

// `lit`: the picture was just added on top of itself at a quarter of its strength.
void CoverDuel(void* g, const Glass& glass, int alpha, bool lit) {
    void* const picture = glass.picture;
    const int x = glass.x + kWord.x, y = glass.y + kWord.y;
    const GRect left = {x - 2, y, 2, kWord.h}, right = {x + kWord.w, y, 2, kWord.h};
    const auto draw = [&](const GRect& from, const GRect& to, uint32_t color) {
        SetColor(g, color);
        Call(kDrawImageScaled, g, picture, &to, &from);
    };
    Call(kSetColorize, g, 1);
    Call(kSetDrawMode, g, 0);
    const int w = kWord.w / kSlices;
    for (int pass = 0; pass <= (lit ? 1 : 0); ++pass) {
        if (pass) Call(kSetDrawMode, g, 1); // adds
        for (int i = 0; i < kSlices; ++i) {
            const GRect to = {kWord.x + i * w, kWord.y, w, kWord.h};
            const int part = 2 * i + 1, whole = 2 * kSlices;
            if (pass) {
                draw(left, to, 0xFF000000 | Mix(0x404040, 0, part, whole));
                draw(right, to, 0xFF000000 | Mix(0, 0x404040, part, whole));
            } else {
                // The left one first, as strong as it takes for both together to come to `alpha`.
                const int r = alpha * part / whole;
                draw(left, to, 0xFFFFFF | static_cast<uint32_t>(255 * (alpha - r) / (255 - r)) << 24);
                draw(right, to, 0xFFFFFF | static_cast<uint32_t>(r) << 24);
            }
        }
    }
    Call(kSetDrawMode, g, 0);
    Call(kSetColorize, g, 0);
}

// `light`: 0 the normal look, 255 the one under the mouse, or on the way between them.
void WriteWord(void* g, void* font, int light, bool lit) {
    static const std::vector<std::unique_ptr<GameText>> letters = [] {
        std::vector<std::unique_ptr<GameText>> all;
        for (const char* c = kNewWord; *c; ++c) all.push_back(std::make_unique<GameText>(std::string(1, *c)));
        return all;
    }();
    Call(kSetFont, g, font);
    // Graphics::DrawImage (4D7810) scales about a point in screen coordinates.
    // Move that point with each copy so the outline and glow stay round.
    At<float>(g, 0x14) = float(kLetterH) / kInkH;
    const auto write = [&](int dx, int dy, uint32_t rgb, int strength) {
        At<float>(g, 0x1C) = At<float>(g, 0xC) + float(kLetterTop + dy);
        if (lit) // a quarter brighter, like the rest of the button
            for (int s = 0; s < 24; s += 8)
                rgb = (rgb & ~(255u << s)) | std::min(255u, (rgb >> s & 255) * 5 / 4) << s;
        SetColor(g, rgb | static_cast<uint32_t>(strength) << 24);
        for (size_t i = 0; i < letters.size(); ++i)
            Call(kDrawString, g, &letters[i]->string, kLetterX[i] + dx, kLetterY + dy);
    };
    const auto between = [&](uint32_t WordColors::*color) { return Mix(kWordColors[0].*color, kWordColors[1].*color, light, 255); };
    const uint32_t above = between(&WordColors::top), below = between(&WordColors::bottom),
                   outline = between(&WordColors::outline), halo = between(&WordColors::glow);
    // Many faint copies: together they fade out like the glow of the words above and below.
    constexpr int glow[][3] = {{-7, 0, 7}, {7, 0, 7}, {0, -7, 7}, {0, 7, 7}, {-5, -5, 7}, {5, -5, 7}, {-5, 5, 7}, {5, 5, 7},
        {-5, -2, 11}, {-5, 2, 11}, {5, -2, 11}, {5, 2, 11}, {-2, -5, 11}, {2, -5, 11}, {-2, 5, 11}, {2, 5, 11},
        {-3, -3, 16}, {3, -3, 16}, {-3, 3, 16}, {3, 3, 16}, {-4, 0, 16}, {4, 0, 16}, {0, -4, 16}, {0, 4, 16}};
    constexpr int edge[][3] = {{-2, 0, 110}, {2, 0, 110}, {0, -2, 110}, {0, 2, 110}, {-1, -1, 255}, {1, -1, 255}, {-1, 1, 255}, {1, 1, 255}};
    for (const auto& d : glow) write(d[0], d[1], halo, d[2] + d[2] * light / 510);
    for (const auto& d : edge) write(d[0], d[1], outline, d[2]);
    const GRect clip = At<GRect>(g, 0x20);
    for (int i = 0; i < kBands; ++i) {
        const int top = kLetterTop + kLetterH * i / kBands, bottom = kLetterTop + kLetterH * (i + 1) / kBands;
        Call(kClipRect, g, 0, top, kDuelW, bottom - top);
        // The glass labels stay yellow at the top and turn green through
        // the middle, with a softer change again near the foot.
        constexpr int n = kBands - 1;
        write(0, 0, Mix(above, below, i * i * (3 * n - 2 * i), n * n * n), 255);
        At<GRect>(g, 0x20) = clip;
    }
}

// Every button of the game is drawn here, some of them twice for one look.
void(__fastcall* oDrawButton)(void*, void*, void*);
void __fastcall hDrawButton(void* button, void*, void* g) {
    if (g_menuStopped) return oDrawButton(button, nullptr, g);
    void* picture = *reinterpret_cast<void**>(kDuelPicture);
    void* font = *reinterpret_cast<void**>(kDuelFont);
    void* panel = *reinterpret_cast<void**>(kMenuPanel);
    bool ours = picture && font && panel && At<void*>(button, 0x120) == picture && At<int>(picture, 0x24) == kDuelW &&
                At<int>(picture, 0x28) == 2 * kDuelH && At<int>(button, 0x38) == kDuelW && At<int>(button, 0x3C) == kDuelH &&
                At<int>(panel, 0x24) == kPanelW && At<int>(panel, 0x28) == kPanelH &&
                At<int>(button, 0xD8) == kDuelW && At<int>(button, 0xDC) == kDuelH && // lit
                At<int>(button, 0xC8) * At<int>(button, 0xCC) == 0 &&   // not lit: it draws nothing itself
                !At<uint8_t>(button, 0x101) && !At<uint8_t>(button, 0x56);
    Glass wall = {panel, 0, 0};
    if (ours) {
        void* menu = At<void*>(button, 0x14);       // the panel is at its top right
        ours = menu && At<uint32_t>(menu, 0) == kMainMenuVtable && At<void*>(menu, 0x9C) == button;
        if (ours) wall = {panel, At<int>(button, 0x30) - (At<int>(menu, 0x38) - kPanelW), At<int>(button, 0x34)};
        ours = ours && wall.x >= 0 && wall.x + kDuelW <= kPanelW && wall.y >= 0 && wall.y + kDuelH <= kPanelH;
    }
    if (!ours) { oDrawButton(button, nullptr, g); return; }

    uint8_t state[0x3C];    // scale and origin, clip, color, font, draw mode, colorize
    memcpy(state, static_cast<uint8_t*>(g) + 0x10, sizeof state);
    const bool lit = At<int>(g, 0x44) == 1; // second time for a pressed button: adds light
    oDrawButton(button, nullptr, g);
    // Pool covers the whole menu. Preserve the stock
    // draw and graphics state, and leave click eligibility unchanged.
    if (widescreen::g_menuCovered && widescreen::g_menuCovered()) {
        memcpy(static_cast<uint8_t*>(g) + 0x10, state, sizeof state);
        return;
    }

    // The same choice as the original (101 hidden and 56 disabled never get here): 58 pressed, 59 under the mouse, 108 how far it has lit up.
    const bool down = At<uint8_t>(button, 0x58) && At<uint8_t>(button, 0x59);
    const double glow = At<double>(button, 0x108);
    const int bright = At<int>(button, down ? 0xE4 : 0xD4) >= kDuelH ? 1 : 0;   // which half of its picture
    const Glass own = {picture, 0, bright * kDuelH};
    if (!down && glow > 0 && glow < 1) {    // on its way
        const int light = static_cast<int>(glow * 255);
        CoverDuel(g, wall, 255, lit);
        CoverDuel(g, own, light, lit);
        WriteWord(g, font, light * bright, lit);
    } else if (down || glow > 0 || At<uint8_t>(button, 0x59)) {
        CoverDuel(g, own, 255, lit);
        WriteWord(g, font, 255 * bright, lit);
    } else {
        CoverDuel(g, wall, 255, lit);
        WriteWord(g, font, 0, lit);
    }
    memcpy(static_cast<uint8_t*>(g) + 0x10, state, sizeof state);
    g_duelRenamed = true;
}

void(__fastcall* oMenuDepress)(void*, void*, int);
void __fastcall hMenuDepress(void* listener, void*, int id) {
    if (id == kDuelId && !g_menuStopped && g_duelRenamed) {
        void* menu = MainMenu();
        if (menu && listener == static_cast<uint8_t*>(menu) + 0x88) { g_menuClick = true; return; }
    }
    oMenuDepress(listener, nullptr, id);
}

Hook g_menuHooks[] = {
    {kDrawButton, reinterpret_cast<void*>(&hDrawButton), reinterpret_cast<void**>(&oDrawButton), {}, false},
    {kMenuDepress, reinterpret_cast<void*>(&hMenuDepress), reinterpret_cast<void**>(&oMenuDepress), {}, false},
};
} // namespace

bool InstallMenuButton(std::string& error) {
    for (const Signature& s : kMenuSignatures) {
        if (Matches(s, reinterpret_cast<const uint8_t*>(s.address))) continue;
        char text[80];
        wsprintfA(text, "The main menu's code is different (at %X).", s.address);
        error = text;
        return false;
    }
    g_menuStopped = true;  // don't change the label until the click handler is installed too
    for (Hook& h : g_menuHooks) {
        void* target = reinterpret_cast<void*>(h.target);
        MH_STATUS status = MH_CreateHook(target, h.detour, h.original);
        if (status == MH_OK || status == MH_ERROR_ALREADY_CREATED) status = MH_EnableHook(target);
        if (status != MH_OK && status != MH_ERROR_ENABLED) {
            error = std::string("The main menu could not be hooked: ") + MH_StatusToString(status);
            UninstallMenuButton();
            return false;
        }
        memcpy(h.patched, target, 5);
        h.enabled = true;
    }
    g_menuStopped = false;
    return true;
}

void UninstallMenuButton() {
    g_menuStopped = true;
    g_duelRenamed = g_menuClick = false;
    for (Hook& h : g_menuHooks) DisableHook(h);
}

bool TakeMenuClick() { return std::exchange(g_menuClick, false); }

bool OnMainMenu() { return MainMenu() != nullptr; }

bool MainMenuFree() {
    void* menu = MainMenu();
    // In place (screens slide in, and every move restarts the countdown at C4), and
    // not showing a certificate.
    return menu && !At<int>(menu, 0x30) && !At<int>(menu, 0x34) && At<int>(menu, 0xC4) <= 0 &&
           At<int>(menu, 0xE8) >= At<int>(menu, 0xEC);
}

bool CanOpenDuel() { return g_duelRenamed && MainMenuFree(); }

void OpenDuel() {
    if (CanOpenDuel()) oMenuDepress(static_cast<uint8_t*>(MainMenu()) + 0x88, nullptr, kDuelId);
}

} // namespace game
} // namespace pvp
