#include "options.h"
#include <windows.h>
#include <MinHook.h>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <utility>
#include <vector>

namespace pvp {
namespace options {
namespace {

// Peggle Deluxe 1.01. OptionsDialog, made at 40C210 and closed at 41C840.
constexpr uint32_t kMake = 0x4AFFD0;            // (in a level) returns the dialog
constexpr uint32_t kEnd = 0x499F40;
constexpr uint32_t kAdded = 0x4956E0;           // to the widget manager
constexpr uint32_t kRemoved = 0x4957B0;
constexpr uint32_t kToFront = 0x495880;
constexpr uint32_t kResize = 0x49A080;
constexpr uint32_t kDraw = 0x49A480;
constexpr uint32_t kChecked = 0x4A9700;         // of its CheckboxListener at +17C
constexpr uint32_t kMakeCheckbox = 0x41BE70;    // cdecl (id, listener, label, kind)
constexpr uint32_t kClose = 0x41C840;           // of the app: (save, slide out)
constexpr uint32_t kSliding = 0x497570;
constexpr uint32_t kSmallFont = 0x64FF4C;

// Everything of the window that is hooked, called or counted on, and its tables. FNV-1a, 64 bits.
struct Part { uint32_t from, size; uint64_t sum; };
const Part kParts[] = {
    {0x4AFFD0, 0x8A7, 0xE01C48977FDB36A0ull}, {0x499F40, 0x5C6, 0x19692A1B8A0126A5ull}, {0x4956C0, 0x280, 0xE6C0A3E3B32590EEull},
    {0x497570, 0x10, 0x66BD135495260426ull}, {0x4A9700, 0x260, 0xD33DC11C10385744ull}, {0x407EF0, 0x22F, 0x5D2CFFCB13DC6115ull},
    {0x41BE70, 0x79, 0xBABA257124C897BFull}, {0x40BC20, 0x1A2, 0x8AC0CB57732D2113ull}, {0x40C210, 0xC1, 0x16EAC05A92A2A9F6ull},
    {0x41C840, 0x119, 0x613039D4444DD105ull}, {0x405E70, 0xAA, 0x3E4FB09EC57A7FFFull}, {0x4CC9D0, 0x31, 0x919A427C5761006Bull},
    {0x4CCFD0, 0x30, 0xB702B90B9C7D8BE1ull}, {0x5FEAA0, 0xF4, 0x9C4799E207383969ull}};
uint64_t Sum(const void* p, size_t size) {
    uint64_t sum = 0xCBF29CE484222325ull;
    for (const uint8_t* b = static_cast<const uint8_t*>(p); size--; ++b) sum = (sum ^ *b) * 0x100000001B3ull;
    return sum;
}

constexpr int kFirstId = 0x5650;                // the game's own have 3 to 6
constexpr int kRows = (Count + 1) / 2;
constexpr int kHelpHeight = 18;
constexpr size_t kMouseOver = 0x59;            // 0x58 is the button held down on it

template <class T> T& At(void* p, size_t offset) { return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + offset); }
template <class R = void, class... A> R Call(uint32_t address, void* self, A... a) { return reinterpret_cast<R(__thiscall*)(void*, A...)>(address)(self, a...); }
template <class R = void, class... A> R Virtual(void* self, size_t slot, A... a) { return Call<R>(At<uint32_t>(At<void*>(self, 0), slot), self, a...); }

struct GameString {             // the game's std::string, only to be read by it
    uint32_t allocator = 0;
    union { char text[16]; const char* far_; };
    uint32_t size, room;
    explicit GameString(const char* s) : size(uint32_t(strlen(s))) {
        memset(text, 0, sizeof text);
        if (size < 16) { memcpy(text, s, size); room = 15; } else { far_ = s; room = size; }
    }
};

bool Ticked(void* box) { return At<uint8_t>(box, 0x90) != 0; }
void Tick(void* box, bool on) {
    if (Ticked(box) == on) return;
    At<uint8_t>(box, 0x90) = on;
    Virtual(box, 0x44);             // to be drawn again
}
void* FullscreenBox(void* dialog) { return At<void*>(dialog, 0x18C); }

struct Dialog { void* self; void* box[Count]; bool chose; int over; };     // chose: a click on Fullscreen or Borderless
struct State {
    std::vector<Dialog> dialogs;        // the last one may still slide away while the next one opens
    Switch now[Count];
    Requests asked = Unchanged();
    int askedFull = -1;
    bool full = false;
    bool installed = false;
} g;

Dialog* Find(void* self) {
    for (Dialog& d : g.dialogs) if (d.self == self) return &d;
    return nullptr;
}

void*(__fastcall* oMake)(void*, void*, uint32_t) = nullptr;
void* __fastcall hMake(void* self, void*, uint32_t inLevel) {
    oMake(self, nullptr, inLevel);
    Dialog d = {self, {}, false, -1};
    for (int i = 0; i < Count; ++i) {
        const GameString label(Label(static_cast<Which>(i)));
        d.box[i] = reinterpret_cast<void*(__cdecl*)(int, void*, const GameString*, int)>(kMakeCheckbox)(kFirstId + i, static_cast<uint8_t*>(self) + 0x17C, &label, 0);
        At<uint8_t>(d.box[i], 0x90) = g.now[i].on;
    }
    if (g.full) At<uint8_t>(At<void*>(self, 0x18C), 0x90) = 1;
    At<int>(self, 0x1B8) += kRows * At<int>(d.box[0], 0x3C) + kHelpHeight;      // the window's extra height
    g.dialogs.push_back(d);
    return self;
}

void(__fastcall* oEnd)(void*, void*) = nullptr;
void __fastcall hEnd(void* self, void*) {
    if (Dialog* d = Find(self)) {
        for (void* box : d->box) Virtual(box, 0, 1);        // its destructor, as the window does it with its own
        g.dialogs.erase(g.dialogs.begin() + (d - g.dialogs.data()));
    }
    oEnd(self, nullptr);
}

using OfManager = void(__fastcall*)(void*, void*, void*);
OfManager oAdded = nullptr, oRemoved = nullptr;
void __fastcall hAdded(void* self, void*, void* manager) {
    oAdded(self, nullptr, manager);
    if (Dialog* d = Find(self)) for (void* box : d->box) Virtual(manager, 0xC, box);
}
void __fastcall hRemoved(void* self, void*, void* manager) {
    oRemoved(self, nullptr, manager);
    if (Dialog* d = Find(self)) for (void* box : d->box) Virtual(manager, 0x10, box);
}
void(__fastcall* oToFront)(void*, void*) = nullptr;
void __fastcall hToFront(void* self, void*) {
    oToFront(self, nullptr);
    if (Dialog* d = Find(self)) for (void* box : d->box) Virtual(At<void*>(self, 0x10), 0x2C, box);
}

// The game's rows: full screen and 3D, under them the cursors and the color blind mode. Ours go on below.
void(__fastcall* oResize)(void*, void*, int, int, int, int) = nullptr;
void __fastcall hResize(void* self, void*, int x, int y, int w, int h) {
    oResize(self, nullptr, x, y, w, h);
    Dialog* d = Find(self);
    if (!d) return;
    for (int i = 0; i < Count; ++i) {
        void* over = At<void*>(self, i % 2 ? 0x194 : 0x18C);
        void* above = At<void*>(self, i % 2 ? 0x198 : 0x190);
        const int top = At<int>(above, 0x34), step = top - At<int>(over, 0x34);
        Virtual(d->box[i], 0xA0, At<int>(above, 0x30), top + step * (1 + i / 2), At<int>(above, 0x38), At<int>(above, 0x3C));
    }
}

// Both draw as before; a line of help under our rows is for the switch under the mouse.
void(__fastcall* oDraw)(void*, void*, void*) = nullptr;
void __fastcall hDraw(void* self, void*, void* graphics) {
    oDraw(self, nullptr, graphics);
    Dialog* d = Find(self);
    void* font = *reinterpret_cast<void**>(kSmallFont);
    if (!d || !font) return;
    for (int i = 0; i < Count; ++i) if (At<uint8_t>(d->box[i], kMouseOver)) {
        const std::string help = Help(static_cast<Which>(i), g.now[i]);
        const GameString text(help.c_str());
        const int wide = Virtual<int>(font, 0x1C, &text), last = At<int>(d->box[Count - 1], 0x34) + At<int>(d->box[Count - 1], 0x3C);
        const int color[4] = {255, 247, 99, 255};
        Call(0x4CC9D0, graphics, font);
        Call(0x4CC9E0, graphics, static_cast<const int*>(color));
        Call(0x4CCFD0, graphics, &text, (At<int>(self, 0x38) - wide) / 2, last - At<int>(self, 0x34) + 14);
    }
}

void(__fastcall* oChecked)(void*, void*, int, uint32_t) = nullptr;
void __fastcall hChecked(void* listener, void*, int id, uint32_t on) {
    Dialog* d = Find(static_cast<uint8_t*>(listener) - 0x17C);
    const int i = id - kFirstId;
    if (!d || i < 0 || i >= Count) {
        oChecked(listener, nullptr, id, on);
        if (!d || id != 3 || Call<bool>(kSliding, d->self)) return;
        d->chose = true;
        return;
    }
    const bool want = (on & 255) != 0;
    if (Call<bool>(kSliding, d->self) || (want && !g.now[i].why.empty())) { Tick(d->box[i], !want); return; }
    if (i != Borderless) g.asked[i] = want; else d->chose = true;
}

// The app closes the window, and changes to what Fullscreen says. For it, borderless is a window. Without a click
// nothing is asked for.
void(__fastcall* oClose)(void*, void*, uint32_t, uint32_t) = nullptr;
void __fastcall hClose(void* app, void*, uint32_t save, uint32_t slide) {
    std::vector<void*> hidden;
    for (Dialog& d : g.dialogs) {
        void* const full = FullscreenBox(d.self);
        if (std::exchange(d.chose, false) && save & 255) { g.asked[Borderless] = Ticked(d.box[Borderless]); g.askedFull = Ticked(full); }
        if (Ticked(full) && Ticked(d.box[Borderless])) { At<uint8_t>(full, 0x90) = 0; hidden.push_back(full); }
    }
    oClose(app, nullptr, save, slide);
    for (void* box : hidden) for (Dialog& d : g.dialogs) if (FullscreenBox(d.self) == box) At<uint8_t>(box, 0x90) = 1;     // it may still slide away
}

struct Hook { uint32_t target; void* detour; void** original; };
#define HOOK(address, name) {address, reinterpret_cast<void*>(&h##name), reinterpret_cast<void**>(&o##name)}
const Hook kHooks[] = {HOOK(kMake, Make), HOOK(kEnd, End), HOOK(kAdded, Added), HOOK(kRemoved, Removed), HOOK(kToFront, ToFront),
                       HOOK(kResize, Resize), HOOK(kDraw, Draw), HOOK(kChecked, Checked), HOOK(kClose, Close)};
#undef HOOK

} // namespace

bool Installed() { return g.installed; }

bool Install(std::string& error) {
    if (g.installed) return true;
    for (const Part& p : kParts) if (Sum(reinterpret_cast<const void*>(p.from), p.size) != p.sum) {
        char text[80];
        sprintf_s(text, "Peggle's Options window is not the one we know (%X).", p.from);
        error = text;
        return false;
    }
    const MH_STATUS init = MH_Initialize();
    MH_STATUS status = init == MH_ERROR_ALREADY_INITIALIZED ? MH_OK : init;
    for (size_t i = 0; status == MH_OK && i < std::size(kHooks); ++i) {
        status = MH_CreateHook(reinterpret_cast<void*>(kHooks[i].target), kHooks[i].detour, kHooks[i].original);
        if (status == MH_OK) status = MH_QueueEnableHook(reinterpret_cast<void*>(kHooks[i].target));
    }
    if (status == MH_OK) status = MH_ApplyQueued();
    g.installed = true;
    if (status == MH_OK) return true;
    Uninstall();
    error = std::string("Peggle's options could not be hooked: ") + MH_StatusToString(status);
    return false;
}

void Uninstall() {
    if (!g.installed) return;
    for (const Hook& h : kHooks) { MH_DisableHook(reinterpret_cast<void*>(h.target)); MH_RemoveHook(reinterpret_cast<void*>(h.target)); }
    g.installed = false;
}

void Set(const Switch (&now)[Count], bool full) {
    g.full = full;
    for (int i = 0; i < Count; ++i) g.now[i] = now[i];
    for (Dialog& d : g.dialogs) {
        int over = -1;
        for (int i = 0; i < Count; ++i) {
            if (At<uint8_t>(d.box[i], kMouseOver)) over = i;
            if (g.asked[i] < 0 && !(i == Borderless && d.chose)) Tick(d.box[i], now[i].on);
        }
        if (!d.chose && g.askedFull < 0) Tick(FullscreenBox(d.self), full);
        if (std::exchange(d.over, over) != over) Virtual(d.self, 0x44);
    }
}
int Take(Which which) { return std::exchange(g.asked[which], -1); }
int TakeFullscreen() { return std::exchange(g.askedFull, -1); }

} // namespace options
} // namespace pvp
