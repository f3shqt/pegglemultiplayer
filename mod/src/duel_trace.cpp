// The recorder: see duel_trace.h. It hooks one function, the tick of the board, and only
// reads there. Everything it needs in a tick was set aside beforehand, outside the game's heap.
#define NOMINMAX
#include <windows.h>
#include <intrin.h>

#include <MinHook.h>

#include "duel_trace.h"

namespace pvp {
namespace trace {
namespace {

template <class T> T& At(void* p, size_t offset) {
    return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + offset);
}
template <class R = void, class... A> R Call(uint32_t fn, void* self, A... a) {
    return reinterpret_cast<R(__thiscall*)(void*, A...)>(fn)(self, a...);
}

constexpr uint32_t kAppPtr = 0x687394;
constexpr uint32_t kRng = 0x686840;             // MT19937: 624 words, then how many were used
constexpr uint32_t kRngWords = 624;
constexpr uint32_t kSseMaths = 0x688FE8;        // int in the game's C library

constexpr uint32_t kBoardTick = 0x410AE0;       // hooked. Board: (bool more). Moves everything once
constexpr uint32_t kSaveBoard = 0x4249C0;       // Board: returns a new saved board, as for Undo
constexpr uint32_t kLoadBoard = 0x424A70;       // Board: (saved board, bool withReplay)
constexpr uint32_t kFire = 0x48461A;            // not called, inside the cannon's shot: 1B0 to 1BC
constexpr uint32_t kMoverTick = 0x479A7E;       // not called: a moving object counts its ticks at 4C
constexpr uint32_t kRandom = 0x4FB6A0;          // not called: the generator's index is at 9C0
constexpr uint32_t kSetSpeed = 0x475600;        // not called: the ball's speed is at FC and 100
constexpr uint32_t kPosition = 0x474E40;        // not called: the ball's position is at EC and F0

struct Signature { uint32_t address; const char* bytes; };
constexpr size_t kSignatureSize = 16;
const Signature kSignatures[] = {
    {kBoardTick, "\x55\x8B\xEC\x83\xEC\x0C\x53\x56\x57\x8B\xF9\x8B\x8F\x54\x01\x00"},
    {kSaveBoard, "\x55\x8B\xEC\x6A\xFF\x68\x96\xFB\x5B\x00\x64\xA1\x00\x00\x00\x00"},
    {kLoadBoard, "\x55\x8B\xEC\x6A\xFF\x68\xCB\xFB\x5B\x00\x64\xA1\x00\x00\x00\x00"},
    {kFire, "\xD9\x86\x50\x01\x00\x00\xD9\x9E\xB0\x01\x00\x00\xD9\x86\x58\x01"},
    {kMoverTick, "\x83\x46\x4C\x01\xEB\x06\x83\x79\x48\x00\x74\x0F\xD9\xEE\x8B\x46"},
    {kRandom, "\x81\xB9\xC0\x09\x00\x00\x70\x02\x00\x00\x0F\x8C\xAE\x00\x00\x00"},
    {kSetSpeed, "\x55\x8B\xEC\xD9\x45\x08\xD9\x99\xFC\x00\x00\x00\xD9\x45\x0C\xD9"},
    {kPosition, "\x55\x8B\xEC\x8B\x45\x08\xD9\x81\xEC\x00\x00\x00\xD9\x18\xD9\x81"},
};

enum { PreShot = 1, Shot = 2, LevelDone = 5, InitLevel = 8 };       // LogicMgr states
enum { Opening = 1, Ball = 2, Round = 3, Line = 4, Polygon = 5 };   // shapes of objects
constexpr uint32_t kMaxPegs = 1024;

bool g_installed = false, g_echo = false;
wchar_t g_folder[MAX_PATH];
unsigned g_file = 0;

struct {
    bool on;
    void* board;                                // only compared
    uint32_t flags, frames, used;
    uint32_t start[kStart], objects[kMaxObjects], objectCount;
    uint32_t x87, sse;
    uint32_t firstIndex, twists, firstWord, lastPeg;
    uint8_t hit[kMaxPegs];
} g;
uint32_t* g_words = nullptr;
unsigned g_shots = 0;                           // recorded so far

uint32_t Word(void* p, size_t offset) { return At<uint32_t>(p, offset); }

// The game's std::list: first node at head, value at +8.
template <class F> void Each(void* list, F f) {
    void* head = At<void*>(list, 4);
    uint32_t left = Word(list, 8);
    if (!head) return;
    for (void* n = At<void*>(head, 0); left-- && n && n != head; n = At<void*>(n, 0))
        if (void* o = At<void*>(n, 8)) f(o);
}
void* Objects(void* board) { return &At<uint8_t>(board, 0x190); }
void* Balls(void* board) { return &At<uint8_t>(board, 0x19C); }

bool IsBucket(void* o) {                        // std::string at 5C
    if (Word(o, 0x10) != Opening || Word(o, 0x70) != 8) return false;
    const char* name = Word(o, 0x74) < 16 ? &At<char>(o, 0x60) : At<const char*>(o, 0x60);
    return name && memcmp(name, "freeball", 8) == 0;
}

uint32_t Place(uint32_t h, void* o) {
    static const uint16_t kRound[] = {0xEC, 0xF0, 0}, kLine[] = {0xEC, 0xF0, 0xF4, 0xF8, 0},
                          kPolygon[] = {0x114, 0x118, 0x11C, 0}, kOpening[] = {0xF4, 0xF8, 0x104, 0x108, 0}, kNone[] = {0};
    const uint32_t shape = Word(o, 0x10);
    for (const uint16_t* f = shape == Round ? kRound : shape == Line ? kLine : shape == Polygon ? kPolygon :
         shape == Opening ? kOpening : kNone; *f; ++f) h = Mix(h, Word(o, *f));
    return h;
}

// What stays the same during a shot. Movers have their place in every tick instead.
uint32_t ObjectHash(void* o) {
    const uint32_t shape = Word(o, 0x10);
    uint32_t h = Mix(0, shape);
    if (shape == Ball) return h;
    for (size_t f : {0x34, 0x38, 0x3C}) h = Mix(h, Word(o, f));     // how it bounces
    if (shape == Round) h = Mix(h, Word(o, 0x13C));                 // radius
    if (shape == Polygon) {                                         // corners
        const uint32_t *p = At<const uint32_t*>(o, 0xE8), *end = At<const uint32_t*>(o, 0xEC);
        if (p && end > p && end - p <= 4096) while (p != end) h = Mix(h, *p++);
    }
    void* m = At<void*>(o, 0x48);
    if (!m) return Place(h, o);
    for (size_t f = 0x10; f < 0x48; f += 4) h = Mix(h, Word(m, f)); // kind, size, period, pauses
    return h;
}

uint32_t ControlX87() {
    uint16_t cw;
    __asm fnstcw cw
    return cw;
}

void ReadFrame(void* board) {
    if (g.used + kMaxFrame + 1 > kMaxWords) { g.flags |= Full; return; }
    void* logic = At<void*>(board, 0x154);
    uint32_t* w = g_words + g.used + 1;
    memset(w, 0, kColumns * sizeof *w);
    w[Tick] = Word(logic, 8);
    w[X87] = g.x87;
    w[Sse] = g.sse;
    w[SlowMotion] = At<uint8_t>(board, 0xC1) ? Word(board, 0xCC) + 1 : 0;
    w[Inputs] = Word(logic, 0xCC);
    w[BoardTick] = Word(board, 0x1C4);

    uint32_t id = 0;
    bool found = false;
    Each(&At<uint8_t>(logic, 0x340), [&](void* peg) {
        void* info = At<void*>(peg, 0xD0);
        const uint32_t i = id++;
        if (!info) return;
        const uint8_t hit = At<uint8_t>(info, 0x14);
        w[PegHash] = Mix(Mix(Mix(w[PegHash], Word(info, 0x10)), hit | At<uint8_t>(peg, 0x24) << 8 | At<uint8_t>(peg, 0x25) << 16),
                         Word(info, 0x18) ^ Word(peg, 0xC8) << 16);
        w[PegsHit] += hit != 0;
        if (i >= kMaxPegs || g.hit[i] == hit) return;
        g.hit[i] = hit;
        if (hit && !found) { found = true; g.lastPeg = i + 1; }
    });
    if (!g.frames) g.lastPeg = 0;               // these were hit in earlier shots
    w[LastPeg] = g.lastPeg;

    // The first word of the state changes each time 624 new numbers are made.
    const uint32_t* rng = reinterpret_cast<const uint32_t*>(kRng);
    if (rng[0] != g.firstWord) { ++g.twists; g.firstWord = rng[0]; }
    w[RandomTaken] = g.twists * kRngWords + rng[kRngWords] - g.firstIndex;
    w[RandomWord] = rng[0];

    uint32_t* next = w + kColumns;
    Each(Balls(board), [&](void* ball) {
        if (w[BallCount] == kMaxBalls) return;
        ++w[BallCount];
        for (size_t f : {0xEC, 0xF0, 0xFC, 0x100}) *next++ = Word(ball, f);
    });
    Each(Objects(board), [&](void* o) {
        if (IsBucket(o)) {
            w[BucketTick] = Word(o, 0x4C);
            w[BucketX] = Word(o, 0xF4);
            w[BucketY] = Word(o, 0xF8);
        }
        void* m = At<void*>(o, 0x48);
        if (!m || w[MoverCount] == kMaxMovers) return;
        ++w[MoverCount];
        *next++ = Word(o, 0x4C);
        w[MoverHash] = Place(Mix(Mix(Mix(w[MoverHash], Word(m, 0x54)), Word(m, 0x58)), Word(m, 0x64)), o);
    });
    w[-1] = static_cast<uint32_t>(next - w);
    g.used += w[-1] + 1;
    ++g.frames;
}

void Begin(void* board, void* logic) {
    const uint32_t x87 = g.x87, sse = g.sse, flags = g.flags & (EchoFirst | EchoSecond);
    memset(&g, 0, sizeof g);
    g.on = true;
    g.board = board;
    g.x87 = x87;
    g.sse = sse;
    g.flags = flags;
    g.start[AimAsked] = Word(logic, 0xE0);
    if (void* gun = At<void*>(board, 0xBC))
        for (int i = 0; i < 4; ++i) g.start[AimUsed + i] = Word(gun, 0x1B0 + 4 * i);
    g.start[Random1] = Word(logic, 0x2C);
    g.start[Random2] = Word(logic, 0x30);
    const uint32_t* rng = reinterpret_cast<const uint32_t*>(kRng);
    for (uint32_t i = 0; i < kRngWords; ++i) g.start[RandomHash] = Mix(g.start[RandomHash], rng[i]);
    g.start[RandomIndex] = g.firstIndex = rng[kRngWords];
    g.firstWord = rng[0];
    g.start[SseMaths] = *reinterpret_cast<const uint32_t*>(kSseMaths);
    g.start[IsDuel] = At<uint8_t>(logic, 0x124);
    g.start[Player] = Word(logic, 0x128);
    for (size_t f = 0x1C4; f < 0x244; f += 4) g.start[Powers] = Mix(g.start[Powers], Word(logic, f));
    g.start[Balls1] = Word(logic, 0x17C);
    g.start[Balls2] = Word(logic, 0x180);
    Each(Objects(board), [](void* o) { if (g.objectCount < kMaxObjects) g.objects[g.objectCount++] = ObjectHash(o); });
    ReadFrame(board);
}

void Finish(bool cut) {
    g.on = false;
    if (cut) g.flags |= Cut;
    HANDLE file = INVALID_HANDLE_VALUE;
    while (file == INVALID_HANDLE_VALUE && g_file < 9999) {
        wchar_t path[MAX_PATH + 32];
        wsprintfW(path, L"%s\\shot-%04u.trace", g_folder, ++g_file);
        file = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_EXISTS) break;
    }
    if (file != INVALID_HANDLE_VALUE) {
        static uint8_t block[1 << 16];
        DWORD used = 0, done;
        Encode(g.flags, g.start, g.objects, g.objectCount, g_words, g.frames, [&](uint8_t b) {
            block[used++] = b;
            if (used == sizeof block) { WriteFile(file, block, used, &done, nullptr); used = 0; }
        });
        WriteFile(file, block, used, &done, nullptr);
        CloseHandle(file);
    }
    g.flags = 0;
    ++g_shots;
}

// True if this tick belongs to a shot that is being recorded.
bool Before(void* board) {
    void* logic = At<void*>(board, 0x154);
    const bool shot = logic && Word(logic, 4) == Shot && !At<uint8_t>(logic, 0xF5);     // F5: Instant Replay
    if (g.on && (g.board != board || !shot)) Finish(g.board != board || Word(board, 0x1A4) != 0);
    if (!shot || At<uint8_t>(board, 0xC2)) return false;        // C2: nothing moves in this tick
    g.x87 = ControlX87();
    g.sse = _mm_getcsr() & ~0x3Fu;
    if (!g.on && Word(logic, 8) == 1 && Word(board, 0x1A4) != 0) Begin(board, logic);
    return g.on;
}

void(__fastcall* oBoardTick)(void*, void*, int);
void __fastcall hBoardTick(void* board, void*, int more) {
    const bool on = Before(board);
    oBoardTick(board, nullptr, more);
    if (on) ReadFrame(board);
}

// ---- echo
// The board is saved once the player has clicked, while the game counts down to the shot, and
// loaded before both shots: loading may round a value, which must not look like a difference.
// The save does not contain the random generator or the countdown.
struct {
    enum { Idle, First, Second } phase;
    void* board;
    void* saved;
    int countdown;
    unsigned shots;
    uint32_t rng[kRngWords + 1];
} e;

void Forget() {
    if (e.saved) (*static_cast<void(__thiscall***)(void*, int)>(e.saved))[0](e.saved, 1);
    e.saved = nullptr;
    e.phase = e.Idle;
    g.flags &= ~(EchoFirst | EchoSecond);
}

bool Again(void* board, void* logic, uint32_t flag) {
    if (!Call<bool>(kLoadBoard, board, e.saved, 0)) return false;
    memcpy(reinterpret_cast<void*>(kRng), e.rng, sizeof e.rng);
    At<uint8_t>(logic, 0xEC) = 1;               // clicked
    At<uint8_t>(logic, 0xED) = 0;
    At<int>(logic, 0xF0) = e.countdown;
    e.shots = g_shots;
    g.flags = flag;
    return true;
}

} // namespace

void Frame(bool alone) {
    if (!g_installed || !g_echo) return;
    if (!alone) { if (e.phase != e.Idle) Forget(); return; }
    void* app = *reinterpret_cast<void**>(kAppPtr);
    void* board = app ? At<void*>(app, 0x7B8) : nullptr;
    void* logic = board ? At<void*>(board, 0x154) : nullptr;
    const uint32_t state = logic ? Word(logic, 4) : 0;
    if (e.phase != e.Idle && (!logic || board != e.board || state == LevelDone || state == InitLevel)) return Forget();
    if (state != PreShot || At<uint8_t>(logic, 0xF5) || At<uint8_t>(board, 0xC2)) return;
    const int countdown = At<int>(logic, 0xF0);
    if (e.phase == e.Idle) {
        const uint32_t player = Word(logic, 0x128);
        if (!At<uint8_t>(logic, 0xEC) || countdown <= 0 || player > 1) return;
        if (Word(logic, 0x20C + 4 * player) != 0) return;       // Zen Ball aims by itself
        e.board = board;
        e.countdown = countdown;
        memcpy(e.rng, reinterpret_cast<void*>(kRng), sizeof e.rng);
        e.saved = Call<void*>(kSaveBoard, board);
        if (!e.saved || !Again(board, logic, EchoFirst)) return Forget();
        e.phase = e.First;
    } else if (g_shots != e.shots) {
        if (e.phase == e.Second || !Again(board, logic, EchoSecond)) return Forget();
        e.phase = e.Second;
    }
}

bool Install(const std::wstring& folder, std::string& error) {
    const DWORD kind = GetFileAttributesW(folder.c_str());
    if (g_installed || kind == INVALID_FILE_ATTRIBUTES || !(kind & FILE_ATTRIBUTE_DIRECTORY)) return true;
    if (folder.size() >= MAX_PATH) { error = "The folder for recordings has too long a path."; return false; }
    for (const Signature& s : kSignatures) {
        const uint8_t* code = reinterpret_cast<const uint8_t*>(s.address);
        const size_t skip = code[0] == 0xE9 ? 5 : 0;            // hooked by another mod
        if (memcmp(code + skip, s.bytes + skip, kSignatureSize - skip) != 0) {
            char text[80];
            wsprintfA(text, "Peggle's code is different from version 1.01 (at %X).", s.address);
            error = text;
            return false;
        }
    }
    if (!g_words) g_words = static_cast<uint32_t*>(VirtualAlloc(nullptr, kMaxWords * 4, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    void* const tick = reinterpret_cast<void*>(kBoardTick);
    const MH_STATUS init = MH_Initialize();
    if (!g_words || (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) ||
        MH_CreateHook(tick, reinterpret_cast<void*>(&hBoardTick), reinterpret_cast<void**>(&oBoardTick)) != MH_OK ||
        MH_EnableHook(tick) != MH_OK) {
        error = "Shots cannot be recorded.";
        return false;
    }
    wcscpy_s(g_folder, folder.c_str());
    const DWORD echo = GetFileAttributesW((folder + L"\\echo").c_str());
    g_echo = echo != INVALID_FILE_ATTRIBUTES && (echo & FILE_ATTRIBUTE_DIRECTORY);
    return g_installed = true;
}

void Uninstall() {
    if (!g_installed) return;
    MH_DisableHook(reinterpret_cast<void*>(kBoardTick));
    MH_RemoveHook(reinterpret_cast<void*>(kBoardTick));
    g_installed = false;
}

} // namespace trace
} // namespace pvp
