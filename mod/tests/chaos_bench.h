// The game's own Duel in memory, with nothing of the PC around it: its Board, its rules, its physics, its powers and
// its texts, all made by its own constructors, and the mod's real hooks on top. For test_chaos_lab.cpp.
//
// Only what belongs to Windows, the disk or the player is made up here: the application object, its list of levels, the
// characters' names, the profile, the fonts, sounds and music, and the memory manager. Each stub says why.
// Include after duel_game.cpp and game.cpp.
#pragma once
#include <intrin.h>
#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <random>
#include "chaos_pictures.h"

namespace bench {
namespace duel = pvp::duel;
namespace game = pvp::game;
using duel::At;
using duel::Call;
template <class T> T& Global(uint32_t a) { return *reinterpret_cast<T*>(a); }

constexpr uint32_t kImage = 0x400000, kSize = 0x2F1000;

// What makes one PC different from the other, as far as it may. Zero: the plain one.
struct Pc {
    uint32_t seed = 0;                  // where memory lies and what is in it when it is new
    bool otherDraws = false;            // looks take other random numbers than on the first PC
    int frame = 1;                      // up to so many steps in one frame
    uint16_t x87 = 0x27F;               // as Direct3D or a driver may leave them
    unsigned sse = 0x1F80;
    bool pictures = false;              // draws its board, see chaos_pictures.cpp
};
inline Pc g_pc;

// ------------------------------------------------------------- where it went wrong
inline const char* g_doing = "";        // for the report
inline volatile bool g_waiting = false;  // for the runner, not in a loop
[[noreturn]] inline void Die(const char* what, uint32_t at, const DWORD* stack) {
    printf("CRASH: %s at %08X while %s. Called from", what, at, g_doing);
    for (int i = 0, n = 0; i < 600 && n < 14; ++i)
        if (!IsBadReadPtr(stack + i, 4) && stack[i] > 0x401000 && stack[i] < 0x5D1000) { printf(" %lX", stack[i]); ++n; }
    puts("");
    TerminateProcess(GetCurrentProcess(), 9);
    for (;;) {}
}
inline LONG CALLBACK OnCrash(EXCEPTION_POINTERS* e) {
    const DWORD code = e->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION && code != EXCEPTION_INT_DIVIDE_BY_ZERO &&
        code != EXCEPTION_PRIV_INSTRUCTION && code != EXCEPTION_STACK_OVERFLOW) return EXCEPTION_CONTINUE_SEARCH;
    const CONTEXT& c = *e->ContextRecord;
    printf("eax %08lX ebx %08lX ecx %08lX edx %08lX esi %08lX edi %08lX, code %08lX, address %08lX\n", c.Eax, c.Ebx, c.Ecx, c.Edx, c.Esi, c.Edi,
           code, e->ExceptionRecord->NumberParameters > 1 ? DWORD(e->ExceptionRecord->ExceptionInformation[1]) : 0);
    Die("exception", c.Eip, reinterpret_cast<const DWORD*>(c.Esp));
}
inline void __cdecl OnTrap(const char* object, int slot, DWORD from) {
    char what[80];
    wsprintfA(what, "%s has no function +%X", object, slot);
    Die(what, from, &from);
}
inline void __cdecl OnGameError(DWORD) { Die("the game's own error", 0, reinterpret_cast<const DWORD*>(_AddressOfReturnAddress())); }

// ------------------------------------------------------------- little functions, made here
// A method of the game cleans up its own arguments, so a stub must know how many there are.
inline uint8_t* CodeAt(size_t n) {
    static uint8_t* const page = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x20000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    static size_t used = 0;
    uint8_t* at = page + used;
    used += (n + 7) & ~size_t(7);
    if (used > 0x20000) Die("no room for stubs", 0, nullptr);
    return at;
}
inline void* Return(int args, uint32_t value = 0) {
    uint8_t* p = CodeAt(8);
    p[0] = 0xB8; memcpy(p + 1, &value, 4);                  // mov eax, value
    p[5] = 0xC2; p[6] = uint8_t(4 * args); p[7] = 0;        // ret 4 * args
    return p;
}
inline void* Trap(const char* object, int slot) {
    uint8_t* p = CodeAt(24);
    p[0] = 0x68; memcpy(p + 1, &slot, 4);                   // push slot, object; call OnTrap
    p[5] = 0x68; memcpy(p + 6, &object, 4);
    p[10] = 0xE8;
    const int32_t to = int32_t(reinterpret_cast<intptr_t>(&OnTrap) - reinterpret_cast<intptr_t>(p + 15));
    memcpy(p + 11, &to, 4);
    return p;
}
inline void Patch(uint32_t from, const void* to) {
    auto* p = reinterpret_cast<uint8_t*>(from);
    p[0] = 0xE9;
    const int32_t by = int32_t(reinterpret_cast<intptr_t>(to) - intptr_t(from + 5));
    memcpy(p + 1, &by, 4);
}
template <class R, class... A> void Patch(uint32_t from, R(__cdecl* to)(A...)) { Patch(from, reinterpret_cast<const void*>(to)); }

// An object of which only the given functions exist. Any other one ends the test and says which was called.
struct Fake {
    void* vtable[0x200];
    std::vector<uint8_t> body;
    Fake(const char* name, size_t size) : body(size) {
        for (int i = 0; i < 0x200; ++i) vtable[i] = Trap(name, 4 * i);
        At<void*>(body.data(), 0) = vtable;
    }
    void* Self() { return body.data(); }
    void Set(int offset, void* f) { vtable[offset / 4] = f; }
};

// ------------------------------------------------------------- memory
// The game sorts some sets by address and leaves some fields unset. So each PC gets its memory from several heaps in an
// order of its own, and what is new holds dirt of its own.
inline HANDLE g_heaps[4];
inline uint32_t g_dice = 1;
inline size_t g_blocks = 0;
inline uint32_t Dice() { g_dice ^= g_dice << 13; g_dice ^= g_dice >> 17; return g_dice ^= g_dice << 5; }
inline void* __cdecl GameNew(size_t n) {
    const uint32_t r = Dice();
    const HANDLE heap = g_heaps[r & 3];
    const size_t pad = g_pc.seed ? r >> 8 & 0x70 : 0;
    auto* p = static_cast<uint8_t*>(HeapAlloc(heap, 0, n + pad + 16));
    if (!p) Die("no memory left", 0, reinterpret_cast<const DWORD*>(_AddressOfReturnAddress()));
    memset(p, uint8_t(r >> 16), n + pad + 16);
    At<HANDLE>(p, 0) = heap;
    ++g_blocks;
    return p + 16;
}
inline void __cdecl GameDelete(void* p) {
    if (!p) return;
    p = static_cast<uint8_t*>(p) - 16;
    --g_blocks;
    HeapFree(At<HANDLE>(p, 0), 0, p);
}
inline LONG WINAPI Inc(LONG volatile* p) { return InterlockedIncrement(p); }
inline LONG WINAPI Dec(LONG volatile* p) { return InterlockedDecrement(p); }
inline int __cdecl TuneInt(int, const char*, int v) { return v; }
inline float __cdecl TuneFloat(int, const char*, float v) { return v; }
inline double __cdecl TuneDouble(int, const char*, double v) { return v; }
inline const char* __cdecl TuneText(int, const char*, const char* v) { return v; }

// ------------------------------------------------------------- the game's std::string
inline void EmptyText(void* s) { At<uint32_t>(s, 0x18) = 15; At<uint32_t>(s, 0x14) = 0; At<char>(s, 4) = 0; }
inline void SetText(void* s, const std::string& t) { Call<void*>(0x40CEA0, s, t.c_str(), t.size()); }
inline std::string TextOf(const void* s) {
    auto* p = const_cast<void*>(s);
    return std::string(At<uint32_t>(p, 0x18) >= 16 ? At<const char*>(p, 4) : &At<char>(p, 4), At<uint32_t>(p, 0x14));
}
inline void* __cdecl Number(void* out, int n) {         // 517E50, "12,345": it asks Windows for the language
    std::string t = std::to_string(n);
    for (int i = int(t.size()) - 3; i > int(n < 0); i -= 3) t.insert(size_t(i), ",");
    EmptyText(out);
    SetText(out, t);
    return out;
}
inline void* __cdecl Format(void* out, const char* format, ...) {   // 509270: its sprintf needs what Windows gave the game at its start
    char text[2048];
    va_list list;
    va_start(list, format);
    vsnprintf(text, sizeof text, format, list);
    va_end(list);
    EmptyText(out);
    SetText(out, text);
    return out;
}

// 52DD40: a word of the game in the player's language, from a file. Without one it is the word it has itself.
inline void* __fastcall Translated(void*, void*, void* out, const void*, const void* own) {
    EmptyText(out);
    SetText(out, TextOf(own));
    return out;
}

// ------------------------------------------------------------- pictures and fonts
// The simulation needs only their sizes. With `pixels` they can also be drawn.
struct Picture { uint32_t id; int w, h, cols, rows; std::string name; void* object; };
inline std::map<uint32_t, Picture> g_pictures;
inline bool LoadSizes(const std::string& path) {        // see LoadArt in bigsurface_scene.h
    std::ifstream f(path, std::ios::binary);
    uint32_t head[6];
    while (f.read(reinterpret_cast<char*>(head), sizeof head)) {
        std::string name(head[5], 0);
        f.read(&name[0], head[5]);
        f.seekg(std::streamoff(head[1]) * head[2] * 4, std::ios::cur);
        void* p = GameNew(0x100);
        memset(p, 0, 0x100);
        Call(0x4E3B20, p);                              // the game's Image
        At<int>(p, 0x24) = int(head[1]); At<int>(p, 0x28) = int(head[2]);
        At<int>(p, 0x2C) = int(head[4]); At<int>(p, 0x30) = int(head[3]);
        g_pictures[head[0]] = {head[0], int(head[1]), int(head[2]), int(head[3]), int(head[4]), name, p};
        if (head[0] >= 0x64F000 && head[0] < 0x651000) Global<void*>(head[0]) = p;
    }
    return !g_pictures.empty();
}
// Every letter 8 wide: a text's width only moves the text.
inline int __fastcall FontWidth(void*, void*, void* s) { return 8 * int(At<uint32_t>(s, 0x14)); }
constexpr uint32_t kFonts[] = {0x650028, 0x64FF10, 0x650098, 0x64FFA4, 0x650280, 0x6501D0, 0x650230, 0x64FF7C, 0x64FFF8, 0x6504BC, 0x64FFB0,
                               0x650188, 0x64FFC4, 0x650480, 0x6503E4};      // the others are listed in look/fonts.txt

// ------------------------------------------------------------- levels
inline std::string g_levels;                            // the folder with the .dat files
inline std::map<std::string, std::vector<uint8_t>> g_files;
inline const std::vector<uint8_t>& LevelFile(std::string path) {
    path = path.substr(path.find_last_of("/\\") + 1);
    auto& bytes = g_files[path];
    if (bytes.empty()) {
        std::ifstream f(g_levels + "/" + path, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    }
    return bytes;
}
// 4227C0. The game reads the file through its resource archives; the objects then come from its own reader, as here.
inline bool __fastcall ReadLevel(void*, void*, void* path, void* objects, bool) {
    std::vector<uint8_t> bytes = LevelFile(TextOf(path));
    if (bytes.empty()) return false;
    static uint8_t archive[0x400];
    memset(archive, 0, sizeof archive);
    Call(0x4BB6F0, archive);
    void* reader = Call<void*>(0x4BB6A0, archive, static_cast<void*>(bytes.data()), static_cast<int>(bytes.size()), 0);
    At<int>(archive, 0x48) = Call<int>(0x4BC190, reader);
    Global<int>(0x650A5C) = Call<bool>(0x4BC1F0, reader);
    reinterpret_cast<void(__cdecl*)(void*, void*, int)>(0x422330)(archive, objects, 0);
    return true;
}

// Pictures by their name. The bucket's and a few others are not here, and the game then draws their outline.
inline void* __fastcall LevelPicture(void*, void*, void* path, bool* had, bool) {
    if (had) *had = false;
    const std::string all = TextOf(path), name = all.substr(all.find_last_of("/\\") + 1);
    if (g_pc.pictures) return chaos_pictures::LevelPicture(name);
    for (const auto& p : g_pictures)
        if (p.first >= 0x1000 && p.first < 0x2000 && p.second.name.substr(p.second.name.find_last_of('/') + 1) == name) return p.second.object;
    return nullptr;
}

// ------------------------------------------------------------- the application around the board
struct World {
    Fake app{"the application", 0xA00}, widgets{"the widget manager", 0x400}, music{"the music", 0x100}, characters{"the characters", 0x100};
    Fake font{"a font", 0x100}, sounds{"the sounds", 0x100}, sound{"a sound", 0x40};
    Fake display{"the display", 0xE00};
    std::vector<uint8_t> profile = std::vector<uint8_t>(0x400), dialogs = std::vector<uint8_t>(0x40);
    std::vector<uint8_t> list = std::vector<uint8_t>(0x100), stage = std::vector<uint8_t>(0x100), info = std::vector<uint8_t>(0x100);
    void* stages[11] = {};
    void* levels[5] = {};
    std::vector<uint8_t> people = std::vector<uint8_t>(10 * 0x7C);
};
inline World* g_world;
inline void* App() { return g_world->app.Self(); }
inline void* B() { return At<void*>(App(), 0x7B8); }
inline void* L() { return At<void*>(B(), 0x154); }

inline void __fastcall AddWidget(void* self, void*, void* w) { At<void*>(w, 0x10) = self; }
inline void __fastcall RemoveWidget(void*, void*, void*) {}
// The game ends a screen once it has slid away, when the next one is there. So does this, with all that the board owns.
inline std::vector<void*> g_closed;
inline void __fastcall CloseScreen(void*, void*, void* w) { if (w && w != g_world->list.data()) g_closed.push_back(w); }
inline void __fastcall Frame(void* app, void*) {
    for (void* w : std::exchange(g_closed, {})) (*static_cast<void(__thiscall***)(void*, int)>(w))[0](w, 1);
    if (At<void*>(app, 0x7B8)) Call(duel::kUpdateBoard, At<void*>(app, 0x7B8));
}

inline bool LoadImage(const char* path) {
    std::ifstream file(path, std::ios::binary);
    std::vector<char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (bytes.size() < kSize) { puts("The memory image could not be read."); return false; }
    if (!VirtualAlloc(reinterpret_cast<void*>(kImage), kSize, MEM_COMMIT, PAGE_EXECUTE_READWRITE)) return false;
    memcpy(reinterpret_cast<void*>(kImage), bytes.data(), kSize);
    AddVectoredExceptionHandler(1, OnCrash);
    return true;
}

// The powers of the ten characters, in Peggle's order (its characters.cfg is not here).
constexpr int kPowers[10] = {1, 3, 4, 5, 2, 6, 9, 13, 12, 7};

// C's rand(), which only the shaking of the board uses. The game's own needs data of a thread that is not here.
inline int __cdecl CRandom() {
    static uint32_t seed = g_pc.otherDraws ? 77 : 1;
    seed = seed * 214013u + 2531011u;
    return static_cast<int>(seed >> 16 & 0x7FFF);
}
inline void Stub() {
    // The snapshot's heap and imports belong to a process that is gone.
    Patch(0x59C159, &GameNew);
    Patch(0x59BB00, &GameDelete);
    Global<void*>(0x5D20E0) = reinterpret_cast<void*>(&Inc);
    Global<void*>(0x5D20DC) = reinterpret_cast<void*>(&Dec);
    Patch(0x59D14D, &CRandom);
    Patch(0x59D8FE, Return(0));                         // atexit
    Global<void*>(0x650A6C) = nullptr;
    Global<uint8_t>(0x650A60) = 0;                      // the level's objects have pictures
    void* const line = GameNew(0x10);                   // the list of a ball's way into the bucket and back, for Spooky Ball
    At<void*>(line, 0) = At<void*>(line, 4) = line;
    Global<void*>(0x6509AC) = line;
    Global<int>(0x6509B0) = 0;
    if (!g_pc.pictures) Patch(0x481DB0, Return(1));     // paints the bent bricks, once for each color
    Patch(0x59CD0B, &OnGameError);                      // a list used wrongly, and a C++ exception
    Patch(0x59CD1B, &OnGameError);
    // Numbers that its makers could change while it ran.
    Patch(0x523C70, &TuneInt);
    Patch(0x523CD0, &TuneFloat);
    Patch(0x523CA0, &TuneDouble);
    Patch(0x523D00, &TuneText);
    Patch(0x517E50, &Number);
    Patch(0x509270, reinterpret_cast<const void*>(&Format));
    // The application's list of pictures, which the display goes through when it is made anew.
    for (uint32_t f : {0x532D90u, 0x5322A0u, 0x5487C0u}) Patch(f, Return(1));
    Patch(0x529030, Return(1));                         // looks at the clock: no frames to catch up with
    // Music: starts a tune, moves it on with each peg, its volumes.
    Patch(0x40BDD0, Return(2));
    Patch(0x4059C0, Return(1));
    Patch(0x4058B0, Return(0));
    Patch(0x40D2C0, Return(1));
    // The way screens slide in and out.
    Patch(0x423480, Return(3));
    Patch(0x4234C0, Return(1));
    Patch(0x4234F0, reinterpret_cast<const void*>(&CloseScreen));
    if (g_pc.pictures) {                                // the frame around the board shows the player's best score
        Patch(0x442FF0, Return(1));
        Patch(0x432920, Return(1));                     // and a face
        Patch(0x439350, Return(2));                     // the character's portrait: no picture of it here
    } else Patch(0x4439B0, Return(0));
    // The disk.
    Patch(0x4101A0, Return(0));                         // writes the level's little picture
    Patch(0x472430, Return(2));                         // the level's best score, for the panel
    Patch(0x52DD40, reinterpret_cast<const void*>(&Translated));
    Patch(0x4227C0, reinterpret_cast<const void*>(&ReadLevel));
    Patch(0x457760, reinterpret_cast<const void*>(&LevelPicture));     // the level's picture, and letting go of the last ones
    Patch(0x457610, Return(0));
}

inline bool Start(const std::string& local, const Pc& pc, const std::string& sharp = "") {
    g_pc = pc;
    g_dice = pc.seed * 2654435761u + 77;
    for (HANDLE& h : g_heaps) h = HeapCreate(0, 0x100000, 0);
    // Several heaps of which any can lie first.
    for (int i = 3; i > 0; --i) std::swap(g_heaps[i], g_heaps[Dice() % (i + 1)]);
    g_levels = local + "/re/risks_levels";
    std::string error;
    if (!game::Install(game::Events(), error)) { puts(error.c_str()); return false; }
    Stub();
    if (!LoadSizes(local + "/look/art.bin")) { puts("Missing local art."); return false; }
    g_world = new World;
    World& w = *g_world;
    const uint32_t copy = reinterpret_cast<uint32_t>(w.font.Self());
    const struct { int args; uint32_t value; } letters[] = {{1, 0}, {0, 15}, {0, 0}, {0, 4}, {0, 19}, {0, 0}, {0, 20}, {}, {1, 8}, {2, 8}, {6, 0}, {0, copy}};
    for (int i = 0; i < 12; ++i) w.font.Set(4 * i, Return(letters[i].args, letters[i].value));     // its end, heights, one letter, draw, copy
    w.font.Set(0x1C, reinterpret_cast<void*>(&FontWidth));
    for (uint32_t f : kFonts) Global<void*>(f) = w.font.Self();
    std::ifstream fonts(local + "/look/fonts.txt");
    for (std::string line; std::getline(fonts, line);)
        if (line[0] == 'F') Global<void*>(std::strtoul(line.c_str() + 1, nullptr, 16)) = w.font.Self();
    void* app = App();
    Global<void*>(game::kAppPtr) = Global<void*>(0x6873AC) = app;
    At<void*>(app, 0x320) = w.widgets.Self();
    At<void*>(app, 0x328) = w.dialogs.data();
    At<void*>(app, 0x374) = w.music.Self();
    At<void*>(app, 0x7CC) = w.list.data();              // "the main menu is there", until the board is
    At<void*>(app, 0x844) = w.characters.Self();
    At<void*>(app, 0x858) = w.list.data();
    At<void*>(app, 0x878) = w.profile.data();
    At<int>(app, 0xC0) = 800; At<int>(app, 0xC4) = 600;
    At<uint8_t>(app, 0x4D2) = 1;                        // in front
    At<void*>(app, 0x36C) = w.display.Self();
    At<uint8_t>(w.display.Self(), 0x38) = !pc.otherDraws;      // with a graphics card there are more effects
    At<void*>(app, 0x4B4) = w.sounds.Self();
    w.sounds.Set(0x20, Return(1, reinterpret_cast<uint32_t>(w.sound.Self())));      // a sound by its number
    const int sound[] = {2, 2, 1, 2, 0, 0};             // volume, pitch, side, play, stop, still on? Never
    for (int i = 0; i < 6; ++i) w.sound.Set(0x10 + 4 * i, Return(sound[i]));
    w.sound.Set(0x04, Return(0));                       // over
    w.app.Set(0x134, Return(1));                        // closes a dialog
    w.app.Set(0x30, Return(0));                         // the mouse pointer changes
    w.widgets.Set(0x0C, reinterpret_cast<void*>(&AddWidget));
    w.widgets.Set(0x10, reinterpret_cast<void*>(&RemoveWidget));
    w.widgets.Set(0x20, Return(1));
    const struct { int offset, args; } music[] = {{0x08, 3}, {0x0C, 1}, {0x18, 0}, {0x24, 0}, {0x28, 0}, {0x30, 4}, {0x38, 3}, {0x44, 2}};
    for (const auto& m : music) w.music.Set(m.offset, Return(m.args));
    w.characters.Set(0x04, Return(0));                  // the portrait moves
    for (void*& s : w.stages) s = w.stage.data();
    for (void*& l : w.levels) l = w.info.data();
    At<void*>(w.list.data(), 0x10) = w.stages; At<void*>(w.list.data(), 0x14) = w.stages + 11;
    At<void*>(w.stage.data(), 0x5C) = w.levels; At<void*>(w.stage.data(), 0x60) = w.levels + 5;
    for (int i = 0; i < 10; ++i) {
        uint8_t* p = &w.people[i * 0x7C];
        for (int t : {0x10, 0x2C}) EmptyText(p + t);
        At<int>(p, 0x6C) = kPowers[i];
    }
    At<void*>(w.characters.Self(), 0x14) = w.people.data(); At<void*>(w.characters.Self(), 0x18) = w.people.data() + w.people.size();
    for (int t : {4, 0x98, 0xB4}) EmptyText(&w.profile[t]);
    EmptyText(&w.info[0x14]);
    game::oUpdateFrames = Frame;
    if (!pc.pictures) return true;
    if (!chaos_pictures::Start(app, local, sharp)) return false;
    At<void*>(w.characters.Self(), 0x0C) = Global<void*>(0x650148);     // the cannon
    return true;
}
} // namespace bench
