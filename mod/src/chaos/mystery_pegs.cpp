// Mystery Pegs: every peg and brick is gray until it is hit. Only the pictures: the game knows the colors all the time.
//
// The gray pictures are made here, once, from the game's own. A round peg then gets its picture from the gray sheet, and
// a brick is bent from a straight gray one. What the game does with them, such as larger pictures, works as always.
#include "rules.h"
#include "../bigpictures.h"

namespace pvp {
namespace chaos {
namespace {

template <class T> T& At(void* p, size_t offset) { return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + offset); }
template <class R = void, class... A> R Call(uint32_t fn, void* self, A... a) {
    return reinterpret_cast<R(__thiscall*)(void*, A...)>(fn)(self, a...);
}
template <class R = void, class... A> R CallVirtual(void* object, size_t offset, A... a) {
    return Call<R>((*static_cast<uint32_t**>(object))[offset / 4], object, a...);
}

constexpr uint32_t kPegs = 0x650550, kPegsMarked = 0x650564, kBricks = 0x6504EC;    // 8 rows each; Marked: for color-blind players
constexpr uint32_t kNew = 0x59C159;             // (size)
constexpr uint32_t kMakeImage = 0x4E3B20;       // image: ()
constexpr uint32_t kCopyRows = 0x4E81C0;        // image: (image). How many pictures are in it
constexpr uint32_t kSetText = 0x40CEA0;         // string: (const char*, length)
constexpr uint32_t kDrawImage = 0x4CD000;       // graphics: (image, float x, float y, const Rect* part)

// The first rows of a picture of the game, in gray. Never deleted; made again if the game has loaded another one.
struct Sheet {
    void* from = nullptr;
    void* image = nullptr;

    void* Of(void* source, int rows) {
        if (!source) return nullptr;
        if (source == from) return image;
        const int w = At<int>(source, 0x24), h = At<int>(source, 0x28) / 8 * rows;
        const uint32_t* texels = CallVirtual<const uint32_t*>(source, 0x7C);
        if (!texels || w <= 0 || h <= 0) return nullptr;
        void* made = Call<void*>(kMakeImage, reinterpret_cast<void*(__cdecl*)(uint32_t)>(kNew)(0x6C));
        CallVirtual(made, 0x78, w, h);
        CallVirtual(made, 0x80, 1, 1);          // it has clear and half clear texels
        Call(kCopyRows, made, source);
        uint32_t* to = CallVirtual<uint32_t*>(made, 0x7C);
        if (!to) return nullptr;
        for (int i = 0; i < w * h; ++i) to[i] = bigpictures::Gray(texels[i]);
        CallVirtual(made, 0x64);                // it has changed
        // By this name bigpictures.cpp finds the larger one and makes it gray as well.
        if (rows == 8) {
            const uint32_t size = At<uint32_t>(source, 0x1C);
            const char* text = At<uint32_t>(source, 0x20) < 16 ? &At<char>(source, 0xC) : At<const char*>(source, 0xC);
            const std::string name = bigpictures::kGray + std::string(text, size);
            Call(kSetText, static_cast<uint8_t*>(made) + 8, name.c_str(), static_cast<uint32_t>(name.size()));
        }
        from = source;
        return image = made;
    }
};
Sheet g_pegs, g_bricks;

// The game takes the row of the color from PegInfo, so it gets one that says blue and does not flash.
bool Paint(void* peg, void* graphics, bool brick, Part::Draws original) {
    alignas(4) uint8_t info[0x40] = {};
    At<int>(info, 0x10) = Blue;
    if (brick) { original(info, peg, graphics); return true; }          // its picture is gray already, see Straight
    void*& pegs = *reinterpret_cast<void**>(kPegs);
    void*& marked = *reinterpret_cast<void**>(kPegsMarked);
    void* const gray = g_pegs.Of(pegs, 8);
    if (!gray) return false;
    // Without 3D a moving peg comes from other pictures, which the game has made for places between two pixels.
    if (!At<uint8_t>(graphics, 0x4C) && At<void*>(peg, 0x48)) {
        const float r = At<float>(peg, 0x13C);
        const int part[4] = {0, 0, At<int>(gray, 0x24), At<int>(gray, 0x28) / 8};
        Call(kDrawImage, graphics, gray, At<float>(peg, 0xEC) - r - 1, At<float>(peg, 0xF0) - r - 1, static_cast<const int*>(part));
        return true;
    }
    void *const own = pegs, *const ownMarked = marked;
    pegs = marked = gray;
    original(info, peg, graphics);
    pegs = own;
    marked = ownMarked;
    return true;
}
void* Straight(int row) { return row == Blue - 1 ? g_bricks.Of(*reinterpret_cast<void**>(kBricks), 1) : nullptr; }
bool Secret(void* peg) { return !Lit(peg); }
bool Calm() { return true; }
void Repaint() { for (const Peg& p : Pegs(true)) Redraw(p.object); }   // the bricks keep their pictures

Part Make() {
    Part p;
    p.start = p.stop = Repaint;
    p.paintPeg = Paint;
    p.straight = Straight;
    p.secret = Secret;
    p.calm = Calm;
    return p;
}

} // namespace
const Part kMysteryPegs = Make();
} // namespace chaos
} // namespace pvp
