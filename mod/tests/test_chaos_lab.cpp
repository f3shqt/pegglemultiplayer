// Plays whole Duels with the game's own rules, on this PC and without the game: the bench for Chaos Mode's effects.
//
//   test_chaos_lab <memory image> <local-only folder> <effect> [shots=50] [pcs=2] [tries=1] [seed=7] [levels=level2,owl] [log=file] [sharp=folder] [ability=Bodyguard]
//
// <effect> is its name without spaces, like RobinHood, or off. Two processes are the two PCs. In turn one of them
// shoots at a random angle, as after a click, and the other one loads that board and plays the shot again, as duel_match.cpp
// lets it. Then everything must be equal: each step, the board with its hash, the scores and who is next.
// With sharp=, or pictures=1, a third PC shows the first two shots of the first game again and saves pictures of them, with the
// effect's own drawing. They must end as they did without it.
// The second PC is different where it may be, see Pc in chaos_bench.h. pcs=1 only plays, for numbers from many games.
// With tries=20 a further process tries that many angles before each shot and the best one is taken: a good player.
#include "../src/duel_game.cpp"
#include "../src/game.cpp"
#include "../src/chaos/rules.h"
#include "chaos_bench.h"
#include <atomic>
#include <mutex>
#include <thread>

namespace pvp { namespace chaos { namespace wheel {     // the show before a game: only looks, and it goes by the clock
void Start(const Spins&, bool) {}
void Stop() {}
bool Showing() { return false; }
void Update() {}
void Draw(void*) {}
void Quiet(bool) {}
} } }

bool Written(uint8_t effect, uint8_t ability);           // chaos_written.cpp

namespace {
using namespace bench;
namespace chaos = pvp::chaos;
using Bytes = std::vector<uint8_t>;

// ------------------------------------------------------------- between the runner and a PC
struct Pack {
    Bytes bytes;
    size_t at = 0;
    template <class T> Pack& operator<<(const T& v) {
        static_assert(std::is_trivially_copyable<T>::value, "as it is");
        const auto* p = reinterpret_cast<const uint8_t*>(&v);
        bytes.insert(bytes.end(), p, p + sizeof v);
        return *this;
    }
    template <class T> Pack& operator>>(T& v) {
        if (at + sizeof v <= bytes.size()) memcpy(&v, &bytes[at], sizeof v);
        at += sizeof v;
        return *this;
    }
    template <class T> Pack& operator<<(const std::vector<T>& v) {
        *this << uint32_t(v.size());
        for (const T& t : v) *this << t;
        return *this;
    }
    template <class T> Pack& operator>>(std::vector<T>& v) {
        uint32_t n = 0;
        *this >> n;
        v.resize(n);
        for (T& t : v) *this >> t;
        return *this;
    }
};
bool Whole(HANDLE h, void* p, DWORD n, bool write) {
    for (DWORD done = 0; n; n -= done, p = static_cast<uint8_t*>(p) + done)
        if (!(write ? WriteFile(h, p, n, &done, nullptr) : ReadFile(h, p, n, &done, nullptr)) || !done) return false;
    return true;
}
bool Send(HANDLE h, const Pack& p) {
    DWORD n = DWORD(p.bytes.size());
    return Whole(h, &n, 4, true) && Whole(h, const_cast<uint8_t*>(p.bytes.data()), n, true);
}
bool Receive(HANDLE h, Pack& p) {
    DWORD n = 0;
    p = {};
    if (!Whole(h, &n, 4, false) || n > 1u << 28) return false;
    p.bytes.resize(n);
    return Whole(h, p.bytes.data(), n, false);
}

struct Opening { uint32_t seed = 0, warmUp = 0, played = 0; char level[32] = {}; uint8_t chaotic = 0, ability = 0, first = 0, character[2] = {}, every = 0, wheels = 0, stack = 0, balls = 0; int32_t points = 0; };

// What a shot does, in each step. The first number that differs names the reason.
const char* const kFields[] = {
    "state", "ball 1 x", "ball 1 y", "ball 1 speed x", "ball 1 speed y", "ball 2 x", "ball 2 y", "ball 2 speed x", "ball 2 speed y",
    "balls in play", "lit pegs", "peg colors", "peg positions", "orange pegs left", "shot score", "base points", "pegs hit in value",
    "multiplier", "score 1", "score 2", "balls left 1", "balls left 2", "Saved.on", "Saved.had", "Saved.spins to last", "Saved.first to waiting",
    // By the number of the effect.
    "own data 0", "own data 1", "own data 2", "own data 3", "own data 4", "own data 5", "own data 6", "own data 7", "own data 8", "own data 9", "own data 10", "own data 11", "own data 12", "own data 13", "own data 14", "own data 15", "own data 16", "own data 17", "own data 18", "own data 19", "own data 20"};
constexpr size_t kFieldCount = sizeof kFields / sizeof *kFields;
struct Row { uint32_t step = 0, field[kFieldCount] = {}; };
bool IsFloat(size_t field) { return field >= 1 && field <= 8; }

struct Played {                     // one shot, as one PC saw it
    uint8_t ok = 0;
    duel::Shot shot;
    std::vector<duel::Input> inputs;
    duel::Result result;
    std::vector<Row> rows;
    int32_t player = 0, gained = 0, oranges = 0, steps = 0;
    uint32_t allBytes = 0;          // of the board after it, for the log
    char problem[120] = {};
};
Pack& operator<<(Pack& p, const duel::State& s) { return p << s.hash << s.bytes; }
Pack& operator>>(Pack& p, duel::State& s) { return p >> s.hash >> s.bytes; }
Pack& operator<<(Pack& p, const Played& s) {
    p << s.ok << s.shot.turn << s.shot.angle << s.shot.before << s.inputs << s.result.turn << s.result.after << s.result.score << s.result.next
      << s.result.over << s.result.winner << s.result.again << s.rows << s.player << s.gained << s.oranges << s.steps;
    return p << s.problem;
}
Pack& operator>>(Pack& p, Played& s) {
    p >> s.ok >> s.shot.turn >> s.shot.angle >> s.shot.before >> s.inputs >> s.result.turn >> s.result.after >> s.result.score >> s.result.next
      >> s.result.over >> s.result.winner >> s.result.again >> s.rows >> s.player >> s.gained >> s.oranges >> s.steps;
    return p >> s.problem;
}

// ------------------------------------------------------------- one PC
constexpr int kLongest = 60000;     // steps of a shot
uint32_t g_turn = 1;
uint8_t g_ability = 0;              // on every turn but the first
bool g_trace = false, g_settled = false, g_aborted = false, g_loaded = false, g_over = false;
Played* g_shot = nullptr;
std::string g_why;
std::atomic<uint32_t> g_alive{0};

uint32_t Bits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
void Note(Row& r) {
    size_t n = 0;
    const auto put = [&](uint32_t v) { r.field[n++] = v; };
    void* logic = L();
    put(At<int>(logic, 4));
    const std::vector<void*> balls = chaos::Balls();
    for (size_t i = 0; i < 2; ++i) {
        const bool is = i < balls.size();
        const chaos::Point at = is ? chaos::Center(balls[i]) : chaos::Point(), v = is ? chaos::Speed(balls[i]) : chaos::Point();
        for (float f : {at.x, at.y, v.x, v.y}) put(Bits(f));
    }
    put(uint32_t(balls.size()));
    uint32_t lit = 0, types = 0, places = 0;
    for (const chaos::Peg& p : chaos::Pegs(true)) {
        const bool on = chaos::Lit(p.object);
        const chaos::Point at = chaos::Center(p.object);
        lit += on;
        types = chaos::Mix(types, uint32_t(chaos::TypeOf(p.object) * 2 + on));
        places = chaos::Mix(chaos::Mix(places, Bits(at.x)), Bits(at.y));
    }
    put(lit); put(types); put(places);
    for (int offset : {0x360, 0x108, 0x10C, 0x12C, 0x114, 0x174, 0x178, 0x17C, 0x180}) put(At<uint32_t>(logic, offset));
    const chaos::Saved& saved = chaos::State();
    uint32_t head[4];
    memcpy(head, &saved, sizeof head);
    for (uint32_t v : head) put(v);
    for (const chaos::Own& own : saved.own) { uint32_t h = 0; for (int32_t v : own.data) h = chaos::Mix(h, uint32_t(v)); put(h); }
}
// The real first thing in each step, after all that the mod does there.
void(__fastcall* g_beginStep)(void*, void*);
void __fastcall BeginStep(void* board, void* edx) {
    ++g_alive;
    // As if both players had just hit a green peg. Each step, so that nothing the effect does can take it away.
    if (g_ability && duel::g.flying && chaos::On()) chaos::State().waiting = {g_ability, g_ability};
    if (g_trace && g_shot && duel::g.flying) {
        g_shot->rows.push_back({duel::Step(board)});
        Note(g_shot->rows.back());
    }
    g_beginStep(board, edx);
}

// One frame, in a program that has the processor set up its own way and draws random numbers for other things.
void Step() {
    uint16_t old, mine = g_pc.x87;
    const unsigned sse = _mm_getcsr();
    __asm fnstcw old
    __asm fldcw mine
    _mm_setcsr(g_pc.sse);
    if (g_pc.otherDraws) reinterpret_cast<void(__cdecl*)(uint32_t)>(duel::kSeed)(Dice());
    Call(game::kUpdateFrames, App());
    __asm fnclex
    __asm fldcw old
    _mm_setcsr(sse);
    ++g_alive;
}

// What this PC's player does, by the game's seed: the same in every run, whatever this process has played before.
uint32_t g_chance = 1;
uint32_t Chance() { return g_chance = chaos::Mix(g_chance, 0x504C4159); }

// The pictures: 1 before the first shot, 2 and 3 in it, 4 before the second one, 5 and 6 in it.
struct { int shot = 0, taken = 0, lit = 0; } g_look;
int LitPegs() {                     // also the ones that are gone
    int lit = 0;
    for (const chaos::Peg& p : chaos::Pegs(true)) lit += chaos::Lit(p.object);
    return lit;
}
void Look(const char* what, int frames) {
    char name[40];
    wsprintfA(name, "%d%c-%s.png", g_look.shot, 'a' + g_look.taken++, what);
    g_doing = "drawing";
    uint8_t& pointed = At<uint8_t>(B(), 0x12C);         // the mouse is over the board: so the game shows the line of dots
    const uint8_t was = std::exchange(pointed, uint8_t(1));
    if (!chaos_pictures::Take(name, B(), chaos::Draw, frames)) puts("A picture could not be made.");
    pointed = was;
    g_doing = "shooting";
}
void LookAtFlight() {
    if (!g_pc.pictures || g_look.taken > 2 || !duel::g.flying) return;
    const int lit = LitPegs() - g_look.lit;
    const int step = int(duel::Step(B()));
    const bool first = g_look.taken == 1;
    if (lit >= (first ? 2 : 7) || step >= (first ? 250 : 500) || At<int>(L(), 4) > 2) Look(first ? "first-pegs" : "later", 20);
}

struct Machine {
    std::unique_ptr<duel::IGame> game;

    bool Ready(bool ballIn) {
        for (int i = 0; i < 6000 && !g_aborted; ++i) {
            if (game->CanShoot() && !(ballIn && At<int>(L(), 0x138))) return true;
            Step();
        }
        return false;
    }
    void Idle(int most) { for (int n = Chance() % (most + 1); n > 0; --n) Step(); }

    Played Open(const Opening& o) {
        Played p;
        g_doing = "opening the board";
        SetText(&g_world->info[0x14], o.level);
        duel::Setup s;
        s.level.seed = o.seed;
        s.played = o.played;
        s.first = o.first;
        s.character = {o.character[0], o.character[1]};
        if (o.chaotic) {
            s.rules[pvp::duel::Chaos] = 1;
            s.rules[pvp::duel::ChaosEvery] = o.every; s.rules[pvp::duel::ChaosWheels] = o.wheels; s.rules[pvp::duel::ChaosStack] = o.stack;
        }
        if (o.balls) for (int n = 0; n < pvp::duel::kRules[pvp::duel::Balls].count; ++n) if (pvp::duel::kRules[pvp::duel::Balls].options[n].value == o.balls) s.rules[pvp::duel::Balls] = uint8_t(n);
        g_turn = 1;
        g_ability = o.ability;
        g_chance = chaos::Mix(o.seed, g_pc.seed);
        // The game's own generator goes on from board to board.
        reinterpret_cast<void(__cdecl*)(uint32_t)>(duel::kSeed)(g_chance);
        g_loaded = g_aborted = g_over = false;
        g_shot = nullptr;
        g_why.clear();
        const bool started = game->Start(s, {"Ann", "Bob"});
        g_aborted = false;                              // the last board has gone
        g_doing = "waiting for the first turn";
        p.ok = started && Ready(true) && g_loaded && g_why.empty();
        if (p.ok && o.points) {                         // close to where Peggle can't count on
            std::array<duel::Score, 2> s2;
            for (int k = 0; k < 2; ++k) s2[size_t(k)] = {o.points, chaos::BallsOf(k)};
            game->ShowScores(s2);
        }
        p.ok = p.ok && game->Save(p.result.after);
        p.oranges = chaos::OrangesLeft();
        lstrcpynA(p.problem, g_why.empty() ? "the first turn did not come" : g_why.c_str(), sizeof p.problem);
        return p;
    }
    bool Load(const duel::State& s) { g_doing = "loading a board"; return Ready(false) && game->Load(s); }

    void Finish(Played& p, int before) {
        while (!g_settled && !g_aborted && p.steps < kLongest) { Step(); LookAtFlight(); ++p.steps; }
        g_shot = nullptr;
        p.steps = p.rows.empty() ? p.steps : int(p.rows.size());
        p.ok = g_settled;
        if (!g_settled) lstrcpynA(p.problem, ("the shot never ended (state " + std::to_string(At<int>(L(), 4)) + "), effects " + std::to_string(chaos::Active()) + ", balls " + std::to_string(chaos::Balls().size()) + ". " + g_why).c_str(), sizeof p.problem);
        p.gained = p.result.score[p.player].points - before;
        p.oranges = chaos::OrangesLeft();
        ++g_turn;
    }
    // Which of these angles takes away the most orange pegs, and then which brings the most points.
    float Best(const duel::State& before, const std::vector<float>& angles) {
        float best = angles[0];
        std::pair<int, int> most{-1000, 0};
        const uint32_t turn = g_turn;
        for (float angle : angles) {
            g_doing = "trying a shot";
            g_turn = turn;
            game->LockInput(true);
            // A board that has ended can be loaded, but it never waits for a shot.
            if ((!g_over && !Ready(false)) || !game->Load(before)) break;
            Played p;
            duel::Shot s;
            s.turn = turn;
            s.angle = angle;
            g_settled = g_over = false;
            g_shot = &p;
            p.player = chaos::Player();
            const int points = chaos::ScoreOf(p.player);
            game->RunTo(duel::kNoLimit);
            if (!game->Fire(s)) continue;
            Finish(p, points);
            if (!p.ok) break;
            const std::pair<int, int> now{p.oranges ? -p.oranges : 1000, p.gained};
            if (now > most) { most = now; best = angle; }
        }
        g_turn = turn + 1;
        return best;
    }
    // Mine: as after a click. The game itself decides how far the cannon can turn. `from`: the board the shot was tried on.
    Played Shoot(float angle, const duel::State& from = duel::State()) {
        Played p;
        g_doing = "waiting for a turn";
        if (!Ready(true)) { lstrcpynA(p.problem, "the next turn did not come", sizeof p.problem); return p; }
        Idle(20);
        g_doing = "shooting";
        g_settled = false;
        g_shot = &p;
        p.player = chaos::Player();
        const int before = chaos::ScoreOf(p.player);
        game->LockInput(false);
        Step();                                         // the effect may have something to do while aiming
        Call(duel::kSetAim, L(), angle);
        for (int i = 0; i < 3; ++i) Step();             // the cannon turns there
        if (!from.bytes.empty()) {
            if (!game->Load(from)) { lstrcpynA(p.problem, "its own board was refused", sizeof p.problem); return p; }
            Call(duel::kSetAim, L(), angle);
        }
        game->FireNow();
        if (!duel::g.flying) { lstrcpynA(p.problem, ("the shot was not fired, effects " + std::to_string(chaos::Active()) + ". " + g_why).c_str(), sizeof p.problem); return p; }
        bool down = false;
        while (!g_settled && !g_aborted && p.steps < kLongest / 10) {       // the flippers, if they have them
            if (Chance() % 40 == 0 && duel::Steering(L(), 1)) {
                down = !down;
                if (down) Call<bool>(duel::kMouseDown, L(), 400, 300, 1, 1, 0);
                else Call<bool>(duel::kMouseUp, L(), 400, 300, 1, 0);
            }
            int32_t choice = 0;                         // an effect lets the player choose something. Sometimes they don't
            if (chaos::Click(choice) && Chance() % 400 == 0) {
                At<int>(g_world->widgets.Self(), 0xE0) = static_cast<int>(Chance() % 800);
                At<int>(g_world->widgets.Self(), 0xE4) = static_cast<int>(Chance() % 600);
                Call<bool>(duel::kMouseDown, L(), 400, 300, 1, 1, 0);
            }
            Step();
            ++p.steps;
        }
        Finish(p, before);
        return p;
    }
    // Theirs: what Match does with it.
    Played Watch(const duel::Shot& s, const std::vector<duel::Input>& inputs, uint32_t last) {
        Played p;
        p.shot = s;
        g_doing = "loading the shot's board";
        game->LockInput(true);
        if (!Ready(false)) { lstrcpynA(p.problem, "the next turn did not come", sizeof p.problem); return p; }
        Idle(90);
        if (!game->Load(s.before)) { lstrcpynA(p.problem, ("the board was refused: " + g_why).c_str(), sizeof p.problem); return p; }
        if (g_pc.pictures) {                            // first as the player who aims sees it
            game->LockInput(false);
            Call(duel::kSetAim, L(), s.angle);
            for (int i = 0; i < 3; ++i) Step();
            g_look = {int(g_turn), 0, LitPegs()};
            Look("aim", 50);
            game->LockInput(true);
            if (!game->Load(s.before)) { lstrcpynA(p.problem, "the board was refused after drawing it", sizeof p.problem); return p; }
        }
        g_doing = "showing the other player's shot";
        g_settled = false;
        g_shot = &p;
        p.player = chaos::Player();
        const int before = chaos::ScoreOf(p.player);
        uint32_t limit = 0;
        game->RunTo(0);
        if (!game->Fire(s)) { lstrcpynA(p.problem, "the shot was not taken", sizeof p.problem); return p; }
        for (const duel::Input& i : inputs) game->Play(i);
        while (!g_settled && !g_aborted && limit < last) {
            limit += Chance() % 30;                       // the messages of the other PC come in bursts
            game->RunTo(limit);
            Step();
            LookAtFlight();
            Step();
        }
        game->RunTo(duel::kNoLimit);
        Finish(p, before);
        return p;
    }
};

int RunPc(HANDLE in, HANDLE out, const std::string& image, const std::string& local, int number, bool trace, const std::string& sharp) {
    Pc pc;
    pc.pictures = number == 2;      // 3 only tries shots
    if (number == 1) {
        pc.seed = 1000 + number;
        pc.otherDraws = true;
        pc.x87 = 0x7F;                                  // 24 bits, as Direct3D leaves it
        pc.sse = 0xFFC0;                                // cuts off, tiny numbers are zero
    }
    g_trace = trace;
    if (!bench::LoadImage(image.c_str()) || !bench::Start(local, pc, sharp)) return 2;
    duel::GameEvents ev;
    ev.loaded = [](bool ok, const std::string& why) { g_loaded = true; if (!ok) g_why = why; };
    ev.note = [](const std::string& s) { g_why = s; };
    ev.settled = [](const duel::Result& r) { g_settled = true; g_over = r.over; if (g_shot) g_shot->result = r; };
    ev.fired = [](const duel::Shot& s) { if (g_shot) g_shot->shot = s; };
    ev.input = [](const duel::Input& i) { if (g_shot) g_shot->inputs.push_back(i); };
    ev.aborted = [] { g_aborted = true; };
    ev.turn = [] { return g_turn; };
    duel::SetEvents(ev);
    Machine m;
    m.game = duel::CreateGame(g_why);
    if (!m.game) { puts(g_why.c_str()); return 2; }
    g_beginStep = std::exchange(duel::oBeginStep, &BeginStep);
    std::thread([] {                                    // an effect that never ends its loop
        for (uint32_t last = 0;; last = g_alive) {
            Sleep(20000);
            if (g_alive == last && !g_waiting) Die("an endless loop", 0, nullptr);
        }
    }).detach();
    Pack p;
    for (;;) {
        g_waiting = true;
        if (!Receive(in, p)) return 0;                  // the runner is done
        g_waiting = false;
        ++g_alive;
        char what = 0;
        p >> what;
        Pack answer;
        if (what == 'O') {
            Opening o;
            p >> o;
            if (g_pc.seed) {                            // this player has played something else before: what an effect keeps
                Opening other = o;                      // outside of Saved is not the same any more
                other.seed = o.warmUp;
                if (m.Open(other).ok) for (uint32_t n = 1 + Chance() % 3; n > 0 && m.Shoot(3.5f + Chance() % 2500 / 1000.f).ok && !g_over; --n) {}
            }
            answer << m.Open(o);
        }
        if (what == 'S') { float angle = 0; duel::State from; p >> angle >> from; answer << m.Shoot(angle, from); }
        if (what == 'B') { duel::State s; if (m.Ready(true)) m.game->Save(s); answer << s; }
        if (what == 'T') { duel::State s; std::vector<float> angles; p >> s >> angles; answer << m.Best(s, angles); }
        if (what == 'L') { duel::State s; p >> s; answer << uint8_t(m.Load(s)); }
        if (what == 'W') {
            duel::Shot s;
            std::vector<duel::Input> inputs;
            uint32_t last = 0;
            p >> s.turn >> s.angle >> s.before >> inputs >> last;
            answer << m.Watch(s, inputs, last);
        }
        if (!Send(out, answer)) return 0;
    }
}

// ------------------------------------------------------------- the runner
struct Options {
    std::string image, local, effect, log, sharp;
    bool pictures = false;
    std::vector<std::string> levels;
    int shots = 50, pcs = 2, tries = 1;
    uint32_t seed = 7;
    uint8_t number = chaos::NoEffect, ability = 0, every = 0, wheels = 0, stack = 0;
    bool mix = false;               // whatever the wheels bring
    uint8_t balls = 0;              // for each player, and the points that both begin with
    int32_t points = 0;
};
Options g_options;
HANDLE g_job;
std::mutex g_spawn;

struct Remote {                     // a PC in its own process
    HANDLE process = nullptr, to = nullptr, from = nullptr;
    int number = 0;
    ~Remote() { Stop(); }
    void Stop() {
        for (HANDLE* h : {&to, &from}) if (*h) CloseHandle(std::exchange(*h, nullptr));
        if (!process) return;
        if (WaitForSingleObject(process, 3000) == WAIT_TIMEOUT) TerminateProcess(process, 4);   // our own
        CloseHandle(std::exchange(process, nullptr));
    }
    bool Run() {
        if (process) return true;
        const std::lock_guard<std::mutex> lock(g_spawn);        // a pipe must not get into another PC's hands
        wchar_t self[MAX_PATH * 4];
        GetModuleFileNameW(nullptr, self, MAX_PATH * 4);
        for (int attempt = 0; attempt < 20; ++attempt) {        // its address for the game must be free
            SECURITY_ATTRIBUTES pass = {sizeof pass, nullptr, TRUE};
            HANDLE in = nullptr, out = nullptr;
            if (!CreatePipe(&in, &to, &pass, 1 << 20) || !CreatePipe(&from, &out, &pass, 1 << 20)) return false;
            SetHandleInformation(to, HANDLE_FLAG_INHERIT, 0);
            SetHandleInformation(from, HANDLE_FLAG_INHERIT, 0);
            const std::string narrow = " pc " + std::to_string(reinterpret_cast<uintptr_t>(in)) + " " + std::to_string(reinterpret_cast<uintptr_t>(out)) +
                " \"" + g_options.image + "\" \"" + g_options.local + "\" " + std::to_string(number) + " " + std::to_string(g_options.pcs > 1) +
                " \"" + g_options.sharp + "\"";
            std::wstring line = L"\"" + std::wstring(self) + L"\"" + std::wstring(narrow.begin(), narrow.end());
            STARTUPINFOW si = {sizeof si};
            si.dwFlags = STARTF_USESTDHANDLES;
            si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
            si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
            PROCESS_INFORMATION pi = {};
            const bool made = CreateProcessW(self, &line[0], nullptr, nullptr, TRUE, CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi) != 0;
            const bool reserved = made && AssignProcessToJobObject(g_job, pi.hProcess) &&
                VirtualAllocEx(pi.hProcess, reinterpret_cast<void*>(kImage), kSize, MEM_RESERVE, PAGE_EXECUTE_READWRITE);
            CloseHandle(in);
            CloseHandle(out);
            process = pi.hProcess;
            if (reserved) { ResumeThread(pi.hThread); CloseHandle(pi.hThread); return true; }
            if (made) { TerminateProcess(pi.hProcess, 3); CloseHandle(pi.hThread); }    // our own paused copy
            Stop();
        }
        puts("Address 0x400000 could not be reserved.");
        return false;
    }
    bool Ask(const Pack& question, Pack& answer) {
        if (process && Send(to, question) && Receive(from, answer)) return true;
        Stop();                     // it has crashed and said where. The next game gets a new one
        return false;
    }
};

struct Game {
    int index = 0;
    Opening opening;
    std::vector<Played> shots;      // the shooter's, without their boards and steps
    std::vector<std::string> problems;
    int oranges = 0;
    bool over = false;
};

std::string Show(size_t field, uint32_t v) {
    char text[40];
    float f;
    memcpy(&f, &v, 4);
    if (IsFloat(field)) snprintf(text, sizeof text, "%.9g", f);
    else snprintf(text, sizeof text, field == 11 || field == 12 ? "%08X" : "%d", v);
    return text;
}
// Empty if both PCs saw the same shot.
std::string Difference(const Played& a, const Played& b) {
    for (size_t i = 0; i < std::max(a.rows.size(), b.rows.size()); ++i) {
        const std::string step = "step " + std::to_string(i) + ": ";
        if (i >= a.rows.size() || i >= b.rows.size())
            return step + "the shot takes " + std::to_string(a.rows.size()) + " steps on one PC and " + std::to_string(b.rows.size()) + " on the other";
        std::string all;
        int more = 0;
        for (size_t f = 0; f < kFieldCount; ++f) {
            const uint32_t x = a.rows[i].field[f], y = b.rows[i].field[f];
            if (x == y || ++more > 3) continue;
            all += (all.empty() ? "" : ", ") + std::string(kFields[f]) + " " + Show(f, x) + " and " + Show(f, y);
        }
        if (more) return step + all + (more > 3 ? " and more" : "");
        // All balls are gone. How long the game then shows Fever and the texts depends on the PC's graphics, so from here on
        // only what comes out counts.
        if (a.rows[i].field[0] > 2) break;
    }
    const duel::Result &r = a.result, &s = b.result;
    if (memcmp(&r.score, &s.score, sizeof r.score) != 0) {
        char text[160];
        snprintf(text, sizeof text, "the end: scores %d:%d and %d:%d, balls %d:%d and %d:%d", r.score[0].points, r.score[1].points, s.score[0].points,
                 s.score[1].points, r.score[0].balls, r.score[1].balls, s.score[0].balls, s.score[1].balls);
        return text;
    }
    if (r.next != s.next || r.again != s.again) return "the end: another player is next";
    if (r.over != s.over || r.winner != s.winner) return "the end: the game is over on one PC, or has another winner";
    if (r.after.hash == s.after.hash) return "";
    size_t at = 0;
    const Bytes &x = r.after.bytes, &y = s.after.bytes;
    while (at < x.size() && at < y.size() && x[at] == y[at]) ++at;
    return "the end: the saved boards differ. Not in what is watched in each step. First other byte, perhaps only looks: " + std::to_string(at) +
           " of " + std::to_string(x.size());
}

float AngleOf(const Opening& o, uint32_t shot, uint32_t attempt = 0) {      // what the cannon can reach, evenly
    return 3.35f + (chaos::Mix(chaos::Mix(o.seed, 0x414E474C), shot + (attempt << 16)) >> 8) % 100000 * 2.7e-5f;
}

void PlayGame(Game& game, Remote* pc) {
    const auto problem = [&](const std::string& s) {
        game.problems.push_back("game " + std::to_string(game.index + 1) + " (" + game.opening.level + "), shot " +
                                std::to_string(game.shots.size() + 1) + ", " + s);
    };
    const int pcs = g_options.pcs;
    Pack question, answer;
    Played open[2];
    question << 'O' << game.opening;
    for (int i = 0; i < pcs; ++i) {
        if (!pc[i].Run() || !pc[i].Ask(question, answer)) { problem("PC " + std::to_string(i + 1) + " crashed while opening the board"); return; }
        answer >> open[i];
        if (!open[i].ok) { problem("PC " + std::to_string(i + 1) + ": " + open[i].problem); return; }
    }
    Remote& trier = pc[2];
    if (g_options.tries > 1 && (!trier.Run() || !trier.Ask(question, answer))) { problem("the PC that tries shots crashed while opening the board"); return; }
    game.oranges = open[0].oranges;
    if (pcs > 1) {
        if (open[0].result.after.hash != open[1].result.after.hash) problem("the new boards are not the same");
        question = {};
        question << 'L' << open[0].result.after;        // as Match does
        uint8_t ok = 0;
        if (!pc[1].Ask(question, answer) || (answer >> ok, !ok)) { problem("the first board was refused"); return; }
    }
    int player = game.opening.first;
    for (uint32_t n = 0; n < 200; ++n) {
        float angle = AngleOf(game.opening, n);
        Remote &mine = pc[pcs > 1 ? player : 0], &other = pc[pcs > 1 ? 1 - player : 0];
        Played a, b;
        duel::State from;
        if (g_options.tries > 1) {                      // a player who looks before shooting
            question = {};
            question << 'B';
            if (!mine.Ask(question, answer)) { problem("the shooter's PC crashed"); return; }
            answer >> from;
            std::vector<float> angles;
            for (int i = 0; i < g_options.tries; ++i) angles.push_back(AngleOf(game.opening, n, uint32_t(i)));
            question = {};
            question << 'T' << from << angles;
            if (!trier.Ask(question, answer)) { problem("the PC that tries shots crashed"); return; }
            answer >> angle;
        }
        question = {};
        question << 'S' << angle << from;
        if (!mine.Ask(question, answer)) { problem("the shooter's PC crashed"); return; }
        answer >> a;
        if (!a.ok) { problem(std::string("the shooter's PC: ") + a.problem); return; }
        if (pcs > 1) {
            question = {};
            question << 'W' << a.shot.turn << a.shot.angle << a.shot.before << a.inputs << uint32_t(a.rows.size());
            if (!other.Ask(question, answer)) { problem("the watcher's PC crashed"); return; }
            answer >> b;
            if (!b.ok) { problem(std::string("the watcher's PC: ") + b.problem); return; }
            const std::string difference = Difference(a, b);
            if (!difference.empty()) {
                char text[60];
                snprintf(text, sizeof text, "angle %.7g, PC %d shoots, ", a.shot.angle, player + 1);
                problem(text + difference);
                if (!a.result.over && !b.result.over) {         // the shooter's board counts
                    question = {};
                    question << 'L' << a.result.after;
                    uint8_t ok = 0;
                    if (!other.Ask(question, answer) || (answer >> ok, !ok)) { problem("the board after the shot was refused"); return; }
                } else if (a.result.over != b.result.over) return;
            }
        }
        const bool over = a.result.over;
        player = a.result.next;
        a.rows = {};
        if (game.index || game.shots.size() > 1) a.shot.before.bytes = {};     // the others are for the pictures
        for (uint8_t v : a.result.after.bytes) a.allBytes = chaos::Mix(a.allBytes, v);
        a.result.after.bytes = {};
        game.shots.push_back(std::move(a));
        if (over) { game.over = true; return; }
    }
    problem("the game never ends");
}

// The first shots of a game once more, loaded and played as by the watcher, on a PC that draws.
void TakePictures(Game& game) {
    Remote pc;
    pc.number = 2;
    Pack question, answer;
    Played p;
    question << 'O' << game.opening;
    if (!pc.Run() || !pc.Ask(question, answer) || (answer >> p, !p.ok)) { game.problems.push_back("no pictures: the board did not open"); return; }
    for (size_t i = 0; i < std::min<size_t>(2, game.shots.size()); ++i) {
        const Played& plain = game.shots[i];
        question = {};
        question << 'W' << plain.shot.turn << plain.shot.angle << plain.shot.before << plain.inputs << uint32_t(plain.steps);
        if (!pc.Ask(question, answer)) { game.problems.push_back("the PC that draws crashed"); return; }
        answer >> p;
        if (!p.ok) { game.problems.push_back(std::string("the PC that draws: ") + p.problem); return; }
        if (p.result.after.hash != plain.result.after.hash || p.gained != plain.gained)
            game.problems.push_back("shot " + std::to_string(i + 1) + " ends differently on a PC that draws: " + std::to_string(plain.gained) + " and " +
                                    std::to_string(p.gained) + " points. Does `draw` change the game?");
    }
}

struct Spread {
    long long sum = 0, least = 0, most = 0;
    int count = 0;
    void Add(long long v) {
        least = count ? std::min(least, v) : v;
        most = count ? std::max(most, v) : v;
        sum += v;
        ++count;
    }
    std::string Text() const {
        char text[90];
        snprintf(text, sizeof text, "%.1f on average, %lld to %lld", count ? double(sum) / count : 0, least, most);
        return text;
    }
};

std::string NameOf(uint8_t e) { return e < chaos::EffectCount ? std::string(chaos::kEffects[e].first) + chaos::kEffects[e].second : "off"; }
std::string Plain(std::string s) {      // no spaces, all small
    s.erase(std::remove_if(s.begin(), s.end(), [](char c) { return c == ' '; }), s.end());
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return s;
}

Opening OpeningOf(int index) {
    Opening o;
    const std::vector<std::string>& levels = g_options.levels;
    const uint32_t h = chaos::Mix(chaos::Mix(g_options.seed, 0x47414D45), uint32_t(index));
    lstrcpynA(o.level, levels[(g_options.seed + index) % levels.size()].c_str(), sizeof o.level);
    o.first = index & 1;
    const size_t n = sizeof duel::kPlayable;
    o.character[0] = duel::kPlayable[size_t(index) % n];        // each of them soon
    o.character[1] = duel::kPlayable[(h >> 16) % n];
    o.chaotic = g_options.number != chaos::NoEffect || g_options.mix;
    o.every = g_options.every; o.wheels = g_options.wheels; o.stack = g_options.stack;
    o.ability = g_options.ability;
    o.balls = g_options.balls; o.points = g_options.points;
    const auto seed = [&](uint32_t from) {
        const auto there = [&] {
            const chaos::Plan plan{from, 0, chaos::Every(o.every), 1 << o.wheels, o.stack != 0};
            return (chaos::FirstSpins(plan).Results() >> g_options.number & 1) != 0;
        };
        while (o.chaotic && !g_options.mix && !there()) ++from;     // the wheel stops there
        return from;
    };
    o.seed = seed(h);
    o.warmUp = seed(h + 0x10000);
    return o;
}

int RunAll() {
    const DWORD began = GetTickCount();
    g_job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit = {};
    limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;     // none stays behind
    SetInformationJobObject(g_job, JobObjectExtendedLimitInformation, &limit, sizeof limit);
    DWORD_PTR mine = 0, all = 0;
    GetProcessAffinityMask(GetCurrentProcess(), &mine, &all);
    int workers = 0;
    for (; mine; mine &= mine - 1) ++workers;           // the cores that dev.ps1 gave us
    workers = std::max(1, std::min(workers, 3));

    // Games in any order, but only as many as are needed for the shots, counted from the first.
    std::vector<std::unique_ptr<Game>> games;
    std::vector<bool> done;
    std::mutex m;
    const auto enough = [&] {
        int shots = 0;
        for (size_t i = 0; i < games.size() && done[i]; ++i) {
            shots += std::max<int>(1, int(games[i]->shots.size()));
            if (shots >= g_options.shots) { games.resize(i + 1); done.resize(i + 1); return true; }
        }
        return false;
    };
    std::atomic<bool> stop{false};
    std::vector<std::thread> threads;
    for (int w = 0; w < workers; ++w) threads.emplace_back([&] {
        Remote pc[3];
        pc[1].number = 1;
        pc[2].number = 3;
        while (!stop) {
            Game* game;
            size_t i;
            {
                const std::lock_guard<std::mutex> lock(m);
                i = games.size();
                games.push_back(std::make_unique<Game>());
                done.push_back(false);
                game = games.back().get();
                game->index = int(i);
            }
            game->opening = OpeningOf(int(i));
            PlayGame(*game, pc);
            const std::lock_guard<std::mutex> lock(m);
            done[i] = true;
            int shots = 0;
            for (size_t k = 0; k < games.size() && done[k]; ++k) shots += std::max<int>(1, int(games[k]->shots.size()));
            if (shots >= g_options.shots) stop = true;
        }
    });
    for (std::thread& t : threads) t.join();
    enough();
    if (g_options.pictures && g_options.pcs > 1 && !games.empty()) TakePictures(*games[0]);

    Spread points, turns, oranges, steps, totals;
    int shots = 0, checks = 0, failed = 0, byOrange = 0, byBalls = 0, early = 0, misses = 0, again = 0, ties = 0, wins[2] = {};
    std::ofstream log;
    if (!g_options.log.empty()) log.open(g_options.log);
    log << "game\tlevel\tshot\tplayer\tangle\tsteps\tpoints\tscore 1\tscore 2\tballs 1\tballs 2\toranges\tnext\tover\thash\tbytes\n";
    for (const auto& g : games) {
        checks += 1 + int(g->shots.size());
        failed += int(g->problems.size());
        for (const std::string& s : g->problems) puts(("DIFFERENT: " + s).c_str());
        int n = 0;
        for (const Played& s : g->shots) {
            ++shots;
            points.Add(s.gained);
            for (const auto& score : s.result.score) totals.Add(score.points);
            steps.Add(s.steps);
            misses += s.gained <= 0;
            again += s.result.again;
            char line[240];
            snprintf(line, sizeof line, "%d\t%s\t%d\t%d\t%08X\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%08X\t%08X\n", g->index + 1, g->opening.level, ++n, s.player + 1,
                     Bits(s.shot.angle), s.steps, s.gained, s.result.score[0].points, s.result.score[1].points, s.result.score[0].balls,
                     s.result.score[1].balls, s.oranges, s.result.next + 1, s.result.over, s.result.after.hash, s.allBytes);
            log << line;
        }
        if (!g->over) continue;
        const Played& last = g->shots.back();
        turns.Add(int(g->shots.size()));
        oranges.Add(last.oranges);
        if (last.result.winner < 0) ++ties; else ++wins[last.result.winner];
        if (!last.oranges) ++byOrange;
        else if (!last.result.score[0].balls && !last.result.score[1].balls) ++byBalls;
        else ++early;
    }
    const std::string which = g_options.mix ? "mix, every " + std::to_string(g_options.every) + ", wheels " + std::to_string(1 << g_options.wheels) + (g_options.stack ? ", stacking" : "") : NameOf(g_options.number);
    const std::string name = "Chaos " + which +
        (g_options.ability ? g_options.ability == chaos::Bodyguard ? " with Bodyguard on every turn" : " with Butterfingers on every turn" : "");
    printf("%s: %d shots in %d games, %s\n", name.c_str(), shots, int(games.size()),
           failed ? (std::to_string(failed) + " PROBLEMS").c_str() : g_options.pcs > 1 ? "the same on both PCs in every step" : "played on one PC only");
    printf("  points in a shot   %s. Without any: %d\n", points.Text().c_str(), misses);
    printf("  total of a player  %s\n", totals.Text().c_str());
    printf("  steps in a shot    %s (100 a second)\n", steps.Text().c_str());
    printf("  turns in a game    %s. Caught by the bucket: %d\n", turns.Text().c_str(), again);
    printf("  games ended by     the last orange peg %d, no balls left %d, the effect before that %d\n", byOrange, byBalls, early);
    printf("  winners            player 1 %d, player 2 %d, ties %d. Orange pegs left at the end: %s\n", wins[0], wins[1], ties, oranges.Text().c_str());
    printf("Chaos: %s %.1f s, %d shots, %d games, %d checks, %d failed\n", which.c_str(), (GetTickCount() - began) / 1000., shots,
           int(games.size()), checks, failed);
    return failed ? 1 : 0;
}
} // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);   // never open a window
    if (argc == 9 && !strcmp(argv[1], "pc"))
        return RunPc(reinterpret_cast<HANDLE>(uintptr_t(strtoul(argv[2], nullptr, 10))), reinterpret_cast<HANDLE>(uintptr_t(strtoul(argv[3], nullptr, 10))),
                     argv[4], argv[5], atoi(argv[6]), atoi(argv[7]) != 0, argv[8]);
    if (argc < 4) { puts("skipped: the memory image, the local folder and an effect are needed"); return 0; }
    Options& o = g_options;
    o.image = argv[1]; o.local = argv[2]; o.effect = argv[3];
    const std::string wanted = Plain(o.effect);
    o.mix = wanted == "mix";
    if (wanted != "off" && !o.mix) {
        for (uint8_t e = 0; e < chaos::EffectCount; ++e) if (Plain(NameOf(e)) == wanted) o.number = e;
        if (o.number == chaos::NoEffect) { printf("There is no effect '%s'.\n", o.effect.c_str()); return 2; }
    }
    for (int i = 4; i < argc; ++i) {
        const std::string a = argv[i], key = a.substr(0, a.find('=')), value = a.find('=') == std::string::npos ? "" : a.substr(a.find('=') + 1);
        if (key == "shots") o.shots = std::max(1, atoi(value.c_str()));
        else if (key == "pcs") o.pcs = atoi(value.c_str()) == 1 ? 1 : 2;
        else if (key == "tries") o.tries = std::max(1, std::min(200, atoi(value.c_str())));
        else if (key == "seed") o.seed = strtoul(value.c_str(), nullptr, 10);
        else if (key == "log") o.log = value;
        else if (key == "balls") o.balls = uint8_t(atoi(value.c_str()));
        else if (key == "points") o.points = atoi(value.c_str());
        else if (key == "every") o.every = uint8_t(std::clamp(atoi(value.c_str()), 0, 4));
        else if (key == "wheels") { const int n = atoi(value.c_str()); o.wheels = n >= 8 ? 3 : n >= 4 ? 2 : n >= 2 ? 1 : 0; }
        else if (key == "stack") o.stack = value != "0";
        else if (key == "sharp") { o.sharp = value; o.pictures = true; }
        else if (key == "ability") {
            o.ability = Plain(value) == "butterfingers" ? chaos::Butterfingers : Plain(value) == "bodyguard" ? chaos::Bodyguard : 0;
            if (!o.ability) { printf("There is no ability '%s'.\n", value.c_str()); return 2; }
        } else if (key == "pictures") o.pictures = value != "0";
        else if (key == "levels") {
            for (size_t at = 0; at <= value.size();) {
                const size_t end = std::min(value.find(',', at), value.size());
                if (end > at) o.levels.push_back(value.substr(at, end - at));
                at = end + 1;
            }
        } else { printf("Unknown: %s\n", a.c_str()); return 2; }
    }
    if (o.ability && o.number == chaos::NoEffect && !o.mix) o.number = chaos::RobinHood;      // they need an effect: one that leaves the board alone
    if (!o.mix && !Written(o.number, o.ability)) { puts("Chaos: this effect or ability has no code yet, so there is nothing to test."); return 2; }
    if (o.levels.empty()) {
        WIN32_FIND_DATAA f;
        const HANDLE h = FindFirstFileA((o.local + "\\re\\risks_levels\\*.dat").c_str(), &f);
        if (h == INVALID_HANDLE_VALUE) { puts("No levels found."); return 2; }
        do {
            const std::string s = f.cFileName;
            if (s[0] != '_') o.levels.push_back(s.substr(0, s.size() - 4));
        } while (FindNextFileA(h, &f));
        FindClose(h);
        std::sort(o.levels.begin(), o.levels.end());
        for (size_t i = o.levels.size(); i > 1; --i) std::swap(o.levels[i - 1], o.levels[chaos::Mix(uint32_t(i), 99) % i]);    // not by the alphabet
    }
    return RunAll();
}
