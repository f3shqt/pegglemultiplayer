// See bigsurface.h.
//
// What the game does, in version 1.01 (all read in its code):
// - 4EAFD0 makes the display. In full screen on a wide display it sets the desktop's mode and shows
//   its picture in the middle (display + B0: 240, 0, 1440, 1080 of 1920x1080). The drawing surface
//   (display + 68) always has the game's own size (display + 7C, 80: 800x600).
// - 4DF720 hands that surface to the 3D part, and 4DF520 makes the device on it (3D + 20).
// - Every drawing call takes the device from 3D + 20 and gives it corner points that are already
//   on the screen: 32 bytes each, format 1C4. Clipping is done before that, by the game.
// - With 3D on, the game cannot lock the drawing surface through a picture (4C2DB0, 4D40E0): it
//   neither draws into it without the device nor reads it back. Only 4DED10 touches it: a lock
//   that waits for the graphics card, and the copy to the screen.
//
// So two places are enough. After 4DF520 the device is made anew on a surface of our own, and
// the game gets a stand-in that moves every corner point (Device below). In 4DED10 our surface
// and its size stand in display + 68, 7C and 80 for the length of that call. Nothing else in the
// game sees the larger surface, and nothing that the game calculates with is changed.
#define NOMINMAX
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>
#include <xmmintrin.h>

#include <MinHook.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "bigpictures.h"
#include "bigsurface.h"
#include "widescreen.h"

namespace pvp {
namespace bigsurface {
namespace {

template <class T> T& At(void* p, size_t offset) {
    return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + offset);
}

constexpr uint32_t kAppPtr = 0x687394;
constexpr uint32_t kMake3D = 0x4DF520;          // 3D: bool (). Makes the device on the drawing surface
constexpr uint32_t kShow = 0x4DED10;            // display: bool (Rect*). The finished picture goes to the screen
constexpr uint32_t kViewport = 0x4C23D0;        // 3D: void (). The device draws on the whole surface
// Not called: these show that the game is the one this was written for.
constexpr uint32_t kHand3D = 0x4DF720;          // 3D: bool (display). The only caller of kMake3D
constexpr uint32_t kIsScreen = 0x4C2DB0;        // bool (picture). The drawing surface, with 3D on
constexpr uint32_t kLockPicture = 0x4D40E0;     // picture: bool (). Refuses the one above
constexpr uint32_t kBeginScene = 0x4C2490;      // 3D: bool (). Sets the drawing target for each picture
constexpr uint32_t kFilter = 0x4DFB20;          // 3D: void (bool). Smooth or not, for one drawing call

struct Signature { uint32_t address; const char* bytes; };
constexpr size_t kSignatureSize = 16;
const Signature kSignatures[] = {
    {kMake3D, "\x55\x8B\xEC\x81\xEC\x14\x01\x00\x00\xA1\xFC\xE6\x64\x00\x33\xC5"},
    {kShow, "\x55\x8B\xEC\x6A\xFF\x68\x18\x72\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kViewport, "\x55\x8B\xEC\x83\xEC\x20\x56\x57\x8B\xF1\x8B\x4E\x04\x8D\x45\xE0"},
    {kHand3D, "\x55\x8B\xEC\x56\x57\x6A\xFF\x8B\xF1\x6A\x00\xB9\x78\xA5\x64\x00"},
    {kIsScreen, "\x55\x8B\xEC\x8B\x4D\x08\x8B\x41\x6C\x80\x78\x38\x00\x74\x0F\x8B"},
    {kLockPicture, "\x57\x8B\xF9\x57\xE8\xC7\xEC\xFE\xFF\x83\xC4\x04\x84\xC0\x74\x04"},
    {kBeginScene, "\xA1\xAC\x73\x68\x00\x80\xB8\xD0\x04\x00\x00\x00\x56\x8B\xF1\x75"},
    {kFilter, "\x55\x8B\xEC\x8A\x45\x08\x38\x05\xC0\x12\x65\x00\x74\x72\x53\x33"},
};

// The interfaces the game asks for, by the numbers it uses itself (60DD0C, 60DCDC).
const GUID kHalDevice = {0x84E63DE0, 0x46AA, 0x11CF, {0x81, 0x6F, 0x00, 0x00, 0xC0, 0x20, 0x15, 0x6E}};
const GUID kFlatSurface = {0x6C14DB81, 0xA733, 0x11CE, {0xA5, 0x21, 0x00, 0x20, 0xAF, 0x0B, 0xE5, 0x60}};
const GUID kDevice7 = {0xF5049E79, 0x4861, 0x11D2, {0xA4, 0x07, 0x00, 0xA0, 0xC9, 0x06, 0x29, 0xA8}};
const GUID kUnknown = {0x00000000, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

constexpr int kFitWidth = 2048, kFitHeight = 1536;      // the second try if the first size is refused; 2880x2160 was, here
constexpr int kAsks = 3;                // times the game is asked to make its display anew for us
constexpr DWORD kAskEveryMs = 2000;
constexpr int kBadStarts = 5;           // displays in a row that never showed a picture: then it is the game's way
constexpr int kTellAfter = 1000;        // pictures, then one line about what was drawn

// The rounding rules of the game's arithmetic, put back whatever a driver did to them in between.
struct KeepRounding {
    uint16_t x87;
    unsigned sse;
    KeepRounding() : sse(_mm_getcsr()) {
        uint16_t w;
        __asm fnstcw w
        x87 = w;
    }
    ~KeepRounding() {
        uint16_t w = x87;
        __asm fldcw w
        _mm_setcsr(sse);
    }
};

// ------------------------------------------------------------- corner points
struct Vertex { float x, y, z, rhw; uint32_t color, specular; float u, v; };
static_assert(sizeof(Vertex) == 32, "the game's corner point");
constexpr DWORD kFormat = 0x1C4;        // on the screen already, two colours, one texture

struct Factor { float x = 1, y = 1, left = 0; };    // left: where the game's picture begins on the surface, see widescreen.h

// A pixel's middle is at a whole number, so the picture begins half a pixel before 0.
inline float PlaceX(float x, Factor f) { return (x + 0.5f) * f.x - 0.5f + f.left; }
inline float PlaceY(float y, Factor f) { return (y + 0.5f) * f.y - 0.5f; }
inline void Place(Vertex& v, Factor f) { v.x = PlaceX(v.x, f); v.y = PlaceY(v.y, f); }

// Bytes of one corner point that is on the screen already; 0 for any other kind.
DWORD Stride(DWORD format) {
    if ((format & D3DFVF_POSITION_MASK) != D3DFVF_XYZRHW) return 0;
    DWORD n = 16;
    if (format & D3DFVF_RESERVED1) n += 4;
    if (format & D3DFVF_DIFFUSE) n += 4;
    if (format & D3DFVF_SPECULAR) n += 4;
    const DWORD sets = (format & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
    for (DWORD i = 0; i < sets; ++i) {
        static const DWORD floats[4] = {2, 3, 4, 1};
        n += 4 * floats[(format >> (16 + 2 * i)) & 3];
    }
    return n;
}

uint32_t Mix(uint32_t a, uint32_t b, float t) {
    if (a == b) return a;
    uint32_t out = 0;
    for (int s = 0; s < 32; s += 8) {
        const float x = float((a >> s) & 255), y = float((b >> s) & 255);
        out |= uint32_t(x + (y - x) * t + 0.5f) << s;
    }
    return out;
}

// One side of a rectangle that shows a part of a texture: where along the side (0 to 1) the
// texture coordinate has which value. The game drew such a rectangle pixel for texel. Enlarged
// and smoothed, its outermost half texel would take colour from whatever lies beside the part
// in the texture: the next letter of a font, the next row of pegs. So the coordinate is held at
// the middle of the first and of the last texel. At an edge of the texture nothing lies beside.
struct Stop { float at, value; };
int Stops(float from, float to, int texels, Stop* s, bool& held) {
    const bool first = from != 0 && from != 1, last = to != 0 && to != 1;
    if (!first && !last) { s[0] = {0, from}; s[1] = {1, to}; return 2; }
    held = true;
    const float across = std::fabs(to - from) * float(texels);
    if (!(across > 1)) { s[0] = {0, (from + to) / 2}; s[1] = {1, (from + to) / 2}; return 2; }
    const float half = 0.5f / across, a = from + (to - from) * half, b = to - (to - from) * half;
    int n = 0;
    s[n++] = {0, first ? a : from};
    if (first) s[n++] = {half, a};
    if (last) s[n++] = {1 - half, b};
    s[n++] = {1, last ? b : to};
    return n;
}

// For an upright rectangle of four corners (a strip), already at its new place. False: it needs
// nothing, draw it as it is. Otherwise up to 16 corners and 54 numbers for a list of triangles.
bool HoldEdges(const Vertex* in, int textureWidth, int textureHeight, Vertex* out, int& corners, WORD* index, int& indices) {
    int down = 1, right = 2;            // the game's order: left top, left bottom, right top, right bottom
    if (!(in[0].x == in[1].x && in[2].x == in[3].x && in[0].y == in[2].y && in[1].y == in[3].y)) {
        if (!(in[0].x == in[2].x && in[1].x == in[3].x && in[0].y == in[1].y && in[2].y == in[3].y)) return false;
        std::swap(down, right);
    }
    const Vertex &a = in[0], &b = in[right], &c = in[down], &d = in[3];
    if (!(a.u == c.u && b.u == d.u && a.v == b.v && c.v == d.v)) return false;
    if (textureWidth <= 0 || textureHeight <= 0) return false;
    Stop across[4], along[4];
    bool held = false;
    const int nx = Stops(a.u, b.u, textureWidth, across, held), ny = Stops(a.v, c.v, textureHeight, along, held);
    if (!held) return false;
    // Text and most sprites have one color at all four corners. The copy
    // from the first corner already provides both colors in that case.
    const bool flat = a.color == b.color && a.color == c.color && a.color == d.color &&
                      a.specular == b.specular && a.specular == c.specular && a.specular == d.specular;
    corners = 0;
    for (int j = 0; j < ny; ++j) for (int i = 0; i < nx; ++i) {
        Vertex& v = out[corners++];
        v = a;
        v.x = a.x + (b.x - a.x) * across[i].at;
        v.y = a.y + (c.y - a.y) * along[j].at;
        if (i == nx - 1) v.x = b.x;     // the very numbers of the neighbour's edge, so that no gap can open
        if (j == ny - 1) v.y = c.y;
        v.u = across[i].value;
        v.v = along[j].value;
        if (!flat) {
            v.color = Mix(Mix(a.color, b.color, across[i].at), Mix(c.color, d.color, across[i].at), along[j].at);
            v.specular = Mix(Mix(a.specular, b.specular, across[i].at), Mix(c.specular, d.specular, across[i].at), along[j].at);
        }
    }
    indices = 0;
    for (int j = 0; j + 1 < ny; ++j) for (int i = 0; i + 1 < nx; ++i) {
        const WORD p = WORD(j * nx + i), q = WORD(p + 1), r = WORD(p + nx), s = WORD(r + 1);
        for (WORD w : {p, r, q, q, r, s}) index[indices++] = w;
    }
    return true;
}

// The same for a rectangle that goes another way than the rest of the picture (widescreen.h): in pieces, each
// evenly to its new place. `in` is at the game's places; it may be mirrored. False: not an upright rectangle.
struct Triangles { std::vector<Vertex> corners; std::vector<WORD> index; };
bool Lead(const Vertex* in, const widescreen::Way& way, int textureWidth, int textureHeight, bool hold, Factor f, Triangles& out) {
    int down = 1, right = 2;
    if (!(in[0].x == in[1].x && in[2].x == in[3].x && in[0].y == in[2].y && in[1].y == in[3].y)) {
        if (!(in[0].x == in[2].x && in[1].x == in[3].x && in[0].y == in[1].y && in[2].y == in[3].y)) return false;
        std::swap(down, right);
    }
    int at[4] = {0, right, down, 3};            // left top, right top, left bottom, right bottom
    if (in[0].x > in[right].x) { std::swap(at[0], at[1]); std::swap(at[2], at[3]); }
    if (in[at[0]].y > in[at[2]].y) { std::swap(at[0], at[2]); std::swap(at[1], at[3]); }
    const Vertex &a = in[at[0]], &b = in[at[1]], &c = in[at[2]], &d = in[at[3]];
    if (!(a.x < b.x && a.y < c.y && a.u == c.u && b.u == d.u && a.v == b.v && c.v == d.v)) return false;
    Stop across[4], along[4];
    bool held = false;
    hold = hold && textureWidth > 0 && textureHeight > 0;
    int nx = 2, ny = 2;
    if (hold) { nx = Stops(a.u, b.u, textureWidth, across, held); ny = Stops(a.v, c.v, textureHeight, along, held); }
    else { across[0] = {0, a.u}; across[1] = {1, b.u}; along[0] = {0, a.v}; along[1] = {1, c.v}; }
    const auto cuts = [](const Stop* s, int n, std::initializer_list<float> more) {
        std::vector<Stop> all(s, s + n);
        for (float at : more) for (size_t i = 0; i + 1 < all.size(); ++i) if (at > all[i].at && at < all[i + 1].at) {
            const float t = (at - all[i].at) / (all[i + 1].at - all[i].at);
            all.insert(all.begin() + ptrdiff_t(i) + 1, {at, all[i].value + (all[i + 1].value - all[i].value) * t});
            break;
        }
        return all;
    };
    out.corners.clear();
    out.index.clear();
    float top = -1e9f;
    for (int n = 0; n < way.bands; ++n) {
        const widescreen::Band& band = way.band[n];
        const float from = std::max(top, a.y), to = std::min(band.bottom, c.y);
        top = band.bottom;
        if (from >= to) continue;
        const auto x = [&](int k) { return k < band.knots ? (band.knot[k].x - a.x) / (b.x - a.x) : -1.0f; };
        const std::vector<Stop> h = cuts(across, nx, {x(0), x(1), x(2), x(3)});
        const float t0 = (from - a.y) / (c.y - a.y), t1 = (to - a.y) / (c.y - a.y);
        const std::vector<Stop> v = cuts(along, ny, {t0, t1});
        size_t row = 0;
        const size_t first = out.corners.size();
        for (const Stop& y : v) {
            if (y.at < t0 || y.at > t1) continue;
            for (const Stop& s : h) {
                Vertex p = a;
                p.x = widescreen::Moved(a.x + (b.x - a.x) * s.at, band);
                p.y = a.y + (c.y - a.y) * y.at;
                p.u = s.value;
                p.v = y.value;
                p.color = Mix(Mix(a.color, b.color, s.at), Mix(c.color, d.color, s.at), y.at);
                p.specular = Mix(Mix(a.specular, b.specular, s.at), Mix(c.specular, d.specular, s.at), y.at);
                Place(p, f);
                out.corners.push_back(p);
            }
            ++row;
        }
        for (size_t j = 0; j + 1 < row; ++j) for (size_t i = 0; i + 1 < h.size(); ++i) {
            const WORD p = WORD(first + j * h.size() + i), q = WORD(p + 1), r = WORD(p + h.size()), s = WORD(r + 1);
            for (WORD w : {p, r, q, q, r, s}) out.index.push_back(w);
        }
    }
    return true;
}

// Lines are one pixel wide on a surface of any size, and the game's pixel is wider now. Each
// piece becomes a rectangle as wide as one pixel of the game, half of that longer at both ends:
// that is what the pixels of the old line covered. The game ends each line with a piece of half
// a pixel so that its last pixel is drawn; that piece is left out. Between two pieces of a line
// that shows what is behind it nothing is added, or the joints would be darker. `in` is at the
// game's places.
void WidenLines(D3DPRIMITIVETYPE type, const Vertex* in, DWORD n, Factor f, std::vector<Vertex>& out) {
    out.clear();
    const auto square = [&](const Vertex& p, const Vertex& q, float ux, float uy, bool before, bool after) {    // (ux, uy): half a pixel along the line
        const float bx = before ? ux : 0, by = before ? uy : 0, ax = after ? ux : 0, ay = after ? uy : 0;
        const float nx = -uy, ny = ux;
        Vertex c[4] = {p, p, q, q};
        c[0].x = p.x - bx + nx; c[0].y = p.y - by + ny;
        c[1].x = p.x - bx - nx; c[1].y = p.y - by - ny;
        c[2].x = q.x + ax + nx; c[2].y = q.y + ay + ny;
        c[3].x = q.x + ax - nx; c[3].y = q.y + ay - ny;
        for (Vertex& v : c) Place(v, f);
        for (int i : {0, 1, 2, 1, 3, 2}) out.push_back(c[i]);
    };
    const DWORD step = type == D3DPT_LINELIST ? 2 : 1;
    const auto length = [&](DWORD i) { return std::hypot(in[i + 1].x - in[i].x, in[i + 1].y - in[i].y); };
    DWORD last = n;                     // the last piece that is drawn
    for (DWORD i = 0; i + 1 < n; i += step) if (length(i) >= 0.75f) last = i;
    bool first = true;
    for (DWORD i = 0; i + 1 < n; i += step) {
        const float l = length(i);
        if (l < 0.75f) continue;
        const bool joined = step == 1 && in[i].color >> 24 != 255;
        const float ux = (in[i + 1].x - in[i].x) / l * 0.5f, uy = (in[i + 1].y - in[i].y) / l * 0.5f;
        square(in[i], in[i + 1], ux, uy, first || !joined, i == last || !joined);
        first = false;
    }
    if (out.empty() && n) square(in[0], in[0], 0.5f, 0, true, true);       // a line of one pixel
}

// ------------------------------------------------------------- the stand-in for the game's device
struct Counts {
    int pictures = 0;                   // scenes begun
    int rectangles = 0, held = 0;       // strips of four; and those of them whose edges were held
    int lines = 0, others = 0;          // line calls; fans, lists and longer strips
    int strange = 0;                    // corner points of another kind: moved if on the screen, else left alone
    int unmoved = 0;                    // calls with corner points we cannot reach (buffers, strided)
    int foreign = 0;                    // a drawing target that is not the game's surface
    int refused = 0;                    // our list of triangles was refused and the game's own call drawn instead
    int unknownTexture = 0;
    int led = 0;                        // rectangles that widescreen.h sent elsewhere
};

void Gone(class Device* device);

class Device final : public IDirect3DDevice7 {
public:
    Device(IDirect3DDevice7* real, IDirectDrawSurface7* large, void* flat, IDirectDrawSurface7* own, Size game, Size size)
        : real_(real), large_(large), flat_(flat), own_(own), game_(game), size_(size) {
        factor_.x = float(size.w - 2 * size.side) / float(game.w);
        factor_.y = float(size.h) / float(game.h);
        factor_.left = float(size.side);
        view_ = {0, 0, DWORD(game.w), DWORD(game.h), 0, 1};
        SetViewport(&view_);
        Smooth();
    }
    void* Flat() const { return flat_; }
    Size Large() const { return size_; }
    Factor By() const { return factor_; }
    IDirect3DDevice7* Real() const { return real_; }
    Counts counts;
    Size asked;                         // the size it was made for; Large() is less if the card refused that
    int shown = 0;                      // pictures of this device that reached the screen
    bool counted = false, told = false;

    HRESULT __stdcall QueryInterface(REFIID id, void** out) override {
        if (!out) return E_POINTER;
        if (IsEqualGUID(id, kDevice7) || IsEqualGUID(id, kUnknown)) { *out = this; AddRef(); return S_OK; }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG __stdcall AddRef() override { return ++references_; }
    ULONG __stdcall Release() override {
        const ULONG left = --references_;
        if (!left) {
            Gone(this);
            real_->Release();
            if (flat_) static_cast<IUnknown*>(flat_)->Release();
            large_->Release();
            delete this;
        }
        return left;
    }
    HRESULT __stdcall GetCaps(LPD3DDEVICEDESC7 d) override { return real_->GetCaps(d); }
    HRESULT __stdcall EnumTextureFormats(LPD3DENUMPIXELFORMATSCALLBACK f, LPVOID p) override { return real_->EnumTextureFormats(f, p); }
    HRESULT __stdcall BeginScene() override {
        ++counts.pictures;
        sizes_.clear();
        bigpictures::BeforePicture();
        return real_->BeginScene();
    }
    HRESULT __stdcall EndScene() override {
        // The optional surround can allocate temporary vertices. A failure
        // must neither leave the scene open nor unwind through Direct3D.
        if (!foreign_ && size_.classic && !frameStopped_) {
            try { widescreen::Finish(real_); }
            catch (...) { frameStopped_ = true; }  // a new device gets another try
        }
        return real_->EndScene();
    }
    HRESULT __stdcall GetDirect3D(LPDIRECT3D7* d) override { return real_->GetDirect3D(d); }
    // The game names its own surface before each picture. A failure means the display is lost,
    // and the game then makes everything anew.
    HRESULT __stdcall SetRenderTarget(LPDIRECTDRAWSURFACE7 target, DWORD flags) override {
        if (target == own_ || !target) return real_->SetRenderTarget(large_, flags);
        ++counts.foreign;
        foreign_ = true;
        return real_->SetRenderTarget(target, flags);
    }
    HRESULT __stdcall GetRenderTarget(LPDIRECTDRAWSURFACE7* target) override {
        if (foreign_ || !target) return real_->GetRenderTarget(target);
        *target = own_;
        own_->AddRef();
        return DD_OK;
    }
    HRESULT __stdcall Clear(DWORD count, LPD3DRECT rects, DWORD flags, D3DCOLOR color, D3DVALUE z, DWORD stencil) override {
        if (!count || !rects || foreign_) return real_->Clear(count, rects, flags, color, z, stencil);
        std::vector<D3DRECT> moved(rects, rects + count);
        for (D3DRECT& r : moved) {
            r.x1 = r.x1 <= 0 ? 0 : Whole(float(r.x1) * factor_.x + factor_.left);
            r.x2 = r.x2 >= game_.w ? size_.w : Whole(float(r.x2) * factor_.x + factor_.left);
            r.y1 = Whole(float(r.y1) * factor_.y); r.y2 = Whole(float(r.y2) * factor_.y);
        }
        return real_->Clear(count, moved.data(), flags, color, z, stencil);
    }
    HRESULT __stdcall SetTransform(D3DTRANSFORMSTATETYPE t, LPD3DMATRIX m) override { return real_->SetTransform(t, m); }
    HRESULT __stdcall GetTransform(D3DTRANSFORMSTATETYPE t, LPD3DMATRIX m) override { return real_->GetTransform(t, m); }
    HRESULT __stdcall SetViewport(LPD3DVIEWPORT7 v) override {
        if (!v) return real_->SetViewport(v);
        view_ = *v;
        if (foreign_) return real_->SetViewport(v);
        D3DVIEWPORT7 moved = *v;
        // All of the game's picture is all of ours.
        const LONG left = !v->dwX ? 0 : Whole(float(v->dwX) * factor_.x + factor_.left), top = Whole(float(v->dwY) * factor_.y);
        moved.dwX = DWORD(left);
        moved.dwY = DWORD(top);
        moved.dwWidth = DWORD((int(v->dwX + v->dwWidth) >= game_.w ? size_.w : Whole(float(v->dwX + v->dwWidth) * factor_.x + factor_.left)) - left);
        moved.dwHeight = DWORD(Whole(float(v->dwY + v->dwHeight) * factor_.y) - top);
        return real_->SetViewport(&moved);
    }
    HRESULT __stdcall MultiplyTransform(D3DTRANSFORMSTATETYPE t, LPD3DMATRIX m) override { return real_->MultiplyTransform(t, m); }
    HRESULT __stdcall GetViewport(LPD3DVIEWPORT7 v) override {
        if (!v) return real_->GetViewport(v);
        *v = view_;
        return D3D_OK;
    }
    HRESULT __stdcall SetMaterial(LPD3DMATERIAL7 m) override { return real_->SetMaterial(m); }
    HRESULT __stdcall GetMaterial(LPD3DMATERIAL7 m) override { return real_->GetMaterial(m); }
    HRESULT __stdcall SetLight(DWORD i, LPD3DLIGHT7 l) override { return real_->SetLight(i, l); }
    HRESULT __stdcall GetLight(DWORD i, LPD3DLIGHT7 l) override { return real_->GetLight(i, l); }
    HRESULT __stdcall SetRenderState(D3DRENDERSTATETYPE s, DWORD v) override { return real_->SetRenderState(s, v); }
    HRESULT __stdcall GetRenderState(D3DRENDERSTATETYPE s, LPDWORD v) override { return real_->GetRenderState(s, v); }
    HRESULT __stdcall BeginStateBlock() override { return real_->BeginStateBlock(); }
    HRESULT __stdcall EndStateBlock(LPDWORD b) override { return real_->EndStateBlock(b); }
    HRESULT __stdcall PreLoad(LPDIRECTDRAWSURFACE7 t) override { return real_->PreLoad(t); }

    HRESULT __stdcall DrawPrimitive(D3DPRIMITIVETYPE type, DWORD format, LPVOID points, DWORD n, DWORD flags) override {
        if (foreign_ || !points || !n) return real_->DrawPrimitive(type, format, points, n, flags);
        if (format != kFormat) {
            ++counts.strange;
            const DWORD stride = Stride(format);
            return stride ? real_->DrawPrimitive(type, format, Moved(points, n, stride), n, flags) : real_->DrawPrimitive(type, format, points, n, flags);
        }
        const Vertex* in = static_cast<const Vertex*>(points);
        if (size_.side) {
            const widescreen::Way* way = widescreen::Look(reinterpret_cast<const widescreen::Corner*>(in), n, type == D3DPT_TRIANGLESTRIP, texture_ ? ownTexture_ : nullptr);
            if (way && way->bands) {
                const bool hold = texture_ && magnify_ == D3DTFG_POINT;
                const Size t = hold ? TextureSize(texture_) : Size();
                if (type == D3DPT_TRIANGLESTRIP && n == 4 && Lead(in, *way, t.w, t.h, hold, factor_, led_) &&
                    SUCCEEDED(real_->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, format, led_.corners.data(), DWORD(led_.corners.size()), led_.index.data(), DWORD(led_.index.size()), flags))) {
                    ++counts.led;
                    return D3D_OK;
                }
            } else if (way && way->move) {
                aside_.assign(in, in + n);
                for (Vertex& v : aside_) v.x += way->move;
                in = aside_.data();
                points = aside_.data();
                ++counts.led;
            }
        }
        if (type == D3DPT_LINELIST || type == D3DPT_LINESTRIP) {
            ++counts.lines;
            WidenLines(type, in, n, factor_, list_);
            return real_->DrawPrimitive(D3DPT_TRIANGLELIST, format, list_.data(), DWORD(list_.size()), flags);
        }
        if (type != D3DPT_TRIANGLESTRIP || n != 4) {
            ++counts.others;
            return real_->DrawPrimitive(type, format, Moved(points, n, sizeof(Vertex)), n, flags);
        }
        ++counts.rectangles;
        Vertex moved[4];
        memcpy(moved, in, sizeof moved);
        for (Vertex& v : moved) Place(v, factor_);
        // Only what the game drew pixel for texel. What it smooths itself it has prepared for that.
        if (texture_ && magnify_ == D3DTFG_POINT) {
            const Size t = TextureSize(texture_);
            Vertex grid[16];
            WORD index[54];
            int corners = 0, indices = 0;
            if (HoldEdges(moved, t.w, t.h, grid, corners, index, indices)) {
                if (SUCCEEDED(real_->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, format, grid, DWORD(corners), index, DWORD(indices), flags))) {
                    ++counts.held;
                    return D3D_OK;
                }
                ++counts.refused;       // never the game's problem: it would turn 3D off for good
            }
        }
        return real_->DrawPrimitive(type, format, moved, n, flags);
    }
    HRESULT __stdcall DrawIndexedPrimitive(D3DPRIMITIVETYPE type, DWORD format, LPVOID points, DWORD n, LPWORD index, DWORD indices, DWORD flags) override {
        const DWORD stride = foreign_ || !points ? 0 : Stride(format);
        if (format != kFormat) ++counts.strange; else ++counts.others;
        return real_->DrawIndexedPrimitive(type, format, stride ? Moved(points, n, stride) : points, n, index, indices, flags);
    }
    HRESULT __stdcall SetClipStatus(LPD3DCLIPSTATUS s) override { return real_->SetClipStatus(s); }
    HRESULT __stdcall GetClipStatus(LPD3DCLIPSTATUS s) override { return real_->GetClipStatus(s); }
    HRESULT __stdcall DrawPrimitiveStrided(D3DPRIMITIVETYPE t, DWORD f, LPD3DDRAWPRIMITIVESTRIDEDDATA d, DWORD n, DWORD flags) override {
        ++counts.unmoved;
        return real_->DrawPrimitiveStrided(t, f, d, n, flags);
    }
    HRESULT __stdcall DrawIndexedPrimitiveStrided(D3DPRIMITIVETYPE t, DWORD f, LPD3DDRAWPRIMITIVESTRIDEDDATA d, DWORD n, LPWORD i, DWORD c, DWORD flags) override {
        ++counts.unmoved;
        return real_->DrawIndexedPrimitiveStrided(t, f, d, n, i, c, flags);
    }
    HRESULT __stdcall DrawPrimitiveVB(D3DPRIMITIVETYPE t, LPDIRECT3DVERTEXBUFFER7 b, DWORD from, DWORD n, DWORD flags) override {
        ++counts.unmoved;
        return real_->DrawPrimitiveVB(t, b, from, n, flags);
    }
    HRESULT __stdcall DrawIndexedPrimitiveVB(D3DPRIMITIVETYPE t, LPDIRECT3DVERTEXBUFFER7 b, DWORD from, DWORD n, LPWORD i, DWORD c, DWORD flags) override {
        ++counts.unmoved;
        return real_->DrawIndexedPrimitiveVB(t, b, from, n, i, c, flags);
    }
    HRESULT __stdcall ComputeSphereVisibility(LPD3DVECTOR c, LPD3DVALUE r, DWORD n, DWORD f, LPDWORD out) override { return real_->ComputeSphereVisibility(c, r, n, f, out); }
    HRESULT __stdcall GetTexture(DWORD stage, LPDIRECTDRAWSURFACE7* t) override { return real_->GetTexture(stage, t); }
    // A larger picture, or the same one with better edges, if there is one: see bigpictures.h.
    HRESULT __stdcall SetTexture(DWORD stage, LPDIRECTDRAWSURFACE7 t) override {
        if (!stage) ownTexture_ = t;
        IDirectDrawSurface7* other = t ? bigpictures::For(t) : nullptr;
        if (other) t = other;
        if (!stage) texture_ = t;
        return real_->SetTexture(stage, t);
    }
    HRESULT __stdcall GetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE s, LPDWORD v) override {
        if (!stage && v && (s == D3DTSS_MAGFILTER || s == D3DTSS_MINFILTER)) { *v = s == D3DTSS_MAGFILTER ? magnify_ : shrink_; return D3D_OK; }
        return real_->GetTextureStageState(stage, s, v);
    }
    // Every picture is enlarged now, so every one is smoothed. What the game asked for is kept:
    // it tells which rectangles it drew pixel for texel.
    HRESULT __stdcall SetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE s, DWORD v) override {
        if (!stage && s == D3DTSS_MAGFILTER) { magnify_ = v; if (v == D3DTFG_POINT) v = D3DTFG_LINEAR; }
        if (!stage && s == D3DTSS_MINFILTER) { shrink_ = v; if (v == D3DTFN_POINT) v = D3DTFN_LINEAR; }
        return real_->SetTextureStageState(stage, s, v);
    }
    HRESULT __stdcall ValidateDevice(LPDWORD p) override { return real_->ValidateDevice(p); }
    HRESULT __stdcall ApplyStateBlock(DWORD b) override { return real_->ApplyStateBlock(b); }
    HRESULT __stdcall CaptureStateBlock(DWORD b) override { return real_->CaptureStateBlock(b); }
    HRESULT __stdcall DeleteStateBlock(DWORD b) override { return real_->DeleteStateBlock(b); }
    HRESULT __stdcall CreateStateBlock(D3DSTATEBLOCKTYPE t, LPDWORD b) override { return real_->CreateStateBlock(t, b); }
    HRESULT __stdcall Load(LPDIRECTDRAWSURFACE7 to, LPPOINT at, LPDIRECTDRAWSURFACE7 from, LPRECT part, DWORD flags) override { return real_->Load(to, at, from, part, flags); }
    HRESULT __stdcall LightEnable(DWORD i, BOOL on) override { return real_->LightEnable(i, on); }
    HRESULT __stdcall GetLightEnable(DWORD i, BOOL* on) override { return real_->GetLightEnable(i, on); }
    HRESULT __stdcall SetClipPlane(DWORD i, D3DVALUE* p) override { return real_->SetClipPlane(i, p); }
    HRESULT __stdcall GetClipPlane(DWORD i, D3DVALUE* p) override { return real_->GetClipPlane(i, p); }
    HRESULT __stdcall GetInfo(DWORD id, LPVOID p, DWORD size) override { return real_->GetInfo(id, p, size); }

private:
    ~Device() = default;
    static LONG Whole(float v) { return LONG(std::floor(v + 0.5f)); }
    void Smooth() {
        real_->SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTFG_LINEAR);
        real_->SetTextureStageState(0, D3DTSS_MINFILTER, D3DTFN_LINEAR);
    }
    void* Moved(const void* points, DWORD n, DWORD stride) {
        raw_.resize(size_t(n) * stride);
        memcpy(raw_.data(), points, raw_.size());
        for (DWORD i = 0; i < n; ++i) {
            float* at = reinterpret_cast<float*>(raw_.data() + size_t(i) * stride);
            at[0] = PlaceX(at[0], factor_);
            at[1] = PlaceY(at[1], factor_);
        }
        return raw_.data();
    }
    // Looked up once for each picture: a texture can go and another one come to its address.
    Size TextureSize(IDirectDrawSurface7* texture) {
        // Many consecutive letters share a texture. Keep the last size
        // handy until the next BeginScene clears the cache.
        if (!sizes_.empty() && sizes_.back().first == texture) return sizes_.back().second;
        for (auto& known : sizes_) if (known.first == texture) {
            std::swap(known, sizes_.back());
            return sizes_.back().second;
        }
        DDSURFACEDESC2 d = {};
        d.dwSize = sizeof d;
        Size size;
        if (SUCCEEDED(texture->GetSurfaceDesc(&d))) { size.w = int(d.dwWidth); size.h = int(d.dwHeight); }
        else ++counts.unknownTexture;
        sizes_.emplace_back(texture, size);
        return size;
    }

    IDirect3DDevice7* real_;
    IDirectDrawSurface7* large_;        // what the device draws on
    void* flat_;                        // the same surface as the game's display knows surfaces
    IDirectDrawSurface7* own_;          // the game's surface, in its size: only compared and handed back
    Size game_, size_;
    Factor factor_;
    D3DVIEWPORT7 view_;                 // as the game set it
    ULONG references_ = 1;
    IDirectDrawSurface7* texture_ = nullptr;
    IDirectDrawSurface7* ownTexture_ = nullptr;     // the game's, in place of which that one is
    DWORD magnify_ = D3DTFG_POINT, shrink_ = D3DTFN_POINT;     // as the game set them
    bool foreign_ = false;
    bool frameStopped_ = false;
    std::vector<uint8_t> raw_;
    std::vector<Vertex> list_, aside_;
    Triangles led_;
    std::vector<std::pair<IDirectDrawSurface7*, Size>> sizes_;
};

// ------------------------------------------------------------- state
struct State {
    Size wanted, askedFor;
    bool installed = false, gaveUp = false;
    Device* device = nullptr;           // the game holds it; it tells us when it is gone
    void* display = nullptr;            // whose it is
    int barsDue = 0;                // for so many pictures yet
    int asks = 0, badStarts = 0;
    DWORD lastAsk = 0;
    bool toldWhy = false;
    std::string news;
} g;

void Tell(const char* format, ...) {
    char line[400];
    va_list args;
    va_start(args, format);
    _vsnprintf_s(line, _TRUNCATE, format, args);
    va_end(args);
    g.news += line;
    g.news += '\n';
}

void Gone(Device* device) {
    if (g.device != device) return;
    g.device = nullptr;
    g.display = nullptr;
    widescreen::SetDevice(nullptr, 1, 1, 0);
    bigpictures::SetDevice(nullptr);
}

void* App() { return *reinterpret_cast<void**>(kAppPtr); }
bool (*g_windowPicture)(int&, int&) = nullptr;

// How many pixels of the screen widescreen.h adds left and right of the game's picture.
int Beside(void* display, Size shown) {
    if (!At<uint8_t>(display, 0x9C) || shown.w <= 0 || shown.h <= 0) return 0;
    return std::min(widescreen::Beside(shown.w, shown.h, At<int>(display, 0xA0)), At<int>(display, 0xB0));
}

// How large the surface should be for this display, or why it stays the game's.
Size Target(void* display, Size own, const char*& why) {
    why = nullptr;
    if (!g.wanted.w) { why = "it is switched off"; return {}; }
    if (!At<uint8_t>(display, 0x38)) { why = "3D is off in Peggle's options"; return {}; }
    Size to = g.wanted, shown = {At<int>(display, 0xB8), At<int>(display, 0xBC)};
    if (At<uint8_t>(display, 0xCE4) && !(g_windowPicture && g_windowPicture(shown.w, shown.h))) {
        why = "in a window with a border the picture is shown as large as the game draws it";
        return {};
    }
    if (to.w == kAsShown) to = shown;
    to.w = std::min(std::max(to.w, own.w), kMostWidth);
    to.h = std::min(std::max(to.h, own.h), kMostHeight);
    if (const int beside = Beside(display, shown)) {        // as many more on both sides as there are on the screen, in our measure
        to.side = MulDiv(beside, to.w, shown.w);
        to.w += 2 * to.side;
        to.classic = widescreen::Classic();
    }
    if (own.w <= 0 || own.h <= 0 || (to.w == own.w && to.h == own.h)) { why = "the picture on the screen is no larger than the game's own"; return {}; }
    return to;
}

// The display reset (53B700 -> 52B360 -> 52CF50) walks the game's image
// list. Never request it while the loader is still filling that list.
bool GameWouldRebuild(void* display, bool firstWide) {
    void* app = At<void*>(display, 0x2C);
    if (!app || app != App() || At<uint8_t>(app, 0x341)) return false;
    if (!At<uint8_t>(app, 0x4FB)) {
        // 52A131 publishes 4FA as the very last operation of the loading
        // worker. If a frame falls before the main tick notices it (52B28E),
        // the initial wide display can already be requested on that frame.
        if (!firstWide || !At<uint8_t>(app, 0x4F9) || !At<uint8_t>(app, 0x4FA) || At<uint8_t>(app, 0x511)) return false;
        if (!At<void*>(app, 0x7C8) || !At<void*>(app, 0x320) || At<void*>(app, 0x36C) != display) return false;
    }
    if (!At<uint8_t>(app, 0x4CE) || At<uint8_t>(app, 0x4CF)) return false;     // not the active program, or minimized
    const HWND window = At<HWND>(app, 0x350);
    return !window || !IsIconic(window);
}

template <class R = void, class... A> R Call(uint32_t address, void* self, A... a) {
    return reinterpret_cast<R(__thiscall*)(void*, A...)>(address)(self, a...);
}

IDirectDrawSurface7* MakeSurface(IDirectDraw7* draw, Size size, HRESULT& result) {
    DDSURFACEDESC2 d = {};
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;           // as the game asks for its own (4EB4D3)
    d.dwWidth = DWORD(size.w);
    d.dwHeight = DWORD(size.h);
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY;
    IDirectDrawSurface7* surface = nullptr;
    result = draw->CreateSurface(&d, &surface, nullptr);
    if (FAILED(result)) return nullptr;
    DDSURFACEDESC2 made = {};
    made.dwSize = sizeof made;
    if (!surface || FAILED(surface->GetSurfaceDesc(&made)) || made.dwWidth != d.dwWidth || made.dwHeight != d.dwHeight) {
        if (surface) surface->Release();
        result = E_FAIL;
        return nullptr;
    }
    return surface;
}

// The game has just made its device on its own surface. Make it on a larger one instead. Whatever
// fails here, the game must come out with a device that works: its own way of noticing an error
// turns 3D off for good.
void Enlarge(void* d3) {
    if (!g.wanted.w || g.gaveUp) return;
    void* app = App();
    void* display = app ? At<void*>(app, 0x36C) : nullptr;
    if (!display || At<void*>(display, 0x30) != d3) return;
    auto* draw = At<IDirectDraw7*>(d3, 0x10);
    auto* own = At<IDirectDrawSurface7*>(d3, 0x14);
    auto* direct3d = At<IDirect3D7*>(d3, 0x1C);
    auto* device = At<IDirect3DDevice7*>(d3, 0x20);
    if (!draw || !own || !direct3d || !device || device == g.device) return;
    const Size game = {At<int>(d3, 8), At<int>(d3, 0xC)};
    const char* why = nullptr;
    Size size = Target(display, game, why);
    if (!size.w) {
        if (!std::exchange(g.toldWhy, true)) Tell("larger drawing surface: not now, %s", why);
        return;
    }
    g.toldWhy = false;
    const Size asked = size;
    KeepRounding rounding;
    // One device at a time: the game's goes, ours comes. If ours is refused, the game's is made again.
    HRESULT result = E_FAIL;
    IDirectDrawSurface7* large = nullptr;
    void* flat = nullptr;
    IDirect3DDevice7* real = nullptr;
    const auto attempt = [&] {
        large = MakeSurface(draw, size, result);
        if (large && FAILED(result = large->QueryInterface(kFlatSurface, &flat))) flat = nullptr;
        if (large && flat) {
            if (auto*& own3D = At<IDirect3DDevice7*>(d3, 0x20)) { own3D->Release(); own3D = nullptr; }
            result = direct3d->CreateDevice(kHalDevice, large, &real);
            if (SUCCEEDED(result) && real && SUCCEEDED(result = real->BeginScene())) result = real->EndScene();
            if (SUCCEEDED(result) && real) return true;
        }
        if (real) real->Release();
        if (flat) static_cast<IUnknown*>(flat)->Release();
        if (large) large->Release();
        real = nullptr; flat = nullptr; large = nullptr;
        return false;
    };
    bool made = attempt();
    if (!made && (size.w > kFitWidth || size.h > kFitHeight)) {
        const double fit = std::min(double(kFitWidth) / size.w, double(kFitHeight) / size.h);
        const int side = int(size.side * fit);
        const Size smaller = {std::max(game.w, int((size.w - 2 * size.side) * fit)) + 2 * side, std::max(game.h, int(size.h * fit)), side, size.classic};
        Tell("larger drawing surface: %dx%d was refused (%08lX), trying %dx%d", size.w, size.h, static_cast<unsigned long>(result), smaller.w, smaller.h);
        size = smaller;
        made = attempt();
    }
    if (!made) {
        g.gaveUp = true;
        Tell("larger drawing surface: the graphics card refused %dx%d (%08lX). The game draws as always.",
             size.w, size.h, static_cast<unsigned long>(result));
        if (At<void*>(d3, 0x20)) return;                    // the game's own is still there
        IDirect3DDevice7* again = nullptr;
        result = direct3d->CreateDevice(kHalDevice, own, &again);
        if (FAILED(result) || !again) { Tell("larger drawing surface: the game's own device COULD NOT BE MADE AGAIN (%08lX)", static_cast<unsigned long>(result)); return; }
        At<IDirect3DDevice7*>(d3, 0x20) = again;
        Call(kViewport, d3);
        again->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);
        return;
    }
    Device* ours = new Device(real, large, flat, own, game, size);
    ours->asked = asked;
    real->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);
    At<IDirect3DDevice7*>(d3, 0x20) = ours;
    g.device = ours;
    g.display = display;
    bigpictures::SetDevice(ours);
    widescreen::SetDevice(real, ours->By().x, ours->By().y, float(size.side) / ours->By().x, draw);
    DDSCAPS2 kind = {};
    kind.dwCaps = DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM;
    DWORD total = 0, free = 0;
    const bool known = SUCCEEDED(draw->GetAvailableVidMem(&kind, &total, &free));
    Tell("larger drawing surface: the game now draws on %dx%d instead of %dx%d (%.3f x %.3f); video memory free: %s%lu MB",
         size.w, size.h, game.w, game.h, ours->By().x, ours->By().y, known ? "" : "unknown, ", static_cast<unsigned long>(known ? free >> 20 : 0));
}

void TellCounts(Device& d) {
    const Counts& c = d.counts;
    Tell("larger drawing surface: in %d pictures %d rectangles (%d with held edges), %d lines, %d other shapes; "
         "%d of another kind, %d out of reach, %d other targets, %d refused lists, %d textures of unknown size",
         c.pictures, c.rectangles, c.held, c.lines, c.others, c.strange, c.unmoved, c.foreign, c.refused, c.unknownTexture);
    const bigpictures::Counts p = bigpictures::Now();
    Tell("larger pictures: %d in use (%u MB), %d with better edges, %d without a file, %d refused, %d unreadable, %d without room, %d still to be read",
         p.larger, p.bytes >> 20, p.edges, p.missing, p.refused, p.unreadable, p.noRoom, p.waiting);
    const auto each = [](const bigpictures::Gaps& t) { return t.sum / std::max(t.pictures, 1); };
    Tell("time from one picture to the next: %.1f ms while files were read, at most %.1f (%d pictures, %d pauses over a second); otherwise %.1f ms, at most %.1f (%d, %d)",
         each(p.reading), p.reading.most, p.reading.pictures, p.reading.pauses, each(p.usual), p.usual.most, p.usual.pictures, p.usual.pauses);
}

bool(__fastcall* oMake3D)(void*, void*) = nullptr;
bool __fastcall hMake3D(void* d3, void*) {
    if (!oMake3D(d3, nullptr)) return false;
    Enlarge(d3);
    return At<void*>(d3, 0x20) != nullptr;
}

// Whether to make the game make its display anew: it does so itself after a picture that could not be
// shown, as when it comes back from Alt+Tab. A few times for each size, in case that changes nothing.
bool Ask(void* display, Size size, bool firstWide = false) {
    if (!GameWouldRebuild(display, firstWide)) return false;
    if (size != g.askedFor) { g.askedFor = size; g.asks = 0; }
    const DWORD now = GetTickCount();
    if (g.asks >= kAsks || (g.asks && now - g.lastAsk < kAskEveryMs)) return false;
    ++g.asks;
    g.lastAsk = now;
    return true;
}

// After a wide picture the bars are black again. In full screen: a window without a border paints its own.
void Bars(void* display) {
    if (!g.barsDue) return;
    --g.barsDue;                            // more than once, the game may show two surfaces in turn
    const auto screen = At<IDirectDrawSurface*>(display, 0x60);
    if (!screen || At<uint8_t>(display, 0xCE4) || !At<uint8_t>(display, 0x9C)) return;
    const LONG w = At<int>(display, 0xA0), h = At<int>(display, 0xA4), left = At<int>(display, 0xB0), right = left + At<int>(display, 0xB8);
    DDBLTFX black = {};
    black.dwSize = sizeof black;
    RECT bars[] = {{0, 0, left, h}, {right, 0, w, h}};
    for (RECT& b : bars) if (b.right > b.left) screen->Blt(&b, nullptr, nullptr, DDBLT_COLORFILL | DDBLT_WAIT, &black);
}

bool(__fastcall* oShow)(void*, void*, void*) = nullptr;
bool __fastcall hShow(void* display, void*, void* part) {
    void* d3 = At<void*>(display, 0x30);
    Device* device = g.device;
    if (device && g.display == display && d3 && At<void*>(d3, 0x20) == device) {
        const char* why = nullptr;
        const Size now = Target(display, {At<int>(display, 0x7C), At<int>(display, 0x80)}, why);
        if (now != device->asked && Ask(display, now)) {
            if (now.w) Tell("larger drawing surface: the picture is shown at %dx%d now, asking the game to make its display anew", now.w, now.h);
            else Tell("larger drawing surface: not now, %s. The game makes its display anew", why);
            g.toldWhy = !now.w;
            return false;
        }
        void*& surface = At<void*>(display, 0x68);
        int& width = At<int>(display, 0x7C);
        int& height = At<int>(display, 0x80);
        void* const ownSurface = surface;
        const int ownWidth = width, ownHeight = height;
        surface = device->Flat();
        width = device->Large().w;
        height = device->Large().h;
        // The place on the screen grows with it. The mouse keeps the game's: it has its own copy of these numbers.
        int& left = At<int>(display, 0xB0);
        int& across = At<int>(display, 0xB8);
        if (device->Large().side) g.barsDue = 3;
        else Bars(display);
        const int ownLeft = left, ownAcross = across, beside = device->Large().side ? Beside(display, {across, At<int>(display, 0xBC)}) : 0;
        left -= beside;
        across += 2 * beside;
        // Without bars beside the picture the game may copy only the part that changed, by its own
        // 800x600 numbers. All of it then.
        const bool ok = oShow(display, nullptr, At<uint8_t>(display, 0x9C) ? part : nullptr);
        surface = ownSurface;
        width = ownWidth;
        height = ownHeight;
        left = ownLeft;
        across = ownAcross;
        if (ok) {
            ++device->shown;
            g.badStarts = 0;
            if (!device->told && device->counts.pictures >= kTellAfter) { device->told = true; TellCounts(*device); }
        } else if (!device->shown && !std::exchange(device->counted, true) && ++g.badStarts >= kBadStarts) {
            g.gaveUp = true;
            Tell("larger drawing surface: %d displays in a row showed no picture with it. The game draws as always from now on.", g.badStarts);
        }
        return ok;
    }
    // A display that the game made before we came, or without us: ask the game to make it anew. It
    // does so itself after a picture that could not be shown, as when it comes back from Alt+Tab.
    if (g.wanted.w && !g.gaveUp && d3 && At<void*>(d3, 0x20) && At<uint8_t>(display, 0xCDC)) {
        const char* why = nullptr;
        const Size size = Target(display, {At<int>(display, 0x7C), At<int>(display, 0x80)}, why);
        // A full-screen 4:3 display cannot use the loading or menu sides.
        // Keep preparing them while a window may still switch to borderless.
        if (size.side > 0 || At<uint8_t>(display, 0xCE4)) widescreen::PrepareLoading();
        if (size.w && Ask(display, size, size.side > 0)) {
            Tell("larger drawing surface: asking the game to make its display anew (%d of %d)", g.asks, kAsks);
            return false;
        }
    }
    Bars(display);
    return oShow(display, nullptr, part);
}

struct Hook { uint32_t target; void* detour; void** original; };
const Hook kHooks[] = {
    {kMake3D, reinterpret_cast<void*>(&hMake3D), reinterpret_cast<void**>(&oMake3D)},
    {kShow, reinterpret_cast<void*>(&hShow), reinterpret_cast<void**>(&oShow)},
};

void RemoveHooks() {
    for (const Hook& h : kHooks) {
        MH_DisableHook(reinterpret_cast<void*>(h.target));
        MH_RemoveHook(reinterpret_cast<void*>(h.target));
    }
    g.installed = false;
}

} // namespace

bool Parse(const std::string& text, Size& size) {
    size = {};
    if (text.empty() || text == "0" || _stricmp(text.c_str(), "off") == 0) return true;
    if (_stricmp(text.c_str(), "screen") == 0) { size.w = size.h = kAsShown; return true; }
    char* end = nullptr;
    const long w = std::strtol(text.c_str(), &end, 10);
    if (end == text.c_str() || (*end != 'x' && *end != 'X')) return false;
    const char* second = end + 1;
    const long h = std::strtol(second, &end, 10);
    if (end == second || *end) return false;
    if (w < kLeastWidth || w > kMostWidth || h < kLeastHeight || h > kMostHeight) return false;
    size = {int(w), int(h)};
    return true;
}

bool Install(Size wanted, const std::wstring& pictures, std::string& error) {
    if (g.installed) { g.wanted = wanted; g.gaveUp = false; g.asks = g.badStarts = 0; return true; }
    if (!wanted.w) return true;
    for (const Signature& s : kSignatures) {
        if (memcmp(reinterpret_cast<const void*>(s.address), s.bytes, kSignatureSize) == 0) continue;
        char text[80];
        wsprintfA(text, "Peggle's code is different from version 1.01 (at %X).", s.address);
        error = text;
        return false;
    }
    g = State();
    g.wanted = wanted;
    const MH_STATUS init = MH_Initialize();
    MH_STATUS status = init == MH_ERROR_ALREADY_INITIALIZED ? MH_OK : init;
    for (size_t i = 0; status == MH_OK && i < std::size(kHooks); ++i) {
        const Hook& h = kHooks[i];
        status = MH_CreateHook(reinterpret_cast<void*>(h.target), h.detour, h.original);
        if (status == MH_OK) status = MH_QueueEnableHook(reinterpret_cast<void*>(h.target));
    }
    if (status == MH_OK) status = MH_ApplyQueued();
    g.installed = true;
    if (status == MH_OK) {
        std::string why;                // without them the surface still works
        if (!bigpictures::Install(pictures, why)) Tell("larger pictures: left off. %s", why.c_str());
        return true;
    }
    RemoveHooks();
    error = std::string("Peggle could not be hooked: ") + MH_StatusToString(status);
    return false;
}

bool Uninstall() {
    if (!g.installed) return true;
    g.wanted = {};
    if (g.device) { g.asks = 0; return false; }
    RemoveHooks();
    bigpictures::Uninstall();
    return true;
}

void* DrawSurface(void* display) {
    if (g.device && display && g.display == display) return g.device->Flat();
    return display ? At<void*>(display, 0x68) : nullptr;
}

void SetWindowPicture(bool (*of)(int&, int&)) { g_windowPicture = of; }
void ShowLarger(bool larger) { bigpictures::Show(larger); }
std::string News() { return std::exchange(g.news, std::string()) + bigpictures::News(); }
bool Active() { return g.device != nullptr; }
Size Now() { return g.device ? g.device->Large() : Size(); }
int BesidePicture(int w, int h, int screen) {
    const int side = g.device && g.device->Large().side ? widescreen::Beside(w, h, screen) : 0;
    return std::min(side, (screen - w) / 2);
}

} // namespace bigsurface
} // namespace pvp
