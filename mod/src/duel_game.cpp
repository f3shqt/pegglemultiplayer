// The game's own Duel behind duel::IGame.
//
// A shot. The player's click is taken away from the game. Once the frame is over, the board is
// saved, loaded from those same bytes, and only then fired, exactly as the other PC will do it.
// From there to the end of the shot both games take the same steps: with the same precision,
// and with random numbers that start anew in every step from the seed, the turn and the step.
//
// Steps are counted by the board itself (1C4). It saves that count, and leaves out the ones that
// slow motion skips.
//
// game.cpp owns the hooks it had before and passes on what matters here, see duel_hooks.h.
#define NOMINMAX
#include <windows.h>

#include <MinHook.h>
#include <xmmintrin.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "duel_board.h"
#include "duel_game.h"
#include "duel_hooks.h"
#include "chaos/engine.h"
#include "chaos/wheel.h"

namespace pvp {
namespace duel {
namespace {

template <class T> T& At(void* p, size_t offset) {
    return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + offset);
}
template <class R = void, class... A> R Call(uint32_t fn, void* self, A... a) {
    return reinterpret_cast<R(__thiscall*)(void*, A...)>(fn)(self, a...);
}

constexpr uint32_t kAppPtr = 0x687394;

// Hooked.
constexpr uint32_t kUpdateBoard = 0x410E10;     // Board: all steps of one frame
constexpr uint32_t kBeginStep = 0x402BA0;       // Board: first thing in each step
constexpr uint32_t kPause = 0x4025C0;           // Board: (bool on)
constexpr uint32_t kShowResult = 0x402280;      // Board
constexpr uint32_t kOpenReplay = 0x42FB00;      // app: (bool)
constexpr uint32_t kShutdown = 0x42D180;        // app
constexpr uint32_t kMouseDown = 0x472810;       // logic: (x, y, button, int, bool always) -> bool
constexpr uint32_t kMouseUp = 0x45EBB0;         // logic: (x, y, button, bool always) -> bool
constexpr uint32_t kComputerAims = 0x465740;    // computer player: four arguments
constexpr uint32_t kComputerFlips = 0x472C70;   // logic

// Called.
constexpr uint32_t kSaveBoard = 0x4249C0;       // Board: returns a new saved board
constexpr uint32_t kLoadBoard = 0x424A70;       // Board: (saved board, bool withReplay) -> bool
constexpr uint32_t kTurnGun = 0x4843A0;         // gun: (angle, bool atOnce)
constexpr uint32_t kSetAim = 0x436FD0;          // logic: (angle), kept within the cannon's range
constexpr uint32_t kSeed = 0x4FB900;            // __cdecl(seed)
constexpr uint32_t kFillTube = 0x457870;        // panel: (balls)
constexpr uint32_t kSpookyBack = 0x45ECA0;      // logic: (ball), it starts again at the top
constexpr uint32_t kDropBall = 0x43C9B0;        // panel: the next ball rolls into the cannon
constexpr uint32_t kShowScores = 0x4482D0;      // panel
constexpr int kSlowPoints = 2000000;            // four seconds of its counting
constexpr uint32_t kShowCharacter = 0x43E320;   // portrait: (character)

struct Signature { uint32_t address; const char* bytes; };
constexpr size_t kSignatureSize = 16;
const Signature kSignatures[] = {
    {kUpdateBoard, "\x56\x8B\xF1\xE8\x78\xDB\x12\x00\x8B\xCE\xE8\xC1\x16\xFF\xFF\x84"},
    {kBeginStep, "\x56\x8B\xF1\x80\xBE\xC1\x00\x00\x00\x00\x0F\x84\x3B\x01\x00\x00"},
    {kPause, "\x55\x8B\xEC\x80\x7D\x08\x00\x56\x8B\xF1\x0F\x84\xA9\x00\x00\x00"},
    {kShowResult, "\x56\x8B\xF1\x8B\x86\x54\x01\x00\x00\x80\xB8\x24\x01\x00\x00\x00"},
    {kOpenReplay, "\x55\x8B\xEC\x6A\xFF\x68\x1B\x0A\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kShutdown, "\x56\x8B\xF1\x80\xBE\x41\x03\x00\x00\x00\x0F\x85\xD1\x00\x00\x00"},
    {kMouseDown, "\x55\x8B\xEC\x6A\xFF\x68\x98\x42\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kMouseUp, "\x55\x8B\xEC\x83\xEC\x08\x56\x8B\xF1\x8A\x86\xF5\x00\x00\x00\x84"},
    {kComputerAims, "\x55\x8B\xEC\xD9\x05\xA4\xBA\x5E\x00\xC7\x05\x5C\x0A\x65\x00\x03"},
    {kComputerFlips, "\x55\x8B\xEC\x83\xEC\x30\x56\x8B\xF1\x8B\x86\x40\x01\x00\x00\x85"},
    {kSaveBoard, "\x55\x8B\xEC\x6A\xFF\x68\x96\xFB\x5B\x00\x64\xA1\x00\x00\x00\x00"},
    {kLoadBoard, "\x55\x8B\xEC\x6A\xFF\x68\xCB\xFB\x5B\x00\x64\xA1\x00\x00\x00\x00"},
    {kTurnGun, "\x55\x8B\xEC\xD9\x45\x08\x83\xEC\x08\x56\xD9\xC0\x8B\xF1\xD9\x86"},
    {kSetAim, "\x55\x8B\xEC\x51\xD9\x45\x08\x56\x51\xD9\x1C\x24\x8B\xF1\xE8\xCD"},
    {kSeed, "\x55\x8B\xEC\x8B\x45\x08\x50\xB9\x40\x68\x68\x00\xE8\x2F\xFD\xFF"},
    {kFillTube, "\x55\x8B\xEC\x51\x53\x56\x57\x8B\x7D\x08\x33\xC0\x8B\xD9\x50\x50"},
    {kSpookyBack, "\x55\x8B\xEC\x6A\xFF\x68\xC3\x21\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kDropBall, "\x55\x8B\xEC\x51\x8B\x81\x68\x01\x00\x00\x85\xC0\x74\x0D\x8B\x91"},
    {kShowScores, "\x8B\x41\x08\x8B\x80\x54\x01\x00\x00\x8B\x90\x74\x01\x00\x00\x89"},
    {kShowCharacter, "\x55\x8B\xEC\x51\x8B\x41\x14\x85\xC0\x74\x72\x56\x8B\x71\x18\x2B"},
};

enum { PreShot = 1, Moving = 2, LevelDone = 5 };    // LogicMgr states
enum { Press = 1, Release = 2, Choice = 3 };        // Input::kind. The value of the last one is a float's bits, for Chaos Mode
constexpr uint32_t kReportSteps = 10;               // how often to say how far our shot is
constexpr int kSaveTries = 300;                     // steps
constexpr uint32_t kFarBehind = 30;                 // steps; then the shown shot runs faster

// ------------------------------------------------------------- state (main thread)
GameEvents g_events;

struct {
    uint32_t seed = 0;
    bool locked = true;
    int allowed = -1;               // whose input is on, if not locked
    bool ready = false;             // the first turn has begun, `loaded` is still to come
    bool leaving = false, told = false; // the player's leaving has been reported
    bool clicked = false;
    bool early = false;             // clicked while the ball was still rolling into the cannon
    float earlyAim = 0;
    float aim = 0;                  // last one reported

    bool flying = false, shown = false;     // a shot is on; it came through Fire
    bool byBot = false;             // from the bot, which sends nothing during it
    float angle = 0;
    uint32_t shotSeed = 0;
    int firstStep = 0;
    uint32_t reported = 0, limit = kNoLimit;
    int turned = 0;                 // the shot is over, and how often its board could not be saved yet
    bool again = false;             // the bucket caught its ball
    std::vector<Input> inputs;      // to come, for the shown shot
    bool playing = false;           // one of those is being applied
    bool thinking = false;          // Peggle's computer player looks for a shot, see Think
    int press = 0;                  // of the logic, before that
    chaos::Spins spins;             // Chaos Mode: what its wheels show before the first turn

    board::Info own;                // our last saved board: what others are measured by
    std::vector<uint8_t> portrait, panel;
} g;

void* App() { return *reinterpret_cast<void**>(kAppPtr); }
void* Logic(void* board) { return At<void*>(board, 0x154); }
bool Ours(void* board) { return board && board == game::DuelBoard(); }
bool OurLogic(void* logic) { return Ours(At<void*>(logic, 0x104)); }
int StateOf(void* logic) { return At<int>(logic, 4); }
bool BallIn(void* logic) { return At<int>(logic, 0x138) == 0; }     // the game looks at this in 472810
int Player(void* logic) { return At<int>(logic, 0x128) == 1 ? 1 : 0; }
uint32_t Step(void* board) { return static_cast<uint32_t>(At<int>(board, 0x1C4) - g.firstStep); }

template <class F, class... A> void Tell(F event, A&&... a) noexcept {
    try { if (event) event(std::forward<A>(a)...); } catch (...) {}
}

uint32_t Mix(uint32_t h, uint32_t v) {
    h = (h ^ v) * 0x9E3779B1u;
    return h ^ h >> 15;
}
// Another one in each turn, and the same on both PCs. The balls left would not do: a ball that
// the bucket caught comes back.
uint32_t TurnSeed() { return Mix(Mix(g.seed, 0x4455454C), g_events.turn ? g_events.turn() : 0); }

// Direct3D may have switched the x87 to 24 bits, on one PC and not on the other.
// The game's C library works out sine, cosine and the like with SSE2, by the rounding that is set there:
// measured, a board plays differently when that one cuts off. So it gets the values Windows starts with.
class Precision {
public:
    Precision() : sse_(_mm_getcsr()) {
        uint16_t old, now = 0x27F;
        __asm fnstcw old
        __asm fldcw now
        old_ = old;
        _mm_setcsr(0x1F80);
    }
    ~Precision() {
        uint16_t old = old_;
        __asm fnclex
        __asm fldcw old
        _mm_setcsr(sse_);
    }
    Precision(const Precision&) = delete;
    Precision& operator=(const Precision&) = delete;
private:
    uint16_t old_;
    unsigned sse_;
};

// The game takes these two for a computer player's, whose aim and clicks it ignores.
void ApplyLock(void* logic) {
    for (int p = 0; p < 2; ++p) At<uint8_t>(logic, 0x244 + p) = g.locked || p != g.allowed;
}
bool Blocked(void* logic) { return g.locked || Player(logic) != g.allowed || At<int>(App(), 0x32C) > 0; } // 32C: open dialogs

void ForgetClick(void* logic) {
    At<uint8_t>(logic, 0xEC) = At<uint8_t>(logic, 0xED) = At<uint8_t>(logic, 0xEE) = 0;
    At<int>(logic, 0xF0) = 0;
}

bool Still(void* board) {
    if (!Ours(board) || game::DuelLoading() || g.flying) return false;
    void* logic = Logic(board);
    void* gun = At<void*>(board, 0xBC);
    return logic && gun && StateOf(logic) == PreShot && At<void*>(gun, 0x1C0) && // the ball
           !At<uint8_t>(logic, 0xF5) && !At<uint8_t>(logic, 0xF6) &&     // a replay, fever
           !At<uint8_t>(logic, 0xEC) && !At<uint8_t>(logic, 0xED) &&
           !At<uint8_t>(board, 0xC1) && !At<uint8_t>(board, 0xC2) && !At<uint8_t>(board, 0xEA) &&     // slow motion, moving away
           At<int>(logic, 0x20C + 4 * Player(logic)) <= 0;              // Zen Ball
}

// ------------------------------------------------------------- saving
// Effects, floating texts and sounds are left out: they differ between equal boards, and what
// they contain could not be checked. The game walks these lists itself, so it gets empty ones.
class WithoutLooks {
public:
    explicit WithoutLooks(void* board) {
        static uint8_t node[0x40];
        void* const end = node;
        memset(node, 1, sizeof node);               // "I am the end" is a byte near the end of it
        for (size_t i = 0; i < 3; ++i) memcpy(node + 4 * i, &end, 4);
        void* effects = At<void*>(board, 0x144);
        for (size_t i = 0; i < 5; ++i) Swap(&At<uint8_t>(effects, 4 + 0xC * i), end);
        Swap(&At<uint8_t>(At<void*>(board, 0x148), 8), end);
        Swap(&At<uint8_t>(At<void*>(board, 0x158), 4), end);
        // The game cannot read a purple peg that is gone.
        void* logic = Logic(board);
        purple_ = &At<void*>(logic, 0x170);
        peg_ = *purple_;
        if (peg_ && (!At<void*>(peg_, 0xD0) || At<uint8_t>(At<void*>(peg_, 0xD0), 0x14))) *purple_ = nullptr;
    }
    ~WithoutLooks() {
        for (const Old& o : old_) { At<void*>(o.list, 4) = o.head; At<int>(o.list, 8) = o.size; }
        *purple_ = peg_;
    }
    WithoutLooks(const WithoutLooks&) = delete;
    WithoutLooks& operator=(const WithoutLooks&) = delete;
private:
    struct Old { void* list; void* head; int size; };
    void Swap(void* list, void* end) {
        old_[count_++] = {list, At<void*>(list, 4), At<int>(list, 8)};
        At<void*>(list, 4) = end;
        At<int>(list, 8) = 0;
    }
    Old old_[7];
    int count_ = 0;
    void** purple_;
    void* peg_;
};

bool SaveBytes(void* board, std::vector<uint8_t>& out) {
    const Precision precision;
    const WithoutLooks without(board);
    void* writer = Call<void*>(kSaveBoard, board);
    if (!writer) return false;
    const auto release = [&] { Call(At<uint32_t>(At<void*>(writer, 0), 0), writer, 1); };
    const uint8_t* bytes = At<const uint8_t*>(writer, 8);
    const int size = At<int>(writer, 0xC);
    bool ok = bytes && size > 0 && static_cast<size_t>(size) <= kMaxState;
    try { if (ok) out.assign(bytes, bytes + size); } catch (...) { ok = false; }
    release();
    return ok;
}

// Chaos Mode has a few things that Peggle's board has no room for. They stand behind its bytes, and the hash covers
// them too. An ordinary Duel has nothing there.
constexpr size_t kBehind = sizeof(chaos::Saved);
uint32_t HashWith(uint32_t hash, const chaos::Saved& s) {
    uint32_t words[kBehind / 4];
    memcpy(words, &s, kBehind);
    for (const uint32_t w : words) hash = Mix(hash, w);
    return hash;
}
// Takes them off again. False: there are none, or they can't belong to this game.
bool Split(std::vector<uint8_t>& bytes, chaos::Saved& s) {
    if (!chaos::On()) return true;
    if (bytes.size() <= kBehind) return false;
    memcpy(&s, bytes.data() + bytes.size() - kBehind, kBehind);
    bytes.resize(bytes.size() - kBehind);
    return chaos::Valid(s);
}

// The player's turn is on. Also remembers what is needed to judge and complete other boards.
bool SaveState(void* board, State& out, std::string& why) {
    if (!SaveBytes(board, out.bytes)) { out = {}; why = "could not be saved"; return false; }
    board::Info info;
    // Until the reader succeeds, the bytes have neither their own panel
    // offsets nor the local record holder removed. Never return them.
    if (!board::Reader(out.bytes.data(), out.bytes.size()).Read(info, why)) { out = {}; return false; }
    out.hash = info.hash;
    board::Piece& holder = info.holder;             // stays here, in g.panel
    const auto cut = [&](const board::Piece& p) {
        return std::vector<uint8_t>(out.bytes.begin() + p.begin, out.bytes.begin() + p.end);
    };
    g.portrait = cut(info.portrait);
    g.panel = cut(info.panel);
    out.bytes[holder.begin - 2] = out.bytes[holder.begin - 1] = 0;  // its length
    out.bytes.erase(out.bytes.begin() + holder.begin, out.bytes.begin() + holder.end);
    info.panel.end -= holder.end - holder.begin;
    holder.end = holder.begin;
    info.words.insert(g.own.words.begin(), g.own.words.end());
    g.own = std::move(info);
    if (chaos::On()) {
        const chaos::Saved& more = chaos::State();
        out.hash = HashWith(out.hash, more);
        const auto* p = reinterpret_cast<const uint8_t*>(&more);
        out.bytes.insert(out.bytes.end(), p, p + kBehind);
        if (out.bytes.size() > kMaxState) { out = {}; why = "too large"; return false; }
    }
    return true;
}

// ------------------------------------------------------------- loading
bool LoadBytes(void* board, const std::vector<uint8_t>& bytes) {
    const Precision precision;
    uint8_t writer[0x20] = {};                      // the game reads only these two from it
    At<const uint8_t*>(writer, 8) = bytes.data();
    At<int>(writer, 0xC) = static_cast<int>(bytes.size());
    bool ok = false;
    try { ok = Call<bool>(kLoadBoard, board, static_cast<void*>(writer), 0); } catch (...) {}
    At<uint8_t>(board, 0x120) = 0;                  // as ProtectProfile in game.cpp
    At<uint8_t>(board, 0x11F) = 1;
    void* logic = Logic(board);
    ApplyLock(logic);
    ForgetClick(logic);
    At<uint8_t>(logic, 0x1F) = 0;                   // the mouse has moved
    g.clicked = false;
    return ok;
}

// A board that was sent or is to be sent, but with our own portrait and panel.
std::vector<uint8_t> WithOwnLooks(const std::vector<uint8_t>& theirs, const board::Info& info) {
    std::vector<uint8_t> all;
    all.reserve(theirs.size() + g.panel.size() + g.portrait.size());
    const auto add = [&](size_t from, size_t to) { all.insert(all.end(), theirs.begin() + from, theirs.begin() + to); };
    add(0, info.portrait.begin);
    all.insert(all.end(), g.portrait.begin(), g.portrait.end());
    add(info.portrait.end, info.panel.begin);
    all.insert(all.end(), g.panel.begin(), g.panel.end());
    add(info.panel.end, theirs.size());
    return all;
}

void RefreshPanel(void* board) {
    void* logic = Logic(board);
    void* panel = At<void*>(board, 0x14C);
    const int player = Player(logic);
    Call(kShowCharacter, At<void*>(board, 0x138), At<int>(logic, 0x184 + 4 * player));
    Call(kFillTube, panel, At<int>(logic, 0x17C + 4 * player));
    Call(kDropBall, panel);
    Call(kShowScores, panel);
}

// ------------------------------------------------------------- Peggle's computer player, for the bot: see Think
void* Computer(void* board) { return At<void*>(board, 0x134); }
bool Searching(void* computer) { return At<uint8_t>(computer, 0x4D) != 0; }
void StopThinking(void* board) {                    // also when it is done
    if (!std::exchange(g.thinking, false)) return;
    At<uint8_t>(Computer(board), 0x4D) = 0;
    At<int>(Logic(board), 0x144) = g.press;         // when it would click during the shot. The mod plays without that
}

// ------------------------------------------------------------- shooting
// Between two frames and on a board that has just been loaded. The game fires in its next step.
void Launch(void* board, float angle, bool shown) {
    const Precision precision;
    StopThinking(board);
    void* logic = Logic(board);
    void* gun = At<void*>(board, 0xBC);
    // The cannon does nothing if it is there already. Turning it at once also makes the game
    // forget the older aim that it would otherwise fire with.
    At<float>(gun, 0x150) = angle + 1;
    Call<bool>(kTurnGun, gun, angle, 1);
    ForgetClick(logic);
    At<uint8_t>(logic, 0x1F) = 0;
    At<float>(logic, 0xE0) = angle;
    At<uint8_t>(logic, 0xEC) = 1;
    g.flying = true;
    g.shown = shown;
    g.angle = angle;
    g.shotSeed = TurnSeed();
    g.firstStep = At<int>(board, 0x1C4);
    g.reported = 0;
    g.turned = 0;
    g.again = false;
    g.inputs.clear();
    if (!shown) g.limit = kNoLimit;
}

// Peggle's counters end at 2,147,483,647 and would go on below zero. Whoever gets that far stays there.
void KeepCounting(void* board) {
    void* logic = Logic(board);
    for (int p = 0; p < kPlayers; ++p) {
        int& points = At<int>(logic, 0x174 + 4 * p);
        if (points >= 0) continue;
        points = INT32_MAX;
        if (p == 0) At<int>(board, 0xE0) = points;      // the board's own copy
    }
}
// The panel counts up by 5000 in each step at most. Millions would take it minutes.
void CatchUp(void* board) {
    void *logic = Logic(board), *panel = At<void*>(board, 0x14C);
    for (int p = 0; p < kPlayers; ++p)
        if (std::llabs(int64_t(At<int>(logic, 0x174 + 4 * p)) - At<int>(panel, 0x94 + 4 * p)) > kSlowPoints) { Call(kShowScores, panel); return; }
}

void ReportLeaving() {
    if (g.leaving || std::exchange(g.told, true)) return;
    Tell(g_events.aborted);
}

void Shoot(void* board) {
    Shot s;
    s.angle = At<float>(Logic(board), 0xE0);
    std::string why;
    if (!SaveState(board, s.before, why)) {         // the player can click again
        Tell(g_events.note, "no shot, the board: " + why);
        return;
    }
    std::vector<uint8_t> bytes = s.before.bytes;
    chaos::Saved more;
    if (!Split(bytes, more) || !LoadBytes(board, WithOwnLooks(bytes, g.own))) {  // nothing sensible can follow
        Tell(g_events.note, "the game could not load its own board");
        ReportLeaving();
        return;
    }
    chaos::Restore(more);
    Launch(board, s.angle, false);
    Tell(g_events.fired, s);
}

Result ResultOf(void* logic, bool over) {
    Result r;
    for (int p = 0; p < kPlayers; ++p) {
        r.score[p].points = At<int>(logic, 0x174 + 4 * p);
        r.score[p].balls = At<int>(logic, 0x17C + 4 * p);
    }
    r.next = static_cast<uint8_t>(Player(logic));
    r.over = over;
    r.again = g.again && !over;
    if (over && r.score[0].points != r.score[1].points) r.winner = r.score[0].points > r.score[1].points ? 0 : 1;
    return r;
}

void Settle(bool over) {
    void* board = game::DuelBoard();
    if (!g.flying || !board) return;
    Result r = ResultOf(Logic(board), over);
    std::string why;
    if (!over && !SaveState(board, r.after, why)) {
        // Perhaps something still has to end. Again in the next step, as the other PC will.
        if (!g.turned) Tell(g_events.note, "the board after a shot, for now: " + why);
        if (++g.turned <= kSaveTries) return;
        g.flying = false;
        ReportLeaving();
        return;
    }
    g.flying = false;
    g.inputs.clear();
    Tell(g_events.settled, r);
}

// ------------------------------------------------------------- called by game.cpp
void OnReady() {
    g.ready = true;
    g.flying = g.clicked = g.early = false;
    g.inputs.clear();
    g.own = board::Info();                          // maybe another level
    if (!chaos::On()) return;
    const Precision precision;
    chaos::Start();
    chaos::wheel::Start(g.spins);
}
void OnAgain() { if (g.flying) g.again = true; }
void OnTurn() {
    chaos::Spins spins;
    if (void* board = game::DuelBoard(); board && g.flying) { KeepCounting(board); CatchUp(board); }
    if (g.flying && chaos::Turn(spins)) chaos::wheel::Start(spins, true);
    Settle(false);
}
void OnOver() {
    if (void* board = game::DuelBoard(); board && g.flying) { KeepCounting(board); chaos::Over(); }
    Settle(true);
}
void OnEnded() { if (g.flying) chaos::Ended(); }
bool OnDecided() { return g.flying && chaos::Decided(); }

void OnFiring(void* logic) {
    if (StateOf(logic) != PreShot) return;
    if (g.flying) {                                 // the mouse must not touch it any more
        At<uint8_t>(logic, 0x1F) = At<uint8_t>(logic, 0xED) = 0;
        At<int>(logic, 0xF0) = 0;
        At<float>(logic, 0xE0) = g.angle;
        return;
    }
    const bool click = At<uint8_t>(logic, 0xED) != 0;
    ForgetClick(logic);
    if (Blocked(logic)) At<uint8_t>(logic, 0x1F) = 0;
    else if (click) g.clicked = true;
    if (g.clicked && chaos::HoldsAim()) At<uint8_t>(logic, 0x1F) = 0;
    if (!Blocked(logic) && !g.clicked && !g.early) chaos::Aiming();
}

void SeedStep(void* board, uint32_t what) {
    reinterpret_cast<void(__cdecl*)(uint32_t)>(kSeed)(Mix(Mix(g.shotSeed, Step(board)), what));
}
void OnShot() {
    if (!g.flying) return;
    if (chaos::On()) chaos::Begin();
    SeedStep(game::DuelBoard(), 1);
}

uint32_t OnDraw(uint32_t what) { return Mix(TurnSeed(), 0x50454700 + what); }

void OnFrame() {
    void* board = game::DuelBoard();
    if (!board || game::DuelLoading()) return;
    void* logic = Logic(board);
    ApplyLock(logic);
    if (chaos::wheel::Showing()) { g.clicked = g.early = false; chaos::wheel::Update(); return; }     // the turn waits for it
    if (!Still(board)) return;
    if (std::exchange(g.ready, false)) {
        State s;
        std::string why;
        const bool ok = SaveState(board, s, why);
        Tell(g_events.loaded, ok, ok ? why : "This level is not ready for online Duel: " + why + ".");
        if (!ok) return;
    }
    const float aim = At<float>(logic, 0xE0);
    if (Blocked(logic)) { g.clicked = g.early = false; return; }
    if (g.early && BallIn(logic) && !g.clicked) {   // as if the click came now, but where it was
        At<uint8_t>(logic, 0x1F) = 0;
        At<float>(logic, 0xE0) = g.earlyAim;
        g.clicked = true;
    }
    if (aim != g.aim) Tell(g_events.aimed, g.aim = aim);
    if (std::exchange(g.clicked, false)) { g.early = false; Shoot(board); }
}

void OnClosed() {
    g.flying = g.ready = false;
    chaos::wheel::Stop();
    chaos::Open(nullptr);
    ReportLeaving();
}

// ------------------------------------------------------------- hooks: time
void Apply(void* logic, const Input& i) {
    g.playing = true;
    if (i.kind == Press) Call<bool>(kMouseDown, logic, 0, 0, 1, 1, 1);
    if (i.kind == Release) Call<bool>(kMouseUp, logic, 0, 0, 1, 1);
    if (i.kind == Choice) chaos::Chosen(i.value);
    g.playing = false;
}

void(__fastcall* oBeginStep)(void*, void*);
void __fastcall hBeginStep(void* board, void*) {
    if (g.flying && Ours(board)) {
        const uint32_t step = Step(board);
        size_t n = 0;
        while (n < g.inputs.size() && g.inputs[n].tick <= step) Apply(Logic(board), g.inputs[n++]);
        g.inputs.erase(g.inputs.begin(), g.inputs.begin() + n);
        SeedStep(board, 0);
        KeepCounting(board);
        if (g.turned) Settle(false);
    }
    if (chaos::On() && Ours(board) && !game::DuelLoading()) {
        chaos::StepAll();
        if (g.flying) SeedStep(board, 3);           // what it lit up may have drawn numbers for its looks
    }
    oBeginStep(board, nullptr);
}

void ReportStep(void* board, bool now) {
    if (!g.flying || g.shown) return;
    const uint32_t step = Step(board);
    if (step == g.reported || (!now && step - g.reported < kReportSteps)) return;
    g.reported = step;
    Tell(g_events.ticked, step);
}

void(__fastcall* oUpdateBoard)(void*, void*);
void __fastcall hUpdateBoard(void* board, void*) {
    if (!Ours(board)) { oUpdateBoard(board, nullptr); return; }
    const Precision precision;
    if (!g.flying || !g.shown || g.limit == kNoLimit) {
        oUpdateBoard(board, nullptr);
        ReportStep(board, false);
        return;
    }
    const uint32_t step = Step(board);
    if (step >= g.limit) return;                    // wait for the other player's game
    const uint32_t left = g.limit - step;
    if (left > kFarBehind) At<int>(board, 0x1D0) = 3;   // more steps in this frame
    // Fast forward could go too far. The game leaves it off while the mouse is over this button.
    uint8_t& over = At<uint8_t>(At<void*>(board, 0x16C), 0x59);
    const uint8_t was = std::exchange(over, uint8_t(1));
    oUpdateBoard(board, nullptr);
    over = was;
}

// ------------------------------------------------------------- hooks: clicks during a shot
// Whether `logic` waits for the flippers in the player's own shot, so that a click counts.
bool Steering(void* logic, int button) {
    return button > 0 && g.flying && !g.shown && !g.playing && StateOf(logic) == Moving &&
           At<int>(logic, 0x1E4 + 4 * Player(logic)) > 0;
}
void ReportInput(void* logic, uint8_t kind, int32_t value = 1) {
    void* board = At<void*>(logic, 0x104);
    ReportStep(board, true);
    Input i;
    i.tick = Step(board);
    i.kind = kind;
    i.value = value;
    Tell(g_events.input, i);
}

bool(__fastcall* oMouseDown)(void*, void*, int, int, int, int, int);
bool __fastcall hMouseDown(void* logic, void*, int x, int y, int button, int a4, int always) {
    if (!OurLogic(logic)) return oMouseDown(logic, nullptr, x, y, button, a4, always);
    if (!(always & 0xFF) && !g.playing && Blocked(logic)) return true;
    int32_t choice = 0;
    if (!(always & 0xFF) && !g.playing && button > 0 && g.flying && !g.shown && StateOf(logic) == Moving && chaos::Click(choice)) {
        ReportInput(logic, Choice, choice);
        chaos::Chosen(choice);
        return true;
    }
    // It counts some clicks in the player's profile.
    void* player = At<void*>(App(), 0x878);
    const int clicks = player ? At<int>(player, 0x54) : 0;
    const uint8_t changed = player ? At<uint8_t>(player, 0xEC) : uint8_t(0);
    if (!(always & 0xFF) && Steering(logic, button)) ReportInput(logic, Press);
    // Peggle drops a click while the ball rolls. The turn has begun by then, so we keep the first one.
    if (!(always & 0xFF) && button > 0 && StateOf(logic) == PreShot && !g.flying && !BallIn(logic) && !std::exchange(g.early, true))
        g.earlyAim = At<float>(logic, 0xE0);
    const bool result = oMouseDown(logic, nullptr, x, y, button, a4, always);
    if (player) {
        At<int>(player, 0x54) = clicks;
        At<uint8_t>(player, 0xEC) = changed;
    }
    return result;
}
bool(__fastcall* oMouseUp)(void*, void*, int, int, int, int);
bool __fastcall hMouseUp(void* logic, void*, int x, int y, int button, int always) {
    if (!OurLogic(logic)) return oMouseUp(logic, nullptr, x, y, button, always);
    if (!(always & 0xFF) && !g.playing && Blocked(logic)) return true;
    if (!(always & 0xFF) && Steering(logic, button)) ReportInput(logic, Release);
    return oMouseUp(logic, nullptr, x, y, button, always);
}

// ------------------------------------------------------------- hooks: what may not happen
void(__fastcall* oPause)(void*, void*, int);
void __fastcall hPause(void* board, void*, int on) { if (!Ours(board)) oPause(board, nullptr, on); }

void(__fastcall* oShowResult)(void*, void*);
void __fastcall hShowResult(void* board, void*) { if (!Ours(board)) oShowResult(board, nullptr); }

void(__fastcall* oOpenReplay)(void*, void*, int);
void __fastcall hOpenReplay(void* app, void*, int a) { if (!game::DuelBoard()) oOpenReplay(app, nullptr, a); }

// The computer player, which our lock would otherwise wake up.
void(__fastcall* oComputerAims)(void*, void*, int, int, int, int);
void __fastcall hComputerAims(void* ai, void*, int a, int b, int c, int d) {
    if (!game::DuelBoard()) oComputerAims(ai, nullptr, a, b, c, d);
}
void(__fastcall* oComputerFlips)(void*, void*);
void __fastcall hComputerFlips(void* logic, void*) { if (!OurLogic(logic)) oComputerFlips(logic, nullptr); }

void(__fastcall* oShutdown)(void*, void*);
void __fastcall hShutdown(void* app, void*) {
    if (!At<uint8_t>(app, 0x341) && game::DuelBoard() && !g.told) {
        ReportLeaving();
        game::RunFrame();                           // no more frames: tell the other player now
        Sleep(50);
    }
    if (!At<uint8_t>(app, 0x341)) Tell(g_events.closing);
    oShutdown(app, nullptr);
}

// ------------------------------------------------------------- install
struct Hook { uint32_t target; void* detour; void** original; };
#define PVP_HOOK(name) {k##name, reinterpret_cast<void*>(&h##name), reinterpret_cast<void**>(&o##name)}
// Renfield's ball comes back in a direction that the game finds with random numbers. Effects may have
// drawn some before it in the same step, and how many can depend on the PC. So it begins anew here.
void(__fastcall* oSpookyBack)(void*, void*, void*);
void __fastcall hSpookyBack(void* logic, void*, void* ball) {
    if (g.flying && OurLogic(logic)) SeedStep(At<void*>(logic, 0x104), 2);
    oSpookyBack(logic, nullptr, ball);
}

const Hook kHooks[] = {
    PVP_HOOK(UpdateBoard), PVP_HOOK(BeginStep), PVP_HOOK(Pause), PVP_HOOK(ShowResult), PVP_HOOK(OpenReplay),
    PVP_HOOK(Shutdown), PVP_HOOK(MouseDown), PVP_HOOK(MouseUp), PVP_HOOK(ComputerAims), PVP_HOOK(ComputerFlips),
    PVP_HOOK(SpookyBack),
};
#undef PVP_HOOK

void RemoveHooks() {
    chaos::Remove();
    for (const Hook& h : kHooks) {
        MH_DisableHook(reinterpret_cast<void*>(h.target));
        MH_RemoveHook(reinterpret_cast<void*>(h.target));
    }
}

bool InstallHooks(std::string& error) {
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
        if (status == MH_OK) status = MH_QueueEnableHook(target);
        if (status != MH_OK) break;
    }
    if (status == MH_OK) status = MH_ApplyQueued();
    if (status == MH_OK) return true;
    RemoveHooks();
    error = std::string("Peggle's Duel could not be hooked: ") + MH_StatusToString(status);
    return false;
}

// ------------------------------------------------------------- IGame
class RealGame final : public IGame {
public:
    bool Start(const Setup& s, const std::array<std::string, kPlayers>& names) override {
        for (uint8_t c : s.character) {
            if (Playable(c)) continue;          // Match sees to that; the game would go wrong
            Tell(g_events.loaded, false, "One of the characters can't play online yet.");
            return true;
        }
        game::DuelRules rules;
        for (int p = 0; p < kPlayers; ++p) {
            rules.character[p] = s.character[p];
            rules.names[p] = names[p].substr(0, 24);
            for (char& c : rules.names[p]) if (c < 32 || c > 126 || c == '^') c = '?';  // ^ changes the color
            if (rules.names[p].empty()) rules.names[p] = p ? "Player 2" : "Player 1";
        }
        rules.first = s.first == 1 ? 1 : 0;
        rules.goAgain = ValueOf(s.rules, GoAgain) != 0;
        rules.balls = ValueOf(s.rules, Balls);
        rules.greens = ValueOf(s.rules, Greens);
        rules.missCosts = ValueOf(s.rules, MissCosts) != 0;
        rules.bucket = ValueOf(s.rules, BucketSpeed);
        for (int p = 0; p < kPlayers; ++p) rules.points[p] = HeadStartOf(s.rules, p);
        rules.ready = OnReady;
        rules.again = OnAgain;
        rules.turn = OnTurn;
        rules.over = OnOver;
        rules.firing = OnFiring;
        rules.shot = OnShot;
        rules.draw = OnDraw;
        rules.oranges = chaos::Oranges;
        rules.ended = OnEnded;
        rules.decided = OnDecided;
        rules.frame = OnFrame;
        rules.closed = OnClosed;
        const auto before = g;
        g = {};
        g.seed = s.level.seed;
        g.locked = before.locked;
        const bool chaotic = ChaosDuel(s);
        const chaos::Plan plan = PlanOf(s);
        if (chaotic) g.spins = SpinsOf(s);
        chaos::wheel::Stop();
        chaos::Open(chaotic ? &plan : nullptr);
        if (game::StartDuel(s.level, rules)) return true;
        if (game::DuelBoard()) g = before;          // still the old one
        return false;
    }
    void Leave() override {
        g.leaving = true;
        game::LeaveLevel();
        g.leaving = game::DuelBoard() != nullptr;
    }
    bool CanShoot() const override { return Still(game::DuelBoard()) && !chaos::wheel::Showing(); }
    bool Save(State& out) override {
        std::string why;
        return CanShoot() && SaveState(game::DuelBoard(), out, why);
    }
    bool Load(const State& s) override {
        void* board = game::DuelBoard();
        if (!board || g.flying || g.own.pegs.empty() || s.bytes.empty() || s.bytes.size() > kMaxState) return false;
        if (!CanShoot() && StateOf(Logic(board)) != LevelDone) return false;
        board::Info theirs;
        std::string why;
        const auto refuse = [&] { Tell(g_events.note, "a board was refused: " + why); return false; };
        std::vector<uint8_t> bytes = s.bytes;
        chaos::Saved more;
        if (!Split(bytes, more)) { why = "its Chaos Mode part is wrong"; return refuse(); }
        if (!board::Reader(bytes.data(), bytes.size()).Read(theirs, why)) return refuse();
        if ((chaos::On() ? HashWith(theirs.hash, more) : theirs.hash) != s.hash) { why = "its hash is wrong"; return refuse(); }
        State now;
        const bool saved = CanShoot() && SaveState(board, now, why);
        const bool same = saved && now.hash == s.hash;
        std::vector<uint8_t> backup;
        const chaos::Saved moreBefore = chaos::State();
        if (saved) {
            chaos::Saved mine;
            Split(now.bytes, mine);
            backup = WithOwnLooks(now.bytes, g.own);
        }
        if (!board::Fits(g.own, theirs, why)) return refuse();
        if (backup.empty() && !SaveBytes(board, backup)) { why = "no backup"; return refuse(); }
        if (!LoadBytes(board, WithOwnLooks(bytes, theirs)) || !Sound(board)) {
            LoadBytes(board, backup);
            chaos::Restore(moreBefore);
            why = "the game did not take it";
            return refuse();
        }
        chaos::Restore(more);
        if (!same) RefreshPanel(board);
        return true;
    }
    void ShowScores(const std::array<Score, kPlayers>& s) override {
        void* board = game::DuelBoard();
        if (!board || g.flying || game::DuelLoading()) return;
        void* logic = Logic(board);
        for (int p = 0; p < kPlayers; ++p) {
            At<int>(logic, 0x174 + 4 * p) = s[p].points;
            At<int>(logic, 0x17C + 4 * p) = s[p].balls;
        }
        At<int>(board, 0xE0) = s[0].points;         // the board's own copy of player 1's
        Call(kShowScores, At<void*>(board, 0x14C));
    }
    void LockInput(bool locked) override {
        g.locked = locked;
        void* board = game::DuelBoard();
        g.allowed = locked || !board ? -1 : Player(Logic(board));
        if (!board || game::DuelLoading()) return;
        ApplyLock(Logic(board));
        if (locked) g.clicked = g.early = false;
    }
    void ShowAim(float angle) override {
        void* board = game::DuelBoard();
        if (!CanShoot() || !InRange(Logic(board), angle)) return;
        At<uint8_t>(Logic(board), 0x1F) = 0;
        At<float>(Logic(board), 0xE0) = angle;
    }
    bool Fire(const Shot& s) override {
        void* board = game::DuelBoard();
        if (!CanShoot() || !InRange(Logic(board), s.angle)) return false;
        g.byBot = s.byBot;
        Launch(board, s.angle, true);
        return true;
    }
    void RunTo(uint32_t tick) override { g.limit = tick; }
    void FireNow() override {                       // even while a dialog of the game is open
        void* board = game::DuelBoard();
        if (!Still(board) || g.locked || Player(Logic(board)) != g.allowed || !BallIn(Logic(board))) return;
        g.clicked = g.early = false;
        Shoot(board);
    }
    void Play(const Input& i) override {
        if (g.flying && g.shown && g.inputs.size() < kMaxInputs && 
            (i.kind == Press || i.kind == Release || (i.kind == Choice && chaos::Takes(i.value))))
            g.inputs.push_back(i);
    }

private:
    // Whether the game would aim there itself. Leaves its aim alone.
    static bool InRange(void* logic, float angle) {
        if (!std::isfinite(angle) || std::fabs(angle) > 100) return false;
        const Precision precision;
        float& aim = At<float>(logic, 0xE0);
        const float old = aim;
        Call(kSetAim, logic, angle);
        const float used = std::exchange(aim, old);
        return std::fabs(used - angle) < 0.001f;
    }
    // Once more on the real thing: these decide what the game saves and shows.
    static bool Sound(void* board) {
        void* logic = Logic(board);
        return At<int>(board, 0xB4) == 3 && StateOf(logic) == PreShot && At<uint8_t>(logic, 0x124) &&
               !At<void*>(At<void*>(board, 0x160), 0x10) && !At<void*>(At<void*>(board, 0x164), 0x10);
    }
};

} // namespace

void SetEvents(const GameEvents& ev) { g_events = ev; }
bool DuelOnScreen() { return game::DuelBoard() != nullptr; }

// ------------------------------------------------------------- Peggle's computer player, for the bot
// It lets balls go on copies of the pegs, a few in each step, picks one and turns the cannon there. Then it sets
// the same mark as a click, which OnFiring takes away as always. So nothing is shot here, and the angle is all we take.
constexpr uint32_t kDifficulty = 0x650910;          // of the search. Below 0 it errs more, from 10 on not at all
constexpr int kTurning = 100;                       // steps from the end of the search to the shot; it counts on them for what moves

bool Think(int difficulty) {
    void* board = game::DuelBoard();
    if (!Still(board) || !BallIn(Logic(board))) return false;
    void* computer = Computer(board);
    if (!computer || Searching(computer)) return false;
    const Precision precision;
    g.thinking = true;
    g.press = At<int>(Logic(board), 0x144);
    At<int>(computer, 0x54) = 10;                   // tries in each step, as in Peggle
    At<int>(computer, 0x60) = kTurning;
    *reinterpret_cast<int*>(kDifficulty) = difficulty;
    oComputerAims(computer, nullptr, 0, 0, 0, -1);  // the second is a float
    return true;
}

Thought Thinking(float& angle) {
    void* board = game::DuelBoard();
    if (!g.thinking) return Thought::None;
    if (!Still(board)) {
        if (board) StopThinking(board);
        g.thinking = false;
        return Thought::None;
    }
    void* computer = Computer(board);
    if (Searching(computer)) return Thought::Busy;
    StopThinking(board);
    if (At<int>(computer, 0x58) < At<int>(computer, 0x50) + kTurning) return Thought::None;    // something ended it
    const Precision precision;
    Call(kSetAim, Logic(board), At<float>(computer, 0x64));     // its little error can lie outside the cannon's range
    if (chaos::On()) Call(kSetAim, Logic(board), At<float>(Logic(board), 0xE0) + chaos::Slip());
    angle = At<float>(Logic(board), 0xE0);
    return Thought::Done;
}

std::unique_ptr<IGame> CreateGame(std::string& error) {
    const chaos::Shots shots{
        [] { return game::DuelBoard(); }, [] { return g.flying; }, [] { return Step(game::DuelBoard()); }, [] { return TurnSeed(); },
        [] { return g.flying && !g.shown; }, [] { return g.flying && g.shown && g.byBot; }};
    if (!InstallHooks(error)) return nullptr;
    if (!chaos::Install(shots, error)) { RemoveHooks(); return nullptr; }
    return std::make_unique<RealGame>();
}

} // namespace duel
} // namespace pvp
