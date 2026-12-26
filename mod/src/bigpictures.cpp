// See bigpictures.h. The game's part, read in its code (1.01):
// - 4E9950 fills the textures of a picture: (texture data)->(picture, device, DirectDraw). It runs
//   again when the picture has changed. Texture data: +4, +8 the pieces, 12 bytes each (surface,
//   width, height); +1C pieces in a row; +24, +28 width and height of a piece.
// - 4DFA30 drops them. Nothing else does.
// - Picture: +8 the name it was loaded by, +24 width, +28 height.
#define NOMINMAX
#include <windows.h>
#include <ddraw.h>
#include <wincodec.h>

#include <MinHook.h>

#include <algorithm>
#include <condition_variable>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <list>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "bigpictures.h"
#include "picture_request.h"
#include "widescreen.h"

namespace pvp {
namespace bigpictures {
namespace {

template <class T> T& At(void* p, size_t offset) { return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + offset); }

constexpr uint32_t kFill = 0x4E9950, kDrop = 0x4DFA30;
struct Signature { uint32_t address; const char* bytes; };
constexpr size_t kSignatureSize = 16;
const Signature kSignatures[] = {
    {kFill, "\x55\x8B\xEC\x81\xEC\x54\x04\x00\x00\xA1\xFC\xE6\x64\x00\x33\xC5"},
    {kDrop, "\x55\x8B\xEC\x51\x53\x56\x57\x8B\xF1\x33\xFF\xE8\x80\x38\xFF\xFF"},
};
constexpr int kScales[] = {2, 4, 3};            // looked for in this order
constexpr unsigned kMostBytes = 192u << 20;     // of larger textures; the system keeps a second copy in memory
constexpr unsigned kMostInARow = 2u << 20;      // bytes to the graphics card before one picture of the game
constexpr size_t kMostUnused = 32u << 20;       // bytes read ahead
constexpr double kPauseMs = 1000;               // longer between two pictures: the game loads, or nobody sees it
constexpr double kMostDifference = 20;          // of 255, on average

using Texels = std::vector<uint32_t>;           // blue, green, red, alpha from the lowest byte
struct Piece { IDirectDrawSurface7* own; IDirectDrawSurface7* edges; IDirectDrawSurface7* large; int x, y, w, h; };
struct Entry { unsigned id; std::vector<Piece> pieces; IDirectDraw7* draw; unsigned bytes; };      // bytes: of the larger ones, 0 none
struct Ours { IDirectDrawSurface7 *edges, *large; };        // either may be missing
struct Job { unsigned id; std::string name; int w, h; Texels little; };
struct Later { Entry* entry; Job job; };       // no pixels kept while Sharp Pictures is off
struct Done { unsigned id; std::string name; int w, h, scale; Texels large; const char* problem; };
using Request = PictureRequest<Job, Done>;

struct State {
    std::wstring folder;                        // "" none
    void* device = nullptr;
    unsigned lastId = 0;
    std::unordered_map<void*, Entry> entries;   // by the game's texture data
    std::map<unsigned, Later> later;            // by entry id, in fill order
    std::unordered_map<IDirectDrawSurface7*, Ours> ours;
    bool show = true;                           // the larger ones; false: the game's, with better edges
    std::set<std::string> named;                // refused, and said so
    double last = 0;                            // when the last picture of the game began, in ms
    bool reading = false;                       // files were waiting then
    Counts counts;
    std::string news;
    int told = 0;
    bool installed = false;
} g;

// What the reading thread shares. Never freed: that thread runs until the game ends.
struct Shared {
    std::mutex lock;
    std::condition_variable work;
    std::list<Request> jobs, done;
    size_t unused = 0;                          // bytes of files that wait to be used
    bool started = false;
}& Common() { static Shared* s = new Shared; return *s; }

void Tell(const char* format, ...) {
    if (g.told >= 600) return;                  // more than there are pictures: something repeats
    ++g.told;
    char line[300];
    va_list args;
    va_start(args, format);
    _vsnprintf_s(line, _TRUNCATE, format, args);
    va_end(args);
    g.news += "larger pictures: ";
    g.news += line;
    g.news += '\n';
}

// Every file that is not used is named, but only once.
void Refuse(const std::string& name, const char* why) noexcept {
    ++g.counts.refused;
    try { if (g.named.insert(name).second) Tell("%s stays the game's: %s", name.c_str(), why); }
    catch (...) {} // even writing the reason may have failed for lack of memory
}

double Milliseconds() {
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return 1e3 * double(t.QuadPart) / double(f.QuadPart);
}
// How far apart the game's pictures begin, while files are read and otherwise.
void Measure() {
    const double now = Milliseconds(), gap = now - g.last;
    if (g.last > 0) {
        Gaps& to = g.reading ? g.counts.reading : g.counts.usual;
        if (gap > kPauseMs) ++to.pauses;
        else { ++to.pictures; to.sum += gap; to.most = std::max(to.most, gap); }
    }
    g.last = now;
    g.reading = g.counts.waiting > 0 || (g.show && !g.later.empty());
}

// ------------------------------------------------------------- names and texels
// The game's std::string: +4 the text itself or, from 16 characters on, where it is; +14 its length; +18 room.
std::string GameName(void* image) {
    uint8_t* s = &At<uint8_t>(image, 8);
    const uint32_t size = At<uint32_t>(s, 0x14), room = At<uint32_t>(s, 0x18);
    if (!size || size > 200 || room < size) return {};
    const char* text = room < 16 ? reinterpret_cast<const char*>(s + 4) : At<const char*>(s, 4);
    std::string name;
    for (uint32_t i = 0; i < size; ++i) {
        const char c = text[i] == '\\' ? '/' : text[i] >= 'A' && text[i] <= 'Z' ? char(text[i] + 32) : text[i];
        const bool plain = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || strchr("/_-. ()'&+!", c);
        if (!plain || !c) return {};
        name += c;
    }
    if (name.find("..") != std::string::npos || name[0] == '/') return {};     // stays inside our folder
    const size_t slash = name.rfind('/'), dot = name.rfind('.');
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) name.resize(dot);
    return name;
}

int Shift(DWORD mask) { int n = 0; while (mask && !(mask & 1)) { mask >>= 1; ++n; } return n; }
struct Channel {
    DWORD mask; int shift; DWORD most;
    explicit Channel(DWORD m) : mask(m), shift(Shift(m)), most(m >> shift) {}
    uint32_t Of(DWORD v) const { return most ? ((v & mask) >> shift) * 255 / most : 255; }
};

// What the game has put into one of its textures, whatever way it stores colors.
bool Read(IDirectDrawSurface7* surface, int w, int h, uint32_t* to, int stride) {
    DDSURFACEDESC2 d = {};
    d.dwSize = sizeof d;
    if (FAILED(surface->Lock(nullptr, &d, DDLOCK_READONLY | DDLOCK_WAIT, nullptr))) return false;
    const DDPIXELFORMAT& f = d.ddpfPixelFormat;
    const bool good = (f.dwFlags & DDPF_RGB) && (f.dwRGBBitCount == 32 || f.dwRGBBitCount == 16) &&
                      !(f.dwFlags & DDPF_PALETTEINDEXED8) && int(d.dwWidth) >= w && int(d.dwHeight) >= h;
    if (good) {
        const Channel r(f.dwRBitMask), green(f.dwGBitMask), b(f.dwBBitMask), a(f.dwFlags & DDPF_ALPHAPIXELS ? f.dwRGBAlphaBitMask : 0);
        const bool same = f.dwRGBBitCount == 32 && f.dwRBitMask == 0xFF0000 && f.dwBBitMask == 0xFF && a.mask == 0xFF000000;
        for (int y = 0; y < h; ++y) {
            const uint8_t* row = static_cast<const uint8_t*>(d.lpSurface) + y * d.lPitch;
            uint32_t* out = to + size_t(y) * stride;
            if (same) { memcpy(out, row, size_t(w) * 4); continue; }
            for (int x = 0; x < w; ++x) {
                const DWORD v = f.dwRGBBitCount == 32 ? reinterpret_cast<const DWORD*>(row)[x] : reinterpret_cast<const WORD*>(row)[x];
                out[x] = a.Of(v) << 24 | r.Of(v) << 16 | green.Of(v) << 8 | b.Of(v);
            }
        }
    }
    surface->Unlock(nullptr);
    return good;
}

IDirectDrawSurface7* Make(IDirectDraw7* draw, int w, int h, const uint32_t* from, int stride, int visibleW = 0, int visibleH = 0) {
    DDSURFACEDESC2 d = {};
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.dwWidth = DWORD(w);
    d.dwHeight = DWORD(h);
    d.ddsCaps.dwCaps = DDSCAPS_TEXTURE;
    d.ddsCaps.dwCaps2 = DDSCAPS2_D3DTEXTUREMANAGE;                  // as the game's own (4DF7A0)
    DDPIXELFORMAT& f = d.ddpfPixelFormat;
    f.dwSize = sizeof f;
    f.dwFlags = DDPF_RGB | DDPF_ALPHAPIXELS;
    f.dwRGBBitCount = 32;
    f.dwRBitMask = 0xFF0000; f.dwGBitMask = 0xFF00; f.dwBBitMask = 0xFF; f.dwRGBAlphaBitMask = 0xFF000000;
    IDirectDrawSurface7* s = nullptr;
    if (FAILED(draw->CreateSurface(&d, &s, nullptr)) || !s) return nullptr;
    DDSURFACEDESC2 l = {};
    l.dwSize = sizeof l;
    if (FAILED(s->Lock(nullptr, &l, DDLOCK_WRITEONLY | DDLOCK_WAIT, nullptr))) { s->Release(); return nullptr; }
    // A piece may run past the image. Extend its last row and column
    // directly into the locked surface, with no intermediate piece.
    if (!visibleW) visibleW = w;
    if (!visibleH) visibleH = h;
    for (int y = 0; y < h; ++y) {
        auto* to = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(l.lpSurface) + y * l.lPitch);
        const auto* row = from + size_t(std::min(y, visibleH - 1)) * stride;
        memcpy(to, row, size_t(visibleW) * 4);
        if (visibleW < w) std::fill(to + visibleW, to + w, row[visibleW - 1]);
    }
    s->Unlock(nullptr);
    return s;
}

// Gives every wholly transparent texel beside a visible one the color of its neighbours. Returns
// how many: 0, and the picture is as good as it was.
int SpreadEdges(Texels& t, int w, int h) {
    int changed = 0;
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const size_t at = size_t(y) * w + x;
        if (t[at] >> 24) continue;
        uint32_t sum[4] = {};
        for (int j = std::max(0, y - 1); j <= std::min(h - 1, y + 1); ++j) for (int i = std::max(0, x - 1); i <= std::min(w - 1, x + 1); ++i) {
            const uint32_t c = t[size_t(j) * w + i], a = c >> 24;
            if (!a) continue;
            sum[3] += a;
            for (int k = 0; k < 3; ++k) sum[k] += (c >> 8 * k & 255) * a;
        }
        if (!sum[3]) continue;
        uint32_t color = 0;
        for (int k = 0; k < 3; ++k) color |= (sum[k] + sum[3] / 2) / sum[3] << 8 * k;
        // Alpha stays zero, so later neighbours still ignore this texel.
        if (color != t[at]) { t[at] = color; ++changed; }
    }
    return changed;
}

// How far the file, shrunk back, is from the game's picture: visible color and alpha, 0 to 255.
// A picture the game has changed after loading it (colored, drawn into) is found out here.
double Difference(const Texels& little, int w, int h, const Texels& large, int scale) {
    double sum = 0, weight = 0;
    const double n = double(scale) * scale;
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const uint32_t s = little[size_t(y) * w + x], sa = s >> 24;
        uint32_t c[4] = {};
        for (int j = 0; j < scale; ++j) for (int i = 0; i < scale; ++i) {
            const uint32_t l = large[(size_t(y) * scale + j) * w * scale + size_t(x) * scale + i], a = l >> 24;
            c[3] += a;
            for (int k = 0; k < 3; ++k) c[k] += (l >> 8 * k & 255) * a;
        }
        if (!sa && !c[3]) continue;
        double worst = std::abs(sa - c[3] / n);
        for (int k = 0; k < 3; ++k) worst = std::max(worst, std::abs((s >> 8 * k & 255) * sa / 255.0 - c[k] / n / 255));
        sum += worst;
        ++weight;
    }
    return weight ? sum / weight : 0;
}

// ------------------------------------------------------------- the thread that reads the files
template <class T> void Free(T*& p) { if (p) p->Release(); p = nullptr; }

bool ReadPng(IWICImagingFactory* wic, const std::wstring& path, int& w, int& h, Texels& t) {
    struct Source {
        IWICBitmapDecoder* decoder = nullptr;
        IWICBitmapFrameDecode* frame = nullptr;
        IWICFormatConverter* plain = nullptr;
        ~Source() { Free(plain); Free(frame); Free(decoder); }
    } src;
    UINT uw = 0, uh = 0;
    const bool ok = SUCCEEDED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &src.decoder)) &&
        SUCCEEDED(src.decoder->GetFrame(0, &src.frame)) && SUCCEEDED(src.frame->GetSize(&uw, &uh)) && uw && uh && uw <= 8192 && uh <= 8192 &&
        SUCCEEDED(wic->CreateFormatConverter(&src.plain)) &&
        SUCCEEDED(src.plain->Initialize(src.frame, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) &&
        (t.resize(size_t(uw) * uh), SUCCEEDED(src.plain->CopyPixels(nullptr, uw * 4, UINT(t.size() * 4), reinterpret_cast<BYTE*>(t.data()))));
    w = int(uw); h = int(uh);
    return ok;
}

// The game makes its sheet of pegs (22x176) out of the file's (20x160) with a clear border of one texel
// around each of the eight, 41C610. A larger file has no border either: it gets the same here.
constexpr int kPeg = 20, kPegs = 8;
void AddPegBorders(Texels& t, int& w, int& h, int scale) {
    const int peg = kPeg * scale, wide = (kPeg + 2) * scale, high = wide * kPegs;
    Texels out(size_t(wide) * high);
    for (int i = 0; i < kPegs; ++i) for (int y = 0; y < peg; ++y)
        std::copy_n(&t[(size_t(i) * peg + y) * peg], peg, &out[(size_t(i) * wide + scale + y) * wide + scale]);
    t = std::move(out);
    w = wide; h = high;
}

// Only after a 2x replacement has passed the source comparison. Run once
// on the reader thread. The game's textures and the files stay untouched.
void SoftenLabels(const std::string& name, int w, int h, Texels& t) {
    if (w != 952 || h != 32 || name != "fonts/overload11" || t.size() != size_t(w) * h) return;
    // The blue rim has green 78. Fade the effect out by 174, before
    // the cyan strokes start around 196. A 7x7 tent (weight sum 256)
    // measures nearby ink. Reading green and only reducing alpha makes
    // the result independent of pixel order.
    constexpr int rim = 78, clear = 174, span = clear - rim;
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        uint32_t& p = t[size_t(y) * w + x];
        const int alpha = p >> 24, green = p >> 8 & 255;
        if (!alpha || green >= clear || (p & 255) < 220 || (p >> 16 & 255) > 120) continue;
        int sum = 0;
        for (int j = std::max(y - 3, 0); j <= std::min(y + 3, h - 1); ++j)
            for (int i = std::max(x - 3, 0); i <= std::min(x + 3, w - 1); ++i) {
                const int nearby = t[size_t(j) * w + i] >> 8 & 255;
                sum += std::max(nearby - rim, 0) * (4 - std::abs(i - x)) * (4 - std::abs(j - y));
            }
        const int glow = 16 + (3 * sum + 128) / 256;
        const int remove = std::max(alpha - glow, 0) * std::min(clear - green, span) / span;
        p -= uint32_t(remove) << 24;
    }
}

Done Load(IWICImagingFactory* wic, const std::wstring& folder, const Job& job) {
    Done d = {job.id, {}, job.w, job.h, 0, {}, "missing"};
    const bool gray = job.name.compare(0, strlen(kGray), kGray) == 0;
    const std::string name = gray ? job.name.substr(strlen(kGray)) : job.name;
    for (int scale : kScales) {
        const std::wstring path = folder + L"\\" + std::to_wstring(scale) + L"x\\" + std::wstring(name.begin(), name.end()) + L".png";
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        int w = 0, h = 0;
        if (!wic || !ReadPng(wic, path, w, h, d.large)) { d.problem = "the file could not be read"; return d; }
        if (job.w == kPeg + 2 && job.h == (kPeg + 2) * kPegs && w == kPeg * scale && h == kPeg * kPegs * scale) AddPegBorders(d.large, w, h, scale);
        if (gray) for (uint32_t& t : d.large) t = Gray(t);
        if (w != job.w * scale || h != job.h * scale) { d.problem = "the file has another size"; return d; }
        if (Difference(job.little, job.w, job.h, d.large, scale) > kMostDifference) { d.problem = "the file shows something else"; return d; }
        if (scale == 2) SoftenLabels(job.name, w, h, d.large);
        SpreadEdges(d.large, w, h);
        d.scale = scale;
        d.problem = nullptr;
        return d;
    }
    return d;
}

IWICImagingFactory* Reader() {
    IWICImagingFactory* wic = nullptr;
    // ole32 is not named in our imports, so that nothing more is loaded while this is off.
    if (const HMODULE ole = LoadLibraryW(L"ole32.dll")) {
        const auto start = reinterpret_cast<HRESULT(WINAPI*)(void*, DWORD)>(GetProcAddress(ole, "CoInitializeEx"));
        const auto create = reinterpret_cast<HRESULT(WINAPI*)(REFCLSID, IUnknown*, DWORD, REFIID, void**)>(GetProcAddress(ole, "CoCreateInstance"));
        if (start && create && SUCCEEDED(start(nullptr, 0 /* many threads */)))
            create(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), reinterpret_cast<void**>(&wic));
    }
    return wic;
}

void ReadFiles(std::wstring folder) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    IWICImagingFactory* const wic = Reader();
    Shared& s = Common();
    std::unique_lock<std::mutex> lock(s.lock);
    for (;;) {
        s.work.wait(lock, [&] { return !s.jobs.empty() && s.unused < kMostUnused; });
        Request& request = s.jobs.front(); // one reader, other threads only append jobs
        lock.unlock();
        request.Read([&](const Job& job, Done& d) { d = Load(wic, folder, job); });
        if (request.result.problem) Texels().swap(request.result.large);
        lock.lock();
        s.unused += request.result.large.size() * 4;
        s.done.splice(s.done.end(), s.jobs, s.jobs.begin());
    }
}

// ------------------------------------------------------------- the game's textures
void Queue(Job job) {
    Shared& s = Common();
    std::lock_guard<std::mutex> lock(s.lock);
    if (!s.started) { std::thread(ReadFiles, g.folder).detach(); s.started = true; }
    s.jobs.push_back({std::move(job), {}});
    ++g.counts.waiting;
    s.work.notify_one();
}

// Widescreen can start with Sharp Pictures off. In that case don't read, decode
// or upload replacements until requested. Only the game thread reads surfaces.
// They belong to the entry until Forget runs, including on a refill or display
// change. Spread the first switch over pictures just like uploading the files.
void RequestLater() {
    unsigned bytes = 0;
    for (int i = 0; i < 8 && bytes < kMostInARow && !g.later.empty(); ++i) {
        auto first = g.later.begin();
        Later item = std::move(first->second);
        g.later.erase(first);
        Job& job = item.job;
        bytes += unsigned(job.w * job.h * 4);
        try {
            job.little.resize(size_t(job.w) * job.h);
            bool ok = true;
            for (const auto& p : item.entry->pieces) {
                if (!Read(p.own, std::min(p.w, job.w - p.x), std::min(p.h, job.h - p.y),
                          job.little.data() + size_t(p.y) * job.w + p.x, job.w)) { ok = false; break; }
            }
            if (ok) Queue(std::move(job));
            else ++g.counts.unreadable;
        } catch (...) { ++g.counts.refused; }
    }
}

void Forget(void* data) {
    widescreen::Dropped(data);
    const auto e = g.entries.find(data);
    if (e == g.entries.end()) return;
    g.later.erase(e->second.id);
    for (const Piece& p : e->second.pieces) {
        const auto o = g.ours.find(p.own);
        if (o != g.ours.end() && o->second.edges == p.edges && o->second.large == p.large) g.ours.erase(o);
        if (p.edges) { p.edges->Release(); --g.counts.edges; }
        if (p.large) p.large->Release();
    }
    if (e->second.bytes) --g.counts.larger;
    g.counts.bytes -= e->second.bytes;
    g.entries.erase(e);
}

void Filled(void* data, void* image, IDirectDraw7* draw) {
    Forget(data);
    const uint8_t *first = At<uint8_t*>(data, 4), *end = At<uint8_t*>(data, 8);
    const int w = At<int>(image, 0x24), h = At<int>(image, 0x28), pw = At<int>(data, 0x24), ph = At<int>(data, 0x28), across = At<int>(data, 0x1C);
    if (!first || end <= first || w <= 0 || h <= 0 || w > 4096 || h > 4096 || pw <= 0 || ph <= 0 || across <= 0 || !draw) return;
    if (!At<int>(data, 0x3C)) return;           // the game could not make them
    // Register first so hFill can free any completed pieces on an allocation failure.
    Entry& entry = g.entries[data];
    entry = {++g.lastId, {}, draw, 0};
    const std::string known = GameName(image);
    const bool wide = widescreen::g_beside > 0, sharp = !g.folder.empty() && !known.empty();
    Texels whole(wide || (sharp && g.show) ? size_t(w) * h : 0);
    const int n = int((end - first) / 12);
    entry.pieces.reserve(n);
    for (int i = 0; i < n; ++i) {
        void* piece = const_cast<uint8_t*>(first) + 12 * i;
        Piece p = {At<IDirectDrawSurface7*>(piece, 0), nullptr, nullptr, i % across * pw, i / across * ph, At<int>(piece, 4), At<int>(piece, 8)};
        if (!p.own || p.w <= 0 || p.h <= 0 || p.x >= w || p.y >= h) { Forget(data); return; }
        Texels own(size_t(p.w) * p.h);
        if (!Read(p.own, p.w, p.h, own.data(), p.w)) { ++g.counts.unreadable; Forget(data); return; }
        if (!whole.empty()) for (int y = 0; y < std::min(p.h, h - p.y); ++y)
            memcpy(&whole[size_t(p.y + y) * w + p.x], &own[size_t(y) * p.w], size_t(std::min(p.w, w - p.x)) * 4);
        if (SpreadEdges(own, p.w, p.h)) p.edges = Make(draw, p.w, p.h, own.data(), p.w);
        entry.pieces.push_back(p);
        if (p.edges) { ++g.counts.edges; g.ours[p.own] = {p.edges, nullptr}; }
    }
    if (wide) {
        std::vector<widescreen::Piece> seen;
        seen.reserve(entry.pieces.size());
        for (const Piece& p : entry.pieces) seen.push_back({p.own, p.x, p.y});
        widescreen::Filled(data, image, known, w, h, whole.data(), seen.data(), int(seen.size()), draw);
    }
    if (sharp) {
        if (g.show) Queue({entry.id, known, w, h, std::move(whole)});
        else g.later.emplace(entry.id, Later{&entry, {entry.id, known, w, h, {}}});
    }
}

void Use(Done& d) {
    --g.counts.waiting;
    const auto found = std::find_if(g.entries.begin(), g.entries.end(), [&](const auto& e) { return e.second.id == d.id; });
    if (found == g.entries.end()) return;                               // dropped or filled again meanwhile
    if (d.problem) {
        if (!strcmp(d.problem, "missing")) ++g.counts.missing;
        else Refuse(d.name, d.problem);
        return;
    }
    Entry& e = found->second;
    unsigned bytes = 0;
    for (const Piece& p : e.pieces) bytes += unsigned(p.w * p.h * 4) * d.scale * d.scale;
    if (g.counts.bytes + bytes > kMostBytes) { if (!g.counts.noRoom++) Tell("%u MB are full, %s and others stay the game's", kMostBytes >> 20, d.name.c_str()); return; }
    std::vector<IDirectDrawSurface7*> made;
    // Reserve all bookkeeping before taking ownership of any surfaces.
    made.reserve(e.pieces.size());
    for (const Piece& p : e.pieces) g.ours.try_emplace(p.own, Ours{p.edges, nullptr});
    const int s = d.scale, w = d.w * s, h = d.h * s;
    for (const Piece& p : e.pieces) {
        const int pw = p.w * s, ph = p.h * s;
        const int x = p.x * s, y = p.y * s;
        made.push_back(Make(e.draw, pw, ph, d.large.data() + size_t(y) * w + x, w, std::min(w - x, pw), std::min(h - y, ph)));
        if (made.back()) continue;
        for (IDirectDrawSurface7*& m : made) Free(m);
        Refuse(d.name, "the graphics card took no texture of that size");
        return;
    }
    for (size_t i = 0; i < made.size(); ++i) {
        Piece& p = e.pieces[i];
        p.large = made[i];
        g.ours[p.own] = {p.edges, p.large};
    }
    e.bytes = bytes;
    g.counts.bytes += bytes;
    ++g.counts.larger;
}

void(__fastcall* oFill)(void*, void*, void*, void*, void*) = nullptr;
void __fastcall hFill(void* data, void*, void* image, void* device, void* draw) {
    oFill(data, nullptr, image, device, draw);
    if (!g.device || device != g.device) { Forget(data); return; }
    try { Filled(data, image, static_cast<IDirectDraw7*>(draw)); } catch (...) { Forget(data); }
}
void(__fastcall* oDrop)(void*, void*) = nullptr;
void __fastcall hDrop(void* data, void*) {
    Forget(data);
    oDrop(data, nullptr);
}

const std::pair<uint32_t, std::pair<void*, void**>> kHooks[] = {
    {kFill, {reinterpret_cast<void*>(&hFill), reinterpret_cast<void**>(&oFill)}},
    {kDrop, {reinterpret_cast<void*>(&hDrop), reinterpret_cast<void**>(&oDrop)}},
};

} // namespace

bool Install(const std::wstring& folder, std::string& error) {
    if (g.installed) return true;
    for (const Signature& s : kSignatures) {
        if (!memcmp(reinterpret_cast<const void*>(s.address), s.bytes, kSignatureSize)) continue;
        char text[80];
        wsprintfA(text, "Peggle's code is different from version 1.01 (at %X).", s.address);
        error = text;
        return false;
    }
    const DWORD kind = folder.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(folder.c_str());
    const bool show = g.show;
    g = State();
    g.show = show;
    if (kind != INVALID_FILE_ATTRIBUTES && (kind & FILE_ATTRIBUTE_DIRECTORY)) g.folder = folder;
    const MH_STATUS init = MH_Initialize();
    MH_STATUS status = init == MH_ERROR_ALREADY_INITIALIZED ? MH_OK : init;
    for (const auto& h : kHooks) {
        if (status == MH_OK) status = MH_CreateHook(reinterpret_cast<void*>(h.first), h.second.first, h.second.second);
        if (status == MH_OK) status = MH_QueueEnableHook(reinterpret_cast<void*>(h.first));
    }
    if (status == MH_OK) status = MH_ApplyQueued();
    g.installed = true;
    if (status == MH_OK) {
        g.news = g.folder.empty() ? "larger pictures: no folder with any, the game's own are used\n" : "larger pictures: looked for in our folder\n";
        return true;
    }
    Uninstall();
    error = std::string("Peggle could not be hooked: ") + MH_StatusToString(status);
    return false;
}

void Uninstall() {
    if (!g.installed) return;
    for (const auto& h : kHooks) { MH_DisableHook(reinterpret_cast<void*>(h.first)); MH_RemoveHook(reinterpret_cast<void*>(h.first)); }
    while (!g.entries.empty()) Forget(g.entries.begin()->first);
    g.installed = false;
}

// The counts are about one display: a new one has new textures.
void SetDevice(void* device) {
    g.device = device;
    if (!device) return;
    Counts now;
    now.waiting = g.counts.waiting; now.larger = g.counts.larger; now.edges = g.counts.edges; now.bytes = g.counts.bytes;
    g.counts = now;
    g.last = 0;
}
void Show(bool larger) { g.show = larger; }
bool HaveFiles(const std::wstring& folder) {
    for (int scale : kScales) {
        const DWORD kind = GetFileAttributesW((folder + L"\\" + std::to_wstring(scale) + L"x").c_str());
        if (kind != INVALID_FILE_ATTRIBUTES && (kind & FILE_ATTRIBUTE_DIRECTORY)) return true;
    }
    return false;
}

IDirectDrawSurface7* For(IDirectDrawSurface7* own) {
    const auto o = g.ours.find(own);
    if (o == g.ours.end()) return nullptr;
    return g.show && o->second.large ? o->second.large : o->second.edges;
}

void BeforePicture() {
    Measure();
    if (g.show && !g.later.empty()) RequestLater();
    if (!g.counts.waiting) return;
    Shared& s = Common();
    for (unsigned bytes = 0; bytes < kMostInARow;) {
        Done d;
        {
            std::unique_lock<std::mutex> lock(s.lock, std::try_to_lock);
            if (!lock || s.done.empty()) return;
            d = std::move(s.done.front().result);
            s.done.pop_front();
            s.unused -= d.large.size() * 4;
            s.work.notify_one();
        }
        bytes += unsigned(d.large.size() * 4) + 1;
        try { Use(d); } catch (...) { Refuse(d.name, "not enough memory"); }
    }
}

Counts Now() {
    Counts counts = g.counts;
    if (g.show) counts.waiting += int(g.later.size());
    return counts;
}
bool ReadPicture(const std::wstring& path, int& w, int& h, std::vector<uint32_t>& t) {
    static thread_local IWICImagingFactory* const wic = Reader();
    return wic && ReadPng(wic, path, w, h, t);
}
IDirectDrawSurface7* MakeTexture(IDirectDraw7* draw, int w, int h, const uint32_t* from, int stride) { return Make(draw, w, h, from, stride); }
std::string News() { return std::exchange(g.news, std::string()); }
void Wait() {
    while (Now().waiting) { BeforePicture(); Sleep(1); }
}

} // namespace bigpictures
} // namespace pvp
