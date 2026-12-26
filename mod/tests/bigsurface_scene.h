// The game's own drawing code (its memory image, see test_game.cpp) on a real Direct3D 7 device
// that no window belongs to: the drawing surface and the "screen" are both surfaces off the screen.
// For test_bigsurface.cpp. Nothing appears on the display and the display's mode is not changed.
#pragma once
#define NOMINMAX
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>
#include <fstream>
#include <map>
#define main TraceMain
#include "test_duel_trace.cpp"
#undef main
#include "../src/bigpictures.cpp"
#include "../src/widescreen.cpp"
#include "../src/bigsurface.cpp"

namespace scene {
#define FN(f) reinterpret_cast<void*>(&f)

struct Art { uint32_t id; int w, h, cols, rows; std::string name; void* picture; };
std::map<uint32_t, Art> art;            // by the address of the game's global, or a small number of our own

// As the game has a picture after loading it.
void* MakePicture(int w, int h, int cols, int rows, const uint32_t* bits, const std::string& name = "") {
    void* p = calloc(1, 0x100);
    Call(0x4E3B20, p);
    uint32_t* b = static_cast<uint32_t*>(calloc(size_t(w) * h + 4, 4));
    if (bits) memcpy(b, bits, size_t(w) * h * 4);
    else for (int i = 0; i < w * h; ++i) b[i] = 0xFF000000 | (i * 2654435761u >> 8);
    b[w * h] = 0x4BEEFADE;
    At<int>(p, 0x24) = w; At<int>(p, 0x28) = h;
    At<int>(p, 0x2C) = rows; At<int>(p, 0x30) = cols;
    At<void*>(p, 0x38) = b;
    At<uint8_t>(p, 0x51) = At<uint8_t>(p, 0x52) = 1;
    At<int>(p, 0x3C) = 1;
    if (!name.empty()) {                // +8: the name, a std::string of the game
        const auto text = static_cast<char*>(calloc(name.size() + 1, 1));
        memcpy(text, name.data(), name.size());
        if (name.size() < 16) memcpy(static_cast<char*>(p) + 0xC, text, name.size() + 1); else At<char*>(p, 0xC) = text;
        At<uint32_t>(p, 0x1C) = uint32_t(name.size());
        At<uint32_t>(p, 0x20) = name.size() < 16 ? 15 : uint32_t(name.size());
    }
    return p;
}
void Put(uint32_t id, int w, int h, int cols, int rows, const uint32_t* bits, const std::string& name = "") {
    void* p = MakePicture(w, h, cols, rows, bits, name);
    art[id] = {id, w, h, cols, rows, name, p};
    if (id >= 0x64F000 && id < 0x651000) *reinterpret_cast<void**>(id) = p;
}
// Records of six numbers (id, width, height, columns, rows, length of the name), the name, the texels.
bool LoadArt(const char* path) {
    std::ifstream f(path, std::ios::binary);
    uint32_t head[6];
    while (f.read(reinterpret_cast<char*>(head), sizeof head)) {
        std::string name(head[5], 0);
        f.read(&name[0], head[5]);
        std::vector<uint32_t> bits(size_t(head[1]) * head[2]);
        if (!f.read(reinterpret_cast<char*>(bits.data()), bits.size() * 4)) return false;
        // Local fonts.bin omitted the paths. Give the small score sheet
        // its recorded resource name so Sharp can test this replacement.
        if (name.empty() && head[0] == 0x30D && head[1] == 476 && head[2] == 16) name = "fonts/overload11";
        Put(head[0], head[1], head[2], head[3], head[4], bits.data(), name);
    }
    return !art.empty();
}
constexpr uint32_t kBackground = 0x100;
// Round, with soft edges and black under what cannot be seen, as the game's own pictures are.
void Discs(uint32_t id, int size, int rows, uint32_t color) {
    std::vector<uint32_t> bits(size_t(size) * size * rows);
    for (int r = 0; r < rows; ++r) for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) {
        const double d = size / 2.0 - 1 - std::hypot(x + 0.5 - size / 2.0, y + 0.5 - size / 2.0);
        const uint32_t a = d <= 0 ? 0 : d >= 1 ? 255 : uint32_t(d * 255);
        if (a) bits[(size_t(r) * size + y) * size + x] = a << 24 | ((color + 0x1F0B07 * r) & 0xFFFFFF);
    }
    Put(id, size, size * rows, 1, rows, bits.data());
}
void MadeUpArt() {
    for (uint32_t a : {0x650564u, 0x650550u}) Discs(a, 22, 8, 0xE07020);
    for (uint32_t a : {0x65023Cu, 0x65036Cu}) Discs(a, 14, 1, 0xF0F0F0);
    for (uint32_t a : {0x650088u, 0x65043Cu, 0x6503ACu, 0x650410u, 0x650164u, 0x65026Cu}) Discs(a, 40, 1, 0x80C0FF);
    for (uint32_t a : {0x65034Cu, 0x650044u, 0x6500CCu, 0x64FF54u, 0x650474u}) Put(a, 60, 30, 1, 1, nullptr);
    std::vector<uint32_t> brick(32 * 160);
    for (int i = 0; i < 32 * 160; ++i) brick[i] = 0xFF000000 | (0x4060C0 + 0x100A05 * (i / 640) + (i % 32) * 0x20202);
    Put(0x6504EC, 32, 160, 1, 8, brick.data());
    Put(0x6502A0, 32, 20, 1, 1, brick.data());
    std::vector<uint32_t> ground(646 * 543);
    for (int y = 0; y < 543; ++y) for (int x = 0; x < 646; ++x)
        ground[size_t(y) * 646 + x] = 0xFF000000 | uint32_t(90 + 60 * std::sin(x * 0.05)) << 16 | uint32_t(100 + 50 * std::sin(y * 0.07)) << 8 | uint32_t(80 + x / 8);
    Put(0x650058, 646, 543, 1, 1, ground.data());
    Put(kBackground, 646, 543, 1, 1, ground.data());
}

void Part(void* to, void* picture, int x, int y, const int* from) { Call(0x4D7810, to, picture, x, y, from); }
void Cell(void* to, uint32_t id, int cell, int x, int y) {
    const auto a = art.find(id);
    if (a == art.end()) return;
    const int w = a->second.w / a->second.cols, h = a->second.h / a->second.rows;
    const int from[4] = {cell % a->second.cols * w, cell / a->second.cols * h, w, h};
    Part(to, a->second.picture, x, y, from);
}

// In place of the parts of the board that need more of the game than there is here.
bool frame = false;
void __fastcall No1(void*, void*, void*) {}
void __fastcall No2(void*, void*, void*, void*) {}
void __fastcall No3(void*, void*, void*, void*, void*) {}
void __fastcall DrawFrame(void*, void*, void* to) {
    if (!frame) return;
    const struct { uint32_t global; int x, y; } part[] = {
        {0x650198, 0, 0}, {0x64FF24, 130, 42}, {0x6504F8, 292, 0}, {0x6502C8, 477, 0}, {0x650408, 511, 42}, {0x650130, 673, 0},
        {0x650488, 0, 147}, {0x64FF3C, 66, 147}, {0x650388, 722, 147}, {0x6501C8, 795, 147}, {0x6500D0, 0, 499}, {0x6503F8, 99, 591}, {0x65047C, 707, 499},
        {0x65027C, 0, 62}, {0x650064, 714, 62}, {0x65033C, 312, 0}};
    for (const auto& p : part) Cell(to, p.global, 0, p.x, p.y);
}
void __fastcall DrawGun(void*, void*, void* to, int) { Cell(to, 0x650438, 0, 294, 27); }
void __fastcall DrawBackground(void*, void*, void* to) { Cell(to, kBackground, 0, 2, 8); }
void __fastcall SetInsertStub(void*, void*, void**, void*) {}
void __fastcall NoteImage(void*, void*, void*) {}

struct Stub { uint32_t address; void* to; uint8_t saved[5]; };
Stub stubs[] = {{0x448820, FN(No1)}, {0x4573B0, FN(No2)}, {0x438E30, FN(No3)}, {0x439350, FN(No2)}, {0x447F60, FN(DrawFrame)}, {0x4417B0, FN(No1)},
                {0x441230, FN(No3)}, {0x440F40, FN(No1)}, {0x448A30, FN(No1)}, {0x441730, FN(No2)}, {0x47C940, FN(DrawGun)}};
// Those that widescreen.cpp has hooked stay: a test puts its own routine behind the hook instead.
bool Hooked(uint32_t address) {
    if (!pvp::widescreen::g.installed) return false;
    for (const auto& h : pvp::widescreen::kHooks) if (h.target == address) return true;
    return false;
}
struct Stubs {
    Stubs() { for (Stub& s : stubs) if (!Hooked(s.address)) { memcpy(s.saved, reinterpret_cast<void*>(s.address), 5); Redirect(s.address, static_cast<uint8_t*>(s.to)); } }
    ~Stubs() { for (Stub& s : stubs) if (!Hooked(s.address)) memcpy(reinterpret_cast<void*>(s.address), s.saved, 5); }
};

template <class T> void Drop(T*& p) { if (p) p->Release(); p = nullptr; }

// The game's display and 3D part, filled in by hand up to where the game's own code takes over.
struct Rig {
    std::vector<uint8_t> dd = std::vector<uint8_t>(0xE00), d3d = std::vector<uint8_t>(0x100), app = std::vector<uint8_t>(0x1000);
    std::vector<uint8_t> pause = std::vector<uint8_t>(0x100), window = std::vector<uint8_t>(0x200), other = std::vector<uint8_t>(0x400);
    std::vector<uint8_t> backgroundObject = std::vector<uint8_t>(0x400);
    void* backgroundVtable[0x100 / 4] = {};
    void* transforms[4] = {transforms, transforms};
    void* image = nullptr;                      // the picture that stands for the drawing surface
    IDirectDraw7* draw = nullptr;
    IDirectDrawSurface7 *own = nullptr, *screen = nullptr;
    IUnknown *ownFlat = nullptr, *screenFlat = nullptr;

    IDirectDrawSurface7* Plain(int w, int h) {
        DDSURFACEDESC2 d = {};
        d.dwSize = sizeof d;
        d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
        d.dwWidth = w; d.dwHeight = h;
        d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY;
        IDirectDrawSurface7* s = nullptr;
        return SUCCEEDED(draw->CreateSurface(&d, &s, nullptr)) ? s : nullptr;
    }
    // A display of that size, with the game's picture in 4:3 in the middle.
    bool SetScreen(int w, int h) {
        Drop(screenFlat);
        Drop(screen);
        screen = Plain(w, h);
        if (!screen || FAILED(screen->QueryInterface(pvp::bigsurface::kFlatSurface, reinterpret_cast<void**>(&screenFlat)))) return false;
        At<void*>(dd.data(), 0x60) = screenFlat;
        At<int>(dd.data(), 0xA0) = w; At<int>(dd.data(), 0xA4) = h;
        const int pw = std::min(w, h * 4 / 3), ph = std::min(h, w * 3 / 4), shown[4] = {(w - pw) / 2, (h - ph) / 2, pw, ph};
        memcpy(&dd[0xB0], shown, sizeof shown);
        return true;
    }
    // False: this PC cannot do it without a window; the test is skipped.
    bool Start() {
        const HMODULE lib = LoadLibraryA("ddraw.dll");
        const auto make = lib ? reinterpret_cast<HRESULT(WINAPI*)(GUID*, void**, REFIID, IUnknown*)>(GetProcAddress(lib, "DirectDrawCreateEx")) : nullptr;
        const GUID draw7 = {0x15E65EC0, 0x3B9C, 0x11D2, {0xB9, 0x2F, 0x00, 0x60, 0x97, 0x97, 0xEA, 0x5B}};
        if (!make || FAILED(make(nullptr, reinterpret_cast<void**>(&draw), draw7, nullptr)) || FAILED(draw->SetCooperativeLevel(nullptr, DDSCL_NORMAL))) return false;
        if (!SetScreen(1920, 1080)) return false;
        InitializeCriticalSection(&At<CRITICAL_SECTION>(dd.data(), 0x3C));
        At<void*>(app.data(), 0x36C) = dd.data();
        At<void*>(dd.data(), 0x2C) = app.data();
        At<void*>(dd.data(), 0x30) = d3d.data();
        At<uint8_t>(dd.data(), 0x38) = 1;
        At<void*>(dd.data(), 0x5C) = draw;
        At<int>(dd.data(), 0x7C) = 800; At<int>(dd.data(), 0x80) = 600;
        At<uint8_t>(dd.data(), 0x9C) = 1;               // bars beside the picture
        At<uint8_t>(dd.data(), 0xCDC) = 1;
        At<uint8_t>(app.data(), 0x368) = 1;             // straight to the screen: there is nothing to flip
        At<float>(d3d.data(), 0x34) = At<float>(d3d.data(), 0x38) = 1;
        At<void*>(d3d.data(), 0x50) = transforms;
        *reinterpret_cast<void**>(0x6873AC) = app.data();
        Redirect(0x4E4820, &SetInsertStub);
        Redirect(0x532D90, &NoteImage);
        Redirect(0x5487C0, &NoteImage);
        image = calloc(1, 0x200);
        Call(0x4E3B20, image);
        At<uint32_t>(image, 0) = 0x60E6F4;
        At<int>(image, 0x24) = 800; At<int>(image, 0x28) = 600;
        At<void*>(image, 0x6C) = dd.data();
        for (void*& f : backgroundVtable) f = FN(Nothing);
        backgroundVtable[0x60 / 4] = FN(No1); backgroundVtable[0x64 / 4] = FN(DrawBackground); backgroundVtable[0x68 / 4] = FN(No1);
        At<void*>(backgroundObject.data(), 0) = backgroundVtable;
        At<uint8_t>(backgroundObject.data(), 0x25) = At<uint8_t>(backgroundObject.data(), 0x27) = 1;
        return true;
    }
    // As 4EAFD0 does it when the display is made, and made anew.
    bool MakeDisplay() {
        EndDisplay();
        own = Plain(800, 600);
        if (!own || FAILED(own->QueryInterface(pvp::bigsurface::kFlatSurface, reinterpret_cast<void**>(&ownFlat)))) return false;
        At<void*>(dd.data(), 0x68) = ownFlat;
        At<void*>(image, 0x70) = ownFlat;
        *reinterpret_cast<void**>(0x687394) = app.data();
        return Call<bool>(0x4DF720, d3d.data(), dd.data());
    }
    void EndDisplay() {
        for (auto& a : art) if (void* data = At<void*>(a.second.picture, 0x40)) { Call(0x4DFA30, data); At<int>(data, 0x3C) = 0; }
        for (void* row : Rows()) if (row) if (void* data = At<void*>(row, 0x40)) { Call(0x4DFA30, data); At<int>(data, 0x3C) = 0; }
        Drop(At<IDirect3DDevice7*>(d3d.data(), 0x20));
        Drop(At<IDirect3D7*>(d3d.data(), 0x1C));
        Drop(At<IDirectDrawSurface7*>(d3d.data(), 0x14));
        Drop(ownFlat);
        Drop(own);
    }
    IDirect3DDevice7* Device() { return At<IDirect3DDevice7*>(d3d.data(), 0x20); }
    static std::vector<void*>& Rows() { static std::vector<void*> rows(9); return rows; }
    void Prepare(World& w) {
        At<void*>(w.app.data(), 0x36C) = dd.data();
        At<void*>(w.app.data(), 0x320) = window.data();
        At<uint32_t>(w.B(), 0) = 0x5D76F4;              // Board
        At<void*>(w.B(), 0x150) = pause.data();
        At<int>(w.B(), 0x1A8) = 75; At<int>(w.B(), 0x1AC) = 40; At<int>(w.B(), 0x1B0) = 650; At<int>(w.B(), 0x1B4) = 560;
        At<void*>(w.B(), 0x144) = other.data(); At<void*>(w.B(), 0x148) = other.data() + 0x100;
        At<void*>(w.B(), 0xB0) = w.app.data();
        for (size_t f : {0x14C, 0x158, 0x15C, 0x160, 0x164}) if (!At<void*>(w.B(), f)) At<void*>(w.B(), f) = other.data() + 0x200;
        for (int i = 0; i < 9; ++i) At<void*>(w.app.data(), 0x7DC + 4 * i) = Row(i);
    }
    // As 4081D0: each color of the bricks is a picture of its own, the ninth is for their shadow.
    static void* Row(int i) {
        void* all = art[0x6504EC].picture;
        if (i == 8) return art[0x6502A0].picture;
        const int wide = At<int>(all, 0x24), high = At<int>(all, 0x28) / 8;
        void*& row = Rows()[i];
        if (!row) row = MakePicture(wide, high, 1, 1, At<const uint32_t*>(all, 0x38) + i * wide * high);
        return row;
    }
    // Drawing between a black surface and the copy to the screen, both by the game's code.
    template <class F> bool Picture(F paint, IDirect3DDevice7* device = nullptr) {
        (device ? device : Device())->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF000000, 1, 0);
        alignas(8) uint8_t graphics[0x80] = {};
        Call(0x4DD230, graphics, image);
        paint(static_cast<void*>(graphics));
        return Call<bool>(0x4DED10, dd.data(), nullptr);
    }
    void PaintBoard(World& w, void* graphics) {
        Stubs in;
        void*& appNow = *reinterpret_cast<void**>(0x687394);
        void* const mine = std::exchange(appNow, w.app.data());    // the board's own app; the display has the rig's
        List& all = At<List>(w.B(), 0x190);             // the background, only here, so that the ticks don't meet it
        void* n[4] = {all.head[0], all.head, backgroundObject.data()};
        static_cast<void**>(all.head[0])[1] = n;
        all.head[0] = n;
        reinterpret_cast<void(__thiscall*)(void*, void*)>((*static_cast<void***>(w.B()))[0x68 / 4])(w.B(), graphics);
        static_cast<void**>(n[0])[1] = all.head;
        all.head[0] = n[0];
        appNow = mine;
    }
    // The shown part of the "screen".
    std::vector<uint32_t> Shown() { return Shown({240, 0, 1680, 1080}); }
    std::vector<uint32_t> Shown(RECT part) {
        const int w = part.right - part.left, h = part.bottom - part.top;
        std::vector<uint32_t> out(size_t(w) * h);
        DDSURFACEDESC2 d = {};
        d.dwSize = sizeof d;
        if (FAILED(screen->Lock(&part, &d, DDLOCK_READONLY | DDLOCK_WAIT, nullptr))) { CHECK(!"the screen can be read"); return out; }
        for (int y = 0; y < h; ++y) memcpy(&out[size_t(y) * w], static_cast<uint8_t*>(d.lpSurface) + y * d.lPitch, size_t(w) * 4);
        screen->Unlock(&part);
        for (uint32_t& c : out) c |= 0xFF000000;
        return out;
    }
};

void Save(const std::string& path, const std::vector<uint32_t>& t, int w, int h) {
    BITMAPFILEHEADER f = {0x4D42, DWORD(sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER) + t.size() * 4), 0, 0, sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER)};
    BITMAPINFOHEADER i = {sizeof i, w, -h, 1, 32, BI_RGB};
    std::ofstream o(path, std::ios::binary);
    o.write(reinterpret_cast<const char*>(&f), sizeof f).write(reinterpret_cast<const char*>(&i), sizeof i);
    o.write(reinterpret_cast<const char*>(t.data()), t.size() * 4);
}

// The colors of a level's pegs, as the game deals them out.
void Deal(World& w, uint32_t seed, int lit, bool special = true) {   // special: also the two colors that need more art
    std::vector<void*> pegs;
    for (void* o : w.All()) if (void* info = At<void*>(o, 0xD0)) pegs.push_back(info);
    std::mt19937 rng(seed);
    for (size_t i = pegs.size(); i > 1; --i) std::swap(pegs[i - 1], pegs[rng() % i]);
    for (size_t i = 0; i < pegs.size(); ++i) {
        At<int>(pegs[i], 0x10) = i < 25 ? 2 : i < 28 && special ? (i == 25 ? 3 : 4) : 1;
        At<uint8_t>(pegs[i], 0x14) = (i % 7) < static_cast<size_t>(lit);
    }
}

LONG WINAPI Tell(EXCEPTION_POINTERS* what) {
    if (what->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    const CONTEXT& c = *what->ContextRecord;
    printf("crash at %08X, eax %08X ecx %08X edx %08X esi %08X edi %08X; called from", unsigned(c.Eip), unsigned(c.Eax), unsigned(c.Ecx), unsigned(c.Edx), unsigned(c.Esi), unsigned(c.Edi));
    const auto* stack = reinterpret_cast<const uint32_t*>(c.Esp);
    for (int i = 0, n = 0; i < 400 && n < 12; ++i) if (stack[i] > 0x401000 && stack[i] < 0x5D0000) { printf(" %X", stack[i]); ++n; }
    puts("");
    ExitProcess(9);
}

bool StartGame(const char* imagePath) {
    const std::vector<char> image = ReadAll(imagePath);
    if (image.size() < kImageSize) return false;
    if (!VirtualAlloc(reinterpret_cast<void*>(kImageBase), kImageSize, MEM_COMMIT, PAGE_EXECUTE_READWRITE)) return false;
    memcpy(reinterpret_cast<void*>(kImageBase), image.data(), kImageSize);
    AddVectoredExceptionHandler(1, Tell);
    Redirect(0x59C159, &GameNew);
    Redirect(0x59BB00, &GameDelete);
    Redirect(0x59F151, &GameDelete);
    Redirect(0x523C70, &Tuned);
    Redirect(0x523CD0, &TunedFloat);
    Redirect(0x4704A0, &Touched);
    Redirect(0x40FED0, &BallLost);
    const struct { uint32_t slot; void* to; } imports[] = {
        {0x5D20E0, FN(Inc)}, {0x5D20DC, FN(Dec)}, {0x5D209C, FN(EnterCriticalSection)}, {0x5D20A0, FN(LeaveCriticalSection)},
        {0x5D22C0, FN(GetClientRect)}, {0x5D22BC, FN(ClientToScreen)}, {0x5D22D4, FN(OffsetRect)}};
    for (const auto& i : imports) *reinterpret_cast<void**>(i.slot) = i.to;
    *reinterpret_cast<uint32_t*>(0x64A58C) = 0;             // the 3D part's last error: none
    *reinterpret_cast<uint32_t*>(0x64A590) = 15;
    *reinterpret_cast<void**>(0x650A6C) = nullptr;
    *reinterpret_cast<uint8_t*>(0x650A60) = 1;
    *reinterpret_cast<uint8_t*>(0x650A55) = 0;
    for (uint32_t a = 0x64FF00; a < 0x650A00; a += 4) {     // pictures of another process
        uint32_t& p = *reinterpret_cast<uint32_t*>(a);
        if (p > 0x700000) p = 0;
    }
    return true;
}
#undef FN
} // namespace scene
