// Runs the parts of Chaos Mode inside the game, and gives them the board. See rules.h.
#define NOMINMAX
#include <windows.h>

#include <MinHook.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "engine.h"
#include "rules.h"

namespace pvp {
namespace chaos {
namespace {

template <class T> T& At(void* p, size_t offset) {
    return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + offset);
}
template <class R = void, class... A> R Call(uint32_t fn, void* self, A... a) {
    return reinterpret_cast<R(__thiscall*)(void*, A...)>(fn)(self, a...);
}
template <class R = void, class... A> R CallVirtual(void* object, size_t offset, A... a) {
    return Call<R>((*static_cast<uint32_t**>(object))[offset / 4], object, a...);
}

constexpr uint32_t kPegHit = 0x46F480;          // logic: (ball, peg, bool byPower)
constexpr uint32_t kAddShotScore = 0x46E740;    // logic: (points)
constexpr uint32_t kFloatText = 0x469EB0;       // logic: (string*, float x, float y, int ticks) -> text
constexpr uint32_t kSetPegType = 0x479870;      // peg: (type)
constexpr uint32_t kSetInsert = 0x41D610;       // set: (12 bytes for the answer, peg**)
constexpr uint32_t kSetErase = 0x448E60;        // set: (peg**)
constexpr uint32_t kContacts = 0x4704A0;        // logic: what the balls touched in this step, a list at collisions+4C
constexpr uint32_t kDrawEffects = 0x4573B0;     // effects: (graphics, layer). Layer -1 comes before the pegs, 0 after them, 1 after the balls
constexpr uint32_t kNewObject = 0x404CA0;       // cdecl (kind) -> object. 5 is a round one
constexpr uint32_t kAddObject = 0x421070;       // board: (object, list, node to put it before)
constexpr uint32_t kSetText = 0x40CEA0;         // string: (text, size)
constexpr uint32_t kNew = 0x59C159;             // cdecl (size)
constexpr uint32_t kMoverInit = 0x47B430;       // mover
constexpr uint32_t kMoverSize = 0x68;
constexpr uint32_t kMoverAt = 0x478EA0;         // mover: (clock, part of its way)
constexpr uint32_t kAssign = 0x476F70;          // a counted pointer: (object)
constexpr uint32_t kListTransfer = 0x422330;    // cdecl (stream, list, 0): reads or writes objects
constexpr uint32_t kListClear = 0x40D420;       // list
constexpr uint32_t kMemoryInit = 0x4BBA70, kMemoryReserve = 0x4BBD70;   // what a stream writes into
constexpr uint32_t kWriterInit = 0x4BB940, kReaderInit = 0x4BB6F0, kReaderOpen = 0x4BB6A0;
constexpr uint32_t kStreamEnd = 0x4BB3E0, kStreamFree = 0x4BB0B0;
constexpr uint32_t kOldLevel = 0x650A5C;        // int: how the stream writes edges. 0 as in a saved board
constexpr int kStreamVersion = 0x42;
constexpr uint32_t kDrawRound = 0x407A60;       // cdecl (graphics, x, y, radius, image, part, more)
constexpr uint32_t kSetColorize = 0x4CCA40, kSetColor = 0x4CC9E0, kSetDrawMode = 0x4CCA20;     // graphics
constexpr uint32_t kPlaySound = 0x458F30;       // sounds: (id, half tones, pan, wait, gap, volume)
constexpr uint32_t kSetLit = 0x476650;          // peg's info: (bool), also forgets when it was hit
constexpr uint32_t kPegEffect = 0x476670;       // peg's info: (kind)
constexpr uint32_t kSetThere = 0x4769F0;        // object: (bool), to see and to hit
constexpr uint32_t kListErase = 0x40D490;       // list: (8 bytes for the answer, list*, node)
constexpr uint32_t kRemoveBall = 0x40FED0;      // Board: (ball)
constexpr uint32_t kAddToBoard = 0x422A90;      // Board: (object)
constexpr uint32_t kMakeBall = 0x480DE0;        // new ball: (bool in the cannon)
constexpr size_t kBallSize = 0x190;
constexpr uint32_t kPlaceBall = 0x474DD0;       // ball: (x, y), with nothing left of where it was before
constexpr uint32_t kSetBurning = 0x4770D0;      // ball: (bool), Fireball
constexpr uint32_t kSetHat = 0x480F50;          // ball: (bool, bool)
constexpr uint32_t kDoPower = 0x46EDF0;         // logic: (ball, peg, power, bool with its name)
constexpr uint32_t kSpookyBack = 0x45ECA0;      // logic: (ball). duel_game.cpp hooks it and checks its bytes
constexpr uint32_t kSpaceBlast = 0x45E330;      // logic: (ball, peg)
constexpr uint32_t kAddEffect = 0x44DE40;       // effects: (kind, float x, float y, int layer, bool in front) -> effect
constexpr uint32_t kPegTone = 0x6503CC;         // its id
constexpr uint32_t kMouseX = 0x407880, kMouseY = 0x4078A0;  // (), on the board
constexpr uint32_t kTurnBrick = 0x47A010;       // brick: (angle)
constexpr uint32_t kSetAim = 0x436FD0;          // logic: (angle)
constexpr uint32_t kAimAtMouse = 0x43ECE0;      // logic: (bool turnTheCannon)
constexpr uint32_t kTurnGun = 0x4843A0;         // cannon: (angle, bool atOnce)
constexpr uint32_t kBallStep = 0x47A450;        // ball: gravity, and where it will be. Also for the guide's and the bot's
constexpr uint32_t kBounceRound = 0x477340;     // ball: (object)
constexpr uint32_t kBounceFlat = 0x4775F0;      // ball: (velocity*, object, normal*, position*, object's velocity*, float*)
constexpr uint32_t kSuspense = 0x45E920;        // logic: (). Slow motion and the zoom to the last orange peg
constexpr uint32_t kDrawPeg = 0x47AD10;         // PegInfo: (peg, graphics). A round one
constexpr uint32_t kDrawBrick = 0x482E40;       // PegInfo: (brick, graphics)
constexpr uint32_t kDrawFlash = 0x476820;       // PegInfo: (peg, graphics)
constexpr uint32_t kDropBrick = 0x477BA0;       // brick: (). Throws its pictures away
constexpr uint32_t kShowBucket = 0x440580;      // logic: (bool). Also the wide one, if it is on
constexpr uint32_t kBendBrick = 0x481DB0;       // brick: (int row). Its picture, if it has none yet
constexpr uint32_t kApp = 0x687394, kColorBlind = 0x650A55;

struct Signature { uint32_t address; const char* bytes; };
constexpr size_t kSignatureSize = 16;
const Signature kSignatures[] = {
    {kPegHit, "\x55\x8B\xEC\x6A\xFF\x68\x58\x33\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kAddShotScore, "\x55\x8B\xEC\x83\xEC\x10\x56\x8B\xF1\x8B\x86\x08\x01\x00\x00\x8B"},
    {kFloatText, "\x55\x8B\xEC\x8B\x81\x04\x01\x00\x00\x8B\x88\x48\x01\x00\x00\x56"},
    {kSetPegType, "\x55\x8B\xEC\x8B\x81\xD0\x00\x00\x00\x85\xC0\x74\x0F\x8B\x55\x08"},
    {kContacts, "\x55\x8B\xEC\x6A\xFF\x68\xB8\x33\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kDrawEffects, "\x55\x8B\xEC\x8B\x55\x0C\x83\xEC\x08\x52\xE8\xA1\x48\xFE\xFF\x3B"},
    {kNewObject, "\x55\x8B\xEC\x6A\xFF\x68\xD3\xCF\x5B\x00\x64\xA1\x00\x00\x00\x00"},
    {kAddObject, "\x55\x8B\xEC\x6A\xFF\x68\xB0\xF5\x5B\x00\x64\xA1\x00\x00\x00\x00"},
    {kSetText, "\x55\x8B\xEC\x53\x56\x8B\xF1\x8B\x4E\x18\x83\xF9\x10\x57\x8D\x5E"},
    {kMoverInit, "\x55\x8B\xEC\x6A\xFF\x68\x53\x3A\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kMoverAt, "\x55\x8B\xEC\x83\xEC\x18\x56\x8B\xF1\x8B\x46\x48\x85\xC0\x57\x74"},
    {kAssign, "\x55\x8B\xEC\x53\x56\x8B\xD9\x8B\x33\x57\x8B\x7D\x08\x3B\xF7\x74"},
    {kListTransfer, "\x55\x8B\xEC\x51\x8B\x4D\x10\x8B\x55\x0C\xC6\x45\xFC\x00\x8B\x45"},
    {kListClear, "\x55\x8B\xEC\x51\x53\x8B\xD9\x8B\x43\x04\x57\x8B\x38\x89\x00\x8B"},
    {kWriterInit, "\x55\x8B\xEC\x6A\xFF\x68\xD0\x67\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kReaderInit, "\x55\x8B\xEC\x6A\xFF\x68\xD0\x67\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kReaderOpen, "\x55\x8B\xEC\x56\x8D\x71\x0C\x56\xE8\xB3\xFF\xFF\xFF\x8B\x45\x10"},
    {kStreamEnd, "\x55\x8B\xEC\x6A\xFF\x68\x58\x67\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kStreamFree, "\x55\x8B\xEC\x6A\xFF\x68\x27\x67\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kDrawRound, "\x55\x8B\xEC\x83\xEC\x20\x56\x8B\x75\x18\x8B\x46\x24\x8B\x56\x28"},
    {kSetLit, "\x55\x8B\xEC\x8A\x45\x08\x33\xD2\x84\xC0\x0F\x95\xC2\x88\x41\x14"},
    {kPegEffect, "\x55\x8B\xEC\x8B\x45\x08\xC7\x41\x20\x01\x00\x00\x00\x89\x41\x24"},
    {kSetThere, "\x55\x8B\xEC\x8A\x45\x08\x88\x41\x24\x88\x41\x25\x5D\xC2\x04\x00"},
    {kListErase, "\x55\x8B\xEC\x83\xEC\x08\x53\x56\x8B\x75\x10\x57\x8B\x7D\x0C\x85"},
    {kRemoveBall, "\x55\x8B\xEC\x6A\xFF\x68\xD0\xD4\x5B\x00\x64\xA1\x00\x00\x00\x00"},
    {kAddToBoard, "\x55\x8B\xEC\x8B\x91\x94\x01\x00\x00\x8D\x81\x90\x01\x00\x00\x52"},
    {kMakeBall, "\x55\x8B\xEC\x56\x8B\xF1\xE8\x75\xF8\xFF\xFF\xD9\xEE\xC7\x06\xB4"},
    {kPlaceBall, "\x55\x8B\xEC\xD9\x45\x0C\x56\x83\xEC\x08\x8B\xF1\xD9\x5C\x24\x04"},
    {kSetBurning, "\x55\x8B\xEC\x8A\x45\x08\x84\xC0\x56\x8B\xF1\x88\x86\x61\x01\x00"},
    {kSetHat, "\x55\x8B\xEC\x6A\xFF\x68\x7B\x3C\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kDoPower, "\x55\x8B\xEC\x6A\xFF\x68\xFC\x32\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kSpaceBlast, "\x55\x8B\xEC\x83\xEC\x14\x83\x3D\x44\x0A\x65\x00\x00\x53\x56\x8B"},
    {kAddEffect, "\x55\x8B\xEC\x6A\xFF\x68\x88\x17\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kPlaySound, "\x55\x8B\xEC\xD9\xEE\x83\xEC\x2C\xD9\x45\x1C\xDD\xE1\xDF\xE0\xDD"},
    {kMouseX, "\xA1\x94\x73\x68\x00\x8B\x88\x20\x03\x00\x00\x8B\x91\xE0\x00\x00"},
    {kMouseY, "\xA1\x94\x73\x68\x00\x8B\x88\x20\x03\x00\x00\x8B\x91\xE4\x00\x00"},
    {kTurnBrick, "\x55\x8B\xEC\x83\xEC\x0C\xD9\x05\x6C\x0E\x5F\x00\x56\x8B\xF1\xD9"},
    {kSetAim, "\x55\x8B\xEC\x51\xD9\x45\x08\x56\x51\xD9\x1C\x24\x8B\xF1\xE8\xCD"},
    {kAimAtMouse, "\x55\x8B\xEC\x83\xEC\x4C\x53\x8B\xD9\x83\x7B\x04\x0A\x0F\x84\x1B"},
    {kTurnGun, "\x55\x8B\xEC\xD9\x45\x08\x83\xEC\x08\x56\xD9\xC0\x8B\xF1\xD9\x86"},
    {kBallStep, "\x55\x8B\xEC\x83\xEC\x18\x56\x8B\xF1\x80\xBE\x8C\x01\x00\x00\x00"},
    {kBounceRound, "\x55\x8B\xEC\x83\xEC\x30\x56\x8B\xF1\xD9\x86\xEC\x00\x00\x00\x57"},
    {kBounceFlat, "\x55\x8B\xEC\x83\xEC\x10\x53\x56\x8B\x75\x10\x8B\x06\x8B\xD9\x80"},
    {kSuspense, "\x55\x8B\xEC\x83\xEC\x08\x56\x8B\xF1\x8B\x8E\x04\x01\x00\x00\x6A"},
    {kDrawPeg, "\x55\x8B\xEC\x83\xEC\x1C\x80\x3D\x55\x0A\x65\x00\x00\x53\x56\x57"},
    {kDrawBrick, "\x55\x8B\xEC\x83\xEC\x10\x57\x8B\xF9\x8B\x47\x10\x83\xE8\x01\x83"},
    {kDrawFlash, "\x55\x8B\xEC\x83\xEC\x64\x56\x57\x8B\xF9\x83\x7F\x18\x00\x0F\x84"},
    {kBendBrick, "\x55\x8B\xEC\x6A\xFF\x68\x0E\x3E\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kDropBrick, "\x53\x56\x57\x8B\xF1\xE8\x16\xEE\xFF\xFF\x8D\xBE\x84\x01\x00\x00"},
    {kShowBucket, "\x55\x8B\xEC\x83\xEC\x14\x80\xB9\xF6\x00\x00\x00\x00\x89\x4D\xF4"},
    // Called by mystery_pegs.cpp and fever_floor.cpp.
    {0x4E3B20, "\x55\x8B\xEC\x6A\xFF\x68\xD8\x75\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {0x4E81C0, "\x55\x8B\xEC\x6A\xFF\x68\x9B\xF4\x5B\x00\x64\xA1\x00\x00\x00\x00"},
    {0x40CEA0, "\x55\x8B\xEC\x53\x56\x8B\xF1\x8B\x4E\x18\x83\xF9\x10\x57\x8D\x5E"},
    {0x4CD000, "\x55\x8B\xEC\x8B\xC1\x80\x78\x48\x00\xD9\x40\x08\xD8\x45\x0C\x8D"},
    {0x479980, "\x55\x8B\xEC\x8B\x45\x08\x89\x41\x4C\xE8\xB2\xFF\xFF\xFF\x5D\xC2"},
};

// ------------------------------------------------------------- the parts
const Part kNothing;
const Part* const kParts[EffectCount] = {
    &kPegParade,
    &kLightsOut,
    &kBucketBrigade,
    &kMusicalPegs,
    &kRubberRoom,
    &kPopcorn,
    &kHotPotato,
    &kFeverRush,
    &kTugOfWar,
    &kMysteryPegs,
    &kChainReaction,
    &kMagnetBucket,
    &kTwinCannons,
    &kWindyDay,
    &kPowerShuffle,
    &kFeverFloor,
    &kSecondLaunch,
    &kRunawayPeg,
    &kRobinHood,
    &kBumperCars,
    &kEncore,
};
const Part* const kAbilities[] = {
    &kButterfingers,
    &kBodyguard,
};
constexpr size_t kAbilityCount = sizeof kAbilities / sizeof *kAbilities;
constexpr uint8_t kAllAbilities = (1 << kAbilityCount) - 1;

constexpr float kMostAfterBounce = 10.5f;       // with an effect that changes it. Pixels in a step

Shots g_shots;
Saved g_saved;
Own g_none;                                     // of the abilities, which keep nothing
Own* g_own = &g_none;                           // of the part that is being called
bool g_on = false;
Plan g_plan;
Spins g_first;                                  // what the wheels before the game stop at
bool (*g_shift)(void*, float&, float&) = nullptr;

// The effects first, then the abilities, always in this order. Our exceptions must not pass through the game.
// One part can set off another, so what is being called is put back each time.
template <class F> void With(uint32_t effects, bool abilities, F f) noexcept {
    if (!g_on || !Board()) return;
    Own* const before = g_own;
    try {
        for (size_t e = 0; e < EffectCount; ++e) {
            if (!(effects >> e & 1)) continue;
            g_own = &g_saved.own[e];
            f(*kParts[e]);
        }
        g_own = &g_none;
        if (abilities) for (const Part* p : kAbilities) f(*p);
    } catch (...) {}
    g_own = before;
}
template <class F> void Each(F f) noexcept { With(g_saved.on, true, f); }
#define PVP_EACH(event) Each([](const Part& p) { if (p.event) p.event(); })

// A green peg also gives the other player one of the abilities, for their next turn.
void GiveAbility(void* peg) {
    const int other = 1 - Player();
    const bool butter = (Random(0x47524545) & 1) != 0;
    g_saved.waiting[static_cast<size_t>(other)] |= butter ? Butterfingers : Bodyguard;
    const Point p = Center(peg);
    SayAt(butter ? "Butterfingers!" : "Bodyguard!", {p.x, p.y - 22}, 0xFFC8FF8A);
}

void(__fastcall* oPegHit)(void*, void*, void*, void*, int);
void __fastcall hPegHit(void* logic, void*, void* ball, void* peg, int byPower) {
    void* info = peg ? At<void*>(peg, 0xD0) : nullptr;
    if (!g_on || !info || !g_shots.flying() || logic != Logic()) {
        oPegHit(logic, nullptr, ball, peg, byPower);
        return;
    }
    const bool power = (byPower & 0xFF) != 0;
    bool counts = true;
    Each([&](const Part& p) { if (p.touch && !p.touch(ball, peg, power)) counts = false; });
    if (!counts) return;
    const bool first = !At<uint8_t>(info, 0x14), green = TypeOf(peg) == Green;
    oPegHit(logic, nullptr, ball, peg, byPower);
    if (first && At<uint8_t>(info, 0x14) && green) try { GiveAbility(peg); } catch (...) {}
    Each([&](const Part& p) { if (p.hit) p.hit(ball, peg, power, first); });
}

void(__fastcall* oContacts)(void*, void*);
void __fastcall hContacts(void* logic, void*) {
    if (g_on && g_shots.flying() && logic == Logic()) {
        struct Touch { void *ball, *object; };
        const uint8_t* manager = At<uint8_t*>(Board(), 0x13C);
        const Touch* const first = *reinterpret_cast<const Touch* const*>(manager + 0x4C);
        const Touch* const end = *reinterpret_cast<const Touch* const*>(manager + 0x50);
        for (const Touch* t = first; t != end; ++t) {
            // A ball and a peg, two balls, and a catcher or hole have rules of their own.
            const int shape = At<int>(t->object, 0x10);
            if (At<void*>(t->object, 0xD0) || shape == 1 || shape == 2) continue;
            if (std::any_of(first, t, [&](const Touch& u) { return u.ball == t->ball && u.object == t->object; })) continue;
            Each([&](const Part& p) { if (p.contact) p.contact(t->ball, t->object); });
        }
    }
    oContacts(logic, nullptr);
}

void(__fastcall* oDrawEffects)(void*, void*, void*, int);
void __fastcall hDrawEffects(void* effects, void*, void* graphics, int layer) {
    void* const board = Board();
    if (graphics && board && At<void*>(board, 0x144) == effects)
        Each([&](const Part& p) {
            if (const auto f = layer == 0 ? p.paint : layer == 1 ? p.under : layer == -1 ? p.behind : nullptr) f(graphics);
        });
    oDrawEffects(effects, nullptr, graphics, layer);
}

void(__fastcall* oBallStep)(void*, void*);
void __fastcall hBallStep(void* ball, void*) {
    // Not while it is in the cannon, waits or is carried.
    if (g_on && !At<uint8_t>(ball, 0x140) && !At<uint8_t>(ball, 0x18C) && At<int>(ball, 0x14C) <= 0)
        Each([&](const Part& p) {
            if (!p.pull) return;
            const Point by = p.pull(ball);
            At<float>(ball, 0xFC) += by.x;
            At<float>(ball, 0x100) += by.y;
        });
    oBallStep(ball, nullptr);
}

// Peggle bounces off its round things by twice this number less one, and off the flat ones by it. 0 stands for the default.
template <class F> void Bounce(void* ball, void* object, bool round, F original) {
    float keep = 0;
    if (g_on && object)
        Each([&](const Part& p) { if (p.bounce) keep = (std::max)(keep, p.bounce(ball, object)); });
    if (keep <= 0) { original(); return; }
    float& own = At<float>(object, 0x34);
    const float before = own, normal = own != 0 ? own : round ? 0.9f : 0.82f;
    const Point came = Speed(ball);
    own = (std::max)(normal, round ? (1 + keep) / 2 : keep);
    original();
    own = before;
    // Something that hits back must not make it faster and faster.
    const Point v = Speed(ball);
    const float most = (std::max)(kMostAfterBounce, std::sqrt(came.x * came.x + came.y * came.y)), speed = std::sqrt(v.x * v.x + v.y * v.y);
    if (speed > most) {
        At<float>(ball, 0xFC) = v.x * most / speed;
        At<float>(ball, 0x100) = v.y * most / speed;
    }
}
void(__fastcall* oBounceRound)(void*, void*, void*);
void __fastcall hBounceRound(void* ball, void*, void* object) {
    Bounce(ball, object, true, [&] { oBounceRound(ball, nullptr, object); });
}
void(__fastcall* oBounceFlat)(void*, void*, void*, void*, void*, void*, void*, void*);
void __fastcall hBounceFlat(void* ball, void*, void* velocity, void* object, void* normal, void* position, void* moves, void* force) {
    Bounce(ball, object, false, [&] { oBounceFlat(ball, nullptr, velocity, object, normal, position, moves, force); });
}

void(__fastcall* oSuspense)(void*, void*);
void __fastcall hSuspense(void* logic, void*) {
    bool calm = false;
    if (logic == Logic()) Each([&](const Part& p) { calm = calm || (p.calm && p.calm()); });
    if (!calm) oSuspense(logic, nullptr);
}

void(__fastcall* oDrawPeg)(void*, void*, void*, void*);
void(__fastcall* oDrawBrick)(void*, void*, void*, void*);
void(__fastcall* oDrawFlash)(void*, void*, void*, void*);
bool Painted(void* info, void* peg, void* graphics, bool brick) {
    if (!On() || At<uint8_t>(info, 0x14) || info != At<void*>(peg, 0xD0)) return false;     // the game draws a flashing peg twice
    const Part::Draws straight = [](void* i, void* p, void* g) { oDrawPeg(i, nullptr, p, g); };
    const Part::Draws bent = [](void* i, void* p, void* g) { oDrawBrick(i, nullptr, p, g); };
    const Part::Draws original = brick ? bent : straight;
    bool done = false;
    Each([&](const Part& p) { done = done || (p.paintPeg && p.paintPeg(peg, graphics, brick, original)); });
    return done;
}
void __fastcall hDrawPeg(void* info, void*, void* peg, void* graphics) {
    if (!Painted(info, peg, graphics, false)) oDrawPeg(info, nullptr, peg, graphics);
}
void __fastcall hDrawBrick(void* info, void*, void* brick, void* graphics) {
    if (!Painted(info, brick, graphics, true)) oDrawBrick(info, nullptr, brick, graphics);
}
void __fastcall hDrawFlash(void* info, void*, void* peg, void* graphics) {
    bool secret = false;
    if (On()) Each([&](const Part& p) { secret = secret || (p.secret && p.secret(peg)); });
    if (!secret) oDrawFlash(info, nullptr, peg, graphics);
}

// The straight bricks are in the application object, from 7DC on. The mark for color-blind players is drawn on top.
void(__fastcall* oBendBrick)(void*, void*, int);
void __fastcall hBendBrick(void* brick, void*, int row) {
    void* own = nullptr;
    if (On() && row >= 0 && row < 8) Each([&](const Part& p) { if (p.straight && !own) own = p.straight(row); });
    if (!own) { oBendBrick(brick, nullptr, row); return; }
    void*& picture = At<void*>(*reinterpret_cast<void**>(kApp), 0x7DC + 4 * static_cast<size_t>(row));
    uint8_t& marks = *reinterpret_cast<uint8_t*>(kColorBlind);
    void* const wasPicture = std::exchange(picture, own);
    const uint8_t wasMarks = std::exchange(marks, uint8_t(0));
    oBendBrick(brick, nullptr, row);
    picture = wasPicture;
    marks = wasMarks;
}

struct Hook { uint32_t target; void* detour; void** original; };
#define PVP_HOOK(name) {k##name, reinterpret_cast<void*>(&h##name), reinterpret_cast<void**>(&o##name)}
const Hook kHooks[] = {PVP_HOOK(PegHit), PVP_HOOK(Contacts), PVP_HOOK(DrawEffects), PVP_HOOK(BallStep), PVP_HOOK(BounceRound), PVP_HOOK(BounceFlat),
                       PVP_HOOK(Suspense), PVP_HOOK(DrawPeg), PVP_HOOK(DrawBrick), PVP_HOOK(DrawFlash), PVP_HOOK(BendBrick)};
#undef PVP_HOOK

// The game's string: an allocator, the text or a pointer to it, its size and its room.
struct Text {
    explicit Text(const std::string& s) : text(s) {
        size = static_cast<uint32_t>(text.size());
        if (size < sizeof inside) { memcpy(inside, text.data(), size); room = sizeof inside - 1; }
        else { const char* at = text.c_str(); memcpy(inside, &at, sizeof at); room = size; }
    }
    Text(const Text&) = delete;
    Text& operator=(const Text&) = delete;
    void* Pointer() { return &allocator; }
    uint32_t allocator = 0;
    char inside[16] = {};
    uint32_t size = 0, room = 0;
    std::string text;
};

template <class F> void ForEach(void* head, F f) {      // of one of the game's lists
    if (!head) return;
    for (void* n = At<void*>(head, 0); n != head; n = At<void*>(n, 0)) f(At<void*>(n, 8));
}

struct Node { void *next, *prev, *object; };
struct List { void* unused = nullptr; void* head = nullptr; int size = 0; };

void* MoverOf(void* object) { return At<void*>(object, 0x48); }
bool Called(void* object, const char* name) {
    const uint32_t size = At<uint32_t>(object, 0x70);
    const char* text = At<uint32_t>(object, 0x74) < 16 ? &At<char>(object, 0x60) : At<const char*>(object, 0x60);
    return size == strlen(name) && memcmp(text, name, size) == 0;
}
// To where its mover has it now, at rest. The game's own step also counts its clock.
void Settle(void* object) {
    for (int i = 0; i < 2; ++i) {
        --At<int>(object, 0x4C);
        CallVirtual(object, 0x58);
    }
}

} // namespace

// ------------------------------------------------------------- engine.h
void SetShift(bool (*shift)(void*, float&, float&)) { g_shift = shift; }
bool Install(const Shots& shots, std::string& error) {
    g_shots = shots;
    for (const Signature& s : kSignatures) {
        const uint8_t* code = reinterpret_cast<const uint8_t*>(s.address);
        const size_t skip = code[0] == 0xE9 ? 5 : 0;    // hooked by another mod
        if (memcmp(code + skip, s.bytes + skip, kSignatureSize - skip) == 0) continue;
        char text[80];
        wsprintfA(text, "Peggle's code is different from version 1.01 (at %X).", s.address);
        error = text;
        return false;
    }
    MH_STATUS status = MH_OK;
    for (const Hook& h : kHooks) {
        void* target = reinterpret_cast<void*>(h.target);
        status = MH_CreateHook(target, h.detour, h.original);
        if (status == MH_OK) status = MH_EnableHook(target);
        if (status != MH_OK) break;
    }
    if (status == MH_OK) return true;
    Remove();
    error = std::string("Chaos Mode could not be hooked: ") + MH_StatusToString(status);
    return false;
}
void Remove() {
    for (const Hook& h : kHooks) {
        MH_DisableHook(reinterpret_cast<void*>(h.target));
        MH_RemoveHook(reinterpret_cast<void*>(h.target));
    }
}

void Open(const Plan* plan) {
    g_on = plan != nullptr;
    g_plan = plan ? *plan : Plan();
    g_first = plan ? FirstSpins(*plan) : Spins();
    g_saved = {};
}
bool On() { return g_on; }
uint32_t Active() { return g_on ? g_saved.on : 0; }
void Bring(uint32_t effects) {
    effects &= ~g_saved.on;
    g_saved.on |= effects;
    With(effects, false, [](const Part& p) { *g_own = {}; if (p.start) p.start(); });
}
void Start() {
    g_saved = {};                       // also after a restart
    if (!g_on || !Board()) return;
    g_saved.first = g_saved.last = static_cast<uint8_t>(Player());
    Bring(g_first.Results());
    With(0, true, [](const Part& p) { if (p.start) p.start(); });
}
bool Due(bool changed) {                // whether the wheels turn before this turn
    switch (g_plan.every) {
    case Every::Game:      return false;
    case Every::Round:     return changed && Player() == g_saved.first;
    case Every::Turn:      return changed;
    case Every::OtherBall: return g_saved.balls >= 2;
    case Every::Ball:      return true;
    }
    return false;
}
bool Turn(Spins& spins) {
    if (!g_on || !Board()) return false;
    g_saved.now = std::exchange(g_saved.waiting[static_cast<size_t>(Player())], uint8_t(0));
    PVP_EACH(turn);
    ++g_saved.balls;
    const bool changed = g_saved.last != Player();
    g_saved.last = static_cast<uint8_t>(Player());
    if (!Due(changed)) return false;
    g_saved.balls = 0;
    const uint32_t was = g_saved.on;
    spins = SpinsFor(g_plan, Mix(g_plan.seed, 0x5350494E + ++g_saved.spins), g_plan.played | g_first.Results() | g_saved.had, was);
    if (!spins.count) return false;     // all of them are on
    const uint32_t next = spins.Results();
    g_saved.had |= next;
    if (!g_plan.stack) {
        With(was & ~next, false, [](const Part& p) { if (p.stop) p.stop(); *g_own = {}; });
        g_saved.on &= next;
    }
    Bring(next);
    return true;
}
void Begin() { PVP_EACH(begin); }
void StepAll() { PVP_EACH(step); }
void Ended() { PVP_EACH(ended); }
void Over() { PVP_EACH(over); }
void Aiming() { PVP_EACH(aiming); }
bool HoldsAim() { return Now(Butterfingers); }
bool Click(int32_t& value) {
    bool chosen = false;
    float f = 0;
    Each([&](const Part& p) { chosen = chosen || (p.click && p.click(f)); });
    memcpy(&value, &f, sizeof f);
    return chosen;
}
void Chosen(int32_t value) {
    float f;
    memcpy(&f, &value, sizeof f);
    Each([&](const Part& p) { if (p.chosen) p.chosen(f); });
}
bool Takes(int32_t value) {
    bool yes = false;
    float f;
    memcpy(&f, &value, sizeof f);
    Each([&](const Part& p) { yes = yes || (p.takes && p.takes(f)); });
    return yes;
}
float Slip() {
    float by = 0;
    Each([&](const Part& p) { if (p.slip) by += p.slip(); });
    return by;
}
bool Decided() {
    bool yes = false;
    Each([&](const Part& p) { yes = yes || (p.decided && p.decided()); });
    return yes;
}
int Oranges() {                         // the board is still being made, so nothing is on yet
    for (size_t e = 0; e < EffectCount; ++e) if (g_first.Results() >> e & 1 && kParts[e]->oranges) return kParts[e]->oranges();
    return 0;
}
void Draw(void* graphics) { Each([&](const Part& p) { if (p.draw) p.draw(graphics); }); }

bool Valid(const Saved& s) {
    if (!g_on || (s.now | s.waiting[0] | s.waiting[1]) > kAllAbilities || (s.on | s.had) > kAllEffects || s.first > 1 || s.last > 1) return false;
    if (Clashing(s.on) & s.on) return false;
    for (size_t e = 0; e < EffectCount; ++e) {
        const Own& own = s.own[e];
        const bool on = s.on >> e & 1;
        if (on && kParts[e]->valid ? !kParts[e]->valid(own) : own.data != Own().data) return false;
    }
    return true;
}
void Restore(const Saved& s) {
    g_saved = s;
    PVP_EACH(loaded);
}

// ------------------------------------------------------------- rules.h
Saved& State() { return g_saved; }
Own& Data() { return *g_own; }
bool Started() { return g_saved.spins > 0; }
bool Now(Ability a) { return On() && (g_saved.now & a) != 0; }
bool Flying() { return g_shots.flying(); }
uint32_t Step() { return Flying() ? g_shots.step() : 0; }
uint32_t Random(uint32_t what) {
    return Mix(Mix(Mix(g_shots.seed(), 0x4348414F), Flying() ? Step() + 1 : 0), what);
}

void* Board() { return g_shots.board ? g_shots.board() : nullptr; }
void* Logic() { void* board = Board(); return board ? At<void*>(board, 0x154) : nullptr; }

std::vector<Peg> Pegs(bool cleared) {
    std::vector<Peg> pegs;
    int id = 0;
    ForEach(At<void*>(Logic(), 0x344), [&](void* peg) {
        void* info = At<void*>(peg, 0xD0);
        if (info && (cleared || (!At<uint8_t>(info, 0x14) && At<uint8_t>(peg, 0x25)))) pegs.push_back({peg, info, id});
        ++id;
    });
    return pegs;
}
Point Center(void* object) {
    float xy[2] = {};
    CallVirtual(object, 0x74, &xy[0]);
    return {xy[0], xy[1]};
}
int TypeOf(void* peg) { return At<int>(At<void*>(peg, 0xD0), 0x10); }
bool Lit(void* peg) { return At<uint8_t>(At<void*>(peg, 0xD0), 0x14) != 0; }

// An unlit peg is in the game's set of oranges or in the one of all others. The sets count references: insert first.
void SetType(void* peg, int type) {
    const int old = TypeOf(peg);
    if (old == type) return;
    Call(kSetPegType, peg, type);
    if (type == Purple) Call<void*>(kAssign, &At<void*>(Logic(), 0x170), peg);
    if (Lit(peg) || (old == Orange) == (type == Orange)) return;
    uint8_t* const sets[] = {&At<uint8_t>(Logic(), 0x364), &At<uint8_t>(Logic(), 0x358)};
    uint32_t answer[3] = {};
    Call(kSetInsert, sets[type == Orange], &answer[0], &peg);
    Call(kSetErase, sets[old == Orange], &peg);
}

std::vector<void*> Balls() {
    std::vector<void*> balls;
    ForEach(At<void*>(Board(), 0x1A0), [&](void* ball) { balls.push_back(ball); });
    return balls;
}
Point Speed(void* ball) { return {At<float>(ball, 0xFC), At<float>(ball, 0x100)}; }
void SetSpeed(void* ball, Point v) { CallVirtual(ball, 0x4C, v.x, v.y); }
void Move(void* object, Point p) { CallVirtual(object, 0x44, p.x, p.y); }

int Player() { return At<int>(Logic(), 0x128) == 1 ? 1 : 0; }
int ScoreOf(int player) { return At<int>(Logic(), 0x174 + 4 * (player == 1)); }
int OrangesLeft() { return At<int>(Logic(), 0x360); }
int ShotScore() { return At<int>(Logic(), 0x108); }
int Multiplier() { return At<int>(Logic(), 0x114); }
void Light(void* ball, void* peg) { Call(kPegHit, Logic(), ball, peg, 1); }
void AddToShot(int points) { Call(kAddShotScore, Logic(), points); }
void AddToPeg(int points) {
    void* logic = Logic();
    At<int>(logic, 0x10C) += points;
    AddToShot(points * At<int>(logic, 0x12C));
}
bool Counts() { return At<uint8_t>(Logic(), 0x18) != 0; }
bool Counting() { const int state = At<int>(Logic(), 4); return state == 2 || state == 3; }     // Shot, PostShot
int StylePoints() { return At<int>(Logic(), 0x110); }
void AddStylePoints(int points) { At<int>(Logic(), 0x110) += points; }
int BallsOf(int player) { return At<int>(Logic(), 0x17C + 4 * (player == 1)); }
int TurnsLeft(int power) { return At<int>(Logic(), 0x1D4 + 8 * static_cast<size_t>(power) + 4 * Player()); }
std::vector<void*> Objects() {
    std::vector<void*> all;
    ForEach(At<void*>(Board(), 0x194), [&](void* object) { all.push_back(object); });
    return all;
}
bool Named(void* object, const char* begin) {
    const uint32_t size = At<uint32_t>(object, 0x70);
    const char* name = At<uint32_t>(object, 0x74) < 16 ? &At<char>(object, 0x60) : At<const char*>(object, 0x60);
    return size >= strlen(begin) && !memcmp(name, begin, strlen(begin));
}
void SayAt(const std::string& text, Point p, uint32_t color) {
    Text t(text);
    void* shown = Call<void*>(kFloatText, Logic(), t.Pointer(), p.x, p.y, -1);
    if (shown) At<uint32_t>(shown, 0x60) = color & 0xFFFFFF;
}

// ------------------------------------------------------------- objects of one's own
void* AddBumper(const char* name, Point p, float radius, uint32_t color) {
    void* o = reinterpret_cast<void*(__cdecl*)(int)>(kNewObject)(5);
    At<float>(o, 0x13C) = radius;
    At<uint32_t>(o, 0x44) = color & 0xFFFFFF;
    Call(kSetText, &At<uint8_t>(o, 0x5C), name, static_cast<int>(strlen(name)));
    Move(o, p);
    uint8_t* list = &At<uint8_t>(Board(), 0x190);
    Call(kAddObject, Board(), o, list, At<void*>(list, 4));
    return o;
}
void Drive(void* object, int way, Point middle, int reach, int period, int phase) {
    void* m = Call<void*>(kMoverInit, reinterpret_cast<void*(__cdecl*)(size_t)>(kNew)(kMoverSize));
    At<int>(m, 0x10) = way;
    At<int>(m, 0x14) = phase;
    At<int>(m, 0x18) = reach;
    At<int>(m, 0x1C) = period;
    At<Point>(m, 0x5C) = At<Point>(m, 0x54) = middle;
    Call(kAssign, &At<void*>(object, 0x48), m);
    At<uint8_t>(object, 0x26) = 1;
    Settle(object);
}
void Steer(void* object, Point middle) { if (void* m = MoverOf(object)) At<Point>(m, 0x5C) = middle; }
void Shift(void* object, float part) {
    void* m = MoverOf(object);
    if (!m) return;
    At<float>(m, 0x20) += part;
    Settle(object);
}

std::vector<void*> Copy(const std::vector<void*>& objects) {
    std::vector<void*> copies;
    if (objects.empty()) return copies;
    const int old = std::exchange(*reinterpret_cast<int*>(kOldLevel), 0);
    alignas(8) uint8_t writer[0xC0] = {}, reader[0xC0] = {}, memory[0x20] = {};
    std::vector<Node> nodes(objects.size() + 1);
    for (size_t i = 0; i < nodes.size(); ++i)
        nodes[i] = {&nodes[(i + 1) % nodes.size()], &nodes[(i + nodes.size() - 1) % nodes.size()], i ? objects[i - 1] : nullptr};
    List from, to;
    from.head = nodes.data();
    from.size = static_cast<int>(objects.size());
    Node end = {&end, &end, nullptr};
    to.head = &end;
    const auto transfer = reinterpret_cast<void(__cdecl*)(void*, void*, int)>(kListTransfer);
    Call(kMemoryInit, memory);
    Call(kMemoryReserve, memory, 0x20);
    Call(kWriterInit, writer, static_cast<void*>(memory));
    At<int>(writer, 0x48) = kStreamVersion;
    transfer(writer, &from, 0);
    Call(kStreamEnd, writer);
    Call(kReaderInit, reader);
    Call(kReaderOpen, reader, At<void*>(memory, 8), At<int>(memory, 0xC), 0);
    At<int>(reader, 0x48) = kStreamVersion;
    transfer(reader, &to, 0);
    Call(kStreamEnd, reader);
    ForEach(to.head, [&](void* o) { copies.push_back(o); });
    void* const board = Board();
    void* const list = &At<uint8_t>(board, 0x190);
    void* const head = At<void*>(list, 4);
    for (void* n = At<void*>(head, 0); n != head; n = At<void*>(n, 0))
        for (size_t i = 0; i < objects.size() && i < copies.size(); ++i) {
            if (At<void*>(n, 8) != objects[i]) continue;
            CallVirtual(copies[i], 0x3C);           // its picture
            Call(kAddObject, board, copies[i], list, n);
        }
    Call(kListClear, &to);                          // the board has them now
    Call(kStreamFree, reader);
    Call(kStreamFree, writer);
    CallVirtual(memory, 0, 0);
    *reinterpret_cast<int*>(kOldLevel) = old;
    return copies;
}

std::vector<void*> Named(const char* name) {
    std::vector<void*> found;
    if (void* board = Board()) ForEach(At<void*>(board, 0x194), [&](void* o) { if (Called(o, name)) found.push_back(o); });
    return found;
}
void Rename(void* object, const char* name) { Call(kSetText, &At<uint8_t>(object, 0x5C), name, static_cast<int>(strlen(name))); }
void Follow(void* object, void* other) {
    void *const mine = MoverOf(object), *const theirs = MoverOf(other);
    if (mine && theirs) {
        memcpy(&At<uint8_t>(mine, 0x10), &At<uint8_t>(theirs, 0x10), 0x38);     // up to 48, the object that it is tied to
        memcpy(&At<uint8_t>(mine, 0x54), &At<uint8_t>(theirs, 0x54), 0x10);
    }
    At<int>(object, 0x4C) = At<int>(other, 0x4C);
    for (const size_t flag : {0x24, 0x25, 0x26, 0x28, 0x29}) At<uint8_t>(object, flag) = At<uint8_t>(other, flag);
    if (mine) Settle(object);
}
void Redraw(void* brick) { if (At<int>(brick, 0x10) == 5) Call(kDropBrick, brick); }    // the game makes it when it needs it
void ShowBucket() { Call(kShowBucket, Logic(), 1); }
void Switch(void* object, bool on) { At<uint8_t>(object, 0x24) = At<uint8_t>(object, 0x25) = on; }
void SwitchSolid(void* object, bool on) { At<uint8_t>(object, 0x24) = on; }
bool Solid(void* object) { return At<uint8_t>(object, 0x24) != 0; }
std::vector<void*> Solids() {
    std::vector<void*> found;
    ForEach(At<void*>(Board(), 0x194), [&](void* o) {
        const int shape = At<int>(o, 0x10);
        if (Solid(o) && shape >= 3 && shape <= 5) found.push_back(o);
    });
    return found;
}
Box BoxOf(void* object) { return At<Box>(object, 0x14); }
bool Round(void* object) { return At<int>(object, 0x10) == 3; }
bool Turns(void* object) {
    void* m = MoverOf(object);
    const int way = m ? std::abs(At<int>(m, 0x10)) : 0;
    return (way >= 6 && way <= 9) || way == 12;
}
Point Later(void* object, float part) {
    void* m = MoverOf(object);
    if (!m || !At<uint8_t>(object, 0x26) || At<void*>(m, 0x48)) return {};      // the last: it hangs on another mover
    uint8_t copy[kMoverSize];
    memcpy(copy, m, sizeof copy);
    Call(kMoverAt, copy, At<int>(object, 0x4C), part);
    const Point then = At<Point>(copy, 0x54), now = At<Point>(m, 0x54);
    return {then.x - now.x, then.y - now.y};
}
int AddPeg(int points) {
    void* logic = Logic();
    points *= Multiplier();
    At<int>(logic, 0x10C) += points;
    const int all = At<int>(logic, 0x12C)++ * points + At<int>(logic, 0x10C);
    AddToShot(all);
    return all;
}

// ------------------------------------------------------------- for `paint` and for the ears
Point Shown(void* object) {
    Point p = Center(object), more;
    if (g_shift && g_shift(object, more.x, more.y)) p = {p.x + more.x, p.y + more.y};
    return p;
}
void Picture(void* graphics, uint32_t image, Point middle, float radius, uint32_t tint, bool add, const int* part) {
    void* const picture = *reinterpret_cast<void**>(image);
    if (!picture || radius < 0.5f) return;
    const int color[4] = {static_cast<int>(tint >> 16 & 255), static_cast<int>(tint >> 8 & 255), static_cast<int>(tint & 255),
                          static_cast<int>(tint >> 24)};
    Call(kSetColorize, graphics, static_cast<int>(tint != 0xFFFFFFFF));
    Call(kSetColor, graphics, &color[0]);
    Call(kSetDrawMode, graphics, static_cast<int>(add));
    reinterpret_cast<void(__cdecl*)(void*, float, float, float, void*, const int*, int)>(kDrawRound)(
        graphics, middle.x, middle.y, radius, picture, part, 0);
    Call(kSetColorize, graphics, 0);
    Call(kSetDrawMode, graphics, 0);
}
void Sound(uint32_t sound, float volume, float halfTones) {
    void* const sounds = At<void*>(Board(), 0x158);
    const int id = *reinterpret_cast<const int*>(sound);
    if (sounds && id > 0) Call(kPlaySound, sounds, id, halfTones, 0, 0, 10, volume);
}

bool Fever() { return At<uint8_t>(Logic(), 0xF6) != 0; }
bool Closeup() { return At<int>(Board(), 0x108) > 0; }
float Radius(void* ball) { return At<float>(ball, 0x13C); }
float Height() { return static_cast<float>(At<int>(Board(), 0x1B4)); }
Point Cannon() {
    void* gun = At<void*>(Board(), 0xBC);
    return {At<float>(gun, 0x114), At<float>(gun, 0x118)};
}
bool Waiting() { return At<int>(Logic(), 4) == 1; }
Mark MarkOf(void* ball) { return {ball, At<int>(ball, 0x58)}; }

void* AddBall(Point p, Point speed, void* like) {
    void* memory = reinterpret_cast<void*(__cdecl*)(size_t)>(kNew)(kBallSize);
    if (!memory) return nullptr;
    void* ball = Call<void*>(kMakeBall, memory, 0);
    if (At<uint8_t>(like, 0x161)) Call(kSetBurning, ball, 1);
    Call(kPlaceBall, ball, p.x, p.y);
    SetSpeed(ball, speed);
    Call(kAddToBoard, Board(), ball);        // the board's lists hold it from here on
    if (At<void*>(like, 0x188) || At<uint8_t>(like, 0x18C)) Call(kSetHat, ball, 1, 1);
    return ball;
}
void RemoveBall(void* ball) { Call(kRemoveBall, Board(), ball); }
bool Returns(void* ball) { return At<uint8_t>(ball, 0x160) != 0; }
void MakeReturn(void* ball) { At<uint8_t>(ball, 0x160) = 1; }
void FallOut(void* ball) { Call(kSpookyBack, Logic(), ball); }

// As new, and no longer among the pegs that disappear after the shot. A burning ball has also hidden it.
bool Unlight(void* peg) {
    void* const logic = Logic();
    void* const info = At<void*>(peg, 0xD0);
    void* const lit = &At<uint8_t>(logic, 0x34C);
    void* const head = At<void*>(lit, 4);
    void* node = At<void*>(head, 0);
    while (node != head && At<void*>(node, 8) != peg) node = At<void*>(node, 0);
    if (node == head || !At<uint8_t>(info, 0x14) || At<int>(peg, 0xC8)) return false;     // C8: it is fading
    uint32_t answer[3] = {};
    Call(kSetInsert, &At<uint8_t>(logic, TypeOf(peg) == Orange ? 0x358 : 0x364), &answer[0], &peg);
    Call(kListErase, lit, &answer[0], lit, node);
    Call(kSetLit, info, 0);
    At<int>(info, 0x1C) = 0;                // how often it was hit, for the ones that crumble
    Call(kSetThere, peg, 1);
    CallVirtual(peg, 0x50, 1);              // a brick's picture
    return true;
}
bool CanBeOrange(void* peg) { return At<uint8_t>(At<void*>(peg, 0xD0), 0x15) != 0; }
int SinceHit(void* peg) { return At<int>(At<void*>(peg, 0xD0), 0x18); }

int PowerOf(int player) { return At<int>(Logic(), 0x1C4 + 4 * (player == 1)); }
void StartPower(void* ball, void* peg, int power) { Call(kDoPower, Logic(), ball, peg, power, 1); }
void Explode(void* ball, void* peg) { Call(kSpaceBlast, Logic(), ball, peg); }
void Glow(void* peg) { Call(kPegEffect, At<void*>(peg, 0xD0), 2); }
void Spark(Point p, Point speed, uint32_t color, int steps) {
    void* e = Call<void*>(kAddEffect, At<void*>(Board(), 0x144), 6, p.x, p.y, 0, 0);
    At<int>(e, 0x10) = steps;
    At<float>(e, 0x1C) = speed.x;
    At<float>(e, 0x20) = speed.y;
    At<uint32_t>(e, 0x34) = color | 0xFF000000;
    At<int>(e, 0x38) = 1;                   // that color, not its own
}
void Tone(float pitch, float volume, int delay) {
    Call(kPlaySound, At<void*>(Board(), 0x158), *reinterpret_cast<int*>(kPegTone), pitch, 0, delay, 6, volume);
}

void* Bucket() {
    if (Fever()) return nullptr;
    const std::vector<void*> found = Named("freeball");
    return found.empty() ? nullptr : found.front();
}
bool Moving() {
    void* board = Board();
    const bool slow = At<uint8_t>(board, 0xC1) && At<int>(board, 0xCC) + At<int>(board, 0xD0) < 1000;    // as 402BA0 finds out
    return !slow && At<int>(Logic(), 4) != 10;      // in state 10 a power is announced
}
constexpr int kBrick = 5;                           // the shape of an object
Stand StandOf(void* peg) {
    Stand s;
    void* mover = At<void*>(peg, 0x48);
    if (At<int>(peg, 0x10) == kBrick) s.angle = At<float>(peg, 0x11C);
    if (!mover) { s.at = Center(peg); return s; }
    s.at = {At<float>(mover, 0x5C), At<float>(mover, 0x60)};
    s.tied = At<void*>(mover, 0x48) != nullptr;
    const int type = std::abs(static_cast<int>(At<int8_t>(mover, 0x10)));
    const float x = std::fabs(static_cast<float>(At<int16_t>(mover, 0x18))), y = std::fabs(static_cast<float>(At<int16_t>(mover, 0x28)));
    s.wide = type == 1 ? 0 : x;                     // 1 only goes up and down, 2 to and fro
    s.high = type == 2 ? 0 : type != 1 && y > 0 ? y : x;
    return s;
}
void SetStand(void* peg, Point at, float angle) {
    if (void* mover = At<void*>(peg, 0x48)) {       // Peggle does the rest, in this step
        At<float>(mover, 0x5C) = at.x;
        At<float>(mover, 0x60) = at.y;
        return;
    }
    const Point was = Center(peg);
    Move(peg, at);
    SetSpeed(peg, {at.x - was.x, at.y - was.y});
    if (At<int>(peg, 0x10) != kBrick) return;
    float& now = At<float>(peg, 0x11C);
    const float by = std::remainder(angle - now, 6.2831853f);
    At<float>(peg, 0x120) = by;                     // as 47BD50 does it for a brick with a path
    At<float>(peg, 0x128) = now = angle;
    Call(kTurnBrick, peg, angle);
}
bool Mine() { return g_shots.mine(); }
bool ByBot() { return g_shots.byBot(); }
float ShotSpeed() { return At<float>(At<void*>(Board(), 0xBC), 0x160); }
void Hold(void* ball, Point p) {
    At<int>(ball, 0x14C) = 2;                       // Peggle lets a ball wait for so many steps, without gravity
    At<uint8_t>(ball, 0x24) = 0;
    Move(ball, p);
    SetSpeed(ball, {});
    At<int>(Logic(), 0x38) = 0;                     // steps without a new peg: it takes stuck balls away
}
void LetGo(void* ball, Point speed) {
    At<int>(ball, 0x14C) = 0;
    At<uint8_t>(ball, 0x24) = 1;
    SetSpeed(ball, speed);
}
Point Mouse() {
    const auto at = [](uint32_t fn) { return static_cast<float>(reinterpret_cast<int(__cdecl*)()>(fn)()); };
    return {at(kMouseX), at(kMouseY)};
}
bool Visible(void* object) { return At<uint8_t>(object, 0x25) != 0; }
float Aim() { return At<float>(Logic(), 0xE0); }
float SetAim(float angle) {
    Call(kSetAim, Logic(), angle);
    Call<bool>(kTurnGun, At<void*>(Board(), 0xBC), Aim(), 1);
    return Aim();
}
bool AimAtMouse() {
    if (!At<uint8_t>(Logic(), 0x1F)) return false;
    Call(kAimAtMouse, Logic(), 0);
    return true;
}
bool Covered() { return At<int>(*reinterpret_cast<void**>(0x687394), 0x32C) > 0 || At<float>(Board(), 0xF8) > 0; }
double Seconds() {
    static const double tick = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return 1.0 / static_cast<double>(f.QuadPart); }();
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return static_cast<double>(now.QuadPart) * tick;
}

} // namespace chaos
} // namespace pvp
