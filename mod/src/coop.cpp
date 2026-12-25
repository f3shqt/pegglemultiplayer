// Co-op on a match level: removes the pegs the partner cleared, and makes
// Peggle's own ball counter show the balls the team shares. Also reads where our
// balls are, so that the partner can see them.
//
// How the level stays open with no balls left: Peggle ends a level in one place
// only, FinishTurn, which runs after every shot and looks at the ball counter.
// While co-op is on it always sees some balls there, so it goes on to the next
// turn as usual and then waits for a click. main.cpp locks shooting until the
// team has a ball again. The game never enters its "level done" state for lack
// of balls, so there is nothing to undo when the partner earns one.
#define NOMINMAX
#include <windows.h>
#undef DrawText

#include <MinHook.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "pvp.h"

namespace pvp {
namespace game {

bool IsMatchLogic(void* logic);         // game.cpp: belongs to a board StartLevel made

namespace coop {

template <class T> T& At(void* p, size_t offset) {
    return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + offset);
}
template <class R = void, class... A> R Call(uint32_t fn, void* self, A... a) {
    return reinterpret_cast<R(__thiscall*)(void*, A...)>(fn)(self, a...);
}

constexpr uint32_t kAppPtr = 0x687394;

constexpr uint32_t kFinishTurn = 0x46E880;      // hooked. LogicMgr: (bool)
constexpr uint32_t kIncNumBalls = 0x45D880;     // hooked. LogicMgr: (int count, int bottom, bool atBottom)
constexpr uint32_t kSetErase = 0x448E60;        // std::set<PhysObj*>: (PhysObj** key), returns count
constexpr uint32_t kSetPegHit = 0x476650;       // PegInfo: (bool)
constexpr uint32_t kPegEffect = 0x476670;       // PegInfo: (int kind)
constexpr uint32_t kTubeSet = 0x457870;         // ball tube: (int balls), at once
constexpr uint32_t kTubeDrop = 0x45C860;        // ball tube: (int balls), they fall in
constexpr uint32_t kBallListUse = 0x425728;     // not called: the board draws its list of balls here
constexpr uint32_t kBallPosition = 0x474E40;    // not called: Ball::GetPosition

struct Signature { uint32_t address; const char* bytes; };
constexpr size_t kSignatureSize = 16;
const Signature kSignatures[] = {
    {kFinishTurn, "\x55\x8B\xEC\x83\xEC\x08\x53\x56\x8B\xF1\x8B\x86\x04\x01\x00\x00"},
    {kIncNumBalls, "\x55\x8B\xEC\x56\x8B\xF1\x8B\x86\x28\x01\x00\x00\x8B\x4D\x08\x01"},
    {kSetErase, "\x55\x8B\xEC\x83\xEC\x10\x8B\x45\x08\x53\x56\x57\x8B\xF1\x50\x8D"},
    {kSetPegHit, "\x55\x8B\xEC\x8A\x45\x08\x33\xD2\x84\xC0\x0F\x95\xC2\x88\x41\x14"},
    {kPegEffect, "\x55\x8B\xEC\x8B\x45\x08\xC7\x41\x20\x01\x00\x00\x00\x89\x41\x24"},
    {kTubeSet, "\x55\x8B\xEC\x51\x53\x56\x57\x8B\x7D\x08\x33\xC0\x8B\xD9\x50\x50"},
    {kTubeDrop, "\x55\x8B\xEC\x83\xEC\x18\x56\x8D\xB1\x64\x01\x00\x00\xC6\x81\x60"},
    {kBallListUse, "\x8B\x86\xA0\x01\x00\x00\x8B\x00\x8D\xBE\x9C\x01\x00\x00\x89\x45"},
    {kBallPosition, "\x55\x8B\xEC\x8B\x45\x08\xD9\x81\xEC\x00\x00\x00\xD9\x18\xD9\x81"},
};

enum { PreShot = 1, Shot = 2, PostShot = 3, PostPostShot = 6 };     // LogicMgr states
constexpr int kOrange = 2;                                          // PegInfo type
// How long a removed peg stays on screen, lit up. The game's own countdown.
constexpr int kFadeTicks = 40;
// FinishTurn announces "last ball" and the like below 4.
constexpr int kEnoughBalls = 4;

bool g_installed = false;
bool g_on = false;
int g_freeBalls = 0;

void* Logic() {
    void* app = *reinterpret_cast<void**>(kAppPtr);
    void* board = app ? At<void*>(app, 0x7B8) : nullptr;
    return board ? At<void*>(board, 0x154) : nullptr;
}
bool Applies(void* logic) {
    return g_on && !At<uint8_t>(logic, 0xF5) && IsMatchLogic(logic);    // F5: replay
}

int(__fastcall* oFinishTurn)(void*, void*, int);
int __fastcall hFinishTurn(void* logic, void*, int afterShot) {
    int& balls = At<int>(logic, 0x17C);
    if (!Applies(logic) || balls > 0) return oFinishTurn(logic, nullptr, afterShot);
    balls = kEnoughBalls;
    const int result = oFinishTurn(logic, nullptr, afterShot);
    balls = 0;
    return result;
}

// The bucket and high scores give free balls. A shot takes one: that is counted
// by onShotStarted.
int(__fastcall* oIncNumBalls)(void*, void*, int, int, int);
int __fastcall hIncNumBalls(void* logic, void*, int count, int bottom, int atBottom) {
    const int result = oIncNumBalls(logic, nullptr, count, bottom, atBottom);
    if (count > 0 && Applies(logic)) g_freeBalls += count;
    return result;
}

} // namespace coop

bool InstallCoop(std::string& error) {
    using namespace coop;
    if (g_installed) return true;
    for (const Signature& s : kSignatures) {
        const uint8_t* code = reinterpret_cast<const uint8_t*>(s.address);
        const size_t skip = code[0] == 0xE9 ? 5 : 0;        // hooked by another mod
        if (memcmp(code + skip, s.bytes + skip, kSignatureSize - skip) != 0) {
            char text[80];
            wsprintfA(text, "Peggle's code is different from version 1.01 (at %X).", s.address);
            error = text;
            return false;
        }
    }
    void* const finish = reinterpret_cast<void*>(kFinishTurn);
    void* const balls = reinterpret_cast<void*>(kIncNumBalls);
    const bool first = MH_CreateHook(finish, reinterpret_cast<void*>(&hFinishTurn), reinterpret_cast<void**>(&oFinishTurn)) == MH_OK;
    const bool second = first &&
        MH_CreateHook(balls, reinterpret_cast<void*>(&hIncNumBalls), reinterpret_cast<void**>(&oIncNumBalls)) == MH_OK;
    if (!second || MH_QueueEnableHook(finish) != MH_OK || MH_QueueEnableHook(balls) != MH_OK || MH_ApplyQueued() != MH_OK) {
        if (second) MH_RemoveHook(balls);
        if (first) MH_RemoveHook(finish);
        error = "Peggle could not be hooked for co-op.";
        return false;
    }
    g_installed = true;
    return true;
}

void SetCoop(bool on) {
    coop::g_on = on && coop::g_installed;
    coop::g_freeBalls = 0;
}

int TakeFreeBalls() {
    const int n = coop::g_freeBalls;
    coop::g_freeBalls = 0;
    return n;
}

bool BoardShowing() {
    using namespace coop;
    void* logic = Logic();
    return logic && Applies(logic) && !At<uint8_t>(At<void*>(logic, 0x104), 0xC2);  // C2: paused
}

// Called between the game's ticks, when nothing is moving or being removed.
bool ReadBalls(std::vector<BallAt>& out) {
    using namespace coop;
    out.clear();
    void* logic = Logic();
    if (!logic || !Applies(logic)) return false;
    void* board = At<void*>(logic, 0x104);
    void* head = At<void*>(board, 0x1A0);               // std::list<Ball*>
    const int size = At<int>(board, 0x1A4);
    if (!head || size < 0) return false;
    void* n = At<void*>(head, 0);
    for (int i = 0; i < size && n && n != head && out.size() < kMaxFlying; ++i, n = At<void*>(n, 0)) {
        void* ball = At<void*>(n, 8);
        // 25: visible. 18C: a helper object with its own picture, not a ball.
        if (!ball || !At<uint8_t>(ball, 0x25) || At<uint8_t>(ball, 0x18C)) continue;
        // 58: the game counts every object it makes.
        const BallAt b{static_cast<uint16_t>(At<uint32_t>(ball, 0x58)), At<float>(ball, 0xEC), At<float>(ball, 0xF0)};
        if (std::isfinite(b.x) && std::isfinite(b.y)) out.push_back(b);
    }
    return true;
}

// Does what the game does when a ball hits a peg, except for the points. Only
// between shots: a ball in play could be touching the peg, and the partner's
// last orange must not disappear under it without the game noticing.
int ClearPegs(const std::vector<uint16_t>& ids) {
    using namespace coop;
    if (!g_on || !CanModifyBoard()) return 0;
    void* logic = Logic();
    void* head = At<void*>(logic, 0x344);
    if (!IsMatchLogic(logic) || !head) return 0;
    int cleared = 0;
    uint16_t id = 0;
    // The peg stays in this list, which also keeps it alive.
    for (void* n = At<void*>(head, 0); n != head; n = At<void*>(n, 0), ++id) {
        if (std::find(ids.begin(), ids.end(), id) == ids.end()) continue;
        void* peg = At<void*>(n, 8);
        void* info = At<void*>(peg, 0xD0);
        if (!info || At<uint8_t>(info, 0x14) || !At<uint8_t>(peg, 0x25)) continue;  // gone already
        // The win check counts what is left in these two sets.
        void* set = static_cast<uint8_t*>(logic) + (At<int>(info, 0x10) == kOrange ? 0x358 : 0x364);
        void* key = peg;
        Call<int>(kSetErase, set, &key);
        Call(kSetPegHit, info, 1);
        Call(kPegEffect, info, 1);
        At<uint8_t>(peg, 0x24) = 0;         // a ball passes through it from now on
        At<int>(peg, 0xC8) = kFadeTicks;    // the game hides it when this reaches 0
        ++cleared;
    }
    return cleared;
}

bool SetSharedBalls(int balls) {
    using namespace coop;
    void* logic = Logic();
    if (!g_on || !logic || !IsMatchLogic(logic) || At<uint8_t>(logic, 0xF5)) return false;
    if (At<uint8_t>(logic, 0xF6)) return false;     // fever turns the leftover balls into points
    const int state = At<int>(logic, 4);
    if (state != PreShot && state != Shot && state != PostShot && state != PostPostShot) return false;
    void* tube = At<void*>(At<void*>(logic, 0x104), 0x14C);
    if (!tube) return false;
    balls = std::clamp<int>(balls, 0, kMaxBalls);
    int& shown = At<int>(logic, 0x17C);
    if (shown == balls) return true;
    shown = balls;
    // Between shots one of the balls is in the cannon, not in the tube.
    const int want = std::max(0, balls - (state == PreShot ? 1 : 0));
    uint8_t* first = At<uint8_t*>(tube, 0x168);
    const int have = first ? static_cast<int>((At<uint8_t*>(tube, 0x16C) - first) / 8) : 0;
    const bool atRest = At<uint8_t>(tube, 0x160) && !At<int>(tube, 0x58) && !At<int>(tube, 0x60);
    // Setting the tube also finishes loading the cannon if that was under way.
    if (want > have && atRest) Call(kTubeDrop, tube, want - have);
    else {
        Call(kTubeSet, tube, want);
        At<int>(tube, 0x60) = 0;        // a ball still on its way in is already in `want`
    }
    return true;
}

} // namespace game
} // namespace pvp
