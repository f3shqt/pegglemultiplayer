#define NOMINMAX
#include "loading.h"

#include <windows.h>
#include <cstdarg>
#include <cstdint>
#include <cstdio>

namespace pvp {
namespace loading {
namespace {

constexpr uint32_t kAppPtr = 0x687394;
constexpr uint32_t kUpdate = 0x4B4270, kUpdateEnd = 0x4B46E5;   // LoadingScreen::Update
constexpr uint32_t kUpdateHash = 0xC67FF023;
constexpr uint32_t kUpdateSlot = 0x606EDC;                      // its place in the class's table

// What the bar's speed is made of. With other values the numbers below would be wrong.
struct Constant { uint32_t address, value; };
const Constant kConstants[] = {
    {0x5DFEE8, 0x3A83126F},     // 0.001 per tick
    {0x60D0E4, 0x3ABB6ED6},     // 0.00143 per tick, with a partner's logo
};

// Ticks, 100 per second.
constexpr int kLogos = 250, kLogosWithPartner = 550;    // until here the bar stays empty
constexpr int kFadeIn = 50;                             // the last of them, out of the black
constexpr int kBarMayBeFull = 1300;                     // from 1250 on nothing holds it back
constexpr float kBarStep = 0.04f, kBarAlmostFull = 0.95f;

template <class T> T& At(void* p, uint32_t offset) { return *reinterpret_cast<T*>(static_cast<char*>(p) + offset); }

using UpdateFn = void(__fastcall*)(void* screen, void*);

bool g_fast = false;
Line g_log = nullptr;
bool g_seen = false, g_files = false, g_loaded = false, g_ready = false;

int SinceStart() {
    FILETIME made, unused, now;
    if (!GetProcessTimes(GetCurrentProcess(), &made, &unused, &unused, &unused)) return 0;
    GetSystemTimeAsFileTime(&now);
    const auto ticks = [](const FILETIME& t) { return (static_cast<int64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    return static_cast<int>((ticks(now) - ticks(made)) / 10000);
}

void Say(const char* format, ...) {
    char text[160];
    const int n = _snprintf_s(text, _TRUNCATE, "loading: %6d ms after Peggle's start, ", SinceStart());
    va_list args;
    va_start(args, format);
    _vsnprintf_s(text + n, sizeof text - n, _TRUNCATE, format, args);
    va_end(args);
    g_log(text);
}

void Step(void* screen) {
    void* app = At<void*>(screen, 0x8C);
    int& tick = At<int>(screen, 0x28);
    const bool ready = At<int>(screen, 0xA0) != 0;      // the bar is full, the button is there
    const auto reached = [](bool now, bool& before) { return now && !before && (before = true); };
    if (reached(true, g_seen))
        Say("mod in, screen at tick %d, %d of %d files", tick, At<int>(app, 0x50C), At<int>(app, 0x508));
    if (reached(At<uint8_t>(app, 0x4FA) != 0, g_files)) Say("all %d files loaded, tick %d", At<int>(app, 0x50C), tick);
    if (reached(At<uint8_t>(app, 0x4FB) != 0, g_loaded)) Say("loading finished, tick %d", tick);
    if (reached(ready, g_ready)) Say("ready for the click, tick %d, %s", tick, g_fast ? "fast" : "Peggle's own speed");

    if (!g_fast || ready || !g_loaded) return;
    if (At<uint8_t>(screen, 0xC4)) return;              // the screen runs as a test of the game's makers
    if (tick < 3 || At<uint8_t>(app, 0x779)) return;    // it starts the music in its first ticks
    const int logos = At<uint8_t>(screen, 0xE8) ? kLogosWithPartner : kLogos;
    if (tick < logos - kFadeIn) {
        tick = logos - kFadeIn;
    } else if (tick > logos) {
        if (tick < kBarMayBeFull) tick = kBarMayBeFull;
        float& bar = At<float>(screen, 0x94);
        if (bar < kBarAlmostFull) bar += kBarStep;      // the last bit is the game's: it also shows the button
    }
}

// Before the game's part, because that one may close the screen.
void __fastcall Update(void* screen, void*) {
    Step(screen);
    reinterpret_cast<UpdateFn>(kUpdate)(screen, nullptr);
}

bool Readable(uint32_t address, size_t size) {
    MEMORY_BASIC_INFORMATION m;
    if (!VirtualQuery(reinterpret_cast<void*>(address), &m, sizeof m)) return false;
    return m.State == MEM_COMMIT && !(m.Protect & (PAGE_NOACCESS | PAGE_GUARD)) &&
           reinterpret_cast<uintptr_t>(m.BaseAddress) + m.RegionSize >= address + size;
}

bool Known() {
    if (!Readable(kUpdate, kUpdateEnd - kUpdate) || !Readable(kUpdateSlot, 4) || !Readable(kAppPtr, 4)) return false;
    uint32_t hash = 0x811C9DC5;
    for (uint32_t a = kUpdate; a < kUpdateEnd; ++a) hash = (hash ^ *reinterpret_cast<const uint8_t*>(a)) * 0x1000193;
    if (hash != kUpdateHash) return false;
    for (const Constant& c : kConstants)
        if (!Readable(c.address, 4) || *reinterpret_cast<const uint32_t*>(c.address) != c.value) return false;
    return true;
}

// One aligned write, so the game sees either the old or the new function.
bool Point(uint32_t from, uint32_t to) {
    const auto slot = reinterpret_cast<volatile LONG*>(kUpdateSlot);
    DWORD old;
    if (!VirtualProtect(const_cast<LONG*>(slot), 4, PAGE_READWRITE, &old)) return false;
    const bool done = InterlockedCompareExchange(slot, static_cast<LONG>(to), static_cast<LONG>(from)) == static_cast<LONG>(from);
    VirtualProtect(const_cast<LONG*>(slot), 4, old, &old);
    return done;
}

uint32_t Ours() { return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&Update)); }

} // namespace

bool Install(bool fast, Line log, std::string& error) {
    if (!Known()) { error = "the loading screen is not the one of Peggle Deluxe 1.01"; return false; }
    g_fast = fast;
    g_log = log;
    g_seen = g_files = g_loaded = g_ready = false;
    if (!Point(kUpdate, Ours())) { error = "another mod has changed the loading screen"; return false; }
    return true;
}

void Uninstall() { if (Known()) Point(Ours(), kUpdate); }

} // namespace loading
} // namespace pvp
