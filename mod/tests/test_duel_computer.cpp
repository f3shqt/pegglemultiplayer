// Peggle's own computer player as the practice bot uses it (Think and Thinking in duel_game.cpp): the game's own
// search and its own physics, on the made-up board of test_duel_game.cpp.
//
//   test_duel_computer <memory image> [shots base.dat level.dat...]
// With level files it also counts what the shots hit, next to shots in a random direction.
void Computer_(int argc, char** argv);
#define OTHER_TESTS Computer_
#include "test_duel_game.cpp"

namespace {
constexpr uint32_t kThinks = 0x4604C0, kSerialize = 0x422330;
void* Mind() { return Mem<void*>(B(), 0x134); }
std::vector<void*> Objects(void* list) {
    std::vector<void*> v;
    void** head = Mem<void**>(list, 4);
    for (void** n = static_cast<void**>(head[0]); n != head; n = static_cast<void**>(n[0])) v.push_back(n[2]);
    return v;
}
void Move(const std::vector<void*>& objects) { for (void* o : objects) Run(Mem<uint32_t>(Mem<void*>(o, 0), 0x58), o); }

// One step of a frame in the game's own order: the computer player, the pegs, the cannon.
void __fastcall ThinkingUpdate(void* b, void*) {
    Run(kBeginStep, b);
    Global<uint8_t>(0x650A60) = 1;                  // Think clears it, and then pegs want their pictures
    Run(kThinks, Mind());
    Move(Objects(&Mem<char>(b, 0x190)));
    Run(game::kUpdateFiring, Mem<void*>(b, 0x154));
}

std::vector<void*> Copy(void* list) {               // the game's own save and load of the pegs
    void *bytes = Zero(0x40), *out = Zero(0x400), *in = Zero(0x400), *copy = Zero(16);
    const auto serialize = reinterpret_cast<void(__cdecl*)(void*, void*, int)>(kSerialize);
    Run<void*>(0x4BBA70, bytes); Run(0x4BBD70, bytes, 0x20); Run<void*>(0x4BB940, out, bytes);
    Mem<int>(out, 0x48) = 0x42; Global<int>(0x650A5C) = 0;
    serialize(out, list, 0); Run(0x4BB3E0, out);
    Run<void*>(0x4BB6F0, in); Run<void*>(0x4BB6A0, in, Mem<void*>(bytes, 8), Mem<int>(bytes, 0xC), 0); Mem<int>(in, 0x48) = 0x42;
    EmptyList(copy);
    serialize(in, copy, 0);
    return Objects(copy);
}

struct Hits { int orange = 0, all = 0; };
// The shot on a copy, with the game's own ball, cannon and collisions.
Hits Try(float angle) {
    const Precision precision;
    std::vector<void*> objects = Copy(&Mem<char>(B(), 0x190));
    void *gun = Zero(0x400), *ball = Zero(0x200), *out = nullptr, *collisions = Zero(0x100);
    Run<void*>(0x486A90, gun, Zero(0x400)); Run(0x476D70, gun, 325.f, 30.f);
    Run<void*>(0x480DE0, ball, 0); Mem<LONG>(ball, 4) = 1000; Mem<void*>(gun, 0x1C0) = ball;
    Run<bool>(kTurnGun, gun, angle, 1); Run<void*>(0x484530, gun, &out, 1); Mem<uint8_t>(ball, 0x140) = 0;
    objects.push_back(ball);
    Run<void*>(0x44D870, collisions);
    for (void* o : objects) Run(0x44D9D0, collisions, o);
    std::vector<void*> seen;
    for (int t = 0; t < 3000; ++t) {
        Move(objects);
        Run(0x45ADD0, collisions, 1);
        for (auto* p = Mem<uint8_t*>(collisions, 0x4C); p < Mem<uint8_t*>(collisions, 0x50); p += 8)
            for (void* o : {Mem<void*>(p, 0), Mem<void*>(p, 4)})
                if (o && o != ball && std::find(objects.begin(), objects.end(), o) != objects.end() && Mem<void*>(o, 0xD0) &&
                    std::find(seen.begin(), seen.end(), o) == seen.end()) seen.push_back(o);
        if (!Mem<uint8_t>(ball, 0x141)) Run(0x475200, ball);
        const float x = Mem<float>(ball, 0xEC), y = Mem<float>(ball, 0xF0);
        if (!(y < 620) || !(x > -20 && x < 820) || y < -40) break;
    }
    Hits h;
    for (void* o : seen) { ++h.all; h.orange += Mem<int>(Mem<void*>(o, 0xD0), 0x10) == 2; }
    return h;
}

unsigned g_dice = 1;
int Dice(int n) { g_dice = g_dice * 1103515245u + 12345u; return int((g_dice >> 16) % unsigned(n)); }
int g_missing = 0;                                  // of 100 pegs, as later in a game
bool Gone(void* o) { return Mem<void*>(o, 0xD0) && Dice(100) < g_missing; }

// The start of a level in this made-up game leaves all pegs blue. The game keeps the orange ones in a list of their own.
void Oranges(int n) {
    std::vector<void*> pegs, orange;
    game::ForEachPeg(L(), [&](uint16_t, void* object, void*) { pegs.push_back(object); });
    const auto color = [](void* o) -> int& { return Mem<int>(Mem<void*>(o, 0xD0), 0x10); };
    for (int tries = 0; tries < 2000 && int(orange.size()) < n; ++tries)
        if (void* o = pegs[Dice(int(pegs.size()))]; color(o) == 1) { color(o) = 2; orange.push_back(o); }
    EmptyTree(&Mem<char>(L(), 0x364));
    for (void* o : pegs) {
        void* where[3];
        Run<void*>(0x41D610, &Mem<char>(L(), color(o) == 2 ? 0x358 : 0x364), static_cast<void*>(where), &o);
    }
}

void OpenBoard(int first, int oranges = 4) {
    CHECK(g_game->Start(MySetup(first), {"Ann", "Bob"}));
    void* mind = Zero(0x100);
    Run<void*>(0x454CB0, mind, B());
    Mem<void*>(B(), 0x134) = mind;
    void* gun = Mem<void*>(B(), 0xBC);
    Run(0x476D70, gun, 325.f, 30.f);
    Begin();
    Oranges(oranges);
    g_game->LockInput(true);
    Frame();
    if (!g_loaded.empty() && !g_loaded[0].empty()) puts(g_loaded[0].c_str());
    CHECK(g_loaded.size() == 1 && g_loaded[0].empty() && g_game->CanShoot());
    Forget();
}

// Asks for a shot and plays frames until it is there. Returns how many, 0 if it never came.
int Wait(int difficulty, float& angle) {
    CHECK(Think(difficulty));
    CHECK(!Think(difficulty));                      // it is busy
    const float from = Mem<float>(Mem<void*>(B(), 0xBC), 0x150); float at = from; int turning = 0;
    for (int n = 1; n < 2000; ++n) {
        const Thought t = Thinking(angle);
        if (t == Thought::Done) { CHECK(std::fabs(std::remainder(at - angle, 6.2831853f)) < 0.01f && (turning > 5 || std::fabs(at - from) < 0.1f)); return n; }
        if (t == Thought::None) return 0;
        Frame();
        const float now = Mem<float>(Mem<void*>(B(), 0xBC), 0x150);
        turning += now != at; at = now;
    }
    return 0;
}

void TestThinking() {
    float a = 0;
    CHECK(Thinking(a) == Thought::None && !Think(0));       // no board
    OpenBoard(1);
    for (int difficulty : {-1, 0, 1, 10}) {
        const State before = Saved();
        const int press = Mem<int>(L(), 0x144);
        const int n = Wait(difficulty, a);
        CHECK(n > 100 && n < 400);
        CHECK(Thinking(a) == Thought::None);                 // once
        CHECK(g_fired.empty() && g_aims.empty() && g_results.empty() && g_log.find('b') == std::string::npos);
        CHECK(g_game->CanShoot() && Mem<int>(L(), 0x144) == press);
        CHECK(Mem<int>(Mem<void*>(B(), 0x134), 0x4D) % 256 == 0);
        const State after = Saved();
        CHECK(after.bytes.size() == before.bytes.size());
        const Hits h = Try(a);
        CHECK(h.all > 0);
        printf("difficulty %d: %d frames, angle %.3f, hits %d, orange %d\n", difficulty, n, a, h.all, h.orange);
    }
    // The shot goes the usual way and the game stays as it was for people.
    Shot shot;
    shot.angle = a;
    CHECK(g_game->Fire(shot));
    g_game->Leave();
    CHECK(Thinking(a) == Thought::None);
    Forget();
    OpenBoard(1);                                           // left in the middle of it
    CHECK(Think(0));
    for (int i = 0; i < 20; ++i) Frame();
    CHECK(Thinking(a) == Thought::Busy);
    g_game->Leave();
    CHECK(Thinking(a) == Thought::None);
    Forget();
    OpenBoard(1);                                           // and a shot in the middle of it ends the search
    const int click = Mem<int>(L(), 0x144);
    CHECK(Think(0));
    for (int i = 0; i < 20; ++i) Frame();
    CHECK(g_game->Fire(shot));
    for (int i = 0; i < 5; ++i) Frame();
    CHECK(Thinking(a) == Thought::None && Mem<int>(L(), 0x144) == click && Mem<int>(Mind(), 0x4D) % 256 == 0);
    g_game->Leave();
    CHECK(Thinking(a) == Thought::None);
    Forget();
}

void Measure(int shots, const char* base, const char* level) {
    const auto read = [](const char* path) { std::ifstream f(path, std::ios::binary); Bytes b; b.assign((std::istreambuf_iterator<char>(f)), {}); return b; };
    g_levels = {read(base), read(level)};
    g_gone = Gone;
    const int kinds[] = {99, -1, 0, 1, 10};                // 99: a random direction
    Hits sum[5]; int misses[5] = {}, frames = 0, worst = 0;
    for (int k = 0; k < shots; ++k) for (int i = 0; i < 5; ++i) {
        g_dice = 1000u * k + 7; g_missing = k % 3 * 35;
        OpenBoard(k % 2, 25 - k % 3 * 9);
        float angle = 0;
        if (kinds[i] == 99) angle = 4.712389f + (Dice(2001) - 1000) / 1000.f * 1.3f;
        else { const int n = Wait(kinds[i], angle); CHECK(n > 0); frames += n; worst = std::max(worst, n); }
        const Hits h = Try(angle);
        sum[i].orange += h.orange; sum[i].all += h.all; misses[i] += !h.all;
        g_game->Leave();
        Forget();
    }
    const char* name = std::max(strrchr(level, '/'), strrchr(level, '\\'));
    printf("%-18s oranges/pegs a shot, misses:", name ? name + 1 : level);
    const char* names[] = {"random", "easy", "normal", "hard", "master"};
    for (int i = 0; i < 5; ++i) printf("  %s %.2f/%.1f %d", names[i], sum[i].orange / double(shots), sum[i].all / double(shots), misses[i]);
    printf("  (%d frames, at most %d)\n", frames / (4 * shots), worst);
}
} // namespace

void Computer_(int argc, char** argv) {
    oUpdateBoard = ThinkingUpdate;
    Redirect(0x481DB0, reinterpret_cast<void*>(&Nop1));         // draws the picture of a peg
    MH_DisableHook(reinterpret_cast<void*>(kComputerAims));     // instead of the stub: the game's own
    oComputerAims = reinterpret_cast<decltype(oComputerAims)>(kComputerAims);
    TestThinking();
    for (int i = 4; i < argc; ++i) Measure(atoi(argv[2]), argv[3], argv[i]);
}
