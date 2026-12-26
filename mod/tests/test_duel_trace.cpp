// Offline test for duel_trace.cpp and tools/duel_trace_diff.cpp. It never opens the game.
//
//   test_duel_trace                                      made-up recordings only
//   test_duel_trace <memory image>                       and the hook and the reads (see test_game.cpp)
//   test_duel_trace <memory image> <base.dat> <level>... and real shots: the game's own tick,
//                                                        objects, cannon and collisions, recorded
//
// Link with /BASE:0x20000000 /DYNAMICBASE:NO /FIXED so that 0x400000 stays free.
#include "../src/duel_trace.cpp"
#define DUEL_TRACE_TEST
#include "../tools/duel_trace_diff.cpp"

#include <memory>
#include <random>

using namespace pvp::trace;

namespace {
int g_failed = 0, g_checks = 0;
#define CHECK(x) (++g_checks, (x) ? void() : (++g_failed, void(printf("FAILED line %d: %s\n", __LINE__, #x))))
bool Has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
uint32_t Bits(float f) { uint32_t w; memcpy(&w, &f, 4); return w; }

// ---- made-up recordings
Recording Made(int ticks = 300) {
    Recording r;
    for (uint32_t i = 0; i < kStart; ++i) r.start.push_back(0x3F800000 + i);
    r.objects = {1, 2, 3, 0xFFFFFFFF, 0};
    for (int t = 0; t <= ticks; ++t) {
        const uint32_t balls = t > 100 && t < 200 ? 2 : 1;      // Multiball
        std::vector<uint32_t> f(kColumns);
        f[Tick] = t + 1;
        f[X87] = 0x27F;
        f[Sse] = 0x1F80;
        f[BucketTick] = 5000 + t;
        f[BucketX] = Bits(300 + 0.7f * t);
        f[PegsHit] = t / 50;
        f[LastPeg] = t / 50 * 3;
        f[PegHash] = Mix(7, t / 50);
        f[RandomTaken] = t / 9;
        f[RandomWord] = 0x12345678;
        f[BoardTick] = 9000 + t;
        f[BallCount] = balls;
        f[MoverCount] = 3;
        for (uint32_t i = 0; i < balls * kBallWords; ++i) f.push_back(Bits(100 + 1.37f * t + i));
        for (uint32_t i = 0; i < 3; ++i) f.push_back(777 * i + t);
        r.frames.push_back(f);
    }
    return r;
}

std::vector<uint8_t> Bytes(const Recording& r) {
    std::vector<uint32_t> words;
    for (const auto& f : r.frames) {
        words.push_back(static_cast<uint32_t>(f.size()));
        words.insert(words.end(), f.begin(), f.end());
    }
    std::vector<uint8_t> out;
    Encode(r.flags, r.start.data(), r.objects.data(), static_cast<uint32_t>(r.objects.size()),
           words.data(), static_cast<uint32_t>(r.frames.size()), [&](uint8_t b) { out.push_back(b); });
    return out;
}

bool Same(const Recording& a, const Recording& b) {
    return a.flags == b.flags && a.start == b.start && a.objects == b.objects && a.frames == b.frames;
}

void TestFormat() {
    Recording made = Made(), back;
    made.flags = EchoSecond;
    const std::vector<uint8_t> bytes = Bytes(made);
    CHECK(Decode(bytes, back) && Same(made, back));
    CHECK(bytes.size() < 300 * 40);
    for (size_t n = 0; n < bytes.size(); n += 7)
        CHECK(!Decode(std::vector<uint8_t>(bytes.begin(), bytes.begin() + n), back));

    std::mt19937 rng(5);
    for (int i = 0; i < 300; ++i) {             // damaged, and damaged with a right check sum
        std::vector<uint8_t> bad = bytes;
        bad[rng() % bad.size()] ^= 1 << rng() % 8;
        CHECK(!Decode(bad, back));
        uint32_t sum = 0;
        for (size_t k = 4; k < bad.size() - 4; ++k) sum = Mix(sum, bad[k]);
        for (int k = 0; k < 4; ++k) bad[bad.size() - 4 + k] = static_cast<uint8_t>(sum >> 8 * k);
        if (Decode(bad, back)) { CHECK(back.start.size() == kStart && !back.frames.empty()); Compare(made, back); }
    }
    Recording wild;                             // values that do not follow any line
    for (int i = 0; i < kStart; ++i) wild.start.push_back(rng());
    for (int t = 0; t < 200; ++t) {
        std::vector<uint32_t> f(kColumns);
        for (uint32_t& w : f) w = rng();
        f[BallCount] = rng() % (kMaxBalls + 1);
        f[MoverCount] = rng() % 50;
        while (f.size() < kColumns + f[BallCount] * kBallWords + f[MoverCount]) f.push_back(rng() % 3 ? rng() : 0);
        wild.frames.push_back(f);
    }
    CHECK(Decode(Bytes(wild), back) && Same(wild, back));
}

void TestCompare() {
    const Recording a = Made();
    Report r = Compare(a, a);
    CHECK(r.code == 0 && Has(r.text, "Identical: all 300 ticks"));

    // Each single bit of each value, at one tick, must be found at that tick.
    for (size_t at = 0; at < a.frames[150].size(); ++at)
        for (int bit = 0; bit < 32; ++bit) {
            if (at == BallCount || at == MoverCount) continue;  // decides how long the tick is
            Recording b = a;
            b.frames[150][at] ^= 1u << bit;
            r = Compare(a, b);
            CHECK(r.code != 0 && Has(r.text, "Tick 150, "));
        }
    for (int i = 0; i < kStart; ++i)
        for (int bit = 0; bit < 32; ++bit) {
            Recording b = a;
            b.start[i] ^= 1u << bit;
            r = Compare(a, b);
            CHECK(r.code == 3 && Has(r.text, "Before the shot, "));
        }

    const auto from = [&](size_t tick, auto change) {
        Recording b = a;
        for (size_t t = tick; t < b.frames.size(); ++t) change(b.frames[t]);
        return b;
    };
    Recording b = from(60, [](auto& f) { ++f[kColumns + BallSpeedX]; });
    r = Compare(a, b);
    CHECK(r.code == 1 && r.tick == 60 && Has(r.text, "ball 1, speed, x") && Has(r.text, "the smallest possible difference"));
    CHECK(Has(r.text, "Nothing else") && Has(r.text, "The last peg hit before it in A was number 3."));

    b.start[AimUsed] ^= 1;
    r = Compare(a, b);
    CHECK(r.code == 1 && Has(r.text, "Before the shot, the aim the cannon used") && !Has(r.text, "Nothing else"));

    b = from(0, [](auto& f) { ++f[BucketTick]; f[BucketX] = Bits(1); });
    for (size_t t = 90; t < b.frames.size(); ++t) b.frames[t][kColumns] = Bits(500);
    r = Compare(a, b);
    CHECK(r.code == 1 && r.tick == 0 && Has(r.text, "the bucket: 1 tick ahead in B") && Has(r.text, "Tick 90, the first ball is more than 1 pixel off."));

    b = from(40, [](auto& f) { f[RandomTaken] += 2; });
    r = Compare(a, b);
    CHECK(r.code == 3 && Has(r.text, "Tick 40, random numbers: B has taken 2 more"));
    for (size_t t = 70; t < b.frames.size(); ++t) b.frames[t][kColumns + BallY] ^= 1;
    r = Compare(a, b);
    CHECK(r.code == 1 && r.tick == 70 && r.text.find("Tick 70, ball 1") < r.text.find("Tick 40, random"));

    b = from(30, [](auto& f) { f[X87] = 0x7F; f[kColumns] ^= 1; });
    r = Compare(a, b);
    CHECK(r.tick == 30 && Has(r.text, "A calculates with 53 bits (027F), B with 24 bits (007F)"));

    b = from(120, [](auto& f) { --f.back(); });
    r = Compare(a, b);
    CHECK(r.tick == 120 && Has(r.text, "1 of 3 moving objects, the first is number 3: 1 tick behind in B"));

    b = from(80, [](auto& f) { f[PegsHit]++; f[LastPeg] = 44; });
    r = Compare(a, b);
    CHECK(r.tick == 80 && Has(r.text, "2 hit in B, last number 44"));

    b = a;
    b.frames.resize(251);
    r = Compare(a, b);
    CHECK(r.code == 1 && r.tick == 251 && Has(r.text, "A has 300 ticks, B has 250"));
    b.flags = Cut;
    CHECK(Has(Compare(a, b).text, "B ends before the shot was over"));

    b = a;
    b.objects[3] ^= 1;
    CHECK(Has(Compare(a, b).text, "1 objects differ, the first is number 4"));
}

// ---- the game's memory
constexpr uint32_t kImageBase = 0x400000, kImageSize = 0x2F1000;
void* __cdecl GameNew(size_t n) {               // never clean, so that reading unset memory shows
    static uint8_t dirt = 0;
    return memset(malloc(n + 16), dirt += 37, n + 16);
}
void __cdecl GameDelete(void*) {}               // the game's lists and ours share objects
LONG WINAPI Inc(LONG volatile* p) { return InterlockedIncrement(p); }
LONG WINAPI Dec(LONG volatile* p) { return InterlockedDecrement(p); }
int __cdecl Tuned(int, const char*, int v) { return v; }
float __cdecl TunedFloat(int, const char*, float v) { return v; }
template <class F> void Redirect(uint32_t from, F* to) {
    auto* p = reinterpret_cast<uint8_t*>(from);
    p[0] = 0xE9;
    *reinterpret_cast<int32_t*>(p + 1) = static_cast<int32_t>(reinterpret_cast<intptr_t>(to) - (from + 5));
}

struct List {                                   // laid out like the game's std::list
    void* unused = nullptr;
    void** head = static_cast<void**>(calloc(1, 16));
    uint32_t size = 0;
    List() { head[0] = head[1] = head; }
    void Add(void* o) {
        void** n = static_cast<void**>(calloc(1, 16));
        n[0] = head; n[1] = head[1]; n[2] = o;
        static_cast<void**>(head[1])[0] = n;
        head[1] = n;
        ++size;
    }
    void Clear() { head[0] = head[1] = head; size = 0; }
    std::vector<void*> All() {
        std::vector<void*> v;
        for (void** n = static_cast<void**>(head[0]); n != head; n = static_cast<void**>(n[0])) v.push_back(n[2]);
        return v;
    }
};

const uint32_t kTransfer = 0x422330;            // the game's own reading and writing of objects
std::vector<void*> ReadObjects(const std::vector<char>& file, int version = 0) {
    void* stream = calloc(1, 0x400);
    Call(0x4BB6F0, stream);
    void* reader = Call<void*>(0x4BB6A0, stream, file.data(), static_cast<int>(file.size()), 0);
    int old = 0;
    if (!version) {                             // a level file starts with this
        version = Call<int>(0x4BC190, reader);
        old = Call<bool>(0x4BC1F0, reader);
    }
    *reinterpret_cast<int*>(0x650A5C) = old;
    At<int>(stream, 0x48) = version;
    List l;
    reinterpret_cast<void(__cdecl*)(void*, void*, int)>(kTransfer)(stream, &l, 0);
    return l.All();
}
std::vector<char> WriteObjects(const std::vector<void*>& objects) {
    List l;
    for (void* o : objects) l.Add(o);
    void *memory = calloc(1, 0x40), *stream = calloc(1, 0x400);
    Call<void*>(0x4BBA70, memory);
    Call(0x4BBD70, memory, 0x20);
    Call<void*>(0x4BB940, stream, memory);
    At<int>(stream, 0x48) = 0x42;
    *reinterpret_cast<int*>(0x650A5C) = 0;
    reinterpret_cast<void(__cdecl*)(void*, void*, int)>(kTransfer)(stream, &l, 0);
    Call(0x4BB3E0, stream);
    const char* p = At<const char*>(memory, 8);
    return std::vector<char>(p, p + At<int>(memory, 0xC));
}

void __fastcall Nothing(void*, void*) {}
struct World* g_world = nullptr;

struct World {
    std::vector<uint8_t> app = std::vector<uint8_t>(0x900), board = std::vector<uint8_t>(0x400), logic = std::vector<uint8_t>(0x400),
                         gun = std::vector<uint8_t>(0x400);
    void* noUpdate[0x80 / 4];
    void* L() { return logic.data(); }
    void* B() { return board.data(); }

    explicit World(const std::vector<void*>& objects) {
        g_world = this;
        *reinterpret_cast<void**>(kAppPtr) = app.data();
        At<void*>(app.data(), 0x7B8) = B();
        At<void*>(B(), 0x154) = L();
        At<int>(B(), 0x1B0) = 650;
        At<int>(B(), 0x1B4) = 560;
        At<void*>(L(), 0x104) = B();
        At<int>(L(), 0x17C) = 9;
        At<int>(L(), 4) = PreShot;
        for (void*& f : noUpdate) f = reinterpret_cast<void*>(&Nothing);
        At<void*>(gun.data(), 0) = noUpdate;
        At<void*>(B(), 0xBC) = gun.data();
        SetObjects(objects);
    }
    void SetObjects(const std::vector<void*>& objects) {
        List all, pegs, balls;
        void* collisions = calloc(1, 0x100);
        Call<void*>(0x44D870, collisions);
        for (void* o : objects) {
            all.Add(o);
            if (At<void*>(o, 0xD0)) pegs.Add(o);
            Call(0x44D9D0, collisions, o);
        }
        memcpy(&At<List>(B(), 0x190), &all, sizeof all);
        memcpy(&At<List>(B(), 0x19C), &balls, sizeof balls);
        memcpy(&At<List>(L(), 0x340), &pegs, sizeof pegs);
        At<void*>(B(), 0x13C) = collisions;
    }
    std::vector<void*> All() { return reinterpret_cast<List*>(&board[0x190])->All(); }
    // What the game does at 46D991, with its own cannon.
    void Fire(float angle) {
        void* cannon = calloc(1, 0x400);
        Call<void*>(0x486A90, cannon, B());
        Call(0x476D70, cannon, 325.f, 30.f);
        void *ball = calloc(1, 0x200), *out = nullptr;
        Call<void*>(0x480DE0, ball, 0);
        At<LONG>(ball, 4) = 1000;
        At<void*>(cannon, 0x1C0) = ball;
        At<float>(L(), 0xE0) = angle;
        Call<bool>(0x4843A0, cannon, angle, 1);
        Call<void*>(0x484530, cannon, &out, 1);
        memcpy(&gun[0x1B0], &At<uint8_t>(cannon, 0x1B0), 16);
        reinterpret_cast<List*>(&board[0x190])->Add(ball);
        reinterpret_cast<List*>(&board[0x19C])->Add(ball);
        Call(0x44D9D0, At<void*>(B(), 0x13C), ball);
        At<int>(L(), 4) = Shot;
        At<int>(L(), 8) = 0;
    }
    void OneTick() {
        ++At<int>(L(), 8);
        ++At<int>(B(), 0x1C4);
        if (At<int>(L(), 8) % 7 == 0) reinterpret_cast<uint32_t(__cdecl*)()>(0x4FCE50)();
        Call(kBoardTick, B(), 0);
    }
    uint32_t Flight() {                         // until the ball is gone; a hash of its path
        uint32_t h = 0;
        for (int t = 0; t < 3000 && At<int>(L(), 4) == Shot; ++t) {
            void* ball = At<uint32_t>(B(), 0x1A4) ? reinterpret_cast<List*>(&board[0x19C])->All()[0] : nullptr;
            OneTick();
            if (ball) for (size_t f : {0xEC, 0xF0, 0xFC, 0x100}) h = Mix(h, Word(ball, f));
            if (!At<uint32_t>(B(), 0x1A4) || t == 2998) { At<int>(L(), 4) = 3; OneTick(); }
        }
        At<int>(L(), 4) = PreShot;
        return h;
    }
};

// In place of the scores and effects: what the ball touched is hit.
void __fastcall Touched(void* logic, void*) {
    void* m = At<void*>(At<void*>(logic, 0x104), 0x13C);
    for (uint8_t *p = At<uint8_t*>(m, 0x4C), *end = At<uint8_t*>(m, 0x50); p < end; p += 8)
        if (void* info = At<void*>(At<void*>(p, 4), 0xD0)) At<uint8_t>(info, 0x14) = 1;
}
void __fastcall BallLost(void* board, void*, void*) { At<List>(board, 0x19C).Clear(); }

struct Saved { void** vtable; std::vector<char> bytes; int ticks; };
int g_saved = 0, g_loaded = 0, g_freed = 0, g_nudge = 0;
void __fastcall FreeSaved(void* s, void*, int) { ++g_freed; delete static_cast<Saved*>(s); }
void* g_savedVtable[] = {reinterpret_cast<void*>(&FreeSaved)};
void* __fastcall SaveStub(void*, void*) {
    ++g_saved;
    return new Saved{g_savedVtable, WriteObjects(g_world->All()), At<int>(g_world->B(), 0x1C4)};
}
bool __fastcall LoadStub(void*, void*, void* saved, int) {
    std::vector<void*> objects = ReadObjects(static_cast<Saved*>(saved)->bytes, 0x42);
    if (++g_loaded == 2 && g_nudge) for (void* o : objects) if (IsBucket(o)) ++At<int>(o, 0x4C);
    g_world->SetObjects(objects);
    At<int>(g_world->B(), 0x1C4) = static_cast<Saved*>(saved)->ticks;
    At<uint8_t>(g_world->L(), 0xEC) = 0;
    return true;
}

const wchar_t kFolder[] = L"trace_test";
std::string File(int n) { return Format("trace_test\\shot-%04d.trace", n); }
void Clean() {
    for (int i = 1; i < 60; ++i) DeleteFileA(File(i).c_str());
    RemoveDirectoryW(L"trace_test\\echo");
    RemoveDirectoryW(kFolder);
    g_file = 0;
}

void TestInstall(const std::vector<uint8_t>& good) {
    auto* image = reinterpret_cast<uint8_t*>(kImageBase);
    std::string error;
    CHECK(Install(kFolder, error) && !g_installed);         // no folder: off
    CHECK(memcmp(image, good.data(), kImageSize) == 0);
    CreateDirectoryW(kFolder, nullptr);
    for (const Signature& s : kSignatures) {
        uint8_t& code = image[s.address - kImageBase + 9];
        code ^= 1;
        CHECK(!Install(kFolder, error) && Has(error, Format("%X", s.address).c_str()));
        code ^= 1;
    }
    CHECK(Install(kFolder, error) && g_installed && !g_echo);
    CHECK(image[kBoardTick - kImageBase] == 0xE9);
    Uninstall();
    CHECK(memcmp(image, good.data(), kImageSize) == 0);
}

// The generator's position, across the place where it makes 624 new numbers.
void TestRandom() {
    const auto rand = reinterpret_cast<uint32_t(__cdecl*)()>(0x4FCE50);
    Call(0x4FB640, reinterpret_cast<void*>(kRng), 99u);
    for (int i = 0; i < 620; ++i) rand();
    World w({});
    memset(&g, 0, sizeof g);
    Begin(w.B(), w.L());
    CHECK(g.start[RandomIndex] == 620);
    uint32_t taken = 0;
    for (int n : {0, 1, 2, 3, 1, 600, 24, 0, 5}) {
        for (int i = 0; i < n; ++i) rand();
        taken += n;
        const uint32_t at = g.used;
        ReadFrame(w.B());
        CHECK(g_words[at + 1 + RandomTaken] == taken);
    }
    // Two balls, and more than fit
    static float ball[0x100];
    for (int i = 0; i < 40; ++i) reinterpret_cast<List*>(&w.board[0x19C])->Add(ball);
    const uint32_t at = g.used;
    ReadFrame(w.B());
    CHECK(g_words[at + 1 + BallCount] == kMaxBalls);
    while (!(g.flags & Full)) ReadFrame(w.B());             // full: stops, and the file says so
    CHECK(g.used <= kMaxWords);
    g.on = false;
    g.flags = 0;
}

double Micros() {
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return 1e6 * t.QuadPart / f.QuadPart;
}

void TestLevel(const std::vector<char>& base, const std::vector<char>& file, const char* name) {
    std::string error;
    const auto load = [&] {
        std::vector<void*> v = ReadObjects(base), more = ReadObjects(file);
        v.insert(v.end(), more.begin(), more.end());
        Call(0x4FB640, reinterpret_cast<void*>(kRng), 4711u);
        reinterpret_cast<uint32_t(__cdecl*)()>(0x4FCE50)();
        return v;
    };
    Recording a, b;
    Report r;
    uint32_t most = 0;
    const auto shot = [&](float angle, auto change) {
        World w(load());
        change(w);
        w.Fire(angle);
        return w.Flight();
    };
    const auto plain = [](World&) {};

    // Without the recorder, then with it: the same path.
    CreateDirectoryW(kFolder, nullptr);
    std::vector<uint32_t> without;
    const float kAngles[] = {3.6f, 4.2f, 4.9f, 5.6f};
    for (float x : kAngles) without.push_back(shot(x, plain));
    CHECK(Install(kFolder, error) && g_installed);
    int file1 = 0;
    for (int i = 0; i < 4; ++i) {
        CHECK(shot(kAngles[i], plain) == without[i]);
        CHECK(shot(kAngles[i], plain) == without[i]);
        CHECK(ReadRecording(File(file1 + 1).c_str(), a) && ReadRecording(File(file1 + 2).c_str(), b));
        file1 += 2;
        r = Compare(a, b);
        CHECK(r.code == 0);
        if (r.code) printf("%s", r.text.c_str());
        most = std::max(most, a.frames[0][MoverCount]);
        const bool stuck = a.frames.size() > 2990;          // nothing removes the pegs it lies on here
        CHECK(a.frames.size() > 30 && a.flags == (stuck ? Cut : 0u) && a.start[AimUsed] == Bits(kAngles[i]));
        CHECK(a.frames[0][BallCount] == 1 && a.frames[1][Tick] == 1 && a.frames[1][BucketTick] == a.frames[0][BucketTick] + 1);
        CHECK(a.frames.back()[BallCount] == (stuck ? 1u : 0u) && a.frames[0][BucketX] != a.frames[20][BucketX]);
        std::ifstream f(File(file1), std::ios::binary);
        const std::string raw((std::istreambuf_iterator<char>(f)), {});
        CHECK(raw.size() < a.frames.size() * 60 + 1000 && !Has(raw, "level") && !Has(raw, "trace") && !Has(raw, "Users"));
    }

    // One value nudged by the smallest step, and the recorder says which.
    const auto nudged = [&](auto change) {
        shot(4.2f, change);
        CHECK(ReadRecording(File(3).c_str(), a) && ReadRecording(File(++file1).c_str(), b));
        return Compare(a, b);
    };
    r = nudged([](World& w) { for (void* o : w.All()) if (IsBucket(o)) ++At<int>(o, 0x4C); });
    CHECK(r.code == 1 && r.tick == 0 && Has(r.text, "the bucket: 1 tick ahead in B"));
    r = nudged([](World&) { reinterpret_cast<uint32_t(__cdecl*)()>(0x4FCE50)(); });
    CHECK(r.code == 3 && Has(r.text, "random generator: B has taken 1 numbers more"));
    {
        World w(load());
        w.Fire(std::nextafter(4.2f, 5.f));
        w.Flight();
        CHECK(ReadRecording(File(++file1).c_str(), b));
        r = Compare(a, b);
        CHECK(r.code == 1 && Has(r.text, "the aim the cannon used") && Has(r.text, "the smallest possible difference"));
    }
    {
        const uint16_t narrow = 0x7F, usual = 0x27F;        // what Direct3D may do to a game
        World w(load());
        __asm fldcw narrow
        w.Fire(4.2f);
        w.Flight();
        __asm fldcw usual
        CHECK(ReadRecording(File(++file1).c_str(), b));
        r = Compare(a, b);
        CHECK(r.code == 1 && Has(r.text, "B with 24 bits (007F)"));
    }

    // Cut off, paused and replayed shots.
    {
        World w(load());
        w.Fire(4.2f);
        for (int i = 0; i < 20; ++i) w.OneTick();
        At<uint8_t>(w.B(), 0xC2) = 1;
        for (int i = 0; i < 5; ++i) w.OneTick();
        At<uint8_t>(w.B(), 0xC2) = 0;
        World other(load());
        other.OneTick();
        CHECK(ReadRecording(File(++file1).c_str(), b) && b.flags == Cut && b.frames.size() == 21);
        At<uint8_t>(other.L(), 0xF5) = 1;
        other.Fire(4.2f);
        other.Flight();
        CHECK(!ReadRecording(File(file1 + 1).c_str(), b));
    }

    // Reading changes nothing, and what it costs.
    {
        World w(load());
        w.Fire(4.2f);
        for (int i = 0; i < 30; ++i) w.OneTick();
        std::vector<std::vector<uint8_t>> before;
        const auto look = [&] {
            std::vector<std::vector<uint8_t>> all{w.board, w.logic, w.gun};
            for (void* o : w.All()) {
                const uint8_t* p = static_cast<uint8_t*>(o);
                all.emplace_back(p, p + 0x140);
            }
            return all;
        };
        before = look();
        const uint32_t x87 = ControlX87(), sse = _mm_getcsr();
        double total = 0, worst = 0;
        for (int i = 0; i < 2000; ++i) {
            const double t = Micros();
            ReadFrame(w.B());
            const double took = Micros() - t;
            total += took;
            worst = std::max(worst, took);
        }
        CHECK(before == look() && x87 == ControlX87() && sse == _mm_getcsr());
        CHECK(total / 2000 < 100);
        At<int>(w.L(), 4) = 3;
        const double t = Micros();
        w.OneTick();
        const double write = Micros() - t;
        CHECK(ReadRecording(File(++file1).c_str(), b));
        printf("%-16s objects %3d moving %2u: %.1f us a tick (worst %.0f), %d bytes for %d ticks, writing %.1f ms\n", name,
               int(b.objects.size()), most, total / 2000, worst, int(Bytes(a).size()), int(a.frames.size()) - 1, write / 1000);
    }
    Uninstall();
    Clean();
}

// Both shots of the echo, with the game's own saving of objects.
void TestEcho(const std::vector<char>& base, const std::vector<char>& file) {
    for (g_nudge = 0; g_nudge < 2; ++g_nudge) {
        CreateDirectoryW(kFolder, nullptr);
        CreateDirectoryW(L"trace_test\\echo", nullptr);
        std::string error;
        CHECK(Install(kFolder, error) && g_echo);
        std::vector<void*> v = ReadObjects(base), more = ReadObjects(file);
        v.insert(v.end(), more.begin(), more.end());
        World w(v);
        g_saved = g_loaded = g_freed = 0;
        Frame(true);
        CHECK(!g_saved);                        // nobody has clicked
        At<uint8_t>(w.L(), 0xEC) = 1;
        At<int>(w.L(), 0xF0) = 8;
        for (int k = 1; k <= 2; ++k) {
            Frame(true);
            CHECK(g_saved == 1 && g_loaded == k && At<uint8_t>(w.L(), 0xEC) == 1 && At<int>(w.L(), 0xF0) == 8);
            Frame(true);
            CHECK(g_loaded == k);
            At<uint8_t>(w.L(), 0xEC) = 0;
            At<int>(w.L(), 0xF0) = 0;
            w.Fire(4.4f);
            w.Flight();
            Frame(true);                        // loads again after the first, lets go after the second
            if (k == 2) CHECK(g_loaded == 2 && g_freed == 1 && e.phase == e.Idle);
        }
        Recording a, b;
        CHECK(ReadRecording(File(1).c_str(), a) && ReadRecording(File(2).c_str(), b));
        CHECK((a.flags & ~Cut) == EchoFirst && (b.flags & ~Cut) == EchoSecond);
        const Report r = Compare(a, b);
        if (r.code != g_nudge) printf("%s", r.text.c_str());
        CHECK(r.code == g_nudge);
        if (g_nudge) CHECK(Has(r.text, "the bucket: 1 tick ahead in B"));
        // The level ends with the first shot: no second one.
        At<uint8_t>(w.L(), 0xEC) = 1;
        At<int>(w.L(), 0xF0) = 8;
        Frame(true);
        At<uint8_t>(w.L(), 0xEC) = 0;
        w.Fire(4.4f);
        w.Flight();
        At<int>(w.L(), 4) = LevelDone;
        Frame(true);
        At<int>(w.L(), 4) = PreShot;
        Frame(true);
        CHECK(g_loaded == 3 && g_freed == 2 && e.phase == e.Idle);
        // Never while playing with someone, and a second shot is dropped when they connect.
        At<uint8_t>(w.L(), 0xEC) = 1;
        At<int>(w.L(), 0xF0) = 8;
        Frame(false);
        CHECK(g_saved == 2);
        Frame(true);
        CHECK(g_saved == 3 && e.phase == e.First);
        Frame(false);
        CHECK(g_freed == 3 && e.phase == e.Idle);
        Uninstall();
        Clean();
    }
}

std::vector<char> ReadAll(const char* path) {
    std::ifstream f(path, std::ios::binary);
    return std::vector<char>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// The address must be reserved before anything else can take it: as in test_game.cpp.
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
            TerminateProcess(pi.hProcess, code);            // our own paused copy
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        if (reserved) return static_cast<int>(code);
    }
    puts("Address 0x400000 could not be reserved.");
    return 3;
}

// Two players' folders: every shot is compared with its partner, also if one side has more.
void TestFolders() {
    namespace fs = std::filesystem;
    const fs::path base = fs::current_path() / "two_players";
    fs::remove_all(base);
    const auto write = [&](const char* side, const std::vector<Recording>& shots, const std::string& log) {
        fs::create_directories(base / side);
        for (size_t i = 0; i < shots.size(); ++i) {
            const std::vector<uint8_t> b = Bytes(shots[i]);
            std::ofstream(base / side / ("shot-000" + std::to_string(i + 1) + ".trace"), std::ios::binary).write(reinterpret_cast<const char*>(b.data()), b.size());
        }
        std::ofstream(base / side / "log.txt") << log;
    };
    std::vector<Recording> shots;
    for (uint32_t i = 0; i < 5; ++i) {
        shots.push_back(Made(20 + i));
        shots[i].start[Player] = i % 2;
        shots[i].start[Balls1] = 6 - (i + 1) / 2;
        shots[i].start[Balls2] = 6 - i / 2;
    }
    const std::string start = "10:00:00 loading level 1-1, characters 0 and 3, game 0000abcd\n", one = " shot 1: points 5:0, balls 5:6, board 01020304\n",
                      two = " shot 2: points 5:7, balls 5:5, board 01020305\n";
    write("a", shots, start + "10:00:01" + one + "10:00:09" + two);
    write("b", shots, start + "11:30:01" + one + "11:30:12" + two);        // another clock
    Report r = CompareFolders(base / "a", base / "b");
    CHECK(r.code == 0 && Has(r.text, "7 the same, 0 different, 0 on one side only") && Has(r.text, "game 0000abcd, shot 2: same, points 5:7"));

    std::vector<Recording> other = shots;
    for (auto& f : other[0].frames) f[Inputs] = 1;                          // only the shooter's own click
    other[3].frames[12][kColumns] ^= 1;                                     // the ball
    other.erase(other.begin() + 1);
    write("c", other, start + "10:00:01" + one + "10:00:09 shot 2: points 5:8, balls 5:5, board 01020306\n10:00:10 note: odd\n");
    r = CompareFolders(base / "a", base / "c");
    CHECK(r.code == 1 && Has(r.text, "4 the same, 2 different, 1 on one side only") && Has(r.text, "shot-0002.trace only in A"));
    CHECK(Has(r.text, "shot-0004.trace / shot-0003.trace: DIFFERENT") && Has(r.text, "Tick 12, ball 1, place, x") && Has(r.text, "Noted in B: note: odd"));
    CHECK(Has(r.text, "shot 2: DIFFERENT\n    A points 5:7") && Has(r.text, "shot-0001.trace / shot-0001.trace: same"));
    // Goes by the bucket: the same player and balls four times, and one of them was not recorded.
    std::vector<Recording> row;
    for (uint32_t i = 0; i < 4; ++i) {
        row.push_back(Made(30 + i));
        row[i].start[Player] = 1;
        row[i].start[Balls1] = row[i].start[Balls2] = 6;
        row[i].start[RandomHash] = 1000 + i;
    }
    other = row;
    other.erase(other.begin() + 1);
    write("e", row, "");
    write("f", other, "");
    r = CompareFolders(base / "e", base / "f");
    CHECK(r.code == 1 && Has(r.text, "3 the same, 0 different, 1 on one side only") && Has(r.text, "shot-0002.trace only in A"));
    write("d", {}, "");
    CHECK(CompareFolders(base / "d", base / "d").code == 2 && CompareFolders(base / "a", base / "d").code == 1);
    fs::remove_all(base);
}
} // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);   // never open a window
    if (argc > 1 && !GetEnvironmentVariableW(L"PVP_TEST_CHILD", nullptr, 0)) return RunWithReservedImage();
    TestFormat();
    TestCompare();
    TestFolders();
    if (argc > 1) {
        const std::vector<char> image = ReadAll(argv[1]);
        if (image.size() < kImageSize) { puts("The memory image could not be read."); return 2; }
        const std::vector<uint8_t> good(image.begin(), image.begin() + kImageSize);
        if (!VirtualAlloc(reinterpret_cast<void*>(kImageBase), kImageSize, MEM_COMMIT, PAGE_EXECUTE_READWRITE)) return 3;
        memcpy(reinterpret_cast<void*>(kImageBase), good.data(), kImageSize);
        Clean();
        TestInstall(good);
        // The snapshot's heap and imports belong to another process.
        Redirect(0x59C159, &GameNew);
        Redirect(0x59BB00, &GameDelete);
        *reinterpret_cast<void**>(0x5D20E0) = reinterpret_cast<void*>(&Inc);
        *reinterpret_cast<void**>(0x5D20DC) = reinterpret_cast<void*>(&Dec);
        Redirect(0x523C70, &Tuned);
        Redirect(0x523CD0, &TunedFloat);
        *reinterpret_cast<void**>(0x650A6C) = nullptr;
        *reinterpret_cast<uint8_t*>(0x650A60) = 1;          // no pictures
        Redirect(0x4704A0, &Touched);
        Redirect(0x40FED0, &BallLost);
        Redirect(kSaveBoard, &SaveStub);
        Redirect(kLoadBoard, &LoadStub);
        TestRandom();
        for (int i = 3; i < argc; ++i) TestLevel(ReadAll(argv[2]), ReadAll(argv[i]), argv[i] + std::string(argv[i]).find_last_of("/\\") + 1);
        if (argc > 3) TestEcho(ReadAll(argv[2]), ReadAll(argv[3]));
        if (argc < 4) puts("skipped: no level files given, so no real shots");
        Clean();
    } else {
        puts("skipped: no memory image given");
    }
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
