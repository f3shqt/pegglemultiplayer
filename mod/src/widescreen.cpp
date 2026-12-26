// See widescreen.h. The game's part, read in its code (1.01):
// - 549520 draws a widget and what is in it: every screen, dialog and button goes through it.
//   Widget: +14 the one it is in, +30, +34 its place there, +38, +3C its size.
// - 425290 draws a level: background, pegs, balls, then 447F60 the panels around the board (made of
//   five pictures that the game puts together itself, and what moves on them), 4417B0 the number of
//   balls and the free ball lights, 441230 the banner of a power.
// - 4A8C00 draws the main menu: sky, the turning sunrise, sun, hill, and the rest.
// - 4CCFD0 writes a text. Graphics: +8 where 0 is, +20 what may be drawn on, +40 the font.
// - 53E3F0 turns a place of the window into one of the game's picture. 407880 is the x at which the
//   aim looks: the last one the widgets were told (app +320 +E0), counted from the board's edge.
#define NOMINMAX
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>

#include <MinHook.h>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <list>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "bigpictures.h"
#include "frame_art.h"
#include "picture_request.h"
#include "widescreen.h"

namespace pvp {
namespace widescreen {
namespace {

template <class T> T& At(void* p, size_t offset) { return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + offset); }

constexpr uint32_t kAppPtr = 0x687394;
constexpr uint32_t kDrawWidget = 0x549520, kDrawBoard = 0x425290, kDrawPanels = 0x447F60, kDrawBalls = 0x4417B0, kDrawBanner = 0x441230, kDrawMenu = 0x4A8C00;
constexpr uint32_t kDrawText = 0x4CCFD0, kPlaceMouse = 0x53E3F0, kAimX = 0x407880;
struct Signature { uint32_t address; const char* bytes; };
constexpr size_t kSignatureSize = 16;
const Signature kSignatures[] = {
    {kDrawWidget, "\x55\x8B\xEC\x6A\xFF\x68\xB3\xE8\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kDrawBoard, "\x55\x8B\xEC\x6A\xFF\x68\x76\xFC\x5B\x00\x64\xA1\x00\x00\x00\x00"},
    {kDrawPanels, "\x55\x8B\xEC\x83\xEC\x30\x53\x56\x57\x8B\xF9\x8B\x47\x08\x8B\x88"},
    {kDrawBalls, "\x55\x8B\xEC\x6A\xFF\x68\xE8\x0F\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kDrawBanner, "\x55\x8B\xEC\x6A\xFF\x68\xF8\x47\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kDrawMenu, "\x55\x8B\xEC\x6A\xFF\x68\xBB\x51\x5C\x00\x64\xA1\x00\x00\x00\x00"},
    {kDrawText, "\x55\x8B\xEC\x8B\xC1\x83\x78\x40\x00\x74\x21\x8B\x48\x40\x8B\x11"},
    {kPlaceMouse, "\x55\x8B\xEC\x56\x8B\xB1\xD4\x00\x00\x00\x85\xF6\x74\x49\x83\xB9"},
    {kAimX, "\xA1\x94\x73\x68\x00\x8B\x88\x20\x03\x00\x00\x8B\x91\xE0\x00\x00"},
};
// The screens by their tables of functions.
constexpr uint32_t kBoard = 0x5D76F4, kMainMenu = 0x5FA4FC, kHelp = 0x5F9A44;
constexpr uint32_t kAdventure = 0x5F2A24, kSelect = 0x5F9CC4, kTrophies = 0x5FCD8C, kLevelScreen = 0x650040;
constexpr uint32_t kOtherScreens[] = {kAdventure, 0x5F4584, 0x5F6A14, kSelect, kTrophies, 0x606E84};     // adventure, story, offer, levels, trophies, loading

constexpr float kWidth = 800, kHeight = 600;
constexpr float kEdge = -0.5f;                  // the picture begins half a pixel before 0 for the card
constexpr float kFar = 1e6f;
constexpr double kMostDifference = 20;          // of 255, on average
constexpr DWORD kFadeMs = 250;                  // from the blurred picture to the wide one

// ---- the places in a level, measured in the game's own pictures
constexpr float kBoardLeft = 78.3f, kBoardRight = 721.7f, kBoardTop = 52, kBoardBottom = 592;
constexpr float kRail = 7.2f;                   // as wide as the one we draw beside the board
constexpr float kPanel = 88;                    // of the pictures left and right

using Texels = std::vector<uint32_t>;
enum Kind { Other, Level, Loading, Menu, End, Full, FrameLeft, FrameRight, FrameEnds, MenuTop, MenuBottom, Help, HelpButton, BoardShadow };
const struct { const char* name; Kind kind; } kNames[] = {
    {"images/loading/loaderback", Loading}, {"images/mainmenu/background", Menu}, {"images/story/theend", End},
    {"images/screenframeleft", FrameLeft}, {"images/screenframeright", FrameRight}, {"images/screenframetop", FrameEnds}, {"images/screenframebottom", FrameEnds},
    {"images/mainmenu/mmleft", FrameLeft}, {"images/mainmenu/mmright", FrameRight}, {"images/mainmenu/mmtop", MenuTop}, {"images/mainmenu/mmbottom", MenuBottom},
    {"images/help/helpscreen", Help}, {"images/help/buttonoverlay", HelpButton}, {"images/interface/backshadow", BoardShadow}};

// A picture cut into textures that every card takes, each with a border of one texel for smoothing.
struct Tile { IDirectDrawSurface7* texture; int x, y, w, h, tw, th; };
struct Sheet { std::vector<Tile> tiles; };
constexpr int kTile = 512, kInner = kTile - 2;
constexpr int kInside = 24, kPad = 32;          // texels of the game's part that we keep, and mirrored ones outside

struct View { float ax = 0, bx = 0, ay = 0, by = 0; uint32_t color = 0xFFFFFFFF; };     // place = a * texel of the game's picture + b
struct Entry {
    unsigned id = 0;
    Kind kind = Other;
    const void* image = nullptr;                // identity only; never dereferenced
    std::string name;
    int w = 0, h = 0;
    IDirectDraw7* draw = nullptr;
    std::vector<std::pair<IDirectDrawSurface7*, POINT>> pieces;
    Sheet blurred, left, right;
    Sheet middle;                               // a level: the game's part of the wide picture, sharp and in one piece with the sides
    Sheet leftOver, rightOver;                  // the main menu: only what is in front of the sunrise
    float leftFrom = 0, rightFrom = 0;          // texel 0 of a sheet, in texels of the game's picture
    float top = 0;
    DWORD ready = 0;                            // when the wide picture came, 0: there is none
    bool waiting = false, showedFallback = false;
    float menuStrength = 0;                    // one value for both the sky and the foreground
    Texels sample;                             // for checking a picture read before its first use
    View view;
};
struct Crop { int x, y, w, h; };                // the part of the game's picture that is in the middle of the file
struct Job { unsigned id; std::string name; Kind kind; std::wstring path; int w, h; Texels little; };
struct Done {
    unsigned id = 0;
    std::string name;
    Texels left, right, middle, leftOver, rightOver, sample;
    int mw = 0, lw = 0, rw = 0, h = 0;
    float leftFrom = 0, rightFrom = 0, top = 0;
    const char* problem = nullptr;
};
struct Ahead { unsigned id = 0; Done picture; };
using Request = PictureRequest<Job, Done>;

struct State {
    bool installed = false, want = true, wantClassic = false;
    bool classic = false;                       // actual style until the next display change
    Sheet frame;
    bool frameTried = false;
    const void* panelImage = nullptr;           // only inside the drawing of a supported screen
    std::unordered_map<std::string, std::wstring> files;
    std::unordered_map<void*, Entry> entries;   // by the game's texture data
    std::unordered_map<IDirectDrawSurface7*, std::pair<void*, POINT>> surfaces;
    IDirect3DDevice7* device = nullptr;
    float fx = 1, fy = 1, margin = 0;
    unsigned lastId = 0;
    int waiting = 0;
    bool primed = false;
    Ahead firstLoading, firstMenu;
    void *level = nullptr, *loading = nullptr, *menu = nullptr;     // the entries drawn last
    bool painting = false, sidesDue = false, middleDue = false, skyDue = false;
    bool mainMenu = false;                      // it is being drawn; the pool table over it has the same sky
    int panels = 0, board = 0;                  // inside the game's routines for them
    bool text = false;
    float textMove = 0, widget = 0;
    uint32_t screen = 0;                        // what was drawn last
    void* screenObject = nullptr;
    int sentX = 0, trueX = 0;
    Way way;
    Counts counts;
    std::set<std::string> named;
    std::string news;
} g;

struct Shared {                                 // with the reading thread; never freed, it runs until the game ends
    std::mutex lock;
    std::condition_variable work;
    std::list<Request> jobs, done;
    bool started = false;
}& Common() { static Shared* s = new Shared; return *s; }

void Tell(const char* format, ...) {
    char line[300];
    va_list args;
    va_start(args, format);
    _vsnprintf_s(line, _TRUNCATE, format, args);
    va_end(args);
    g.news += "widescreen: ";
    g.news += line;
    g.news += '\n';
}

template <class T> struct Set {                 // a value for as long as this lives
    T& at; T was;
    Set(T& a, T now) : at(a), was(std::exchange(a, now)) {}
    ~Set() { at = was; }
};

bool On() { return g.device && g.margin > 0 && !g.classic; }

// ------------------------------------------------------------- the files
Crop CropOf(Kind kind, int w, int h) {
    if (kind == Loading) return {12, 12, 776, 576};             // the game's picture has only the sky, the hill is another one
    if (kind == Menu) return {0, 4, 541, 525};
    return {0, 0, w, h};
}

// What of the main menu's sides is in front of the sunrise: on the left the hill, whose edge is where the green
// begins; on the right all that is low, for the sunrise does not get there.
void InFront(Done& d) {
    d.leftOver = d.left;
    d.rightOver = d.right;
    const auto green = [](uint32_t p) { return int(p >> 8 & 255) - int(p & 255); };
    std::vector<int> edge(size_t(d.lw), d.h);
    for (int x = 0; x < d.lw; ++x) for (int y = d.h / 3, run = 0; y < d.h; ++y) {
        run = green(d.left[size_t(y) * d.lw + x]) > 0 ? run + 1 : 0;
        if (run == 10) { edge[size_t(x)] = y - 9; break; }
    }
    for (int x = 0; x < d.lw; ++x) {            // the middle one of its neighbours: a blade of grass or a flower is no hill
        int near_[21], n = 0;
        for (int i = -10; i <= 10; ++i) near_[n++] = edge[size_t(std::min(std::max(x + i, 0), d.lw - 1))];
        std::nth_element(near_, near_ + 10, near_ + 21);
        for (int y = 0; y < d.h; ++y) {
            uint32_t& p = d.leftOver[size_t(y) * d.lw + x];
            const float seen = std::min(std::max((float(green(p)) + 30) / 50, 0.0f), 1.0f), deep = float(y - near_[10]);
            const float a = deep < -24 ? 0 : deep > 40 ? 1 : std::max(seen, std::min(std::max((deep - 10) / 30, 0.0f), 1.0f));
            p = (p & 0xFFFFFF) | uint32_t(a * 255 + 0.5f) << 24;
        }
    }
    const float from = float(d.h) * 0.69f, to = float(d.h) * 0.75f;
    for (int y = 0; y < d.h; ++y) for (int x = 0; x < d.rw; ++x) {
        uint32_t& p = d.rightOver[size_t(y) * d.rw + x];
        p = (p & 0xFFFFFF) | uint32_t(std::min(std::max((float(y) - from) / (to - from), 0.0f), 1.0f) * 255 + 0.5f) << 24;
    }
}

// Read the wide sky while the game loads. It must still match the game's
// own picture when that arrives. Only keep the same sparse sample we normally
// compare, not a second copy of a full-screen image.
constexpr int kRim = 8, kSkyEnd = 200;
template <class F> void Samples(Crop c, int last, F pixel) {
    for (int y = c.y + kRim; y < last; y += 2)
        for (int x = c.x + kRim; x < c.x + c.w - kRim; x += 2) pixel(x, y);
}
struct Match {
    double sum = 0;
    int n = 0;
    void Add(uint32_t little, uint32_t large) {
        if (little >> 24 < 255) return;
        int worst = 0;
        for (int s = 0; s < 24; s += 8) worst = std::max(worst, std::abs(int(little >> s & 255) - int(large >> s & 255)));
        sum += worst;
        ++n;
    }
    bool Good() const { return n >= 1000 && sum / n <= kMostDifference; }
};
bool SameSky(const Texels& original, const Texels& large) {
    if (original.size() != large.size()) return false;
    Match match;
    for (size_t i = 0; i < original.size(); ++i) match.Add(original[i], large[i]);
    return match.Good();
}

const char* Cut(const Job& job, int w, int h, const Texels& t, Done& d) {
    const Crop c = CropOf(job.kind, job.w, job.h);
    const int beside = (w - 2 * c.w) / 2;
    if (h != 2 * c.h || w < 2 * c.w || w > h * 9 / 5) return "the file has another size";
    const bool sky = job.kind == Loading || job.kind == Menu, early = sky && job.little.empty();
    if (!early && (job.w < c.x + c.w || job.little.empty())) return "the game's picture is too small";
    const int last = sky ? kSkyEnd : c.y + c.h - kRim;
    Match match;
    Samples(c, early ? last : std::min(last, job.h), [&](int x, int y) {
        const uint32_t* at = &t[size_t(2 * (y - c.y)) * w + beside + 2 * (x - c.x)];
        uint32_t large = 0;
        for (int s = 0; s < 24; s += 8)
            large |= ((at[0] >> s & 255) + (at[1] >> s & 255) + (at[w] >> s & 255) + (at[w + 1] >> s & 255) + 2) / 4 << s;
        if (early) d.sample.push_back(large);
        else match.Add(job.little[size_t(y) * job.w + x], large);
    });
    if (!early && !match.Good()) return "the file shows something else";
    d.h = h;
    d.top = float(c.y);
    d.lw = d.rw = kPad + beside + kInside;
    d.left.resize(size_t(d.lw) * h);
    d.right.resize(size_t(d.rw) * h);
    for (int y = 0; y < h; ++y) for (int x = 0; x < d.lw; ++x) {
        const uint32_t* row = &t[size_t(y) * w];
        const int l = std::abs(x - kPad), r = w - beside - kInside + x;
        d.left[size_t(y) * d.lw + x] = row[std::min(l, w - 1)] | 0xFF000000;
        d.right[size_t(y) * d.rw + x] = row[std::max(0, r < w ? r : 2 * (w - 1) - r)] | 0xFF000000;
    }
    if (job.kind == Level) {
        d.mw = 2 * c.w;
        d.middle.resize(size_t(d.mw) * h);
        for (int y = 0; y < h; ++y) for (int x = 0; x < d.mw; ++x) d.middle[size_t(y) * d.mw + x] = t[size_t(y) * w + beside + x] | 0xFF000000;
    }
    if (job.kind == Menu) InFront(d);
    d.leftFrom = float(c.x) - float(beside + kPad) / 2;
    d.rightFrom = float(c.x + c.w) - float(kInside) / 2;
    return nullptr;
}

void ReadFiles() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    Shared& s = Common();
    std::unique_lock<std::mutex> lock(s.lock);
    for (;;) {
        s.work.wait(lock, [&] { return !s.jobs.empty(); });
        Request& request = s.jobs.front(); // one reader, other threads only append jobs
        lock.unlock();
        request.Read([](const Job& job, Done& d) {
            Texels t;
            int w = 0, h = 0;
            if (!bigpictures::ReadPicture(job.path, w, h, t)) d.problem = "the file could not be read";
            else d.problem = Cut(job, w, h, t, d);
        });
        lock.lock();
        s.done.splice(s.done.end(), s.jobs, s.jobs.begin());
    }
}

void Queue(Job job) {
    Shared& s = Common();
    std::lock_guard<std::mutex> lock(s.lock);
    if (!s.started) { std::thread(ReadFiles).detach(); s.started = true; }
    s.jobs.push_back({std::move(job), {}});
    ++g.waiting;
    s.work.notify_one();
}

void Prime() {
    if (!Wanted() || Classic() || g.primed) return;
    g.primed = true;
    const auto request = [](Ahead& ahead, const char* key, Kind kind) {
        const auto file = g.files.find(key);
        if (file == g.files.end()) return;
        const unsigned id = ++g.lastId;
        Queue({id, key, kind, file->second, 0, 0, {}});
        ahead.id = id;
    };
    try {
        request(g.firstLoading, "loading-screen", Loading);
        request(g.firstMenu, "main-menu", Menu);
    } catch (...) {}                           // the ordinary path can still read on demand
}

// ------------------------------------------------------------- our pictures on the card
void Free(Sheet& s) { for (Tile& t : s.tiles) if (t.texture) t.texture->Release(); s.tiles.clear(); }
void FreeWide(Entry& entry) { for (Sheet* s : {&entry.left, &entry.right, &entry.middle, &entry.leftOver, &entry.rightOver}) Free(*s); }
void Free(Entry& entry) { FreeWide(entry); Free(entry.blurred); }

// A short final row or column still needs a texel of padding on both
// ends. Use powers of two so normalization keeps the same texel centers.
int Extent(int pixels, DWORD minimum) {
    int n = 64;
    while (n < kTile && (n < pixels + 2 || DWORD(n) < minimum)) n *= 2;
    return n;
}

IDirectDrawSurface7* MakeTile(IDirectDraw7* draw, const Texels& image, int w, int h,
                              int x, int y, int tw, int th, Texels& scratch) {
    const int from = std::max(0, x - 1), pad = x == 0 ? 1 : 0;
    const int count = std::min(w - from, tw - pad);
    for (int j = 0; j < th; ++j) {
        const auto* row = image.data() + size_t(std::clamp(y + j - 1, 0, h - 1)) * w + from;
        auto* to = scratch.data() + size_t(j) * tw;
        if (pad) to[0] = row[0];
        memcpy(to + pad, row, size_t(count) * 4);
        std::fill(to + pad + count, to + tw, row[count - 1]);
    }
    return bigpictures::MakeTexture(draw, tw, th, scratch.data(), tw);
}

bool Make(IDirectDraw7* draw, const Texels& t, int w, int h, Sheet& sheet) {
    D3DDEVICEDESC7 caps{};
    const bool known = g.device && SUCCEEDED(g.device->GetCaps(&caps));
    const int aspect = (caps.dpcTriCaps.dwTextureCaps & D3DPTEXTURECAPS_SQUAREONLY) ? 1 :
                       int(std::clamp<DWORD>(caps.dwMaxTextureAspectRatio, 1, 8));
    sheet.tiles.reserve(size_t((w + kInner - 1) / kInner) * ((h + kInner - 1) / kInner));
    Texels scratch(size_t(kTile) * kTile);
    for (int ty = 0; ty < h; ty += kInner) for (int tx = 0; tx < w; tx += kInner) {
        const int width = std::min(kInner, w - tx), height = std::min(kInner, h - ty);
        int tw = known ? Extent(width, caps.dwMinTextureWidth) : kTile;
        int th = known ? Extent(height, caps.dwMinTextureHeight) : kTile;
        while (tw * aspect < th) tw *= 2;
        while (th * aspect < tw) th *= 2;
        auto* texture = MakeTile(draw, t, w, h, tx, ty, tw, th, scratch);
        if (!texture && (tw != kTile || th != kTile)) {
            tw = th = kTile;
            texture = MakeTile(draw, t, w, h, tx, ty, tw, th, scratch);
        }
        if (!texture) { Free(sheet); return false; }
        sheet.tiles.push_back({texture, tx, ty, width, height, tw, th});
    }
    return true;
}

// The picture at 64x64, smoothed until nothing in it can be told apart. `bright`: one color for all of
// it, for which what is dark counts for little (the black windows of a frame).
constexpr int kSmall = 64;
bool Blur(IDirectDraw7* draw, const uint32_t* t, int w, int h, bool bright, Sheet& sheet) {
    std::vector<float> c(kSmall * kSmall * 3), n(c.size());
    for (int y = 0; y < kSmall; ++y) for (int x = 0; x < kSmall; ++x) {
        float sum[4] = {};
        for (int j = y * h / kSmall; j < (y + 1) * h / kSmall; j += 2) for (int i = x * w / kSmall; i < (x + 1) * w / kSmall; i += 2) {
            const uint32_t p = t[size_t(j) * w + i];
            float a = float(p >> 24);
            if (bright) { const float most = float(std::max({p & 255, p >> 8 & 255, p >> 16 & 255})); a *= most * most; }
            for (int k = 0; k < 3; ++k) sum[k] += float(p >> 8 * k & 255) * a;
            sum[3] += a;
        }
        for (int k = 0; k < 3; ++k) c[(y * kSmall + x) * 3 + k] = sum[3] > 0 ? sum[k] / sum[3] : 0;
    }
    for (int pass = 0; pass < 6; ++pass) {      // six runs of a box of five, first across, then down
        const int dx = pass % 2 ? 0 : 1, dy = 1 - dx;
        for (int y = 0; y < kSmall; ++y) for (int x = 0; x < kSmall; ++x) for (int k = 0; k < 3; ++k) {
            float sum = 0;
            for (int d = -2; d <= 2; ++d) {
                const int i = std::min(std::max(x + d * dx, 0), kSmall - 1), j = std::min(std::max(y + d * dy, 0), kSmall - 1);
                sum += c[(j * kSmall + i) * 3 + k];
            }
            n[(y * kSmall + x) * 3 + k] = sum / 5;
        }
        c.swap(n);
    }
    if (bright) for (int k = 0; k < 3; ++k) {       // and only one color, a little darker toward the bottom
        float sum = 0;
        for (size_t i = k; i < c.size(); i += 3) sum += c[i];
        for (int y = 0; y < kSmall; ++y) for (int x = 0; x < kSmall; ++x)
            c[(y * kSmall + x) * 3 + k] = std::min(255.0f, sum / (kSmall * kSmall) * (1.3f - 0.6f * float(y) / kSmall));
    }
    Texels out(kSmall * kSmall);
    for (size_t i = 0; i < out.size(); ++i) out[i] = 0xFF000000 | uint32_t(c[i * 3 + 2]) << 16 | uint32_t(c[i * 3 + 1]) << 8 | uint32_t(c[i * 3]);
    sheet.tiles.reserve(1);
    IDirectDrawSurface7* texture = bigpictures::MakeTexture(draw, kSmall, kSmall, out.data(), kSmall);
    if (!texture) return false;
    sheet.tiles.push_back({texture, 0, 0, kSmall, kSmall, kSmall, kSmall});
    return true;
}

void Use(Done& d) {
    const auto found = std::find_if(g.entries.begin(), g.entries.end(), [&](const auto& e) { return e.second.id == d.id; });
    if (found == g.entries.end()) return;      // the game dropped it
    Entry& e = found->second;
    e.waiting = false;
    if (!d.problem && !d.sample.empty() && !SameSky(e.sample, d.sample)) d.problem = "the file shows something else";
    Texels().swap(e.sample);
    if (!d.problem) {
        try {
            if (Make(e.draw, d.left, d.lw, d.h, e.left) && Make(e.draw, d.right, d.rw, d.h, e.right)) {
                // Without these it still works, as with a picture in three parts.
                if (d.mw) Make(e.draw, d.middle, d.mw, d.h, e.middle);
                if (!d.leftOver.empty() && Make(e.draw, d.leftOver, d.lw, d.h, e.leftOver) && !Make(e.draw, d.rightOver, d.rw, d.h, e.rightOver)) Free(e.leftOver);
                e.leftFrom = d.leftFrom;
                e.rightFrom = d.rightFrom;
                e.top = d.top;
                e.ready = std::max<DWORD>(GetTickCount(), 1);
                ++g.counts.read;
                return;
            }
            Free(e.left);
            d.problem = "the graphics card took no texture of that size";
        } catch (...) {
            FreeWide(e);
            d.problem = "not enough memory";
        }
    }
    if (!d.problem) return;
    ++g.counts.refused;
    try { if (g.named.insert(d.name).second) Tell("%s is not used: %s", d.name.c_str(), d.problem); }
    catch (...) {} // the original background is still available
}

void Take() {
    if (!g.waiting) return;
    Shared& s = Common();
    for (;;) {
        Done d;
        {
            std::unique_lock<std::mutex> lock(s.lock, std::try_to_lock);
            if (!lock || s.done.empty()) return;
            d = std::move(s.done.front().result);
            s.done.pop_front();
        }
        --g.waiting;
        if (d.id == g.firstLoading.id) g.firstLoading.picture = std::move(d);
        else if (d.id == g.firstMenu.id) g.firstMenu.picture = std::move(d);
        else Use(d);
    }
}

// ------------------------------------------------------------- drawing beside the game's picture
struct Map { float a, b; float operator()(float v) const { return a * v + b; } };   // from texels to places
float Smooth(float from, float to, float v) { const float t = std::min(std::max((v - from) / (to - from), 0.0f), 1.0f); return t * t * (3 - 2 * t); }
uint32_t Shade(uint32_t color, float light, float alpha = 1) {
    uint32_t out = uint32_t(std::min(std::max(alpha, 0.0f), 1.0f) * float(color >> 24) + 0.5f) << 24;
    for (int s = 0; s < 24; s += 8) out |= uint32_t(std::min(255.0f, float(color >> s & 255) * light + 0.5f)) << s;
    return out;
}

// All that we change on the device, put back as it was: the game remembers what it has set.
class Canvas {
public:
    Canvas() : painting_(g.painting, true), d_(g.device) {
        for (size_t i = 0; i < std::size(kStates); ++i) d_->GetRenderState(kStates[i], &states_[i]);
        for (size_t i = 0; i < std::size(kStages); ++i) d_->GetTextureStageState(0, kStages[i], &stages_[i]);
        d_->GetTexture(0, &texture_);
        d_->SetRenderState(D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
        d_->SetRenderState(D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA);
        d_->SetRenderState(D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA);
        d_->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        d_->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        d_->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        d_->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
        d_->SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTFG_LINEAR);
        d_->SetTextureStageState(0, D3DTSS_MINFILTER, D3DTFN_LINEAR);
    }
    ~Canvas() {
        for (size_t i = 0; i < std::size(kStates); ++i) d_->SetRenderState(kStates[i], states_[i]);
        for (size_t i = 0; i < std::size(kStages); ++i) d_->SetTextureStageState(0, kStages[i], stages_[i]);
        d_->SetTexture(0, texture_);
        if (texture_) texture_->Release();
    }
    // Everything between the first and the last of `xs` and of `ys` (places of the game, in order), with
    // the color of `color(x, y)` at each of them and evenly between them.
    template <class F> void Fill(const std::vector<float>& xs, const std::vector<float>& ys, F color) {
        Set2(nullptr);
        std::vector<Corner> list;
        for (size_t j = 0; j + 1 < ys.size(); ++j) for (size_t i = 0; i + 1 < xs.size(); ++i)
            Cell(list, xs[i], ys[j], xs[i + 1], ys[j + 1], 0, 0, 0, 0, color(xs[i], ys[j]), color(xs[i + 1], ys[j]), color(xs[i], ys[j + 1]), color(xs[i + 1], ys[j + 1]));
        Draw(list);
    }
    template <class F> void Picture(const Sheet& sheet, int border, Map mx, Map my, const std::vector<float>& xs, const std::vector<float>& ys, F color) {
        for (const Tile& t : sheet.tiles) {
            Set2(t.texture);
            const std::vector<float> cx = Cuts(xs, mx(float(t.x)), mx(float(t.x + t.w))), cy = Cuts(ys, my(float(t.y)), my(float(t.y + t.h)));
            std::vector<Corner> list;
            const auto u = [&](float x) { return ((x - mx.b) / mx.a - float(t.x) + float(border)) / float(t.tw); };
            const auto v = [&](float y) { return ((y - my.b) / my.a - float(t.y) + float(border)) / float(t.th); };
            for (size_t j = 0; j + 1 < cy.size(); ++j) for (size_t i = 0; i + 1 < cx.size(); ++i)
                Cell(list, cx[i], cy[j], cx[i + 1], cy[j + 1], u(cx[i]), v(cy[j]), u(cx[i + 1]), v(cy[j + 1]),
                     color(cx[i], cy[j]), color(cx[i + 1], cy[j]), color(cx[i], cy[j + 1]), color(cx[i + 1], cy[j + 1]));
            Draw(list);
        }
    }

private:
    static constexpr D3DRENDERSTATETYPE kStates[] = {D3DRENDERSTATE_ALPHABLENDENABLE, D3DRENDERSTATE_SRCBLEND, D3DRENDERSTATE_DESTBLEND};
    static constexpr D3DTEXTURESTAGESTATETYPE kStages[] = {D3DTSS_COLOROP, D3DTSS_COLORARG1, D3DTSS_COLORARG2, D3DTSS_ALPHAOP, D3DTSS_ALPHAARG1,
                                                           D3DTSS_ALPHAARG2, D3DTSS_MAGFILTER, D3DTSS_MINFILTER};
    void Set2(IDirectDrawSurface7* texture) {
        d_->SetTexture(0, texture);
        d_->SetTextureStageState(0, D3DTSS_COLOROP, texture ? D3DTOP_MODULATE : D3DTOP_SELECTARG2);
        d_->SetTextureStageState(0, D3DTSS_ALPHAOP, texture ? D3DTOP_MODULATE : D3DTOP_SELECTARG2);
    }
    static std::vector<float> Cuts(const std::vector<float>& all, float from, float to) {
        std::vector<float> out;
        from = std::max(from, all.front());
        to = std::min(to, all.back());
        if (from >= to) return out;
        out.push_back(from);
        for (float v : all) if (v > from && v < to) out.push_back(v);
        out.push_back(to);
        return out;
    }
    static void Cell(std::vector<Corner>& list, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
        const auto place = [](float v, float f) { return (v + 0.5f) * f - 0.5f; };
        const float l = place(x0 + g.margin, g.fx), r = place(x1 + g.margin, g.fx), t = place(y0, g.fy), o = place(y1, g.fy);
        const Corner q[4] = {{l, t, 0, 1, a, 0, u0, v0}, {r, t, 0, 1, b, 0, u1, v0}, {l, o, 0, 1, c, 0, u0, v1}, {r, o, 0, 1, d, 0, u1, v1}};
        for (int i : {0, 1, 2, 1, 3, 2}) list.push_back(q[i]);
    }
    void Draw(std::vector<Corner>& list) { if (!list.empty()) d_->DrawPrimitive(D3DPT_TRIANGLELIST, 0x1C4, list.data(), DWORD(list.size()), 0); }

    Set<bool> painting_;
    IDirect3DDevice7* d_;
    DWORD states_[3] = {}, stages_[8] = {};
    IDirectDrawSurface7* texture_ = nullptr;
};

// What lies beside the picture. `left` and `right`: where the game's own begins, seen from the edges.
// `over`: so far beyond that ours still covers the game's, fading out over the second half of it.
// `front`: only what is in front of the sunrise.
float Strength(const Entry& e) {
    if (!e.ready) return 0;
    if ((e.kind == Menu || e.kind == Loading) && !e.showedFallback) return 1;
    return std::min(1.0f, float(GetTickCount() - e.ready) / kFadeMs);
}
template <class F> void PaintBeside(Canvas& c, const Entry& e, float left, float right, float over, F light, bool front = false) {
    const float m = g.margin, end = kWidth + kEdge;
    const float strength = e.kind == Menu ? e.menuStrength : Strength(e);
    for (int side = 0; side < 2; ++side) {
        const float in = side ? right : left, out = side ? end + m : kEdge - m, sign = side ? -1.0f : 1.0f;
        const auto away = [&](float x) { return std::max((in - x) * sign, 0.0f); };          // outward from the edge
        const auto xs = [&](std::vector<float> all) { std::sort(all.begin(), all.end()); return all; };
        const auto steps = [&](bool soft) {
            std::vector<float> all = {out, in + sign * (soft ? over : 0)};
            for (float d : {40.0f, 26.0f, 17.0f, 12.0f, 8.0f, 4.0f, 0.0f}) if (d < std::fabs(in - out)) all.push_back(in - sign * d);
            if (soft && over > 0) all.push_back(in + sign * over / 2);
            all = xs(all);
            all.erase(std::unique(all.begin(), all.end()), all.end());
            return all;
        };
        const std::vector<float> ys = {kEdge, kBoardTop - 2, kBoardTop + 4, kBoardTop + 10, kBoardTop + 16, kBoardTop + 22, kHeight + kEdge};
        if (!front && strength < 1) {
            c.Fill(steps(false), {kEdge, kHeight + kEdge}, [](float, float) { return 0xFF000000; });
            const float wide = kWidth + 2 * kMostMargin;
            c.Picture(e.blurred, 0, {wide / kSmall, kEdge - kMostMargin}, {kHeight / kSmall, kEdge}, steps(false), ys,
                      [&](float x, float y) { return Shade(e.view.color | 0xFF000000, 0.62f * (0.45f + 0.55f * Smooth(0, 39, away(x))) * light(0.0f, y)); });
        }
        if (strength <= 0) continue;
        const Sheet& sheet = front ? (side ? e.rightOver : e.leftOver) : side ? e.right : e.left;
        const float from = side ? e.rightFrom : e.leftFrom;
        const Map mx = {e.view.ax / 2, e.view.ax * from + e.view.bx}, my = {e.view.ay / 2, e.view.ay * e.top + e.view.by};
        c.Picture(sheet, 1, mx, my, steps(true), ys, [&](float x, float y) {
            const float inside = (x - in) * sign, seen = over > 0 && inside > over / 2 ? 1 - (inside - over / 2) / (over / 2) : 1;
            return Shade(e.view.color | 0xFF000000, light(away(x), y), strength * seen);
        });
    }
    ++(e.ready ? g.counts.wide : g.counts.blurred);
}
constexpr auto kPlain = [](float, float) { return 1.0f; };

// The rails that the ball bounces off, where the panels were: the same profile from left to right.
void PaintRails(Canvas& c) {
    static const uint32_t across[] = {0x0A1E3C, 0x19508C, 0x3C96D7, 0x96D7FA, 0x55AFEB, 0x2878BE, 0x195596, 0x0F3C6E, 0x0A2346, 0x050F23};
    constexpr int n = int(std::size(across));
    for (const float x : {kBoardLeft - kRail, kBoardRight}) {
        const float shadow = 9, top = kBoardTop - 3;
        c.Fill({x - shadow, x}, {kBoardTop, kBoardBottom}, [&](float at, float) { return at < x ? 0u : 0x8C000000u; });
        c.Fill({x + kRail, x + kRail + shadow}, {kBoardTop, kBoardBottom}, [&](float at, float) { return at > x + kRail ? 0u : 0x8C000000u; });
        std::vector<float> xs;
        for (int i = 0; i < n; ++i) xs.push_back(x + kRail * float(i) / float(n - 1));
        c.Fill(xs, {top, kBoardBottom}, [&](float at, float) { return 0xFF000000 | across[std::min(int((at - x) / kRail * float(n - 1) + 0.5f), n - 1)]; });
    }
}

Entry* Find(void* data) { const auto e = g.entries.find(data); return e == g.entries.end() ? nullptr : &e->second; }

void PaintBoardSides() {
    g.sidesDue = false;
    Take();
    Entry* e = Find(g.level);
    Canvas c;
    const float in = kBoardLeft - kRail / 2, out = kBoardRight + kRail / 2;
    static const Entry none;
    // Covers all that the panels covered before: pegs and balls that are outside the board.
    if (!e) c.Fill({kEdge - g.margin, in}, {kEdge, kHeight + kEdge}, [](float, float) { return 0xFF000000; });
    if (!e) c.Fill({out, kWidth + kEdge + g.margin}, {kEdge, kHeight + kEdge}, [](float, float) { return 0xFF000000; });
    if (e) PaintBeside(c, *e, in, out, 0, [](float, float y) { return 0.35f + 0.65f * Smooth(kBoardTop - 2, kBoardTop + 22, y); });
    PaintRails(c);
}
// The board's own part of the wide picture, over the game's: in one piece with the sides, and as sharp.
void PaintMiddle() {
    g.middleDue = false;
    Take();
    Entry* e = Find(g.level);
    if (!e || e->middle.tiles.empty()) return;
    const float strength = Strength(*e);
    if (strength <= 0) return;
    const View& v = e->view;
    Canvas c;
    c.Picture(e->middle, 1, {v.ax / 2, v.bx}, {v.ay / 2, v.by}, {v.bx, v.ax * float(e->w) + v.bx}, {v.by, v.ay * float(e->h) + v.by},
              [&](float, float) { return Shade(v.color | 0xFF000000, 1, strength); });
}
// The main menu's sides right after its sky: the sunrise goes over them.
constexpr float kMenuLeft = 15, kMenuRight = 556;
void PaintSky() {
    g.skyDue = false;
    Take();
    Entry* e = Find(g.menu);
    if (!e) return;
    if (!e->ready) e->showedFallback = true;
    e->menuStrength = Strength(*e);
    Canvas c;
    PaintBeside(c, *e, kMenuLeft + kEdge, kMenuRight + kEdge, 10, kPlain);
}
void PaintInFront() {                           // and what is in front of it, last
    Entry* e = Find(std::exchange(g.menu, nullptr));
    // Never repaint an opaque sky on top of the turning sunrise, even if the
    // file is late or missing. Only the hill belongs in front during the fade.
    if (!e || e->menuStrength <= 0 || e->leftOver.tiles.empty() || e->rightOver.tiles.empty()) return;
    Canvas c;
    PaintBeside(c, *e, kMenuLeft + kEdge, kMenuRight + kEdge, 10, kPlain, true);
}
void PaintFrame(void*& which, float left, float right) {        // once for each time the picture in the frame was drawn
    Take();
    Entry* e = Find(std::exchange(which, nullptr));
    if (!e) return;
    if (!e->ready) e->showedFallback = true;
    Canvas c;
    PaintBeside(c, *e, left + kEdge, right + kEdge, 10, kPlain);
}

// ------------------------------------------------------------- what goes where
Way& Shift(float by) { g.way.bands = 0; g.way.move = by; return g.way; }
Way& Warp(std::initializer_list<Band> bands) {
    g.way.bands = 0;
    for (const Band& b : bands) g.way.band[g.way.bands++] = b;
    return g.way;
}
Way& Panels() {
    const float m = g.margin;
    return Warp({{580, 4, {{166.7f, 166.7f - m}, {227.8f, 227.8f}, {566.7f, 566.7f}, {594.4f, 594.4f + m}}}, {kFar, 2, {{344, 344 - m}, {389, 389 + m}}}});
}
float Side(float x, float left, float right) { return x < left ? -g.margin : x > right ? g.margin : 0; }

// Classic Frame shares its two textures with the three full-screen
// backplates. In Extended, create them on first use, once per display.
void PrepareFrame(IDirectDraw7* draw) {
    if (!g.frameTried && draw) {
        g.frameTried = true;
        // Only two ordinary textures. Neither external files nor Peggle's artwork.
        try {
            g.frame.tiles.reserve(2);
            Make(draw, frame::Paint(), frame::kWidth, frame::kHeight, g.frame);
        } catch (...) { Free(g.frame); }
    }
}

void PaintMargins(Canvas& c, uint32_t tint) {
    const float px = std::max(kMostMargin, g.margin) / frame::kSide;
    for (int side : {0, 1}) {
        const float in = kEdge + (side ? kWidth : 0);
        const std::vector<float> xs = {in - (side ? 0 : g.margin), in + (side ? g.margin : 0)};
        if (g.frame.tiles.empty()) {
            c.Fill(xs, {kEdge, 185, kHeight + kEdge}, [](float, float y) { return y == 185 ? 0xFF194675 : 0xFF07152B; });
            continue;
        }
        c.Picture(g.frame, 1, {px, in - px * (side ? frame::kWidth - frame::kSide : frame::kSide)},
                  {kHeight / frame::kHeight, kEdge}, xs, {kEdge, kHeight + kEdge}, [=](float, float) { return tint; });
    }
}

const Way* ByKind(Entry& e, IDirectDrawSurface7* texture, const POINT& piece, const Corner* c, bool upright, float x0, float x1) {
    const float m = g.margin;
    switch (e.kind) {
    case Level: case Loading: case Menu: case End: case Full: {
        const float u0 = c[0].u, v0 = c[0].v;
        const Corner* across = nullptr;
        for (int i = 1; upright && i < 4; ++i) if (c[i].u != u0 && c[i].v != v0) across = &c[i];
        DDSURFACEDESC2 d = {};
        d.dwSize = sizeof d;
        if (!across || FAILED(texture->GetSurfaceDesc(&d))) break;
        const float tu = float(d.dwWidth), tv = float(d.dwHeight);
        View& v = e.view;
        v.ax = (across->x - c[0].x) / ((across->u - u0) * tu);
        v.ay = (across->y - c[0].y) / ((across->v - v0) * tv);
        v.bx = c[0].x - v.ax * (float(piece.x) + u0 * tu);
        v.by = c[0].y - v.ay * (float(piece.y) + v0 * tv);
        v.color = c[0].color;
        void* const key = g.surfaces.find(texture)->second.first;
        if (e.kind == Level) { g.level = key; g.middleDue = g.board != 0; }
        else if (e.kind == Loading) g.loading = key;
        else if (e.kind == Menu) { if (g.mainMenu) { g.menu = key; g.skyDue = true; } }
        // The whole picture of the game: beside it before its first piece.
        else if (!piece.x && !piece.y && v.ax > 0.99f && v.ax < 1.01f && std::fabs(v.bx - kEdge) < 2 && std::fabs(v.by - kEdge) < 2) {
            Take();
            const bool panel = e.kind == Full && g.panelImage && g.panelImage == e.image && !g.board && !g.mainMenu &&
                               v.color == 0xFFFFFFFF && std::fabs(v.ax - 1) < 0.001f && std::fabs(v.ay - 1) < 0.001f &&
                               std::fabs(v.bx - kEdge) < 0.05f && std::fabs(v.by - kEdge) < 0.05f;
            if (panel) PrepareFrame(e.draw);
            Canvas canvas;
            if (panel && !g.frame.tiles.empty()) PaintMargins(canvas, 0xFFBFD9F0);
            else PaintBeside(canvas, e, kEdge, kWidth + kEdge, 0, kPlain);
        }
        break;
    }
    case FrameLeft:
        if (g.screen == kMainMenu) PaintInFront(); else PaintFrame(g.loading, 12, 788);
        return &Shift(-m);
    case FrameRight: return &Shift(m);
    case FrameEnds: return &Warp({{kFar, 2, {{50, 50 - m}, {750, 750 + m}}}});
    case MenuTop: return &Warp({{kFar, 2, {{196, 196 - m}, {446, 446 + m}}}});
    case MenuBottom: return &Warp({{kFar, 4, {{98.5f, 98.5f - m}, {103.5f, 103.5f}, {521.5f, 521.5f}, {524.5f, 524.5f + m}}}});
    case Help:
        return &Warp({{57, 4, {{100, 100 - m}, {200, 200}, {600, 600}, {700, 700 + m}}},
                      {541, 4, {{45, 45 - m}, {70, 70}, {735, 735}, {757, 757 + m}}},
                      {kFar, 2, {{100, 100 - m}, {600, 600 + m}}}});
    // Its ragged ends were behind the panels. Now they are behind the rails, under the picture beside the board.
    case BoardShadow: return g.board ? &Warp({{kFar, 4, {{95, 69}, {180, 180}, {620, 620}, {705, 731}}}}) : nullptr;
    case HelpButton: return &Shift(Side((x0 + x1) / 2, 100, 700));
    default: break;
    }
    return nullptr;
}

// ------------------------------------------------------------- the game's routines
template <class R = void, class... A> R Call(uint32_t address, void* self, A... a) { return reinterpret_cast<R(__thiscall*)(void*, A...)>(address)(self, a...); }
void* App() { return *reinterpret_cast<void**>(kAppPtr); }

struct Place { int x, y, w, h; };
Place PlaceOf(void* widget) { return At<Place>(widget, 0x30); }
// The buttons on what we move, by their place on their screen.
float MoveOf(void* widget, uint32_t table) {
    const Place p = PlaceOf(widget);
    const float x = float(p.x) + float(p.w) / 2;
    switch (table) {
    case kBoard: return Side(x, kBoardLeft - kRail, kBoardRight + kRail);
    case kMainMenu: return p.x + p.w <= 80 && p.y >= 500 ? -g.margin : p.x >= 560 ? g.margin : 0;
    case kHelp: return p.x >= 720 && p.y >= 500 ? g.margin : 0;
    default: return 0;
    }
}

void(__fastcall* oDrawWidget)(void*, void*, void*, void*) = nullptr;
void __fastcall hDrawWidget(void* widget, void*, void* flags, void* to) {
    if (!On()) { oDrawWidget(widget, nullptr, flags, to); return; }
    const uint32_t table = At<uint32_t>(widget, 0);
    if (table == kBoard || table == kMainMenu || table == kHelp || std::find(std::begin(kOtherScreens), std::end(kOtherScreens), table) != std::end(kOtherScreens)) {
        g.screen = table;
        g.screenObject = widget;
    }
    void* const in = At<void*>(widget, 0x14);
    const float move = in ? MoveOf(widget, At<uint32_t>(in, 0)) : 0;
    Set<float> now(g.widget, move ? move : g.widget);
    // Levels and trophies draw the same stock picture. Adventure draws a
    // private composite. Match that exact image during this widget only.
    // A button, a transition or the last screen drawn is not enough.
    const void* background = table == kAdventure ? At<void*>(widget, 0x98) :
                             table == kSelect || table == kTrophies ? *reinterpret_cast<void**>(kLevelScreen) : nullptr;
    Set<const void*> panel(g.panelImage, background);
    oDrawWidget(widget, nullptr, flags, to);
}

void(__fastcall* oDrawBoard)(void*, void*, void*) = nullptr;
void __fastcall hDrawBoard(void* board, void*, void* to) {
    if (!On()) { oDrawBoard(board, nullptr, to); return; }
    Set<int> inside(g.board, 1);
    g.level = nullptr;
    // What flies over the edge of the game's picture may be seen there. Only this copy of the pen knows it.
    const Place clip = At<Place>(to, 0x20);
    const int m = int(std::ceil(g.margin));
    if (clip.x <= 0 && clip.x + clip.w >= int(kWidth)) At<Place>(to, 0x20) = {-m, clip.y, int(kWidth) + 2 * m, clip.h};
    oDrawBoard(board, nullptr, to);
    At<Place>(to, 0x20) = clip;
    g.sidesDue = g.middleDue = false;
}
void(__fastcall* oDrawMenu)(void*, void*, void*) = nullptr;
void __fastcall hDrawMenu(void* menu, void*, void* to) {        // the sunrise turns on beside the game's picture
    if (!On()) { oDrawMenu(menu, nullptr, to); return; }
    const Place clip = At<Place>(to, 0x20);
    const int m = int(std::ceil(g.margin));
    if (clip.x <= 0 && clip.x + clip.w >= int(kWidth)) At<Place>(to, 0x20) = {-m, clip.y, int(kWidth) + 2 * m, clip.h};
    // The game draws its normal menu and buttons even under a full-screen
    // game. Skip the extra sky and hill while they are completely covered.
    const bool covered = g_menuCovered && g_menuCovered();
    if (covered) { g.menu = nullptr; Take(); }
    { Set<bool> now(g.mainMenu, !covered); oDrawMenu(menu, nullptr, to); }
    At<Place>(to, 0x20) = clip;
    g.skyDue = false;
}

void(__fastcall* oDrawPanels)(void*, void*, void*) = nullptr;
void __fastcall hDrawPanels(void* self, void*, void* to) {
    Set<int> inside(g.panels, 1);
    g.sidesDue = On() && g.board;
    oDrawPanels(self, nullptr, to);
}
void(__fastcall* oDrawBalls)(void*, void*, void*) = nullptr;
void __fastcall hDrawBalls(void* self, void*, void* to) {
    Set<int> inside(g.panels, 1);
    oDrawBalls(self, nullptr, to);
}
void(__fastcall* oDrawBanner)(void*, void*, void*, void*, void*) = nullptr;
void __fastcall hDrawBanner(void* self, void*, void* a, void* b, void* c) {
    Set<int> inside(g.panels, 1);
    oDrawBanner(self, nullptr, a, b, c);
}

// A text keeps together: all of it goes with its middle.
void(__fastcall* oDrawText)(void*, void*, void*, int, int) = nullptr;
void __fastcall hDrawText(void* to, void*, void* text, int x, int y) {
    void* const font = At<void*>(to, 0x40);
    if (!On() || !(g.panels || g.board) || !font) { oDrawText(to, nullptr, text, x, y); return; }
    const int wide = reinterpret_cast<int(__thiscall*)(void*, void*)>((*static_cast<void***>(font))[0x1C / 4])(font, text);
    const float middle = At<float>(to, 8) + float(x) + float(wide) / 2;
    float move = 0;
    if (g.panels) move = middle < 212 || (middle > 400 && middle >= 592) ? Side(middle, 212, 592) : 0;
    else move = Side(middle, kBoardLeft - kRail, kBoardRight + kRail);
    Set<bool> is(g.text, true);
    Set<float> by(g.textMove, move);
    oDrawText(to, nullptr, text, x, y);
}

// ------------------------------------------------------------- the mouse
bool Dialog() { void* app = App(); return app && At<int>(app, 0x32C) > 0; }
// The place of the game's picture that belongs to x, which may be beside it. Where a panel was, there is
// now something else: that place gets one nearby where the game has nothing to press.
void Point(int& x, int& y) {
    const int m = int(std::lround(g.margin));
    if (Dialog()) return;
    switch (g.screen) {
    case kBoard:
        if (x < 78 - m) x += m;
        else if (x < 80) x = 80;
        else if (x >= 722 + m) x -= m;
        else if (x > 720) x = 720;
        break;
    case kMainMenu:
        if (x < 80 - m) x += m;
        else if (x < 80 && y >= 500) { x = 92; y = 560; }
        else if (x >= 555 + m) x -= m;
        else if (x > 545) x = 545;
        break;
    case kHelp:
        if (x >= 700 + m) x -= m;
        else if (x > 700 && y >= 500) x = 700;
        break;
    default: break;
    }
}

void(__fastcall* oPlaceMouse)(void*, void*, int*, int*) = nullptr;
void __fastcall hPlaceMouse(void* manager, void*, int* x, int* y) {
    oPlaceMouse(manager, nullptr, x, y);
    if (!On() || !x || !y) return;
    g.trueX = *x;
    Point(*x, *y);
    g.sentX = *x;
}
int(__cdecl* oAimX)() = nullptr;
int __cdecl hAimX() {
    const int x = oAimX();
    void* app = App();
    if (!On() || g.screen != kBoard || g.trueX == g.sentX || !app || At<int>(At<void*>(app, 0x320), 0xE0) != g.sentX) return x;
    return x + g.trueX - g.sentX;
}

struct Hook { uint32_t target; void* detour; void** original; };
#define WIDE_HOOK(name) {k##name, reinterpret_cast<void*>(&h##name), reinterpret_cast<void**>(&o##name)}
const Hook kHooks[] = {WIDE_HOOK(DrawWidget), WIDE_HOOK(DrawBoard), WIDE_HOOK(DrawPanels), WIDE_HOOK(DrawBalls), WIDE_HOOK(DrawBanner), WIDE_HOOK(DrawMenu),
                       WIDE_HOOK(DrawText), WIDE_HOOK(PlaceMouse), WIDE_HOOK(AimX)};
#undef WIDE_HOOK
void RemoveHooks() {
    for (const Hook& h : kHooks) { MH_DisableHook(reinterpret_cast<void*>(h.target)); MH_RemoveHook(reinterpret_cast<void*>(h.target)); }
}

// 01-2_level2.png is for the picture level2: what is before the first _ is only for the order.
void ListFiles(const std::wstring& folder) {
    WIN32_FIND_DATAW f;
    const HANDLE h = FindFirstFileW((folder + L"\\*.png").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring name = f.cFileName;
        const size_t from = name.find(L'_') + 1, to = name.rfind(L'.');
        if (!from || to <= from || (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        std::string key;
        for (size_t i = from; i < to; ++i) key += name[i] < 128 ? char(name[i] >= 'A' && name[i] <= 'Z' ? name[i] + 32 : name[i]) : '?';
        g.files[key] = folder + L"\\" + name;
    } while (FindNextFileW(h, &f));
    FindClose(h);
}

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
    State fresh;                    // what the reading thread still has to do goes on
    fresh.want = g.want;
    fresh.wantClassic = g.wantClassic;
    fresh.lastId = g.lastId;
    fresh.waiting = g.waiting;
    g = std::move(fresh);
    ListFiles(folder);
    const MH_STATUS init = MH_Initialize();
    MH_STATUS status = init == MH_ERROR_ALREADY_INITIALIZED ? MH_OK : init;
    for (const Hook& h : kHooks) {
        if (status == MH_OK) status = MH_CreateHook(reinterpret_cast<void*>(h.target), h.detour, h.original);
        if (status == MH_OK) status = MH_QueueEnableHook(reinterpret_cast<void*>(h.target));
    }
    if (status == MH_OK) status = MH_ApplyQueued();
    if (status != MH_OK) {
        RemoveHooks();
        error = std::string("Peggle could not be hooked: ") + MH_StatusToString(status);
        return false;
    }
    g.installed = true;
    Tell("%u wide pictures found", unsigned(g.files.size()));
    return true;
}

void Uninstall() {
    if (!g.installed) return;
    RemoveHooks();
    while (!g.entries.empty()) Dropped(g.entries.begin()->first);
    SetDevice(nullptr, 1, 1, 0);
    g.installed = false;
}

void Want(bool on, bool classic) { g.want = on; g.wantClassic = classic; }
bool Classic() { return g.wantClassic; }
bool Wanted() { return g.want && g.installed; }
std::string News() { return std::exchange(g.news, std::string()); }

int Beside(int w, int h, int screen) {
    if (!Wanted() || w <= 0 || h <= 0) return 0;
    const int wide = std::min(screen, MulDiv(h, 16, 9)), side = (wide - w) / 2;
    return float(side) * kWidth < kLeastMargin * float(w) ? 0 : side;
}

void PrepareLoading() {
    if (!Wanted() || Classic() || g.primed) return;
    void* app = App();
    if (app && At<void*>(app, 0x7C8)) Prime();    // the loading screen
}

void SetDevice(IDirect3DDevice7* real, float fx, float fy, float margin, IDirectDraw7* draw) {
    Free(g.frame);
    g.frameTried = false;
    g.device = real;
    g.fx = fx;
    g.fy = fy;
    g.margin = real ? margin : 0;
    g.classic = g.margin > 0 && Classic();
    g_beside = g.classic ? 0 : g.margin;       // the panels stay put, including the mod's table and Menu button
    g.level = g.loading = g.menu = nullptr;
    g.sentX = g.trueX = 0;
    if (g.classic) PrepareFrame(draw);
    if (g.margin > 0) Tell("on, %.1f of the game's pixels more on each side%s", margin, g.classic ? ", classic frame" : "");
}

void Finish(IDirect3DDevice7* real) {
    if (!g.classic || g.device != real) return;
    if (g.waiting) Take();                      // discard any late reads from the previous display
    Canvas c;
    PaintMargins(c, 0xFFFFFFFF);
}

float Moved(float x, const Band& b) {
    const Knot* k = b.knot;
    if (!b.knots) return x;
    if (x <= k[0].x) return x + k[0].to - k[0].x;
    for (int i = 1; i < b.knots; ++i) if (x <= k[i].x) return k[i - 1].to + (k[i].to - k[i - 1].to) * (x - k[i - 1].x) / (k[i].x - k[i - 1].x);
    return x + k[b.knots - 1].to - k[b.knots - 1].x;
}

const Way* Look(const Corner* c, unsigned count, bool strip, IDirectDrawSurface7* texture) {
    if (!On() || g.painting || !count) return nullptr;
    if (g.middleDue || g.skyDue) {              // the first thing after all pieces of that picture
        const auto s = texture ? g.surfaces.find(texture) : g.surfaces.end();
        void* const from = s == g.surfaces.end() ? nullptr : s->second.first;
        if (g.middleDue && from != g.level) PaintMiddle();
        if (g.skyDue && from != g.menu) PaintSky();
    }
    if (g.sidesDue) PaintBoardSides();
    float x0 = c[0].x, x1 = x0, y0 = c[0].y, y1 = y0;
    for (unsigned i = 1; i < count; ++i) { x0 = std::min(x0, c[i].x); x1 = std::max(x1, c[i].x); y0 = std::min(y0, c[i].y); y1 = std::max(y1, c[i].y); }
    const bool upright = strip && count == 4 && ((c[0].x == c[1].x && c[2].x == c[3].x && c[0].y == c[2].y && c[1].y == c[3].y) ||
                                                 (c[0].x == c[2].x && c[1].x == c[3].x && c[0].y == c[1].y && c[2].y == c[3].y));
    if (g.text) return &Shift(g.textMove ? g.textMove : g.widget);
    if (upright && !texture && x0 <= 0.5f && x1 >= kWidth - 1.5f)               // all of the picture gets darker, or a color
        return &Warp({{kFar, 2, {{0, -g.margin}, {kWidth - 1, kWidth - 1 + g.margin}}}});
    if (g_place == WithLeft || g_place == WithRight) return &Shift(g_place == WithLeft ? -g.margin : g.margin);
    if (g.panels || g_place == Frame) {
        const Way& all = Panels();
        if (upright) return &all;
        const float x = (x0 + x1) / 2, by = Moved(x, all.band[(y0 + y1) / 2 < all.band[0].bottom ? 0 : 1]) - x;
        return &Shift(by < -g.margin / 2 ? -g.margin : by > g.margin / 2 ? g.margin : 0);
    }
    if (texture) {
        const auto s = g.surfaces.find(texture);
        if (s != g.surfaces.end()) if (Entry* e = Find(s->second.first)) {
            if (const Way* way = ByKind(*e, texture, s->second.second, c, upright, x0, x1)) return way;
        }
    }
    return g.widget ? &Shift(g.widget) : nullptr;
}

void Filled(void* data, const void* image, const std::string& name, int w, int h, const uint32_t* texels, const Piece* pieces, int count, IDirectDraw7* draw) {
    Dropped(data);
    // There is no use for side images on the ordinary 4:3 surface. A
    // switch to wide rebuilds the display, including its textures.
    if (!g.installed || !On() || count <= 0) return;
    Kind kind = Other;
    std::string key;
    for (const auto& n : kNames) if (name == n.name) kind = n.kind;
    if (kind == Loading) key = "loading-screen";
    if (kind == Menu) key = "main-menu";
    if (kind == End) key = "the-end";
    if (kind == Other && name.compare(0, 7, "levels/") == 0 && name.find('/', 7) == std::string::npos && w >= 600 && h >= 500) { kind = Level; key = name.substr(7); }
    if (kind == Other && w == int(kWidth) && h == int(kHeight)) kind = Full;
    if (kind == Other) return;
    // The fill hook calls Dropped on failure. Register the entry before
    // taking ownership of its first texture.
    Entry& e = g.entries[data];
    e.id = ++g.lastId;
    e.kind = kind;
    e.image = image;
    e.name = name;
    e.w = w;
    e.h = h;
    e.draw = draw;
    for (int i = 0; i < count; ++i) e.pieces.push_back({pieces[i].own, {pieces[i].x, pieces[i].y}});
    if (kind == Level || kind == Loading || kind == Menu || kind == End || kind == Full) Blur(draw, texels, w, h, kind == Full, e.blurred);
    if (kind == Loading) Prime();
    const auto file = key.empty() ? g.files.end() : g.files.find(key);
    Ahead* ahead = kind == Loading ? &g.firstLoading : kind == Menu ? &g.firstMenu : nullptr;
    if (ahead && ahead->id) {
        // The worker may still be reading. Give this entry its existing job
        // number, so either order of arrival uses exactly one read.
        const Crop c = CropOf(kind, w, h);
        if (w >= c.x + c.w && h >= kSkyEnd)
            Samples(c, kSkyEnd, [&](int x, int y) { e.sample.push_back(texels[size_t(y) * w + x]); });
        e.id = std::exchange(ahead->id, 0u);
        e.waiting = true;
    } else if (file != g.files.end()) {
        Queue({e.id, key, kind, file->second, w, h, Texels(texels, texels + size_t(w) * h)});
        e.waiting = true;
    } else if (!key.empty()) ++g.counts.missing;
    for (const auto& p : e.pieces) g.surfaces[p.first] = {data, p.second};
    if (ahead && ahead->picture.id) {
        Done d = std::exchange(ahead->picture, Done{});
        Use(d);
    }
}

void Dropped(void* data) {
    const auto e = g.entries.find(data);
    if (e == g.entries.end()) return;
    for (const auto& p : e->second.pieces) {
        const auto s = g.surfaces.find(p.first);
        if (s != g.surfaces.end() && s->second.first == data) g.surfaces.erase(s);
    }
    Free(e->second);
    for (void** last : {&g.level, &g.loading, &g.menu}) if (*last == data) *last = nullptr;
    g.entries.erase(e);
}

void Wait() {
    while (g.waiting) { Take(); Sleep(1); }
    for (auto& e : g.entries) if (e.second.ready) e.second.ready = std::max<DWORD>(GetTickCount() - 2 * kFadeMs, 1);
}
Counts Now() { return g.counts; }

} // namespace widescreen
} // namespace pvp
