// Walks a board as Peggle 1.01 saves it (format 0x42), without calling the game.
//
// The game checks lengths when it reads one, but not what a reference points to, nor some
// counts it then trusts. So everything from the network goes through Read and Fits first.
// The same walk works out the hash: what affects later shots, and only that.
//
// Order and sizes follow the game's own routines; their addresses stand at each one.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace pvp {
namespace duel {
namespace board {

struct Piece { size_t begin = 0, end = 0; };

struct Info {
    uint32_t hash = 0;
    std::string level;
    std::array<std::string, 2> names;
    std::array<int, 2> character{}, power{}, score{}, balls{};
    int player = 0;
    std::vector<uint8_t> pegs;          // the kind of each, in level order
    std::set<std::string> words;        // pictures and names used by the level's objects
    Piece portrait, panel;              // looks only and without references: each PC keeps its own
    Piece holder;                       // in the panel: the level's record holder on that PC, a name nobody else needs
};

class Reader {
public:
    Reader(const uint8_t* data, size_t size) : data_(data), size_(size) {}

    // False, with a reason, for anything the game should not get to see.
    bool Read(Info& out, std::string& why) {
        return Try([&] { Board(); }, out, why);
    }
    // Only a list of objects, as in a level file. For the test.
    bool ReadObjects(Info& out, std::string& why) {
        return Try([&] { List(&Reader::Object); Need(at_ == size_, "bytes left over"); }, out, why);
    }

private:
    struct Bad { const char* why; };
    enum Kind : uint8_t { Mover, Base, Wall, Polygon, Ball, Round, Brick, Gun, Spot };  // 1 to 8: the game's own numbers
    struct Item { Kind kind; bool peg = false, done = false; uint32_t digest = 0; };
    static constexpr int kDepth = 8;
    static constexpr int kCannon = -1;  // comes without a number, so nothing can refer to it
    static constexpr float kFar = 1e6f;
    static constexpr int kMost = 1000000, kMostPoints = 2147483647;

    static void Need(bool ok, const char* why) { if (!ok) throw Bad{why}; }

    template <class F> bool Try(F f, Info& out, std::string& why) {
        try {
            f();
            info_.hash = hash_;
            out = std::move(info_);
            return true;
        } catch (const Bad& b) {
            why = std::string(b.why) + " at " + std::to_string(at_);
            return false;
        }
    }

    // ------------------------------------------------------------ plain values
    void Raw(void* to, size_t n) {
        bit_ = 0;
        Need(n <= size_ - at_, "too short");
        std::memcpy(to, data_ + at_, n);
        at_ += n;
    }
    template <class T> T Get() { T v; Raw(&v, sizeof v); return v; }
    int Any() { return Get<int32_t>(); }
    int Int(int low = -kMost, int high = kMost) {
        const int v = Any();
        Need(v >= low && v <= high, "number out of range");
        return v;
    }
    void Ints(int n) { while (n--) Int(); }
    void Points(int n) { while (n--) Any(); }   // or other numbers beside them. Nothing holds down what a shot brings
    float Float() {
        const float v = Get<float>();
        Need(std::isfinite(v) && std::fabs(v) <= kFar, "bad fraction");
        return v;
    }
    void Floats(int n) { while (n--) Float(); }
    bool Flag() {
        const uint8_t v = Get<uint8_t>();
        Need(v <= 1, "bad flag");
        return v != 0;
    }
    bool Bit() {                        // eight share a byte; EndBits or any other value starts anew
        if (bit_ == 0) { bits_ = Get<uint8_t>(); }
        const bool v = (bits_ >> bit_ & 1) != 0;
        bit_ = (bit_ + 1) % 8;
        return v;
    }
    void EndBits() { bit_ = 0; }
    template <size_t N> std::array<bool, N> Bits() {
        std::array<bool, N> b;
        for (bool& x : b) x = Bit();
        EndBits();
        return b;
    }
    std::string Text(size_t most) {
        const size_t n = Get<uint16_t>();
        Need(n <= most && n <= size_ - at_, "text too long");
        std::string s(reinterpret_cast<const char*>(data_ + at_), n);
        at_ += n;
        for (char c : s) Need(c >= 32 && c <= 126, "strange text");
        return s;
    }
    Piece AnyText(size_t most) {        // never looked at, so any characters; without its length
        const size_t n = Get<uint16_t>();
        Need(n <= most && n <= size_ - at_, "text too long");
        at_ += n;
        return {at_ - n, at_};
    }
    void Word() { info_.words.insert(Text(100)); }
    int Count(size_t each) {            // of things that take at least `each` bytes
        const int n = Any();
        Need(n >= 0 && static_cast<size_t>(n) <= (size_ - at_) / each, "bad count");
        return n;
    }

    // ------------------------------------------------------------ the hash
    static uint32_t Mix(uint32_t h, uint32_t v) {
        for (int i = 0; i < 4; ++i) h = (h ^ (v >> i * 8 & 255)) * 16777619u;
        return h;
    }
    void Hash(uint32_t v) { hash_ = Mix(hash_, v); }

    // ------------------------------------------------------------ references
    Item& At(int i) { return i == kCannon ? cannon_ : items_[i]; }
    // 0 none, 1 a new one that follows, else one seen before: 3 is the first. All kinds share them.
    // A new one has its number before it has been read, so it could refer to itself.
    template <class F> int Ref(F read) {
        const int id = Any();
        if (id == 0) return -1;
        if (id != 1) {
            Need(id >= 3 && static_cast<size_t>(id) - 3 < items_.size(), "unknown reference");
            Need(items_[id - 3].done, "reference to itself");
            return id - 3;
        }
        Need(depth_ < kDepth && items_.size() < 20000, "too many objects");
        ++depth_;
        const int at = static_cast<int>(items_.size());
        items_.push_back(Item{Base});
        read(at);
        items_[at].done = true;
        --depth_;
        return at;
    }
    int Object() {                      // 4067C0, 408DF0
        const int i = Ref([&](int at) {
            const int kind = Int(Base, Spot);
            Body(at, static_cast<Kind>(kind));
        });
        Need(i < 0 || items_[i].kind != Mover, "not an object");
        return i;
    }
    int BallRef() {                     // 483360: no kind, it is always a ball in play
        const int i = Ref([&](int at) { Body(at, Ball); });
        Need(i < 0 || items_[i].kind == Ball, "not a ball");
        return i;
    }
    int PegRef() {                      // 43DEA0: a new one would be read as a plain object
        const int i = Ref([&](int) { Need(false, "a peg from nowhere"); });
        Need(i < 0 || items_[i].peg, "not a peg");
        return i;
    }
    int MoverRef() {                    // 408E30
        const int i = Ref([&](int at) { items_[at].kind = Mover; MoverBody(at); });
        Need(i < 0 || items_[i].kind == Mover, "not a mover");
        return i;
    }
    std::vector<int> List(int (Reader::*read)()) {
        std::vector<int> all;
        std::set<int> seen;
        for (int n = Count(4); n > 0; --n) {
            const int i = (this->*read)();
            Need(i >= 0 && seen.insert(i).second, "empty or double entry");
            all.push_back(i);
        }
        return all;
    }

    // ------------------------------------------------------------ objects
    void MoverBody(int at) {            // 47A9F0
        uint32_t d = Mix(1, static_cast<uint8_t>(Get<int8_t>()));
        Floats(2);
        d = Mix(d, Get<uint16_t>());    // period: the bucket changes speed
        const auto a = Bits<8>();
        const auto b = Bits<7>();
        if (a[0]) d = Mix(d, static_cast<uint16_t>(Get<int16_t>()));    // phase
        if (a[1]) Get<int16_t>();
        Floats(a[2] + a[3]);
        if (a[4]) Get<int16_t>();
        if (a[5]) Get<uint16_t>();
        if (a[6]) Get<uint16_t>();
        if (a[7]) Get<int8_t>();
        if (b[0]) Get<int8_t>();
        Floats(b[1] + b[2] + b[3] + b[6]);
        if (b[4]) { Floats(2); Need(MoverRef() >= 0, "mover without its parent"); }
        if (b[5]) Floats(2);
        items_[at].digest = d;
    }

    // Returns whether a mover moves it.
    bool BaseBody(int at) {             // 480750
        const auto a = Bits<8>();
        const auto b = Bits<8>();
        const auto c = Bits<8>();
        const auto e = Bits<6>();
        uint32_t d = Mix(2, At(at).kind);
        Floats(a[0] + a[1]);
        d = Mix(d, a[4] ? Any() : 0);                   // clock
        d = Mix(d, int(a[5]) | a[6] << 1 | a[7] << 2);  // solid, there, moving
        if (b[0]) Any();
        if (b[1]) Any();                                // color
        if (b[2]) Word();
        Floats(b[3] + b[4] + b[5]);
        d = Mix(d, c[0] ? Int() : 0);                   // disappears in
        if (c[1]) Word();
        d = Mix(d, c[2] ? Int() : 0);                   // stops moving in
        if (c[3]) Get<uint8_t>();
        if (c[5]) Word();
        if (c[7]) Float();
        if (e[2]) Int();
        if (e[3]) Get<uint8_t>();
        if (a[2]) {                                     // 479560
            const int type = Get<uint8_t>();
            Need(type >= 1 && type <= 4, "unknown kind of peg");
            const auto p = Bits<8>();
            d = Mix(d, type | p[0] << 8);
            if (p[2]) Int();
            if (p[4]) Int();
            if (p[5]) Get<uint8_t>();
            if (p[7]) Get<uint8_t>();
            At(at).peg = true;
        }
        if (a[3]) {
            const int m = MoverRef();
            Need(m >= 0, "object without its mover");
            d = Mix(d, items_[m].digest);
        }
        At(at).digest = d;
        return a[3];
    }

    void Place(bool given, bool moved) {
        Need(given || moved, "object without a place");
        if (given) Floats(2);
    }

    void BallBody(int at, bool inPlay) {    // 483410
        const bool loaded = std::exchange(loaded_, false);
        const bool moved = BaseBody(at);
        const auto a = Bits<8>();
        Place(a[1], moved);
        // The Fireball. Loading it starts its sound, and the ball it replaces stops its own (47DAE0).
        Need(!a[7] || loaded, "a burning ball");        // only the one in the cannon
        if (a[7]) Hash(1);
        Float();                                        // size
        if (!inPlay) return;                            // a round peg
        Floats(6);
        Any();
        Floats(10);
        const auto b = Bits<8>();
        Int();
        const auto c = Bits<5>();
        if (a[2]) Int();
        if (a[5]) Int();
        if (a[6]) Object();
        if (b[2]) Int();
        if (b[3]) Int();
        if (b[4]) Int();
        if (c[3]) Ints(3);
        if (c[1]) Need(BallRef() >= 0, "hat without its ball");
        At(at).digest = Mix(At(at).digest, a[3]);        // spooky
    }

    void PolygonBody(int at, bool points) { // 487D00
        const bool moved = BaseBody(at);
        const auto a = Bits<8>();
        const auto b = Bits<4>();
        Floats(a[2] + a[3] + a[5]);
        if (a[1]) Get<int8_t>();
        Place(a[4], moved);
        if (points) {
            const int n = Count(8);
            Need(n >= 2 && n <= 1000, "bad outline");
            Floats(2 * n);
        }
        if (b[0]) Get<uint8_t>();
        if (b[1]) Any();
        if (b[2]) Get<uint16_t>();
    }

    void BrickBody(int at) {            // 488030
        PolygonBody(at, false);
        const auto a = Bits<8>();
        const auto b = Bits<3>();
        Floats(b[0] + b[1]);
        if (a[2]) Get<uint8_t>();
        if (a[3]) Get<uint8_t>();
        Floats(a[5] + 2 * a[6] + a[4] + a[7]);          // one of them is saved twice
        Floats(2);
        for (int i = 0; i < 4; ++i) Get<uint8_t>();
    }

    void GunBody(int at) {              // 4882C0
        PolygonBody(at, false);
        const auto a = Bits<6>();
        if (a[0]) Any();
        if (a[2]) Floats(4);
        Float();
        loaded_ = true;
        Need(BallRef() >= 0, "no ball in the cannon");
        loaded_ = false;
    }

    void Body(int at, Kind kind) {
        items_[at].kind = kind;
        switch (kind) {
        case Base: BaseBody(at); return;
        case Wall: {                    // 4814F0
            BaseBody(at);
            const auto a = Bits<3>();
            Floats(4 + a[0] + a[1]);
            return;
        }
        case Polygon: PolygonBody(at, true); return;
        case Ball: BallBody(at, true); return;
        case Round: BallBody(at, false); return;
        case Brick: BrickBody(at); return;
        case Spot: {                    // 481210
            const bool moved = BaseBody(at);
            const auto a = Bits<7>();
            Ints(2);
            if (a[1]) Get<uint16_t>();
            if (a[3]) Int();
            if (a[5]) Int();
            if (a[4]) Object();
            Place(a[2], moved);
            if (a[6]) Floats(2);
            return;
        }
        default: Need(false, "an object that does not belong here");
        }
    }

    // ------------------------------------------------------------ the rest
    void Statistics() {                 // 402E00: trusts the number of entries
        Need(Get<uint8_t>() == 1, "unknown statistics");
        for (int i = 0; i < 7; ++i) Any();
        Need(Any() == 20, "wrong number of statistics");
        for (int i = 0; i < 20; ++i) Any();
    }

    void Logic() {                      // 45CB60
        Need(Any() == 1, "not a player's turn");
        Ints(2);
        const auto a = Bits<8>();
        const auto b = Bits<8>();
        const auto c = Bits<8>();
        Need(a[3] && !a[4] && !a[5], "not waiting for a shot");         // Duel, about to fire, fever
        Need(!b[5], "a challenge");
        Hash(a[2]);                                                     // green peg was hit
        Ints(c[1] + c[2] + c[3]);
        Hash(Int());                                                    // green pegs to come
        Float();
        Points(4);
        info_.player = Int(0, 1);
        Hash(info_.player);
        Points(2);
        Hash(Int());                                                    // the bucket's speed
        Any(); Any();                                                   // two random numbers
        Any();
        Points(2);
        for (int& x : info_.character) x = Int(0, 9);
        Points(1);
        Int(-1, 100); Int(-1, 100);                                     // the computer player's skill
        Points(10);
        Text(40);
        Any(); Any();
        for (int n = Count(16); n > 0; --n) { Points(2); Floats(2); }
        Points(1);
        Int(0, 100);                                                    // highest character for a random power
        for (int i = 0; i < 4; ++i) Get<uint8_t>();
        Points(1);
        Statistics();
        Statistics();
        Get<uint16_t>();
        Get<uint8_t>();
        const auto e = Bits<8>();
        if (e[0]) Float();
        Points(2);
        for (int i = 0; i < 8; ++i) Any();
        Bits<1>();
        Any();
        const int purple = PegRef();
        for (int p = 0; p < 2; ++p) {
            Hash(info_.score[p] = Int(0, kMostPoints));
            Hash(info_.balls[p] = Int(0, 50));
            Need(Text(100) == info_.names[p], "names differ");
            info_.power[p] = Int(0, 13);
            Need(Any() == 0, "a power without end");
            for (int i = 0; i < 14; ++i) Hash(Int(0, 100));             // turns left of each power
        }
        Floats(4);
        const std::vector<int> pegs = List(&Reader::Object);
        for (size_t i = 0; i < pegs.size(); ++i) {
            const Item& peg = items_[pegs[i]];
            Need(peg.peg, "not a peg in the list of pegs");
            info_.pegs.push_back(peg.kind);
            Hash(peg.digest);
            if (pegs[i] == purple) Hash(static_cast<uint32_t>(i));
        }
        const std::set<int> known(pegs.begin(), pegs.end());
        Need(purple < 0 || known.count(purple), "purple peg is not in the list");
        List(&Reader::Object);
        std::set<int> sorted;
        for (int set = 0; set < 2; ++set)
            for (int i : List(&Reader::Object))
                Need(known.count(i) && sorted.insert(i).second, "pegs sorted wrongly");
    }

    void Panel() {                      // 45C5A0
        Bits<2>();
        for (int i = 0; i < 9; ++i) Any();
        for (int n = Count(8); n > 0; --n) Floats(2);
        for (int i = 0; i < 3; ++i) Any();
        info_.holder = AnyText(1000);
        for (int i = 0; i < 5; ++i) Any();
        for (int i = 0; i < 2; ++i) { Any(); Text(200); }
        for (int i = 0; i < 3; ++i) Any();
        Get<uint16_t>(); Get<uint16_t>();
        Any(); Any();
    }

    void Board() {                      // 424090
        Need(Any() == 0x42, "another format");
        Flag();
        const int stage = Int(-1, 1000);
        Any();
        const int score = Any(), balls = Any();
        Need(Any() == 0, "a trophy game");
        info_.level = Text(60);
        Need(Bits<1>()[0], "not a Duel");
        const int score2 = Any();
        for (std::string& n : info_.names) n = Text(100);

        const std::vector<int> objects = List(&Reader::Object);
        for (int i : objects) {
            Need(items_[i].kind != Ball, "a ball is in play");
            if (!items_[i].peg) Hash(items_[i].digest);
        }
        GunBody(kCannon);

        // Slow motion ends with each shot. With speed 0 this board would never move again.
        const bool slow = Flag();
        Points(2);
        const bool frozen = Flag();
        Flag();
        Need(!slow && !frozen, "in slow motion");
        Points(3);
        info_.portrait.begin = at_;
        for (int i = 0; i < 3; ++i) Any();
        Bits<1>();
        info_.portrait.end = at_;
        for (int i = 0; i < 5; ++i) Need(Any() == 0, "effects");
        Int();
        Need(Any() == 0, "floating texts");
        Logic();
        Need(info_.score[0] == score && info_.score[1] == score2 && info_.balls[0] == balls, "two different scores");
        Need(Any() == 0, "sounds");
        Int();
        info_.panel.begin = at_;
        Panel();
        info_.panel.end = at_;
        Any();                                                          // ticks so far
        Points(3);
        Need(Any() == stage, "two different stages");
        Need(Any() == 3, "another mode");
        Need(Any() == 0, "a trophy game");
        Bits<3>();
        const auto zoom = Bits<2>();
        if (zoom[1]) { Floats(3); Int(); }
        Need(!Bits<1>()[0], "a window is open");
        Need(at_ == size_, "bytes left over");
    }

    const uint8_t* data_;
    size_t size_, at_ = 0;
    uint8_t bits_ = 0;
    int bit_ = 0, depth_ = 0;
    bool loaded_ = false;               // the next ball is the one in the cannon
    std::vector<Item> items_;
    Item cannon_{Gun};
    uint32_t hash_ = 2166136261u;
    Info info_;
};

// Whether a board that Read accepted is another moment of the same game as `own`.
inline bool Fits(const Info& own, const Info& theirs, std::string& why) {
    const auto need = [&](bool ok, const char* text) { if (!ok && why.empty()) why = text; };
    why.clear();
    need(own.level == theirs.level, "another level");
    need(own.names == theirs.names, "other names");
    need(own.character == theirs.character && own.power == theirs.power, "other characters");
    need(own.pegs == theirs.pegs, "other pegs");
    need(std::includes(own.words.begin(), own.words.end(), theirs.words.begin(), theirs.words.end()), "unknown pictures");
    return why.empty();
}

} // namespace board
} // namespace duel
} // namespace pvp
