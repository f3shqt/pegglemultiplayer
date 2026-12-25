// Everything that touches Peggle Deluxe 1.01 (popcapgame1.exe) itself.
//
// Addresses are absolute: the game has no ASLR and always loads at 0x400000.
// Install() checks the bytes of every function used here before hooking any.
//
// "Owned" below means a board that StartLevel() created. Only owned boards get
// match rules and profile protection; every other board is left alone.
#define NOMINMAX
#include <windows.h>
#undef DrawText

#include <MinHook.h>

#include <algorithm>
#include <cstring>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "pvp.h"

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

// Hooked.
constexpr uint32_t kUpdateFrames = 0x42D2D0;
constexpr uint32_t kDrawScreen = 0x5484A0;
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
constexpr uint32_t kPegHit = 0x46F480;
constexpr uint32_t kStartFever = 0x458AE0;
constexpr uint32_t kUpdatePostShot = 0x471030;
constexpr uint32_t kCoinFlip = 0x4373F0;
constexpr uint32_t kDoLevelDone = 0x46A9C0;
constexpr uint32_t kUpdateLevelDone = 0x46CE00;
constexpr uint32_t kUpdateFiring = 0x46D630;
constexpr uint32_t kTutorial = 0x46A370;

// Called.
constexpr uint32_t kShowBoard = 0x42F860;
constexpr uint32_t kDoToMenu = 0x42D7A0;
constexpr uint32_t kSetState = 0x436FB0;
constexpr uint32_t kSeedRng = 0x4FB640;
constexpr uint32_t kAssignPegPtr = 0x476F70;
constexpr uint32_t kPegEffect = 0x476670;
constexpr uint32_t kSetPegType = 0x479870;
constexpr uint32_t kSetInsert = 0x41D610;
constexpr uint32_t kSetErase = 0x448E60;
constexpr uint32_t kGraphicsCopy = 0x4DD1C0;
constexpr uint32_t kGraphicsDtor = 0x4DD310;
constexpr uint32_t kSetFont = 0x4CC9D0;
constexpr uint32_t kSetColor = 0x4CC9E0;
constexpr uint32_t kSetDrawMode = 0x4CCA20;
constexpr uint32_t kFillRect = 0x4D7470;
constexpr uint32_t kDrawString = 0x4CCFD0;
constexpr uint32_t kMarkAllDirty = 0x541F50;

// LogicMgr states.
enum State { PreShot = 1, TotalMiss = 4, LevelDone = 5, PostPostShot = 6, CharacterDialog = 9 };
// PegInfo types.
enum { Blue = 1, Orange = 2, Purple = 3, Green = 4 };

constexpr int kQuickPlay = 2;
// Bjorn (Super Guide): it only shows the player's own next shots, so it needs
// nothing synchronized and adds no balls, timers or random hits.
constexpr int kMatchCharacter = 0;
constexpr int kLastLevelProgress = 54;      // 11 stages of 5: everything is unlocked
constexpr int kLastLayer = 0x7FFFFFFF;

struct Signature { uint32_t address; const char* bytes; };
constexpr size_t kSignatureSize = 16;
const Signature kSignatures[] = {
    {kUpdateFrames, "\x56\x8B\xF1\xE8\xE8\x77\x0F\x00\x8B\x86\x84\x04\x00\x00\x99\xB9"},
    {kDrawScreen, "\x55\x8B\xEC\x6A\xFF\x68\x51\xE7\x5C\x00\x64\xA1\x00\x00\x00\x00"},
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
    {kPegHit, "\x55\x8B\xEC\x6A\xFF\x68\x58\x33\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kStartFever, "\x55\x8B\xEC\x51\x56\x8B\xF1\x80\xBE\xF6\x00\x00\x00\x00\x0F\x85"},
    {kUpdatePostShot, "\x55\x8B\xEC\x6A\xFF\x68\x50\x34\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kCoinFlip, "\x56\x8B\xF1\x8B\x86\x28\x01\x00\x00\x8B\x96\x04\x01\x00\x00\x33"},
    {kDoLevelDone, "\x55\x8B\xEC\x6A\xFF\x68\x18\x6F\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kUpdateLevelDone, "\x55\x8B\xEC\x6A\xFF\x68\x18\x6F\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kUpdateFiring, "\x55\x8B\xEC\x6A\xFF\x68\xC8\x31\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kTutorial, "\x55\x8B\xEC\x6A\xFF\x68\x93\x2F\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kShowBoard, "\x55\x8B\xEC\x6A\xFF\x68\x8B\x70\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kDoToMenu, "\x56\x8B\xF1\x8B\x06\x8B\x90\x34\x01\x00\x00\x6A\x0D\xFF\xD2\x8B"},
    {kSetState, "\x55\x8B\xEC\x8B\x45\x08\x89\x41\x04\xC7\x41\x08\x00\x00\x00\x00"},
    {kSeedRng, "\x55\x8B\xEC\x8B\x45\x08\x85\xC0\x75\x05\xB8\x05\x11\x00\x00\x89"},
    {kAssignPegPtr, "\x55\x8B\xEC\x53\x56\x8B\xD9\x8B\x33\x57\x8B\x7D\x08\x3B\xF7\x74"},
    {kPegEffect, "\x55\x8B\xEC\x8B\x45\x08\xC7\x41\x20\x01\x00\x00\x00\x89\x41\x24"},
    {kSetPegType, "\x55\x8B\xEC\x8B\x81\xD0\x00\x00\x00\x85\xC0\x74\x0F\x8B\x55\x08"},
    {kSetInsert, "\x55\x8B\xEC\x83\xEC\x0C\x53\x8B\x5D\x0C\x56\x57\x8B\xF9\x8B\x77"},
    {kSetErase, "\x55\x8B\xEC\x83\xEC\x10\x8B\x45\x08\x53\x56\x57\x8B\xF1\x50\x8D"},
    {kGraphicsCopy, "\x55\x8B\xEC\x53\x56\x57\x8B\xF9\x8D\x77\x04\x33\xC0\x8D\x4E\x2C"},
    {kGraphicsDtor, "\xC7\x01\x5C\xDE\x60\x00\x83\xC1\x5C\xE9\x72\x1E\xF6\xFF\xCC\xCC"},
    {kSetFont, "\x55\x8B\xEC\x8B\x45\x08\x89\x41\x40\x5D\xC2\x04\x00\xCC\xCC\xCC"},
    {kSetColor, "\x55\x8B\xEC\x8B\x45\x08\x8B\x10\x89\x51\x30\x8B\x50\x04\x89\x51"},
    {kSetDrawMode, "\x55\x8B\xEC\x8B\x45\x08\x89\x41\x44\x5D\xC2\x04\x00\xCC\xCC\xCC"},
    {kFillRect, "\x55\x8B\xEC\x83\xEC\x20\x56\x8B\xF1\x83\x7E\x3C\x00\x74\x4E\xD9"},
    {kDrawString, "\x55\x8B\xEC\x8B\xC1\x83\x78\x40\x00\x74\x21\x8B\x48\x40\x8B\x11"},
    {kMarkAllDirty, "\x53\x56\x8B\xF1\x8B\x06\x8B\x50\x44\x57\xFF\xD2\x8B\x46\x08\x8D"},
};

// ------------------------------------------------------------- mod state (main thread)
Events g_events;
bool g_matchMode = false;
bool g_inputLocked = false;
bool g_starting = false;        // inside StartLevel's ShowBoard call
void* g_own = nullptr;          // Board* made by StartLevel, compared but never trusted
bool g_abortSent = false;
bool g_skippedLostFocus = false;
uint32_t g_seed = 0;
uint32_t g_purpleMoves = 0;

void* g_loadingLogic = nullptr; // LogicMgr* between InitLevel and its first turn
bool g_shotOpen = false;
ShotResult g_shot;
bool g_clearedSent = false;     // once per level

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
bool Owned(void* board) { return board && (g_starting || board == g_own); }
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

bool ReadBoardFrom(void* logic, BoardState& out) {
    if (!logic || At<int>(logic, 0x348) <= 0) return false;
    out.pegs.clear();
    ForEachPeg(logic, [&](uint16_t id, void* peg, void* info) {
        Peg p;
        p.id = id;
        switch (At<int>(info, 0x10)) {
        case Orange: p.type = PegType::Orange; break;
        case Purple: p.type = PegType::Purple; break;
        case Green: p.type = PegType::Green; break;
        default: p.type = PegType::Blue; break;
        }
        p.cleared = Cleared(peg, info);
        float xy[2] = {0, 0};
        Position(peg, xy);
        p.x = xy[0];
        p.y = xy[1];
        out.pegs.push_back(p);
    });
    out.orangeLeft = At<int>(logic, 0x360);
    out.ballsLeft = At<int>(logic, 0x17C);
    out.score = At<int>(logic, 0x174);
    return true;
}

// Our C++ exceptions must never unwind through the game's frames.
template <class F> void NoThrow(F f) noexcept {
    try { f(); } catch (...) {}
}
void Fire(void (*event)()) noexcept {
    if (event) NoThrow(event);
}

void ReportAbort() {
    if (g_abortSent) return;
    g_abortSent = true;
    Fire(g_events.onLevelAborted);
}

void ReportCleared() {
    if (g_clearedSent) return;
    g_clearedSent = true;
    Fire(g_events.onBoardCleared);
}

void FinishShot(void* logic) {
    if (!g_shotOpen) return;
    g_shotOpen = false;
    NoThrow([&] {
        ReadBoardFrom(logic, g_shot.after);
        if (g_events.onShotFinished) g_events.onShotFinished(g_shot);
    });
}

// ------------------------------------------------------------- hooks: frame and drawing
void(__fastcall* oUpdateFrames)(void*, void*);
void __fastcall hUpdateFrames(void* app, void*) {
    oUpdateFrames(app, nullptr);
    if (g_own && Board() != g_own) {    // the player left the match level
        g_own = nullptr;
        if (g_matchMode) ReportAbort();
    }
    Fire(g_events.onFrame);
}

bool(__fastcall* oDrawScreen)(void*, void*);
bool __fastcall hDrawScreen(void* widgets, void*) {
    // Without changes on screen the game presents nothing. Redraw everything
    // while the overlay is up, and look every 100 ms whether it wants to be.
    static DWORD lastProbe = 0;
    if (g_events.onDraw) {
        const DWORD now = GetTickCount();
        if (g_drewOverlay || now - lastProbe >= 100) {
            lastProbe = now;
            Call(kMarkAllDirty, widgets);
        }
    }
    return oDrawScreen(widgets, nullptr);
}

void(__fastcall* oFlushOverlays)(void*, void*, int);
void __fastcall hFlushOverlays(void* widgets, void*, int layer) {
    oFlushOverlays(widgets, nullptr, layer);
    void* current = At<void*>(widgets, 0x58);
    if (layer != kLastLayer || !current || !g_events.onDraw) return;
    alignas(8) uint8_t copy[0x80] = {};     // Sexy::Graphics is 0x68 bytes
    Call<void*>(kGraphicsCopy, copy, static_cast<const void*>(current));
    Call(kSetDrawMode, copy, 0);
    const unsigned before = g_drawCalls;
    NoThrow([&] { g_events.onDraw(copy); });
    g_drewOverlay = g_drawCalls != before;
    Call(kGraphicsDtor, copy);
}

// ------------------------------------------------------------- hooks: focus
// Losing focus pauses the board. In a match it must keep running, and the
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
void(__fastcall* oInitLevel)(void*, void*, int, int, int);
void __fastcall hInitLevel(void* logic, void*, int a, int b, int keepPegs) {
    const bool fresh = (keepPegs & 0xFF) == 0;
    if (fresh) {
        g_loadingLogic = logic;
        g_shotOpen = g_clearedSent = false;
    }
    if (!fresh || !OwnedLogic(logic)) return oInitLevel(logic, nullptr, a, b, keepPegs);
    // hPickOrange seeds the shared generator; give the game its own state back
    // afterwards so later luck (such as the coin flip) stays random.
    uint8_t saved[kRngSize];
    void* rng = reinterpret_cast<void*>(kRng);
    memcpy(saved, rng, kRngSize);
    g_purpleMoves = 0;
    oInitLevel(logic, nullptr, a, b, keepPegs);
    memcpy(rng, saved, kRngSize);
}

void(__fastcall* oPickOrange)(void*, void*);
void __fastcall hPickOrange(void* logic, void*) {
    if (OwnedLogic(logic)) Call(kSeedRng, reinterpret_cast<void*>(kRng), g_seed);
    oPickOrange(logic, nullptr);
}

// The game picks purple and green from a set sorted by memory address, which
// differs between PCs, so in a match pick them in level order instead.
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
        std::mt19937 rng(g_seed ^ (0x50555250u + 0x9E3779B9u * g_purpleMoves++));
        void* peg = blue[rng() % blue.size()];
        Call<void*>(kAssignPegPtr, &current, peg);
        Call(kSetPegType, peg, static_cast<int>(Purple));
        if (StateOf(logic) != 0) Call(kPegEffect, At<void*>(peg, 0xD0), 2);
    });
}

void(__fastcall* oPickGreen)(void*, void*);
void __fastcall hPickGreen(void* logic, void*) {
    if (!OwnedLogic(logic)) return oPickGreen(logic, nullptr);
    NoThrow([&] {
        constexpr float kLowest = 370.0f, kApart = 150.0f;  // the game's own limits
        const std::vector<void*> blue = BluePegs(logic);
        std::vector<void*> pool;
        for (void* peg : blue) {
            float xy[2] = {0, 0};
            Position(peg, xy);
            if (xy[1] < kLowest) pool.push_back(peg);
        }
        if (pool.empty())
            for (void* peg : blue)
                if (At<uint8_t>(At<void*>(peg, 0xD0), 0x15)) pool.push_back(peg);
        std::mt19937 rng(g_seed ^ 0x4752454Eu);
        Shuffle(pool, rng);
        if (pool.empty()) return;
        void* first = pool[0];
        void* second = pool.size() > 1 ? pool[1] : nullptr;
        float a[2] = {0, 0};
        Position(first, a);
        for (size_t i = 1; i < pool.size(); ++i) {
            float b[2] = {0, 0};
            Position(pool[i], b);
            const float dx = a[0] - b[0], dy = a[1] - b[1];
            if (dx * dx + dy * dy >= kApart * kApart) { second = pool[i]; break; }
        }
        Call(kSetPegType, first, static_cast<int>(Green));
        if (second) Call(kSetPegType, second, static_cast<int>(Green));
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

void(__fastcall* oChooseCharacters)(void*, void*, int);
void __fastcall hChooseCharacters(void* board, void*, int again) {
    void* player = At<void*>(At<void*>(board, 0xB0), 0x878);
    if (!Owned(board) || !player) return oChooseCharacters(board, nullptr, again);
    const int one = At<int>(player, 0x40), two = At<int>(player, 0x44);
    At<int>(player, 0x40) = At<int>(player, 0x44) = kMatchCharacter;
    oChooseCharacters(board, nullptr, again);
    At<int>(player, 0x40) = one;
    At<int>(player, 0x44) = two;
}

void(__fastcall* oBoardReset)(void*, void*);
void __fastcall hBoardReset(void* board, void*) {
    if (!g_starting && board == g_own && !g_matchMode) g_own = nullptr; // an ordinary game again
    const bool owned = Owned(board);
    oBoardReset(board, nullptr);
    if (!owned) return;
    ProtectProfile(board);
    if (!g_starting) ReportAbort();         // restarted from the game's own menu
}

// ------------------------------------------------------------- hooks: playing
void(__fastcall* oBoardButton)(void*, void*, int);
void __fastcall hBoardButton(void* listener, void*, int id) {
    void* board = static_cast<uint8_t*>(listener) - 0x88;
    if (id == 1 && Owned(board)) return;    // Instant Replay, which also offers Undo
    oBoardButton(listener, nullptr, id);
}

void(__fastcall* oBoardChar)(void*, void*, int);
void __fastcall hBoardChar(void* board, void*, int c) {
    // The game listens for typed cheat words. One turns on Flippers and marks
    // the player's profile. Space still pauses.
    if (Owned(board) && static_cast<char>(c) != ' ') return;
    oBoardChar(board, nullptr, c);
}

void(__fastcall* oUpdateFiring)(void*, void*);
void __fastcall hUpdateFiring(void* logic, void*) {
    // Forget a new click, and one already counting down to a shot.
    if (g_inputLocked && OwnedLogic(logic) && StateOf(logic) == PreShot) {
        At<uint8_t>(logic, 0xEC) = 0;
        At<uint8_t>(logic, 0xED) = 0;
        At<int>(logic, 0xF0) = 0;
    }
    oUpdateFiring(logic, nullptr);
}

int(__fastcall* oBeginShot)(void*, void*, int);
int __fastcall hBeginShot(void* logic, void*, int replayPoint) {
    if (Replaying(logic)) return oBeginShot(logic, nullptr, replayPoint);
    // A shot can already be open after Shot Extender; it counts as one shot.
    const bool opened = !g_shotOpen;
    if (opened) {
        g_shot.pegsHit = g_shot.orangeHit = 0;
        g_shot.greenHit = false;
        g_shotOpen = true;
    }
    const int result = oBeginShot(logic, nullptr, replayPoint);
    if (opened) Fire(g_events.onShotStarted);
    return result;
}

void(__fastcall* oPegHit)(void*, void*, void*, void*, int);
void __fastcall hPegHit(void* logic, void*, void* ball, void* peg, int a4) {
    // Runs on every contact; only the first one on a peg counts.
    void* info = peg ? At<void*>(peg, 0xD0) : nullptr;
    if (g_shotOpen && info && !Replaying(logic) && !At<uint8_t>(info, 0x14)) {
        const int type = At<int>(info, 0x10);
        ++g_shot.pegsHit;
        if (type == Orange) ++g_shot.orangeHit;
        if (type == Green) g_shot.greenHit = true;
    }
    oPegHit(logic, nullptr, ball, peg, a4);
}

// The last orange peg was just hit. The game has already taken it out of the
// orange set, and marks the peg itself as hit before it gets here.
void(__fastcall* oStartFever)(void*, void*);
void __fastcall hStartFever(void* logic, void*) {
    const bool again = At<uint8_t>(logic, 0xF6) != 0;
    oStartFever(logic, nullptr);
    if (!again && !Replaying(logic)) ReportCleared();
}

// A shot that hits nothing leads to a coin flip for the ball, unless the bucket
// caught it (+19). Say so once the balls are gone: the game then goes straight
// to the next turn, without the coin and without giving a ball.
void(__fastcall* oUpdatePostShot)(void*, void*);
void __fastcall hUpdatePostShot(void* logic, void*) {
    if (OwnedLogic(logic) && At<int>(logic, 0x12C) == 0) At<uint8_t>(logic, 0x19) = 1;
    oUpdatePostShot(logic, nullptr);
}
// Should a flip start anyway, it is lost. (It always wins on a new profile.)
bool(__fastcall* oCoinFlip)(void*, void*);
bool __fastcall hCoinFlip(void* logic, void*) {
    return OwnedLogic(logic) ? false : oCoinFlip(logic, nullptr);
}

void(__fastcall* oBeginTurn2)(void*, void*);
void __fastcall hBeginTurn2(void* logic, void*) {
    const int before = StateOf(logic);
    oBeginTurn2(logic, nullptr);
    if (Replaying(logic) || StateOf(logic) != PreShot) return;
    if (g_loadingLogic == logic) {
        g_loadingLogic = nullptr;
        g_shotOpen = false;
        Fire(g_events.onLevelLoaded);
    } else if (before == PostPostShot || before == TotalMiss) {
        FinishShot(logic);                  // not after Shot Extender or Undo
    }
}

void(__fastcall* oDoLevelDone)(void*, void*);
void __fastcall hDoLevelDone(void* logic, void*) {
    if (Replaying(logic)) return oDoLevelDone(logic, nullptr);
    const bool everyPeg = At<uint8_t>(logic, 0xFB) != 0;
    const bool won = At<int>(logic, 0x360) == 0 && (!everyPeg || At<int>(logic, 0x36C) == 0);
    // The original also writes high scores and statistics to the profile.
    if (OwnedLogic(logic)) Call(kSetState, logic, static_cast<int>(LevelDone));
    else oDoLevelDone(logic, nullptr);
    FinishShot(logic);
    if (won) ReportCleared();               // normally sent when Fever started
    else if (!g_clearedSent) Fire(g_events.onOutOfBalls);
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
    PVP_HOOK(BeginShot), PVP_HOOK(PegHit), PVP_HOOK(StartFever), PVP_HOOK(UpdatePostShot),
    PVP_HOOK(CoinFlip), PVP_HOOK(DoLevelDone), PVP_HOOK(UpdateLevelDone),
    PVP_HOOK(UpdateFiring), PVP_HOOK(Tutorial),
};
#undef PVP_HOOK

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
        const uint8_t* code = image + (s.address - kImageBase);
        // Another mod's hook replaces the first five bytes with a jump. That
        // is fine to share; the rest must still be the function we expect.
        const size_t skip = code[0] == 0xE9 ? 5 : 0;
        if (memcmp(code + skip, s.bytes + skip, kSignatureSize - skip) != 0) {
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
    g_matchMode = g_inputLocked = g_drewOverlay = false;
    for (Hook& h : g_hooks) {
        // If someone hooked on top of us, restoring the bytes would cut them
        // off. Our function then stays as a harmless pass-through.
        if (h.enabled && memcmp(reinterpret_cast<void*>(h.target), h.patched, 5) == 0 &&
            MH_DisableHook(reinterpret_cast<void*>(h.target)) == MH_OK)
            h.enabled = false;
    }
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

bool CurrentLevel(LevelRef& out) {
    if (!InLevel()) return false;
    if (At<int>(Board(), 0xB4) == 4) return false;  // challenges use their own level lists
    const int stage = At<int>(App(), 0x764), level = At<int>(App(), 0x768);
    if (stage < 0 || stage > 10 || level < 0 || level > 4) return false;
    out.stage = stage;
    out.level = level;
    out.seed = Owned(Board()) ? g_seed : 0;
    return true;
}

bool CanModifyBoard() {
    void* logic = Logic();
    return logic && g_loadingLogic != logic && StateOf(logic) == PreShot && !Replaying(logic) &&
           !At<uint8_t>(logic, 0xF6) &&     // fever
           !At<uint8_t>(logic, 0xEC) && !At<uint8_t>(logic, 0xED) && At<int>(logic, 0xF0) == 0 && // about to fire
           !At<uint8_t>(Board(), 0xC2);     // paused
}

bool ReadBoard(BoardState& out) { return ReadBoardFrom(Logic(), out); }

int ConvertBlueToOrange(int count, uint32_t seed) {
    if (count <= 0 || !CanModifyBoard()) return 0;
    void* logic = Logic();
    std::vector<void*> blue = BluePegs(logic);
    std::mt19937 rng(seed);
    Shuffle(blue, rng);
    const int changed = std::min(count, static_cast<int>(blue.size()));
    void* orangeSet = static_cast<uint8_t*>(logic) + 0x358;
    void* otherSet = static_cast<uint8_t*>(logic) + 0x364;
    for (int i = 0; i < changed; ++i) {
        // Same three steps as the game's own routine at 4582F0. The win check
        // counts orangeSet, so the type alone is not enough. Insert first: each
        // set holds a reference to the peg.
        void* key = blue[i];
        void* where[3] = {};
        Call<void*>(kSetInsert, orangeSet, static_cast<void*>(where), &key);
        Call<int>(kSetErase, otherSet, &key);
        Call(kSetPegType, key, static_cast<int>(Orange));
    }
    return changed;
}

// Call from onFrame only: it destroys the current board.
bool StartLevel(const LevelRef& level) {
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

    g_matchMode = true;
    g_seed = level.seed;
    g_abortSent = false;
    g_shotOpen = false;
    g_own = nullptr;
    At<int>(app, 0x760) = kQuickPlay;
    At<int>(app, 0x764) = level.stage;
    At<int>(app, 0x768) = level.level;
    g_starting = true;
    Call(kShowBoard, app, 0, 1);
    g_starting = false;
    g_own = Board();
    if (!g_own) return false;
    ProtectProfile(g_own);
    // The new board is not paused. If the window is in the background, the
    // next GotFocus has nothing to undo.
    g_skippedLostFocus = !At<uint8_t>(app, 0x4D2);
    return true;
}

// Turning it off leaves a finished match board protected and held until the
// player leaves or restarts it.
void SetMatchMode(bool on) { g_matchMode = on; }
void SetInputLocked(bool locked) { g_inputLocked = locked; }

// Call from onFrame only.
void LeaveLevel() {
    void* board = Board();
    if (!board || board != g_own) return;
    g_own = nullptr;                        // our own doing, not an abort
    Call(kDoToMenu, App());
    if (Board() == board) g_own = board;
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
} // namespace

void FillRect(void* g, int x, int y, int w, int h, uint32_t argb) {
    ++g_drawCalls;
    if (!g || w <= 0 || h <= 0) return;
    SetColor(g, argb);
    Call(kFillRect, g, x, y, w, h);
}

void DrawText(void* g, int x, int y, const std::string& s, uint32_t argb) {
    ++g_drawCalls;
    void* font = *reinterpret_cast<void**>(kFont);  // null until loading finishes
    if (!g || !font || s.empty()) return;
    std::string text = s;
    for (char& c : text) {                  // characters this font does not have
        if (c == '\\') c = '/';
        else if (c == '|') c = '!';
        else if (c < 32 || c > 126) c = '?';
    }
    GString gs = {};
    gs.size = static_cast<uint32_t>(text.size());
    if (gs.size < sizeof gs.inside) {
        memcpy(gs.inside, text.data(), gs.size);
        gs.capacity = sizeof gs.inside - 1;
    } else {
        gs.outside = text.c_str();
        gs.capacity = gs.size;
    }
    Call(kSetFont, g, font);
    SetColor(g, argb);
    Call(kDrawString, g, static_cast<const GString*>(&gs), x, y + At<int>(font, 4)); // baseline
}

} // namespace game
} // namespace pvp
