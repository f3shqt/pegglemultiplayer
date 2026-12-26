// See pool_screen.h. Coordinates are Peggle's logical 800x600.
//
// The frame around the table is the one of Peggle's own levels, put together from the same
// pictures at the same places: the ball tube holds the potted balls, the Fevermeter shows the
// power, and the round window above says whose turn it is. Table, cue and balls are our own
// shapes, made of the game's white discs. Every picture has a plain version.
#include "pool_screen.h"        // before windows.h, which takes the words near and far
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef DrawText
#include "pool_art.h"
#include "../pvp.h"
#include "../widescreen.h"
#include "../window_input.h"

#include <algorithm>
#include <bitset>
#include <chrono>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace pool {
namespace screen {
namespace {
namespace wide = pvp::widescreen;

// What the table takes from game.cpp. The first use of each goes to the log.
namespace game {
using pvp::game::Art;
using pvp::game::FillRect;
using pvp::game::MouseToScreen;
using pvp::game::OnMainMenu;
using pvp::game::TextSize;
int TextWidth(const std::string& s, TextSize size = TextSize::Medium) {
    art::Step(art::Kind::Width, static_cast<int>(size));
    return pvp::game::TextWidth(s, size);
}
void DrawText(void* gr, int x, int y, const std::string& s, uint32_t color, TextSize size) {
    art::Step(art::Kind::Font, static_cast<int>(size));
    pvp::game::DrawText(gr, x, y, s, color, size);
}
bool DrawArt(void* gr, Art a, int row, int x, int y, int w, int h, uint32_t tint = 0xFFFFFFFF) {
    art::Step(art::Kind::Box, static_cast<int>(a));
    return pvp::game::DrawArt(gr, a, row, x, y, w, h, tint);
}
void PlayClick() { art::Step(art::Kind::Click, 0); pvp::game::PlayClick(); }
}
using art::Part;
using art::Pic;
using art::Place;
using art::Sound;
using game::TextSize;

// ---------------------------------------------------------------- looks
constexpr double kPi = 3.14159265358979323846;
constexpr double kBallR = 9, kPixel = 65536;
constexpr double kTableW = 560, kTableH = 280;
constexpr int kLeft = 120, kTop = 172, kRight = 680, kBottom = 452;     // the playing area
constexpr int kCushion = 14, kRail = 34;                                // the wood ends 34 pixels out
constexpr int kInL = 80, kInT = 40, kInR = 722, kInB = 591;             // the opening of Peggle's frame

constexpr uint32_t kWhite = 0xFFFFFFFF, kDim = 0xFFB4C8F0, kValue = 0xFF74E2FF, kTitle = 0xFF63F7FF;
constexpr uint32_t kRed = 0xFFFF9A8A, kWin = 0xFFB8FF6C, kTeal = 0xFF2E8C96, kPlate = 0xFF0C1660, kOutline = 0xFF1C1410;
constexpr uint32_t kBronzeLight = 0xFFF2D08C, kBronze = 0xFFC08A48, kBronzeDark = 0xFF6E4326;
constexpr uint32_t kClothLight = 0xFF239AA0, kClothDark = 0xFF0C5F6C;
constexpr uint32_t kColorOf[4] = {0xFFE8EEF4, 0xFFFF9A3C, 0xFF6FA8FF, 0xFFE58CFF};  // text and lines: cue, orange, blue, the eight

// The faces in the round window: Bjorn and Jimmy Lightning. Neither is orange, and their frames differ.
constexpr int kFace[2] = {0, 1};
constexpr int kTheme = 0;           // whose colors the frame has

constexpr double kBannerTime = 1.5, kDropTime = 0.28, kFallTime = 0.35, kFlashTime = 0.45, kStrikeTime = 0.30;
constexpr double kSettleTime = 0.7; // a click meant for the table must not press a new button
constexpr double kNoteTime = 4.0;
constexpr double kPressTime = 0.12;
constexpr double kHandTime = 0.5;   // after the clock ran out: a click that was meant for the shot must not place the cue ball
constexpr double kBehind = 0.012;   // between two ticks: a tick, and what one may come late
constexpr double kFarBall = 50;     // in one tick: put there, not rolled. The hardest shot makes 44
constexpr double kHurry = 5;        // the last seconds of the clock

// ---------------------------------------------------------------- state
enum Item { MenuBtn, KeepBtn, QuitBtn, AgainBtn, LeaveBtn, ChangeBtn, RollLess, RollMore, PowerLess, PowerMore, PocketLess, PocketMore, ClockBtn, ResetBtn,
            ItemCount, None = -1 };
enum class Front { Table, Ask, Result };

struct Box { int x = 0, y = 0, w = 0, h = 0; bool Has(double px, double py) const { return px >= x && py >= y && px < x + w && py < y + h; } };

struct Turned {                     // how a ball lies: the picture of its own x, y and z axes
    double m[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    double rolled = 0;
};
struct Drop { int ball; Point from, to; double since; };            // into a pocket
struct Moment { double at = 0; BallView balls[kBalls]; };          // where they were at a tick
struct Flash { Point at; uint32_t color; double since; int spin; };
struct Note { std::string text; uint32_t color = kWhite; double since = -100; };

struct State {
    std::shared_ptr<IPlay> play;
    bool online = false;            // `net` counts then
    Online net;
    bool differ = false;            // to say when the shot that brought it has begun
    uint32_t seed = 0;
    int breaker = 0, wins[2] = {0, 0}, games = 0;
    Front front = Front::Table;
    bool counted = false;           // this game is in `wins`
    double overSince = 0;           // the end of the game, or the opening of a question
    double last = 0;                // time up to which the game has been played

    Turned turned[kBalls];
    Point shown[kBalls];            // where each ball was last drawn
    Moment moments[4];              // [0] is the newest
    int known = 0;
    std::vector<Drop> drops;
    std::vector<Flash> flashes;
    std::vector<std::pair<int, double>> tube;   // potted balls and when they fell in
    Note note, banner;
    double timeUp = -100;           // when the clock last ran out
    int beeped = 0;                 // the last second that was heard
    double struck = -100;           // the last shot: when, how hard, and where the cue was
    double strikePower = 0, strikeAngle = 0;
    Point strikeAt;

    double x = -1, y = -1;          // mouse; x < 0: not known
    int wheel = 0;                  // fraction of a notch, in WHEEL_DELTA units
    unsigned aimKey = 0;            // only repeat a key first pressed while aiming
    Box rects[ItemCount];
    int pressed = None, focus = KeepBtn, flash = None;
    double flashSince = -100;
    bool click = false;             // play the sound of a button at the next chance
    int chosen = None;              // done in the next frame, outside the window's message
};
State g;

// These outlive a game.
Tuning g_tuning;
bool g_shotClock = false;
bool g_panel = false;
bool g_report = false, g_failed = false;
int g_reportGames = 0, g_onlineGames = 0;
Wish g_wish = Wish::None;
std::bitset<256> g_keys;            // pressed in here: the release is ours too
std::bitset<3> g_buttons;
bool g_capture = false;             // we hold the mouse for a pull

double SystemTime() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
double (*g_time)() = SystemTime;    // replaced by the test
bool (*g_ctrl)() = [] { return GetKeyState(VK_CONTROL) < 0; };      // as well: somebody may be typing on that PC

uint32_t Fade(uint32_t argb, double part) {
    return (argb & 0xFFFFFF) | static_cast<uint32_t>((argb >> 24) * std::clamp(part, 0.0, 1.0) + 0.5) << 24;
}
uint32_t Mix(uint32_t a, uint32_t b, double part) {
    uint32_t c = 0;
    for (int s = 0; s < 32; s += 8) {
        const double x = a >> s & 255, y = b >> s & 255;
        c |= static_cast<uint32_t>(x + (y - x) * std::clamp(part, 0.0, 1.0) + 0.5) << s;
    }
    return c;
}
uint32_t Gray(double level) { return Mix(0xFF000000, 0xFFFFFFFF, level); }

// ---------------------------------------------------------------- shapes
int Whole(double v) { return static_cast<int>(std::floor(v + 0.5)); }

// A disc from the game's white ones: the small soft one, or for larger discs the big one with its hard edge.
void Disc(void* gr, double x, double y, double r, uint32_t color, bool add = false) {
    if (r <= 0 || !(color >> 24)) return;
    struct { Pic pic; double across; } const all[] = {{Pic::Disc12, 11.9}, {Pic::Disc101, 100.6}};
    const auto& d = all[r <= 12 ? 0 : 1];
    Place at;
    at.x = x; at.y = y; at.sx = at.sy = 2 * r / d.across; at.tint = color; at.add = add;
    if (art::DrawAt(gr, d.pic, 0, at)) return;
    if (add) return;
    for (int row = Whole(y - r); row < y + r; ++row) {
        const double dy = row + 0.5 - y, half = r * r - dy * dy;
        if (half <= 0) continue;
        const int a = Whole(x - std::sqrt(half)), b = Whole(x + std::sqrt(half));
        if (b > a) game::FillRect(gr, a, row, b - a, 1, color);
    }
}

enum Corner { TL = 1, TR = 2, BL = 4, BR = 8, AllCorners = 15 };
// A box with round corners, all in one color.
void Round(void* gr, int x, int y, int w, int h, int r, uint32_t color, int corners = AllCorners) {
    game::FillRect(gr, x + r, y, w - 2 * r, h, color);
    game::FillRect(gr, x, y + r, r, h - 2 * r, color);
    game::FillRect(gr, x + w - r, y + r, r, h - 2 * r, color);
    for (int i = 0; i < 4; ++i) {
        const bool right = i % 2 != 0, low = i > 1;
        const int cx = right ? x + w - r : x, cy = low ? y + h - r : y;
        if (!(corners & 1 << i)) { game::FillRect(gr, cx, cy, r, r, color); continue; }
        const bool little = r <= 12;
        const int half = little ? 6 : 50, edge = little ? 1 : 0;      // the disc begins that far inside its picture
        const int second = little ? 7 : 51;                           // where its right and lower half begin
        Place at;
        at.x = cx + r / 2.0; at.y = cy + r / 2.0; at.sx = at.sy = static_cast<double>(r) / half; at.tint = color;
        if (art::DrawAt(gr, little ? Pic::Disc12 : Pic::Disc101, 0, at, {right ? second : edge, low ? second : edge, half, half})) continue;
        for (int row = 0; row < r; ++row) {
            const double d = low ? row + 0.5 : r - row - 0.5;
            const int len = Whole(std::sqrt(r * r - d * d));
            if (len > 0) game::FillRect(gr, right ? cx : cx + r - len, cy + row, len, 1, color);
        }
    }
}

// A straight glossy stick: a strip of Peggle's frame, which has one for each character.
void Stick(void* gr, Point at, double angle, double from, double to, double thick, int strip, uint32_t tint, uint32_t plain) {
    const double middle = (from + to) / 2, length = to - from;
    Place p;
    p.x = at.x - std::cos(angle) * middle; p.y = at.y - std::sin(angle) * middle;
    p.sx = length / 200; p.sy = thick / 9; p.angle = angle; p.tint = tint;
    if (art::DrawAt(gr, Pic::FrameBottom, strip, p, {200, 0, 200, 9})) return;
    for (double d = from; d < to; d += 1)
        game::FillRect(gr, Whole(at.x - std::cos(angle) * d - thick / 2), Whole(at.y - std::sin(angle) * d - thick / 2), Whole(thick), Whole(thick), plain);
}

// Glides from one shade to another in steps of a few pixels.
void Shades(void* gr, int x, int y, int w, int h, int step, uint32_t first, uint32_t last) {
    for (int i = 0; i < h; i += step) game::FillRect(gr, x, y + i, w, std::min(step, h - i), Mix(first, last, (i + step / 2.0) / h));
}

// ---------------------------------------------------------------- text
std::string Clean(const std::string& s, int maxW, TextSize size) {
    if (game::TextWidth(s, size) <= maxW) return s;
    std::string out = s;
    while (!out.empty() && game::TextWidth(out + "..", size) > maxW) out.pop_back();
    return out.empty() ? out : out + "..";
}
void Text(void* gr, int x, int y, int maxW, const std::string& s, uint32_t color, TextSize size = TextSize::Medium) {
    const std::string t = Clean(s, maxW, size);
    if (!t.empty() && color >> 24) game::DrawText(gr, x, y, t, color, size);
}
void Centered(void* gr, int x, int y, int w, const std::string& s, uint32_t color, TextSize size = TextSize::Medium) {
    const std::string t = Clean(s, w, size);
    if (!t.empty() && color >> 24) game::DrawText(gr, x + (w - game::TextWidth(t, size)) / 2, y, t, color, size);
}
// ---------------------------------------------------------------- who is who
bool You(int player) { return g.online && player == g.net.me; }         // two players at one mouse are both called by name
bool Mine() { return !g.online || g.net.mine; }
bool CanFineAim(const View& v) {
    return g.front == Front::Table && !g_panel && Mine() && v.phase == Phase::Aiming && !v.pulling &&
           (!g.online || (You(v.game.turn) && !g.net.over && !g.net.waiting && g.net.ended.empty()));
}
void ClearFineInput() { g.wheel = 0; g.aimKey = 0; }
std::string Name(int player, int most = 118) {      // only the name gets shorter in a text that would be too long
    return !g.online ? player ? "Player 2" : "Player 1" : Clean(g.net.names[player ? 1 : 0], most, TextSize::Medium);
}
// "You break" or "Bob breaks"
std::string Does(int player, const std::string& you, const std::string& other) { return You(player) ? "You " + you : Name(player) + " " + other; }
std::string TurnOf(int player) { return You(player) ? "Your turn" : Name(player) + "'s turn"; }
std::string Percent(int perMille) { return std::to_string((perMille + 5) / 10) + "%"; }

// ---------------------------------------------------------------- what may be hit
int CountLeft(const View& v, int color) {
    int n = 0;
    for (int i = 1; i < kBalls; ++i) n += v.balls[i].in && ColorOf(i) == color;
    return n;
}
// Nothing left but the eight. Fouls can clear the table before there are colors: then it is for both.
bool OnEight(const View& v, int player) {
    const int color = v.game.color[player];
    return color ? !CountLeft(v, color) : !CountLeft(v, 1) && !CountLeft(v, 2);
}
// Would hitting this ball first be a foul?
bool Allowed(const View& v, int ball) {
    const int me = v.game.turn, mine = v.game.color[me];
    if (v.game.breaking) return true;
    if (OnEight(v, me)) return ball == 8;
    return mine ? ColorOf(ball) == mine : ball != 8;
}

// ---------------------------------------------------------------- balls
constexpr double kFaces[6][3] = {{0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}};
int KindOf(int ball) { return ball == 0 ? 0 : ball == 8 ? 3 : ColorOf(ball); }

// Turns a ball by the way it has rolled since the last picture.
void Roll(Turned& t, const BallView& b) {
    const double d = b.rolled - t.rolled, len = std::hypot(b.heading.x, b.heading.y);
    t.rolled = b.rolled;
    if (!(std::fabs(d) > 1e-9) || !(std::fabs(d) < 1e6) || !(len > 1e-6)) return;
    const double ax = -b.heading.y / len, ay = b.heading.x / len, c = std::cos(d / kBallR), s = std::sin(d / kBallR);
    for (int k = 0; k < 3; ++k) {
        const double x = t.m[0][k], y = t.m[1][k], z = t.m[2][k], along = (ax * x + ay * y) * (1 - c);
        t.m[0][k] = x * c + ay * z * s + ax * along;
        t.m[1][k] = y * c - ax * z * s + ay * along;
        t.m[2][k] = z * c + (ax * y - ay * x) * s;
    }
    for (int k = 0; k < 3; ++k) {       // small errors must not add up
        for (int j = 0; j < k; ++j) {
            const double dot = t.m[0][k] * t.m[0][j] + t.m[1][k] * t.m[1][j] + t.m[2][k] * t.m[2][j];
            for (int i = 0; i < 3; ++i) t.m[i][k] -= dot * t.m[i][j];
        }
        const double n = std::sqrt(t.m[0][k] * t.m[0][k] + t.m[1][k] * t.m[1][k] + t.m[2][k] * t.m[2][k]);
        if (n > 1e-6) for (int i = 0; i < 3; ++i) t.m[i][k] /= n;
        else { t = Turned(); t.rolled = b.rolled; return; }
    }
}

// A round spot on a ball at (x, y) with the radius `ball`: `p` is its middle on a ball of radius 1, `r` its own
// radius there. Seen from above it is an ellipse, and nearer to the middle than p.
void Mark(void* gr, double x, double y, double ball, const double (&p)[3], double r, uint32_t color) {
    const double away = std::hypot(p[0], p[1]), deep = std::sqrt(1 - r * r);
    Place at;
    at.x = x + p[0] * deep * ball; at.y = y + p[1] * deep * ball;
    at.sx = 2 * r * ball * std::max(p[2], 0.02) / 11.9; at.sy = 2 * r * ball / 11.9;
    at.angle = away > 0.01 ? std::atan2(p[1], p[0]) : 0;
    at.tint = color;
    if (!art::DrawAt(gr, Pic::Disc12, 0, at)) Disc(gr, at.x, at.y, r * ball * std::max(p[2], 0.05), color);
}

// The 8 on its white spot, painted on the ball: it turns, tilts and goes round the edge with it. On two
// opposite sides, as on a real one.
void Eight(void* gr, double x, double y, double ball, const Turned& now, double alpha, double light) {
    struct Ring { double up, r; uint32_t color; };
    static const Ring rings[] = {{0, 0.60, 0xFFFFFFFF}, {-0.19, 0.225, 0xFF2A0836}, {0.19, 0.265, 0xFF2A0836}, {-0.195, 0.095, 0xFFFFFFFF}, {0.195, 0.125, 0xFFFFFFFF}};
    for (const double side : {1.0, -1.0}) {
        if (now.m[2][2] * side < -0.3) continue;
        for (const Ring& ring : rings) {
            double p[3];
            const double high = std::sqrt(1 - ring.up * ring.up) * side;
            for (int i = 0; i < 3; ++i) p[i] = now.m[i][1] * ring.up + now.m[i][2] * high;
            const double seen = std::clamp(p[2] / 0.2, 0.0, 1.0);       // what goes over the edge fades
            if (seen > 0) Mark(gr, x, y, ball, p, ring.r, Fade(Mix(0xFF000000, ring.color, light), alpha * seen));
        }
    }
}

// A round spot on the surface of a ball, seen from above.
void Spot(void* gr, double x, double y, double scale, const double (&p)[3], double r, uint32_t color) {
    const double flat = std::max(p[2], 0.05), away = std::hypot(p[0], p[1]);
    Place at;
    at.x = x + p[0] * 8 * scale; at.y = y + p[1] * 8 * scale;
    at.sx = 2 * r * scale * (away > 0.01 ? flat : 1) / 11.9; at.sy = 2 * r * scale / 11.9;
    at.angle = away > 0.01 ? std::atan2(p[1], p[0]) : 0;
    at.tint = color;
    if (!art::DrawAt(gr, Pic::Disc12, 0, at)) Disc(gr, at.x, at.y, r * scale * flat, color);
}

const Turned kUpright;
// `light` 1: normal, 0: black. `t` null: a ball in a display, with its mark up.
void Ball(void* gr, int ball, double x, double y, double r, const Turned* t = nullptr, double light = 1, double alpha = 1) {
    const int kind = KindOf(ball);
    const double k = r / kBallR;
    const auto shade = [&](uint32_t c) { return Fade(Mix(0xFF000000, c, light), alpha); };
    const bool pictures = art::Has(Pic::Peg) && art::Has(Pic::Disc12);
    if (kind == 0) {                    // ivory, brighter toward the lamp
        Disc(gr, x, y, r, shade(0xFF4A5866));
        Disc(gr, x, y, r - 0.7 * k, shade(0xFFB9C6D2));
        Disc(gr, x - 0.7 * k, y - 0.9 * k, r - 1.9 * k, shade(0xFFDDE6EE));
        Disc(gr, x - 1.3 * k, y - 1.6 * k, r - 3.7 * k, shade(0xFFF6F9FC));
    } else {
        Place at;
        at.x = x; at.y = y; at.sx = at.sy = r / 9.86; at.tint = Fade(Gray(light), alpha);
        if (!art::DrawAt(gr, Pic::Peg, kind == 1 ? 5 : kind == 2 ? 4 : 6, at)) {
            constexpr uint32_t dark[] = {0, 0xFF7A2E08, 0xFF10247A, 0xFF5A0E6C}, face[] = {0, 0xFFF07818, 0xFF2E62E0, 0xFFB838D0};
            Disc(gr, x, y, r, shade(dark[kind]));
            Disc(gr, x, y, r - 1.2 * k, shade(face[kind]));
            Disc(gr, x - 2.6 * k, y - 2.8 * k, 2 * k, shade(0xFFFFFFFF));
        }
    }
    if (!pictures && kind != 3) return;
    // Marks that move with the surface show how it rolls: red dots on the cue ball as on training
    // balls, a light spot on the colors, and the 8 on its white spot.
    const Turned& now = t ? *t : kUpright;
    if (!t && kind != 3) return;
    if (kind == 3) { Eight(gr, x, y, r * 0.93, now, alpha, light); return; }
    for (int f = 0; f < 6; ++f) {
        if (kind != 0 && f > 1) break;
        double p[3];
        for (int i = 0; i < 3; ++i) p[i] = now.m[i][0] * kFaces[f][0] + now.m[i][1] * kFaces[f][1] + now.m[i][2] * kFaces[f][2];
        if (p[2] < 0.12) continue;
        const double clear = std::clamp((p[2] - 0.12) / 0.25, 0.0, 1.0);
        if (kind == 0) { Spot(gr, x, y, k * 0.93, p, 1.7, Fade(shade(0xFFD23A2E), clear)); continue; }
        Spot(gr, x, y, k * 0.75, p, 4.2, Fade(shade(kind == 1 ? 0xFF8A2C04 : 0xFF0E2A90), clear * 0.8));
        Spot(gr, x, y, k * 0.75, p, 3.0, Fade(shade(0xFFFFFFFF), clear));
    }
}

// ---------------------------------------------------------------- the table
// The black holes, on the screen. All six look the same size: that at which a ball falls into a
// corner. For the middle ones the game uses a smaller circle, so theirs lie farther back. How far
// is measured: a ball that has not fallen is then never more than half over the black.
// Pockets above 100% are drawn a little smaller than they are, or the upper middle one would lie
// under the portrait: there a ball falls when it reaches the edge.
struct Hole { double x, y, r; };
Hole HoleOf(const Table& t, int k) {
    const Pocket& p = t.pocket[k];
    const double size = t.side / static_cast<double>(kSide), more = std::max(0.0, size - 1);
    const double back = more > 0 ? 12.5 - 8.5 * more : 13.4 * size - 0.9;
    const double y = k % 3 != 1 ? p.y / kPixel : k > 2 ? kTableH + back : -back;
    return {kLeft + p.x / kPixel, kTop + y, more > 0 ? 19 + 14 * more : t.pocket[0].r / kPixel};
}

// Where a potted ball starts to fall: on the edge of its pocket. `seen` is where it was last drawn.
// That can be far away if pictures were skipped, so it only tells the side.
void Fall(const Table& t, Point place, Point seen, Point& from, Point& to) {
    Hole hole = HoleOf(t, 0);
    for (int k = 1; k < 6; ++k) {
        const Hole p = HoleOf(t, k);
        if (std::hypot(p.x - place.x, p.y - place.y) < std::hypot(hole.x - place.x, hole.y - place.y)) hole = p;
    }
    to = {hole.x, hole.y};
    double dx = seen.x - hole.x, dy = seen.y - hole.y;
    if (!(std::hypot(dx, dy) < 2000)) { dx = 400 - hole.x; dy = 312 - hole.y; }     // not known: from the middle
    const double away = std::hypot(dx, dy), part = away > hole.r ? hole.r / away : 1;
    from = {hole.x + dx * part, hole.y + dy * part};
}

// A pair of brass and bottle-green shades, with pools of light on the wall.
// Everything here uses the game's drawing calls, including on a plain 800x600
// display with both picture switches off.
void Light(void* gr, double x, double y, double w, double h, uint32_t color) {
    art::DrawAt(gr, Pic::Glow, 0, {x, y, w / 48, h / 48, 0, color, true});
}
void Oval(void* gr, double x, double y, double w, double h, uint32_t color) {
    art::DrawAt(gr, Pic::Disc101, 0, {x, y, w / 101, h / 101, 0, color});
}
void Inlay(void* gr, double x, double y, double w, double h, double angle, uint32_t color) {
    // A solid portion of the white disc gives a fine straight edge at any angle.
    art::DrawAt(gr, Pic::Disc101, 0, {x, y, w / 40, h / 40, angle, color}, {30, 30, 40, 40});
}

void HangingLamp(void* gr, int x) {
    Light(gr, x, 124, 376, 188, 0xFF36546B);
    game::FillRect(gr, x - 3, 42, 6, 34, 0xFF100E1C);
    game::FillRect(gr, x - 2, 42, 4, 34, 0xFFB9783B);
    game::FillRect(gr, x - 1, 42, 1, 34, 0xFFFFE199);
    Disc(gr, x, 74, 8, 0xFF552C18);
    Disc(gr, x, 73, 7, 0xFFC48341);
    Disc(gr, x - 2, 71, 3, 0xFFFFECA9);
    Oval(gr, x, 98, 95, 16, 0xFF09172A);
    // A flared shade and a narrow band of brass around its base.
    for (int i = 0; i < 22; ++i) {
        const int r = 10 + (i * (i + 35) + 16) / 33;
        const double t = (i - 5) / 17.0;
        game::FillRect(gr, x - r - 1, 76 + i, 2 * r + 2, 1, 0xFF072431);
        game::FillRect(gr, x - r, 76 + i, 2 * r, 1, Mix(0xFF17A092, 0xFF04484F, t * t));
        game::FillRect(gr, x - 2 * r / 3, 76 + i, std::max(1, r / 3), 1, 0x365EF8BC);
    }
    game::FillRect(gr, x - 12, 76, 24, 2, 0xFFDBA658);
    Oval(gr, x, 98, 95, 13, 0xFF814323);
    Oval(gr, x, 97, 93, 10, 0xFFE8AB60);
    Oval(gr, x, 98, 87, 8, 0xFFFFE596);
    Oval(gr, x, 98, 73, 5, 0xFFFFFFDB);
    Light(gr, x, 101, 200, 43, 0xFFAA6F27);
    Light(gr, x, 119, 234, 80, 0xFF654317);
}

// A brass sign in the extra space outside the table. At 4:3 and on narrow
// displays the ball tube and power meter already fill that space.
void ClubSign(void* gr, bool right) {
    if (wide::g_beside < 65) return;
    const wide::Along side(right ? wide::WithRight : wide::WithLeft);
    const double x = right ? 716 - wide::g_beside / 2 : 84 + wide::g_beside / 2;
    const double y = 310, k = std::min(1.0, wide::g_beside / 120.0);
    // Keep the edges sharp even where the sign is too small for a ball.
    const auto disc = [&](double dx, double dy, double radius, uint32_t color) {
        Oval(gr, x + dx * k, y + dy * k, 2 * radius * k, 2 * radius * k, color);
    };
    Light(gr, x, y, k * 228, 494, 0xFF163C67);
    for (int sign : {-1, 1}) {
        const double dx = sign * k;
        for (int i : {-1, 1}) {
            Inlay(gr, x + dx * 46, y + i * 127, k * 1.2, 164, 0, 0x4247AEBC);
            Inlay(gr, x + dx * 40, y + i * 106, k, 161, 0, 0x2747AEBC);
            Inlay(gr, x + dx * 46, y + i * 209, k * 4, k * 4, kPi / 4, 0x99C89C5F);
            Inlay(gr, x + dx * 40, y + i * 186, k * 3, k * 3, kPi / 4, 0x996CA8AB);
            Inlay(gr, x + dx * 19, y + i * 78 * k, k * 1.5, k * 94, sign * i * kPi / 8, 0xCCA26E38);
            Inlay(gr, x + dx * 13, y + i * 70 * k, k, k * 68, sign * i * kPi / 8, 0x8857C9C6);
        }
        for (int i : {126, 148}) {
            const double sz = k * (i == 126 ? 10 : 5);
            Inlay(gr, x, y + dx * i, sz, sz, kPi / 4, 0xFFD09C56);
        }
    }
    disc(0, 3, 42, 0x85030B14);
    disc(0, 0, 41, 0xFF87502C);
    disc(0, -1, 40, 0xFFCE985A);
    disc(0, 0, 38, 0xFF0D253D);
    disc(0, 0, 34, 0xFF457683);
    disc(0, 0, 33, 0xFF102F43);
    for (int sign : {-1, 1}) {
        const double angle = sign * kPi / 4;
        Inlay(gr, x, y, k * 99, k * 3.5, angle, 0xFFE8C483);
        Inlay(gr, x + sign * 26 * k, y + 26 * k, k * 26, k * 5, angle, 0xFF9E5834);
        Inlay(gr, x + sign * 32 * k, y + 32 * k, k * 3, k * 5, angle, 0xFFE9AD59);
    }
    disc(0, 0, 20, 0xFFE3AD60);
    disc(0, 0, 18.5, 0xFF050B1E);
    disc(-2, -2, 16, 0xFF13233A);
    disc(0, 0, 12, 0xFFEFCC8C);
    disc(0, 0, 10.5, 0xFFFFE8B2);
    disc(-10, -12, 2, 0xB6EDF6FF);
    for (int sign : {-1, 1}) {
        disc(0, 3.4 * sign, 4.8, 0xFF1A2332);
        disc(0, 3.4 * sign, 2.1, 0xFFFFE8B2);
    }
}

void DrawBackground(void* gr) {
    game::FillRect(gr, 0, 0, 800, 600, 0xFF080F26);    // nothing of the menu may show through
    Shades(gr, 0, 40, 800, 240, 8, 0xFF0A1128, 0xFF142F4A);
    Shades(gr, 0, 280, 800, 312, 8, 0xFF142F4A, 0xFF070A21);
    // Slim brass rails cast a shadow across the indigo wall.
    for (int y : {71, 568}) {
        game::FillRect(gr, 0, y, 800, 5, 0xFF050A1B);
        game::FillRect(gr, 0, y, 800, 2, 0xFF74472F);
        game::FillRect(gr, 0, y, 800, 1, 0xFFBB8F55);
        game::FillRect(gr, 0, y + 6, 800, 1, 0x52419AAD);
    }
    if (!art::Has(Pic::Disc101)) return;
    ClubSign(gr, false);
    ClubSign(gr, true);
    for (int x : {200, 600}) HangingLamp(gr, x);
    for (int sign : {-1, 1}) {
        const double x = 400 + sign * 256;
        Light(gr, x, 530, 268, 100, 0xFF143261);
        for (int i : {-1, 1}) {
            const double z = x + 35 * i;
            Inlay(gr, z, 529, 44, 1, 0, 0xFFC99054);
            Inlay(gr, z + 7 * i, 533, 26, 1, 0, 0xFF6C5948);
        }
        Inlay(gr, x, 529, 12, 12, kPi / 4, 0xFFD3A566);
        Inlay(gr, x, 529, 8, 8, kPi / 4, 0xFF18375C);
        Inlay(gr, x, 529, 4, 4, kPi / 4, 0xFF63B6BF);
    }
}

void Rail(void* gr, int x, int y, int w, int h, bool across) {     // wood, lighter on its upper left side
    constexpr uint32_t wood[] = {0xFFB06A34, 0xFF97552A, 0xFF7E4422, 0xFF5E2F18};
    const int deep = across ? h : w;
    for (int i = 0; i < deep; i += 2) {
        const double at = std::min(3.0, 3.0 * (i + 0.5) / std::max(1, deep - 1));
        const int n = std::min(2, static_cast<int>(at));
        const uint32_t c = Mix(wood[n], wood[n + 1], at - n);
        const int t = std::min(2, deep - i);
        across ? game::FillRect(gr, x, y + i, w, t, c) : game::FillRect(gr, x + i, y, t, h, c);
    }
}

// `breaking`: show where the cue ball may lie for the break.
void DrawTable(void* gr, const Table& t, bool breaking) {
    const int x = kLeft - kRail, y = kTop - kRail, w = 560 + 2 * kRail, h = 280 + 2 * kRail;
    for (int i = 0; i < 4; ++i) Round(gr, x + 1 + i, y + 3 + i, w + 4 - i, h + 4 - i, 26, 0x20000010);
    Round(gr, x, y, w, h, 24, kOutline);
    Round(gr, x + 1, y + 1, w - 2, h - 2, 23, kBronzeLight);
    Round(gr, x + 2, y + 2, w - 3, h - 3, 22, kBronzeDark);
    Round(gr, x + 3, y + 3, w - 6, h - 6, 21, kBronze);
    // Wood between the metal corners and side plates.
    const int in = 20;                  // from the outer edge to the cushions
    const int span[2][2] = {{x + 48, 400 - 27}, {400 + 27, x + w - 48}};
    for (const auto& s : span) for (const bool low : {false, true}) {
        const int ry = low ? kBottom + kCushion : y + 3;
        game::FillRect(gr, s[0] - 2, ry, s[1] - s[0] + 4, in - 3, kBronzeDark);
        Rail(gr, s[0], ry, s[1] - s[0], in - 3, true);
    }
    for (const bool right : {false, true}) {
        const int rx = right ? kRight + kCushion : x + 3;
        game::FillRect(gr, rx, y + 46, in - 3, h - 92, kBronzeDark);
        Rail(gr, rx, y + 48, in - 3, h - 96, false);
    }
    for (int i = 1; i < 8; ++i) if (i != 4) for (const double dy : {y + 11.0, y + h - 11.0}) {
        Disc(gr, kLeft + i * 70, dy + 0.6, 2.6, 0x90000000);
        Disc(gr, kLeft + i * 70, dy, 2.2, 0xFFF8E8C0);
    }
    for (int i = 1; i < 4; ++i) for (const double dx : {x + 11.0, x + w - 11.0}) {
        Disc(gr, dx, kTop + i * 70 + 0.6, 2.6, 0x90000000);
        Disc(gr, dx, kTop + i * 70, 2.2, 0xFFF8E8C0);
    }
    for (int k = 0; k < 6; ++k) {       // metal around the pockets; the cloth covers its inner side
        const Hole p = HoleOf(t, k);
        Disc(gr, p.x, p.y, p.r + 4, kBronzeDark);
        Disc(gr, p.x, p.y, p.r + 3, kBronzeLight);
        Disc(gr, p.x + 0.8, p.y + 0.8, p.r + 2, kBronze);
    }
    // Cloth, lit from above the middle.
    const int cx = kLeft - kCushion, cy = kTop - kCushion, cw = 560 + 2 * kCushion, ch = 280 + 2 * kCushion;
    for (int i = 0; i < ch; i += 7) {
        const double d = (i + 3.5 - ch / 2.0) / (ch / 2.0);
        game::FillRect(gr, cx, cy + i, cw, std::min(7, ch - i), Mix(kClothLight, kClothDark, 0.75 * d * d));
    }
    for (int i = 0; i < cw / 2; i += 14) {
        const double d = 1 - (i + 7) / (cw / 2.0);
        const uint32_t c = Fade(kClothDark | 0xFF000000, 0.8 * d * d);
        game::FillRect(gr, cx + i, cy, 14, ch, c);
        game::FillRect(gr, cx + cw - i - 14, cy, 14, ch, c);
    }
    Disc(gr, kLeft + 420, kTop + 140, 2, 0x50FFFFFF);
    const int line = Whole(kLineX);
    if (breaking) game::FillRect(gr, kLeft, kTop, line - kLeft, 280, 0x1CFFFFFF);
    for (int i = 0; i < 280; i += 8) game::FillRect(gr, line, kTop + i, 1, 4, breaking ? 0xB0FFFFFF : 0x38FFFFFF);
    // Cushions, exactly as long as the ones the balls meet.
    constexpr uint32_t top = 0xFF35B4B4, body = 0xFF1E8A90, edge = 0xFF7FE6DC, under = 0x48001018;
    const double corner = t.corner / kPixel, side = t.side / kPixel;
    const int a = Whole(corner), m = Whole(side), r = 5;
    const int along[2][2] = {{kLeft + a - r, 400 - m + r}, {400 + m - r, kRight - a + r}};
    for (const auto& s : along) {
        const int len = s[1] - s[0];
        Round(gr, s[0] + 1, cy, len, kCushion + 4, r, under, BL | BR);
        Round(gr, s[0], cy, len, kCushion, r, edge, BL | BR);
        Round(gr, s[0] + 1, cy, len - 2, kCushion - 1, r - 1, body, BL | BR);
        game::FillRect(gr, s[0] + 1, cy, len - 2, 3, Mix(body, kOutline, 0.45));
        Round(gr, s[0], kBottom, len, kCushion, r, edge, TL | TR);
        Round(gr, s[0] + 1, kBottom + 1, len - 2, kCushion - 1, r - 1, top, TL | TR);
        game::FillRect(gr, s[0] + 1, kBottom + kCushion - 5, len - 2, 5, body);
    }
    for (const bool right : {false, true}) {
        const int sx = right ? kRight : cx, sy = kTop + a - r, len = 280 - 2 * a + 2 * r, round = right ? TL | BL : TR | BR;
        if (!right) Round(gr, sx, sy + 1, kCushion + 3, len, r, under, round);
        Round(gr, sx, sy, kCushion, len, r, edge, round);
        Round(gr, right ? sx + 1 : sx, sy + 1, kCushion - 1, len - 2, r - 1, right ? top : body, round);
        game::FillRect(gr, right ? sx + kCushion - 5 : sx, sy + 1, right ? 5 : 3, len - 2, right ? body : Mix(body, kOutline, 0.45));
    }
    for (int k = 0; k < 6; ++k) {
        const Hole p = HoleOf(t, k);
        Disc(gr, p.x, p.y, p.r, 0xFF1E1420);
        Disc(gr, p.x + 0.5, p.y + 1.2, p.r - 1.5, 0xFF0C0810);
        Disc(gr, p.x + 1, p.y + 2.5, p.r - 4.5, 0xFF040206);
    }
}

// ---------------------------------------------------------------- aiming
void Dots(void* gr, Point a, Point b, double from, double to, double gap, double r, uint32_t color) {
    const double dx = b.x - a.x, dy = b.y - a.y, d = std::hypot(dx, dy);
    if (!(d > 0.01) || d > 2000) return;
    for (double s = from; s < d - to; s += gap) Disc(gr, a.x + dx * s / d, a.y + dy * s / d, r, color);
}

void DrawAim(void* gr, const View& v) {
    const Point cue = v.balls[0].at;
    const bool good = v.aimBall < 1 || v.aimBall >= kBalls || Allowed(v, v.aimBall);
    const uint32_t line = good ? 0xF0FFFBE0 : 0xF0FF9A8A;
    Dots(gr, cue, v.aimEnd, kBallR + 7, kBallR + 2, 9, 1.75, 0x70001820);
    Dots(gr, cue, v.aimEnd, kBallR + 7, kBallR + 2, 9, 1.25, line);
    if (std::hypot(v.aimEnd.x - cue.x, v.aimEnd.y - cue.y) > 2) {
        Disc(gr, v.aimEnd.x, v.aimEnd.y, kBallR, Fade(line, 0.25));
        for (int i = 0; i < 24; ++i) Disc(gr, v.aimEnd.x + std::cos(i * kPi / 12) * (kBallR - 0.7), v.aimEnd.y + std::sin(i * kPi / 12) * (kBallR - 0.7), 0.95, line);
    }
    if (!v.aimHits || v.aimBall < 1 || v.aimBall >= kBalls) return;
    if (!good) {                        // a cross, so that color is not the only sign
        for (const double turn : {kPi / 4, -kPi / 4}) {
            const Point c = {v.aimEnd.x + std::cos(turn) * 5, v.aimEnd.y + std::sin(turn) * 5};
            Stick(gr, c, turn, 0, 10, 2.4, 7, kWhite, kRed);
        }
    }
    // Where the cue ball goes after that. A full hit leaves it almost there, then there is nothing to see.
    Dots(gr, v.aimEnd, v.aimCueTo, kBallR + 4, 0, 7, 1.7, 0x70001820);
    Dots(gr, v.aimEnd, v.aimCueTo, kBallR + 4, 0, 7, 1.2, 0xD0FFFFFF);
    Dots(gr, v.balls[v.aimBall].at, v.aimBallTo, kBallR + 4, 0, 7, 1.7, 0x70001820);
    Dots(gr, v.balls[v.aimBall].at, v.aimBallTo, kBallR + 4, 0, 7, 1.2, kColorOf[KindOf(v.aimBall)]);
}

void DrawCue(void* gr, Point ball, double angle, double back, double alpha) {
    const Point shadow = {ball.x + 3, ball.y + 6};
    const double a = kBallR + 3 + back;
    int* const clip = reinterpret_cast<int*>(static_cast<uint8_t*>(gr) + 0x20);     // on a wide screen it is whole beside the table too
    const int was[2] = {clip[0], clip[2]}, more = wide::g_beside > 0 ? static_cast<int>(std::ceil(wide::g_beside)) : 0;
    clip[0] -= more; clip[2] += 2 * more;
    Stick(gr, shadow, angle, a, a + 236, 6, 5, Fade(0x60000008, alpha), Fade(0x60000008, alpha));
    const auto part = [&](double from, double to, double thick, int strip, uint32_t plain, uint32_t tint = kWhite) {
        Stick(gr, ball, angle, a + from, a + to, thick, strip, Fade(tint, alpha), Fade(plain, alpha));
    };
    part(0, 3, 4.4, 0, 0xFF4A90E0);     // chalk
    part(3, 9, 4.6, 9, 0xFFF0F0F0);
    part(9, 60, 5, 9, 0xFFE8C070, 0xFFF2CC88);
    part(60, 128, 5.7, 9, 0xFFE8C070, 0xFFEABF78);
    part(128, 132, 6.4, 9, 0xFFF0F0F0);
    part(132, 172, 6.6, 5, 0xFF401018);
    part(172, 230, 7.2, 7, 0xFFC02020);
    part(230, 236, 7.4, 5, 0xFF401018);
    clip[0] = was[0]; clip[2] = was[1];
}

// ---------------------------------------------------------------- effects
void DrawFlashes(void* gr, double now) {
    for (const Flash& f : g.flashes) {
        const double t = (now - f.since) / kFlashTime;
        if (t < 0 || t >= 1) continue;
        Place at;
        at.x = f.at.x; at.y = f.at.y; at.sx = at.sy = 0.9 + 1.6 * t; at.tint = Mix(0xFF000000, f.color, 1 - t); at.add = true;
        art::DrawAt(gr, Pic::Glow, 0, at);
        for (int i = 0; i < 6; ++i) {
            const double a = (i + f.spin * 0.37) * kPi / 3, d = 8 + 26 * std::sqrt(t);
            Place s;
            s.x = f.at.x + std::cos(a) * d; s.y = f.at.y + std::sin(a) * d; s.add = true;
            art::DrawAt(gr, Pic::Sparkle, std::min(13, static_cast<int>(t * 14)), s);
        }
    }
}

void DrawDrops(void* gr, double now) {
    for (const Drop& d : g.drops) {
        const double t = (now - d.since) / kDropTime;
        if (t < 0 || t >= 1) continue;
        const double go = std::min(1.0, t * 2);
        Ball(gr, d.ball, d.from.x + (d.to.x - d.from.x) * go, d.from.y + (d.to.y - d.from.y) * go + 3 * t, kBallR * (1 - 0.4 * t), &g.turned[d.ball], 1 - t);
    }
}

// ---------------------------------------------------------------- the frame of a Peggle level
void DrawFrame(void* gr) {
    const wide::Along frame(wide::Frame);
    const int c = kTheme;
    struct { Pic pic; int x, y; } const parts[] = {     // the places of 0x4439B0
        {Pic::FrameTopLeft, 0, 0}, {Pic::FrameTop1, 130, 42}, {Pic::FrameTop2, 292, 0}, {Pic::FrameTop3, 477, 0}, {Pic::FrameTop4, 511, 42},
        {Pic::FrameTopRight, 673, 0}, {Pic::FrameLeft1, 0, 147}, {Pic::FrameLeft2, 66, 147}, {Pic::FrameRight1, 722, 147}, {Pic::FrameRight2, 795, 147},
        {Pic::FrameBottomLeft, 0, 499}, {Pic::FrameBottom, 99, 591}, {Pic::FrameBottomRight, 707, 499}};
    // Behind them, for the gaps and if one of them is missing.
    game::FillRect(gr, 0, 0, kInL, 600, 0xFF2A5AB8);
    game::FillRect(gr, kInR, 0, 800 - kInR, 600, 0xFF2A5AB8);
    game::FillRect(gr, kInL, 0, kInR - kInL, 42, 0xFF2A5AB8);
    game::FillRect(gr, kInL, kInB, kInR - kInL, 600 - kInB, 0xFF2A5AB8);
    bool all = true;
    for (const auto& p : parts) all &= art::Draw(gr, p.pic, c, p.x, p.y);
    if (!all) {
        constexpr uint32_t line = 0xFFE0BC78;
        game::FillRect(gr, kInL - 2, 42, 2, kInB - 42, line);
        game::FillRect(gr, kInR, 42, 2, kInB - 42, line);
        game::FillRect(gr, kInL - 2, 40, kInR - kInL + 4, 2, line);
        game::FillRect(gr, kInL - 2, kInB, kInR - kInL + 4, 2, line);
    }
}

constexpr int kTubeX = 39, kTubeFloor = 497, kTubeStep = 19;

void DrawTube(void* gr, const View& v, double now) {
    const wide::Along left(wide::WithLeft);
    if (!art::Draw(gr, Pic::TubeBack, 0, 24, 180)) game::FillRect(gr, 24, 180, 30, kTubeFloor - 178, 0xFF08101E);
    else game::FillRect(gr, 24, 180, 30, kTubeFloor - 178, 0xD0060812);
    int n = 0;
    for (const int ball : v.potted) {
        if (ball < 1 || ball >= kBalls || n >= 15) continue;
        const double rest = kTubeFloor - 10 - kTubeStep * n++;
        double since = 100;
        for (const auto& f : g.tube) if (f.first == ball) since = now - f.second;
        const double t = std::clamp((since - kDropTime) / kFallTime, 0.0, 1.0);
        if (since >= kDropTime) Ball(gr, ball, kTubeX, 190 + (rest - 190) * t * t, 9);
    }
    if (!art::Draw(gr, Pic::Tube, 0, 0, 62)) {
        Round(gr, 6, 90, 66, 66, 20, 0xFFE0BC78);
        Round(gr, 9, 93, 60, 60, 18, 0xFF0C3A34);
        constexpr uint32_t line = 0xFFE0BC78;
        game::FillRect(gr, 22, 176, 2, kTubeFloor - 174, line);
        game::FillRect(gr, 54, 176, 2, kTubeFloor - 174, line);
        game::FillRect(gr, 22, kTubeFloor + 1, 34, 2, line);
    }
    art::Draw(gr, Pic::TubeGlass, 0, 3, 92);
    // In the round window: what this player has to pot now.
    if (v.game.over) return;
    const int me = v.game.turn, color = v.game.color[me];
    if (OnEight(v, me)) Ball(gr, 8, 40, 124, 17);
    else if (color) Ball(gr, color == 1 ? 1 : 9, 40, 124, 17);
    else { Ball(gr, 1, 31, 119, 11); Ball(gr, 9, 48, 129, 11); }
}

void DrawPower(void* gr, const View& v, double now) {
    const wide::Along right(wide::WithRight);
    constexpr int parts = 25;
    if (!art::Draw(gr, Pic::Meter, 0, 714, 62, kWhite, false, 461)) {
        Round(gr, 728, 90, 66, 66, 20, 0xFFE0BC78);
        Round(gr, 731, 93, 60, 60, 18, 0xFF5A1808);
        game::FillRect(gr, 733, 168, 55, 354, 0xFFE0BC78);
        game::FillRect(gr, 735, 170, 51, 350, 0xFF380C0C);
        for (int i = 0; i < parts; ++i) game::FillRect(gr, 737, 509 - 14 * i, 47, 12, 0xFF5A1818);
    }
    // While the balls roll, the power of the shot fades slowly.
    const double after = now - g.struck;
    const bool pulling = v.phase == Phase::Aiming && v.pulling;
    const double power = pulling ? v.power : v.phase == Phase::Rolling || after < 1 ? g.strikePower : 0;
    const double alpha = pulling ? 1 : std::clamp(1.6 - after, 0.0, 1.0);
    const int lit = std::clamp(static_cast<int>(std::ceil(power * parts - 1e-6)), 0, parts);
    if (alpha > 0) for (int i = 0; i < lit; ++i) {
        const Pic pic = i == 0 ? Pic::MeterBottom : i == parts - 1 ? Pic::MeterTop : Pic::MeterPart;
        const int y = 509 - 14 * i;
        if (!art::Draw(gr, pic, 0, 737, y, Fade(kWhite, alpha))) game::FillRect(gr, 737, y, 47, 12, Fade(Mix(0xFFFFD028, 0xFFFF5018, i / 24.0), alpha));
        else if (pulling && i == lit - 1) art::Draw(gr, pic, 0, 737, y, 0xFF606060, true);
    }
    if (alpha > 0 && power > 0) Centered(gr, 728, 114, 64, Percent(static_cast<int>(power * 1000 + 0.5)), Fade(kWhite, alpha), TextSize::Plain);
    else Centered(gr, 728, 116, 64, "Power", 0xFFFFE0B0, TextSize::Small);
}

void DrawNames(void* gr, const View& v, double now) {
    for (int p = 0; p < 2; ++p) {
        const int x = p ? 488 : 110;
        const bool mine = !v.game.over && v.game.turn == p;
        const wide::Along along(wide::Frame);
        if (!art::Draw(gr, p ? Pic::NameRight : Pic::NameLeft, 0, x, 0)) {
            Round(gr, x, 2, 204, 40, 12, 0xFF0A4A58);
            Round(gr, x + 2, 4, 200, 36, 11, 0xFF1020A0);
        }
        if (mine) {
            const double soft = std::clamp((now - g.banner.since) / 0.25, 0.0, 1.0);
            if (!art::Draw(gr, Pic::NameLit, 0, p ? 492 : 113, 2, Fade(kWhite, soft))) Round(gr, x + 2, 4, 200, 36, 11, 0xFF1C78D8);
        }
        wide::g_place = p ? wide::Middle : wide::WithLeft;          // the names stand at the outer and inner end
        Text(gr, x + 12, 13, 78, Name(p, 78), mine ? kWhite : kDim);
        wide::g_place = p ? wide::WithRight : wide::Middle;
        const int color = v.game.color[p], left = color ? CountLeft(v, color) : 0;
        const int bx = x + 100;
        if (!color) { Centered(gr, bx - 6, 15, 100, "open table", mine ? kWhite : kDim, TextSize::Small); continue; }
        if (!left) {
            Text(gr, bx + 4, 15, 60, "8-ball", mine ? kWhite : kDim, TextSize::Small);
            Ball(gr, 8, bx + 78, 22, 9);
            continue;
        }
        for (int i = 0; i < 7; ++i) {
            const double cx = bx + 13.5 * i + 2;
            if (i < 7 - left) { Disc(gr, cx, 22, 4.4, 0x80000838); Disc(gr, cx, 22, 1.4, 0xA0B4C8F0); }
            else Ball(gr, color == 1 ? 1 : 9, cx, 22, 6.6);
        }
    }
}

void DrawMedal(void* gr, const View& v, double now) {
    const int who = v.game.over && v.game.winner >= 0 ? v.game.winner : v.game.turn;
    const int face = kFace[who ? 1 : 0];
    Place back;
    back.x = 400; back.y = 80;
    const bool art0 = art::DrawAt(gr, Pic::OrbBack, face, back);
    if (!art0) { Disc(gr, 400, 73, 58, kBronze); Disc(gr, 400, 73, 48, who ? 0xFF2E9A3C : 0xFF3E8AE0); }
    Place head;
    const double pop = std::clamp((now - g.banner.since) / 0.2, 0.0, 1.0);
    head.x = 400; head.y = 74; head.sx = head.sy = (0.94 + 0.06 * pop) * 84 / 61;
    // The picture is square and the ring round: toward the bottom only as wide as the ring hides.
    // Each part begins a little inside the one above, or a thin line would show between them.
    bool drawn = art0 && art::Has(Pic::Orb);
    constexpr Part rows[] = {{0, 0, 61, 44}, {4, 42, 53, 9}, {9, 49, 43, 7}, {16, 54, 29, 7}};
    for (const Part& r : rows) if (drawn) {
        Place part = head;
        part.y += (r.y + r.h / 2.0 - 30.5) * head.sy;
        drawn = art::DrawAt(gr, Pic::Faces, face, part, r);
    }
    art::Draw(gr, Pic::Orb, 0, 312, 0);
    if (!drawn) Centered(gr, 360, 58, 80, std::to_string(who + 1), kWhite, TextSize::Huge);
    Centered(gr, 350, 5, 100, v.game.over ? "winner" : You(who) ? "your turn" : "turn", 0xFFFFE7A8, TextSize::Small);
}

// ---------------------------------------------------------------- buttons and boxes
bool Enabled(int item) {
    switch (item) {
    case MenuBtn: return g.front == Front::Table;
    case KeepBtn: case QuitBtn: return g.front == Front::Ask;
    case AgainBtn: return g.front == Front::Result && (!g.online || (g.net.ended.empty() && !g.net.iAgreed));
    case ChangeBtn: return g.front == Front::Result && g.online && g.net.me == 0 && g.net.ended.empty();
    case LeaveBtn: return g.front == Front::Result;
    case None: return false;
    }
    return g_panel && g.front == Front::Table && (!g.online || g.net.me == 0);
}
bool Settled(double now) { return g.front == Front::Table || now - g.overSince >= kSettleTime * (g.front == Front::Ask ? 0.4 : 1); }

// The button Menu is on the left panel, which stands farther out on a wide screen.
bool Under(int item, double x, double y) { return g.rects[item].Has(item == MenuBtn ? x + wide::g_beside : x, y); }

int LookOf(int item, double now) {      // 0 normal, 1 under the mouse or chosen with the keys, 2 pressed
    const bool under = Under(item, g.x, g.y);
    if (g.flash == item && now - g.flashSince < kPressTime) return 2;
    if (!Enabled(item)) return 0;
    if (g.pressed == item && under) return 2;
    return (under && g.pressed == None) || (g.front != Front::Table && g.focus == item) ? 1 : 0;
}

void Button(void* gr, int item, const std::string& label, int x, int y, int w, double now) {
    constexpr int h = 34;
    g.rects[item] = {x, y, w, h};
    const int look = LookOf(item, now);
    if (g.focus == item && !game::DrawArt(gr, game::Art::Plate, 0, x + 7, y + 1, w - 14, h - 3)) game::FillRect(gr, x + 7, y + 1, w - 14, h - 3, kWhite);
    if (!game::DrawArt(gr, game::Art::Button, look, x, y, w, h)) {
        constexpr uint32_t face[] = {0xFFBE320A, 0xFFE07808, 0xFFC8A000};
        game::FillRect(gr, x + 9, y + 3, w - 18, h - 7, face[look]);
    }
    Centered(gr, x + 12, y + 8, w - 24, label, kWhite, look == 2 ? TextSize::ButtonDown : look == 1 ? TextSize::ButtonOver : TextSize::Button);
}
void SmallButton(void* gr, int item, const std::string& label, int x, int y, int w, double now, bool on = false) {
    constexpr int h = 27;
    g.rects[item] = {x, y, w, h};
    const int look = on ? 2 : LookOf(item, now);
    if (!game::DrawArt(gr, game::Art::Toggle, look, x, y, w, h)) {
        constexpr uint32_t face[] = {0xFF0A14D2, 0xFF1478F0, 0xFF1E9A40};
        game::FillRect(gr, x, y, w, h, kTeal);
        game::FillRect(gr, x + 2, y + 2, w - 4, h - 4, face[look]);
    }
    Centered(gr, x + 8, y + 3, w - 16, label, kWhite, look == 2 ? TextSize::ToggleOn : look == 1 ? TextSize::ToggleOver : TextSize::Toggle);
}

void Dialog(void* gr, int x, int y, int w, int h, const std::string& title, uint32_t color) {
    game::FillRect(gr, 0, 0, 800, 600, 0x50000018);     // the table steps back
    if (!game::DrawArt(gr, game::Art::Dialog, 0, x, y, w, h)) {
        game::FillRect(gr, x, y, w, h, kOutline);
        game::FillRect(gr, x + 1, y + 1, w - 2, h - 2, 0xFFBE8E58);
        game::FillRect(gr, x + 7, y + 7, w - 14, h - 14, kTeal);
        game::FillRect(gr, x + 9, y + 9, w - 18, h - 18, 0xFF24137B);
        game::FillRect(gr, x + 9, y + 9, w - 18, 38, 0xFF14229A);
    }
    // The game's title font mixes in blue, which only suits its own color.
    Centered(gr, x + 44, y + (color == kTitle ? 14 : 18), w - 88, title, color, color == kTitle ? TextSize::Title : TextSize::Large);
}

void Plate(void* gr, int x, int y, int w, int h, uint32_t color, double alpha = 1) {
    const auto box = [&](int d, uint32_t c) {
        if (!game::DrawArt(gr, game::Art::Plate, 0, x + d, y + d, w - 2 * d, h - 2 * d, c)) game::FillRect(gr, x + d, y + d, w - 2 * d, h - 2 * d, c);
    };
    box(0, Fade(color, alpha));
    box(2, Fade(kPlate, alpha));
}

// The shot clock, below the name of the player whose time it is.
void DrawClock(void* gr, const View& v) {
    if (v.timeLeft < 0 || (v.phase != Phase::Aiming && v.phase != Phase::Placing)) return;
    constexpr int w = 116, h = 44, y = 62;
    const int x = (v.game.turn == 1 ? 590 : 212) - w / 2;
    const double left = std::min(v.timeLeft, 999.0);
    const bool hurry = left <= kHurry;
    const double beat = hurry ? 0.5 + 0.5 * std::cos((left - std::floor(left)) * 2 * kPi) : 0;     // brightest with each new second
    const uint32_t line = hurry ? Mix(0xFFC0392B, 0xFFFFB0A0, beat) : kTeal;
    if (hurry) Plate(gr, x - 3, y - 3, w + 6, h + 6, line, 0.4 + 0.6 * beat);
    Plate(gr, x, y, w, h, line);
    Centered(gr, x + 10, y + 7, w - 20, std::to_string(static_cast<int>(std::ceil(left))), hurry ? kRed : kWhite, TextSize::Large);
    constexpr int bar = w - 24;
    const int full = std::clamp(Whole(bar * left / kShotSeconds), 0, bar);
    game::FillRect(gr, x + 12, y + h - 11, bar, 4, 0xFF000830);
    if (full) game::FillRect(gr, x + 12, y + h - 11, full, 4, hurry ? kRed : kValue);
}

// ---------------------------------------------------------------- the line below the table
std::string Help(const View& v) {
    const int me = v.game.turn, color = v.game.color[me];
    if (g.online && !g.net.mine && v.phase != Phase::Rolling && v.phase != Phase::Over) {
        const std::string other = Name(1 - g.net.me);
        if (g.net.slow) return "Still waiting for " + other + ". Esc: leave";
        if (g.net.waiting || You(me)) return "Waiting for " + other;
        return other + (v.phase == Phase::Placing ? " places the cue ball" : v.pulling ? " pulls back" : " is aiming");
    }
    switch (v.phase) {
    case Phase::Placing: return !v.placeOk ? "The cue ball doesn't fit there" : v.game.breaking ? "Put the cue ball left of the line, then click" : "Put the cue ball anywhere on the table, then click";
    case Phase::Aiming:
        if (v.pulling) return v.power < 0.05 ? "Pull back for power. Right click: cancel" : "Let go to shoot. Right click: cancel";
        if (v.game.breaking) return "Aim with the mouse. Hold the button, pull back, let go";
        if (v.aimHits && !Allowed(v, v.aimBall)) return OnEight(v, me) ? "You need the 8-ball now" : !color ? "Not the 8-ball yet" : color == 1 ? "You have orange" : "You have blue";
        if (OnEight(v, me)) return "Pot the 8-ball to win";
        return !color ? "Pot any color to choose it" : color == 1 ? "Pot the orange balls" : "Pot the blue balls";
    case Phase::Rolling: case Phase::Over: break;
    }
    return "";
}

bool ClockOn() { return g.online ? g.net.clock : g_shotClock; }

constexpr Box kPanel = {88, 511, 626, 79};
void DrawPanel(void* gr, double now) {
    constexpr int x = kPanel.x, y = kPanel.y, w = kPanel.w, h = kPanel.h;
    Plate(gr, x, y, w, h, kTeal);
    const Tuning t = g.online ? g.play->GetTuning() : g_tuning;
    struct { const char* name; int value, less, more; } const rows[] = {
        {"Friction", t.rollPerMille, RollLess, RollMore}, {"Power", t.powerPerMille, PowerLess, PowerMore},
        {"Pockets", t.pocketPerMille, PocketLess, PocketMore}};
    int cx = x + 10;
    for (const auto& r : rows) {
        Text(gr, cx + 8, y + 4, 90, r.name, kDim);
        const std::string value = Percent(r.value);
        Text(gr, cx + 154 - game::TextWidth(value), y + 4, 70, value, kValue);
        SmallButton(gr, r.less, "Less", cx, y + 21, 80, now);
        SmallButton(gr, r.more, "More", cx + 82, y + 21, 80, now);
        cx += 174;
    }
    const bool clock = ClockOn();
    Centered(gr, cx - 4, y + 4, 90, "Clock", kDim);
    SmallButton(gr, ClockBtn, clock ? std::to_string(static_cast<int>(kShotSeconds)) + " sec" : "Off", cx, y + 21, 82, now, clock);
    SmallButton(gr, ResetBtn, "Reset", cx, y + 49, 82, now);
    Centered(gr, x + 10, y + 55, cx - x - 20, g.online && g.net.me ? "Only " + Name(0) + " can change this. T: close" :
             "It counts at once, or after the shot. T: close", kDim, TextSize::Small);
}

void DrawLine(void* gr, const View& v, double now) {
    const double age = now - g.note.since;
    const bool note = age >= 0 && age < kNoteTime && !(v.phase == Phase::Aiming && v.pulling);
    std::string text = note ? g.note.text : Help(v);
    const uint32_t color = note ? g.note.color : kWhite;
    const int h = 26, y = g_panel ? 484 : 514;
    if (!text.empty()) {
        const int w = std::clamp(game::TextWidth(text) + 40, 220, 600), x = 401 - w / 2;
        Plate(gr, x, y, w, h, color == kRed ? 0xFFC0392B : kTeal);
        if (color == kRed) game::FillRect(gr, x + 8, y + 6, 4, h - 12, kRed);
        Centered(gr, x + 16, y + 5, w - 32, text, color);
    }
    if (!g_panel && g.front == Front::Table) {
        // Drawn on the grass, so it needs its own dark ground.
        std::string keys = std::string(g.online ? "Esc: leave" : "Esc: main menu") + "    T: table and shot clock";
        if (CanFineAim(v)) keys += "    Left/Right or wheel: fine aim";
        const int w = game::TextWidth(keys, TextSize::Small) + 24;
        Plate(gr, 401 - w / 2, 552, w, 26, 0xFF1C3A60, 0.75);
        Centered(gr, 401 - w / 2, 558, w, keys, kDim, TextSize::Small);
    }
}

void DrawBanner(void* gr, double now) {
    const double age = now - g.banner.since;
    if (g.banner.text.empty() || age < 0 || age >= kBannerTime) return;
    const double alpha = std::min(std::clamp(age / 0.12, 0.0, 1.0), std::clamp((kBannerTime - age) / 0.35, 0.0, 1.0));
    const int w = std::min(game::TextWidth(g.banner.text, TextSize::Large) + 60, 560);
    Plate(gr, 400 - w / 2, 94 + 96, w, 40, kTeal, alpha * 0.9);
    Centered(gr, 400 - w / 2 + 12, 94 + 104, w - 24, g.banner.text, Fade(g.banner.color, alpha), TextSize::Large);
}

int WinnerOf(const View& v) { return (g.online ? g.net.winner : v.game.winner) == 1 ? 1 : 0; }

std::string WhyOver(const View& v) {
    if (!v.game.over) return g.net.ended.empty() ? "The game was not played to the end." : g.net.ended;     // somebody left
    const int winner = v.game.winner == 1 ? 1 : 0, loser = 1 - winner;
    if (v.game.turn == winner) return Does(winner, "potted the 8-ball.", "potted the 8-ball.");
    if (v.game.foul == Foul::CueBall) return Does(loser, "potted the cue ball with the 8-ball.", "potted the cue ball with the 8-ball.");
    if (!OnEight(v, loser)) return Does(loser, "potted the 8-ball too early.", "potted the 8-ball too early.");
    if (v.game.foul == Foul::WrongBall) return Does(loser, "hit the wrong ball before the 8-ball.", "hit the wrong ball before the 8-ball.");
    return "The 8-ball fell with " + (You(loser) ? "your" : Name(loser) + "'s") + " last ball.";
}

void DrawResult(void* gr, const View& v, double now) {
    const int w = g.online ? 456 : 420, h = g.online ? 238 : 216, x = 400 - w / 2, y = 190;
    const int winner = WinnerOf(v);
    Dialog(gr, x, y, w, h, Does(winner, "win!", "wins!"), g.online && !You(winner) ? kValue : kWin);
    const double in = std::clamp((now - g.overSince) / 0.3, 0.0, 1.0);
    for (const int s : {-1, 1}) {
        Place star;
        star.x = 400 + s * (w / 2 - 42); star.y = y + 30; star.sx = star.sy = 0.55 * in + 0.01; star.angle = s * 0.25;
        art::DrawAt(gr, winner ? Pic::StarRed : Pic::StarBlue, 0, star);
    }
    Centered(gr, x + 28, y + 66, w - 56, WhyOver(v), kWhite);
    Centered(gr, x + 28, y + 92, w - 56, "Games won", kDim, TextSize::Small);
    for (int p = 0; p < 2; ++p) {
        const int cx = p ? 404 : x + 35, room = w / 2 - 39;
        Centered(gr, cx, y + 110, room, Name(p, room - 50) + ":  " + std::to_string(g.online ? g.net.wins[p] : g.wins[p]), p == winner ? kWin : kWhite);
    }
    if (g.online) {
        const std::string other = Name(1 - g.net.me);
        if (!g.net.ended.empty()) {
            Button(gr, LeaveBtn, "Leave", 400 - 79, y + 142, 158, now);
            if (v.game.over) Centered(gr, x + 28, y + 184, w - 56, g.net.ended, kWhite, TextSize::Small);
            return;
        }
        const bool host = g.net.me == 0;
        const int wide = host ? 150 : 268;
        Button(gr, AgainBtn, g.net.iAgreed ? "Waiting" : "Play again", x + 35, y + 142, wide, now);
        if (host) Button(gr, ChangeBtn, "Change", x + 35 + 154, y + 142, 114, now);
        Button(gr, LeaveBtn, "Leave", x + 35 + 272, y + 142, 114, now);
        Centered(gr, x + 28, y + 184, w - 56, g.net.iAgreed ? "Waiting for " + other : g.net.theyAgreed ? other + " is ready. It starts when you are too." :
                 "The next game starts when you are both ready", g.net.theyAgreed && !g.net.iAgreed ? kWin : kDim, TextSize::Small);
        return;
    }
    Button(gr, AgainBtn, "Play again", x + 32, y + 142, 190, now);
    Button(gr, LeaveBtn, "Leave", x + 230, y + 142, 158, now);
}

void DrawAsk(void* gr, double now) {
    constexpr int w = 400, h = 176, x = 400 - w / 2, y = 208;
    Dialog(gr, x, y, w, h, g.online ? "Leave?" : "Main menu?", kTitle);
    Centered(gr, x + 28, y + 62, w - 56, g.online ? "Do you want to leave this game?" : "Do you want to leave the pool table?", kWhite);
    Centered(gr, x + 28, y + 82, w - 56, g.online ? Name(1 - g.net.me) + " wins if you do." : "This game will be gone.", kDim);
    Button(gr, KeepBtn, "Keep playing", x + 28, y + 110, 175, now);
    Button(gr, QuitBtn, "Leave", x + 209, y + 110, 163, now);
}

void DrawMenuButton(void* gr, double now) {
    constexpr int x = 12, y = 540;
    const wide::Along left(wide::WithLeft);
    g.rects[MenuBtn] = {x, y, 51, 51};
    const int look = LookOf(MenuBtn, now);
    if (art::Has(Pic::Tube) && art::Has(Pic::MenuButton)) { if (look) art::Draw(gr, Pic::MenuButton, 1, x, y); return; }
    if (art::Has(Pic::Tube)) return;    // it is painted there
    Round(gr, x, y, 51, 51, 14, 0xFFE0BC78);
    Round(gr, x + 2, y + 2, 47, 47, 13, look ? 0xFFB04AC8 : 0xFF6A1C80);
    Centered(gr, x, y + 18, 51, "Menu", kWhite, TextSize::Small);
}

// ---------------------------------------------------------------- what happens
void ReleaseMouse() {
    if (g_capture) { g_capture = false; ReleaseCapture(); }
}

void Say(const std::string& text, uint32_t color, double now) { g.note = {text, color, now}; }
void Announce(const std::string& text, uint32_t color, double now) { g.banner = {text, color, now}; }

std::string FoulText(int foul) {
    switch (foul) {
    case 1:  return "Foul: the cue ball was potted";
    case 2:  return "Foul: no ball was hit";
    case 3:  return "Foul: the wrong ball was hit first";
    case 4:  return "Foul: no ball reached a cushion";
    case 5:  return "Foul: fewer than " + std::to_string(kBreakBalls) + " balls hit a cushion";
    case 6:  return "Foul: the time is up";
    }
    return "Foul";
}

// Sounds of one kind come in bursts: a break has dozens of hits in a tenth of a second. Only
// the hardest of a frame are heard, and never more than a few at once.
struct Voices {
    std::vector<double> started;
    double lastHit = -100, lastForce = 0;
};
Voices g_voices;
constexpr size_t kMostVoices = 8;
constexpr double kVoiceTime = 0.35, kHitGap = 0.03;
double Pan(double x) { return std::clamp((x - 400) / 280, -1.0, 1.0) * 0.6; }
double Loud(double force) { return std::clamp(0.10 + 0.90 * std::pow(std::max(force, 0.0), 0.55), 0.0, 1.0); }

void Heard(Sound s, double volume, double pan, double pitch, double now, bool important) {
    auto& v = g_voices.started;
    v.erase(std::remove_if(v.begin(), v.end(), [&](double t) { return now - t > kVoiceTime || t > now; }), v.end());
    if (!important && v.size() >= kMostVoices) return;
    if (art::Play(s, volume, pan, pitch)) v.push_back(now);
}

void Sounds(const std::vector<Happened>& all, double now) {
    const Happened* loudest = nullptr;
    const Happened* cushion = nullptr;
    for (const Happened& h : all) {
        if (h.what == What::BallHit && h.force > 0.004 && (!loudest || h.force > loudest->force)) loudest = &h;
        if (h.what == What::Cushion && h.force > 0.02 && (!cushion || h.force > cushion->force)) cushion = &h;
        switch (h.what) {
        case What::Shot:         Heard(Sound::Shot, 0.25 + 0.6 * h.force, Pan(h.at.x), 0, now, true); break;
        case What::Potted:       Heard(Sound::Pocket, 0.7 + 0.3 * Loud(h.force), Pan(h.at.x), 0, now, true); break;
        case What::CuePotted:    Heard(Sound::Pocket, 0.7, Pan(h.at.x), -5, now, true); break;
        case What::Foul:         Heard(Sound::Foul, 0.8, 0, 0, now, true); break;
        case What::ColorsChosen: Heard(Sound::Colors, 0.7, 0, 0, now, true); break;
        case What::GameOver:     Heard(Sound::Win, 1, 0, 0, now, true); Heard(Sound::Applause, 0.8, 0, 0, now, true); break;
        default: break;
        }
    }
    if (loudest && (now - g_voices.lastHit >= kHitGap || now < g_voices.lastHit || loudest->force > 2 * g_voices.lastForce)) {
        g_voices.lastHit = now; g_voices.lastForce = loudest->force;
        Heard(Sound::Hit, Loud(loudest->force), Pan(loudest->at.x), -8 + 8 * std::min(1.0, loudest->force * 1.5), now, false);
    }
    if (cushion) Heard(Sound::Cushion, 0.6 * Loud(cushion->force), Pan(cushion->at.x), 0, now, false);
}

void Happen(const View& v, double now) {
    const std::vector<Happened> all = g.play->TakeHappened();
    if (all.empty()) return;
    Sounds(all, now);
    bool foul = false, eightBack = false;
    for (const Happened& h : all) eightBack |= h.what == What::EightBack;
    const int next = v.game.turn;
    const std::string places = You(next) ? "you place the cue ball" : Name(next) + " places the cue ball", breaks = Does(next, "break", "breaks");
    const bool again = v.game.breaking && !v.game.over;         // no ball was reached, or no time left: the break is still to be played
    for (const Happened& h : all) {
        const int ball = h.ball >= 0 && h.ball < kBalls ? h.ball : 0;
        switch (h.what) {
        case What::Shot:
            g.struck = now; g.strikePower = h.force; g.strikeAt = h.at; g.strikeAngle = v.angle;
            g.note.since = -100;
            break;
        case What::Potted: case What::CuePotted: {
            const int b = h.what == What::CuePotted ? 0 : ball;
            Point from, to;
            Fall(Table(v.tuning.rollPerMille, v.tuning.powerPerMille, v.tuning.pocketPerMille), h.at, g.shown[b], from, to);
            g.drops.push_back({b, from, to, now});
            if (b) g.tube.push_back({b, now});
            g.flashes.push_back({h.at, b ? kColorOf[KindOf(b)] : 0xFFC04030, now, b});
            break;
        }
        case What::Foul:
            foul = true;
            if (g.online && h.ball == static_cast<int>(Foul::Time)) { g.timeUp = now; ReleaseMouse(); }     // the session's time doesn't pass in Pass
            Say(again ? (h.ball == static_cast<int>(Foul::Time) ? FoulText(h.ball) : "Foul: the break hit no ball") + ". " + breaks :
                eightBack ? "Foul in the break. The 8-ball is back, " + places :
                FoulText(h.ball) + (v.game.over ? "" : You(next) ? ". You place the cue ball" : ". " + places), kRed, now);
            break;
        case What::EightBack: if (!foul) Say("8-ball in the break: it goes back. " + Does(next, "go on", "goes on"), kWin, now); break;
        case What::ColorsChosen: {      // the event tells the shooter's color; the view has both
            const int orange = v.game.color[0] == 1 ? 0 : 1;
            Say(Does(orange, "have orange, ", "has orange, ") + (You(1 - orange) ? "you have blue" : Name(1 - orange) + " has blue"), kWin, now);
            break;
        }
        case What::TurnChanged: Announce(again ? breaks : foul ? (You(next) ? TurnOf(next) : Name(next)) + ": ball in hand" : TurnOf(next), foul ? 0xFFFFD27A : kWhite, now); break;
        case What::GameOver:
            if (!g.counted) {
                g.counted = true; if (g.online) ++g_onlineGames; ++g.games; ++g.wins[v.game.winner == 1 ? 1 : 0];
                g_report = true; g_reportGames = g.online ? g_onlineGames : g.games;
            }
            g.overSince = now;
            break;
        case What::BallHit: case What::Cushion: break;
        }
    }
    const auto old = [&](double since, double life) { return now - since > life || since > now; };
    g.drops.erase(std::remove_if(g.drops.begin(), g.drops.end(), [&](const Drop& d) { return old(d.since, kDropTime); }), g.drops.end());
    g.flashes.erase(std::remove_if(g.flashes.begin(), g.flashes.end(), [&](const Flash& f) { return old(f.since, kFlashTime); }), g.flashes.end());
}

// Lets time pass. Called when drawing too, so that the balls are where they are at that moment.
void Pass(double now) {
    const double dt = now - g.last;
    g.last = now;
    // A question stops the clock, but not balls that roll.
    const View& v = g.play->Now();
    if (!(dt > 0) || (g.front != Front::Table && v.phase != Phase::Rolling)) return;
    const int turn = v.turnNumber;
    g.play->Advance(dt);
    if (g.play->Now().turnNumber != turn && g.play->Now().game.foul == Foul::Time) { g.timeUp = now; ReleaseMouse(); }
}

// The session of an online game counts whole milliseconds of the same clock, so its balls are where they were at such a one.
double PlayedUntil(double now) {
    if (!g.online) return now;
    const double ms = std::floor(now * 1000);
    const uint32_t since = static_cast<uint32_t>(static_cast<uint64_t>(ms)) - g.net.time;
    return since < 1000 ? (ms - since) / 1000 : now;
}

void Remember(const View& v, double at) {
    if (g.known && at <= g.moments[0].at) {                                     // the same moment again
        --g.known;
        std::copy(g.moments + 1, g.moments + 4, g.moments);
    }
    if (g.known && !(at - g.moments[0].at < 0.05)) g.known = 0;                // a pause
    std::copy_backward(g.moments, g.moments + 3, g.moments + 4);
    g.moments[0].at = at;
    std::copy(std::begin(v.balls), std::end(v.balls), g.moments[0].balls);
    g.known = std::min(g.known + 1, 4);
}

BallView Between(const BallView& now, int ball, double at) {
    int i = 0;
    while (i < g.known && g.moments[i].at > at) ++i;            // [i] is the last one before that
    if (!i || i >= g.known) return i ? g.moments[g.known - 1].balls[ball] : now;
    const Moment &a = g.moments[i], &b = g.moments[i - 1];
    BallView from = a.balls[ball], to = b.balls[ball];
    if (!from.in || !to.in || !(std::hypot(to.at.x - from.at.x, to.at.y - from.at.y) <= kFarBall)) return to.in ? to : now;
    const double part = (at - a.at) / (b.at - a.at);
    to.at.x = from.at.x + (to.at.x - from.at.x) * part;
    to.at.y = from.at.y + (to.at.y - from.at.y) * part;
    to.rolled = from.rolled + (to.rolled - from.rolled) * part;
    return to;
}

// One quiet tick for each of the last seconds.
void Tick(const View& v, double now) {
    const bool runs = v.timeLeft > 0 && v.timeLeft <= kHurry && g.front == Front::Table && (v.phase == Phase::Aiming || v.phase == Phase::Placing);
    const int second = runs ? static_cast<int>(std::ceil(v.timeLeft)) : 0;
    if (second && second != g.beeped) Heard(Sound::Cushion, 0.35, 0, 12, now, true);
    g.beeped = second;
}

void NewGame() {
    ClearFineInput();
    g.play->New(g.seed, g.breaker);
    g.play->TakeHappened();
    g.front = Front::Table;
    g.counted = false;
    g.pressed = None;
    g.drops.clear(); g.flashes.clear(); g.tube.clear();
    g.struck = g.note.since = g.banner.since = g.timeUp = -100;
    g.beeped = 0;
    for (Turned& t : g.turned) t = Turned();
    // Each ball lies differently, the eight with its mark up.
    uint32_t r = g.seed | 1;
    for (int i = 1; i < kBalls; ++i) if (i != 8) {
        BallView b;
        r = r * 1664525u + 1013904223u;
        b.rolled = 3 + (r >> 16) % 24; b.heading = {std::cos(i * 2.4), std::sin(i * 2.4)};
        Roll(g.turned[i], b);
        g.turned[i].rolled = 0;
    }
    const View& v = g.play->Now();
    for (int i = 0; i < kBalls; ++i) { g.shown[i] = v.balls[i].at; g.turned[i].rolled = v.balls[i].rolled; }
    g.last = g_time();
    g.known = 0;
    Announce(Does(v.game.turn, "break", "breaks"), kWhite, g.last);
    if (g.x >= 0) g.play->MouseMove(g.x, g.y);
}

void Tune(int item) {
    Tuning t = g_tuning;
    switch (item) {
    case RollLess:   t.rollPerMille -= 100; break;
    case RollMore:   t.rollPerMille += 100; break;
    case PowerLess:  t.powerPerMille -= 50; break;
    case PowerMore:  t.powerPerMille += 50; break;
    case PocketLess: t.pocketPerMille -= 25; break;
    case PocketMore: t.pocketPerMille += 25; break;
    default:         t = Tuning(); break;
    }
    g.play->SetTuning(t);
    const Tuning now = g.play->GetTuning();     // it has its own limits
    if (now == g_tuning) return;
    g_tuning = now;
    g_report = true;
}

void SwitchClock() {
    if (g.online) { g.play->SetClock(g.net.clock ? 0 : kShotSeconds, true); return; }      // for this match only; the friend is told
    g_shotClock = !g_shotClock;
    g.play->SetClock(g_shotClock ? kShotSeconds : 0, true);
    g_report = true;
}

void Ask(double now) {
    ClearFineInput();
    g.play->CancelPull();
    g.front = Front::Ask; g.focus = KeepBtn; g.pressed = None; g.overSince = now;
}

void Do(int item) {
    if (!Enabled(item)) return;
    switch (item) {
    case MenuBtn: Ask(g_time()); break;
    case KeepBtn: g.front = Front::Table; break;
    case AgainBtn:
        if (g.online) { g_wish = Wish::Again; break; }
        g.seed = g.seed * 1664525u + 1013904223u;
        g.breaker = 1 - g.breaker;
        NewGame();
        break;
    case ChangeBtn: g_wish = Wish::Change; break;
    case QuitBtn: case LeaveBtn: if (g.online) g_wish = Wish::Leave; else Close(); break;
    case ClockBtn: SwitchClock(); break;
    default: Tune(item); break;
    }
}

// ---------------------------------------------------------------- input
void Cancel() {                         // the pull, or a button that is held down
    ClearFineInput();
    ReleaseMouse();
    if (g.play) g.play->CancelPull();
    g.pressed = None;
}

int ItemAt(double x, double y) {
    for (int i = ItemCount - 1; i >= 0; --i) if (Enabled(i) && Under(i, x, y)) return i;
    return None;
}

void Key(WPARAM vk, bool repeat) {
    const double now = g_time();
    if (g.front == Front::Table && (vk == VK_LEFT || vk == VK_RIGHT)) {
        if ((!repeat || g.aimKey == vk) && g_buttons.none() && CanFineAim(g.play->Now())) {
            g.aimKey = unsigned(vk);
            g.play->FineAim(vk == VK_LEFT ? -1 : 1);
        }
        return;
    }
    if (repeat) return;
    if (vk == VK_ESCAPE || vk == VK_F8) {
        if (g.front == Front::Ask) g.chosen = KeepBtn;
        else if (g.front == Front::Result) { if (Settled(now) && !g.online) g.chosen = LeaveBtn; }     // a friend may still want to play on
        else if (Mine() && g.play->Now().pulling) Cancel();
        else Ask(now);
        return;
    }
    if (g.front == Front::Table) {
        if (vk == 'T') { ClearFineInput(); g_panel = !g_panel; g.pressed = None; }
        return;
    }
    const int one = g.front == Front::Ask ? KeepBtn : AgainBtn, two = g.front == Front::Ask ? QuitBtn : LeaveBtn;
    const bool middle = Enabled(ChangeBtn);
    if (g.focus != one && g.focus != two && !(middle && g.focus == ChangeBtn)) g.focus = one;
    const bool back = vk == VK_LEFT || vk == VK_UP;
    if (vk == VK_TAB || back || vk == VK_RIGHT || vk == VK_DOWN)
        g.focus = !middle ? g.focus == one ? two : one : g.focus == one ? back ? two : ChangeBtn : g.focus == two ? back ? ChangeBtn : one : back ? one : two;
    if (vk == VK_RETURN && Settled(now)) { g.flash = g.focus; g.flashSince = now; g.click = true; g.chosen = g.focus; }
}

void Mouse(HWND h, UINT msg, WPARAM w, LPARAM l) {
    double x = -1, y = -1;
    // Wheel messages carry desktop coordinates. Never use them as the aim
    // point or as the start of a pull. Some wheels report partial notches.
    if (msg == WM_MOUSEWHEEL) {
        if (g_buttons.none() && CanFineAim(g.play->Now())) {
            g.wheel += static_cast<short>(HIWORD(w));
            const int steps = g.wheel / WHEEL_DELTA;
            g.wheel %= WHEEL_DELTA;
            if (steps) g.play->FineAim(-steps);
        }
        return;
    }
    if (msg == 0x020E) return;  // horizontal wheel
    const bool known = game::MouseToScreen(static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l)), x, y);
    if (known && (g.x != x || g.y != y)) ClearFineInput();
    if (known) { g.x = x; g.y = y; }
    const bool table = g.front == Front::Table;
    switch (msg) {
    case WM_MOUSEMOVE:
        if (g_buttons[0] && !(w & MK_LBUTTON)) {                    // let go where we could not see it
            g_buttons[0] = false;
            Cancel();
        }
        if (known && table) g.play->MouseMove(x, y);
        break;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        ClearFineInput();
        g_buttons[0] = true;
        if (!known || !Settled(g_time())) break;
        const int item = ItemAt(x, y);
        if (item != None) {
            g.pressed = item; g.click = true;
            if (!table) g.focus = item;
            break;
        }
        if (!table || Under(MenuBtn, x, y) || (g_panel && kPanel.Has(x, y)) || g_time() - g.timeUp < kHandTime) break;
        g.play->MouseDown(x, y);
        // A pull may leave the window.
        if (Mine() && g.play->Now().pulling) { g_capture = true; SetCapture(h); }
        break;
    }
    case WM_LBUTTONUP: {
        if (!g_buttons[0]) break;   // no matching press, or the pull was cancelled
        g_buttons[0] = false;
        ReleaseMouse();
        const int item = std::exchange(g.pressed, static_cast<int>(None));
        if (item != None) { if (known && ItemAt(x, y) == item) g.chosen = item; break; }
        if (!table) break;
        if (known) g.play->MouseUp(x, y); else g.play->CancelPull();
        break;
    }
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: g_buttons[1] = true; Cancel(); break;
    case WM_RBUTTONUP: g_buttons[1] = false; break;
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: g_buttons[2] = true; break;
    case WM_MBUTTONUP: g_buttons[2] = false; break;
    }
}

void Fail() {
    Close();                    // no pending rematch or tuning panel left for another game
    g_failed = g_report = true;
}

template <class F> void Safely(F&& f) {
    try { f(); } catch (...) { Fail(); }
}

} // namespace

// ---------------------------------------------------------------- interface
void Open(uint32_t seed) {
    if (g.play) return;
    Safely([&] {
        g = State();
        g.seed = seed;
        g.breaker = (seed >> 8 & 1) != 0;
        g_reportGames = 0;
        g_voices = Voices();
        g.play = CreatePlay();
        if (!g.play) return;
        g.play->SetTuning(g_tuning);
        g_tuning = g.play->GetTuning();
        g.play->SetClock(g_shotClock ? kShotSeconds : 0, true);
        NewGame();
    });
}

void OpenOnline(std::shared_ptr<IPlay> play, uint32_t seed, const Online& now) {
    if (!play) return;
    Safely([&] {
        const double x = g.x, y = g.y;
        const bool again = g.online;
        Cancel();
        g = State();
        if (!again) g_onlineGames = 0;
        g.seed = seed; g.online = true; g.net = now; g.x = x; g.y = y;
        g_voices = Voices(); g_wish = Wish::None;
        g.play = std::move(play);
        NewGame();
    });
}

void SetOnline(const Online& now) {
    if (!g.online) return;
    Safely([&] {
        if (!now.mine || now.over || now.waiting) ClearFineInput();
        g.differ |= now.differences > g.net.differences;
        g.net = now;
    });
}

Wish TakeWish() { return std::exchange(g_wish, Wish::None); }
Tuning LastTuning() { return g_tuning; }

void Close() {
    g = State();
    g_wish = Wish::None;
    g_panel = false;
    ReleaseMouse();
}

bool IsOpen() { return g.play != nullptr; }
bool Showing() { return g.play && game::OnMainMenu(); }

bool OnInput(void* hwnd, unsigned msg, uintptr_t w, intptr_t l) {
    if (pvp::input::Interrupted(msg, w)) {
        g_keys.reset(); g_buttons.reset();
        Safely(Cancel);
        return false;
    }
    if (msg == WM_CAPTURECHANGED) {
        if ((g_capture || g.pressed != None) && reinterpret_cast<HWND>(l) != static_cast<HWND>(hwnd)) {
            g_capture = false; g_buttons.reset();
            Safely(Cancel);
        }
        return false;
    }
    const size_t vk = static_cast<size_t>(w & 0xFF);
    const bool repeat = (l & (1L << 30)) != 0;
    bool ours = false;
    const bool on = Showing();
    if (msg == WM_KEYUP) {              // whatever is on the screen by now
        if (vk == g.aimKey) g.aimKey = 0;
        ours = g_keys[vk];
        g_keys[vk] = false;
        return ours;
    }
    if (!on) {
        if (msg == WM_KEYDOWN) { ours = repeat && g_keys[vk]; g_keys[vk] = ours; return ours; }
        if (msg == WM_CHAR) return g_keys.any();
        const int button = msg == WM_LBUTTONUP ? 0 : msg == WM_RBUTTONUP ? 1 : msg == WM_MBUTTONUP ? 2 : -1;
        if (button < 0) return false;
        ours = g_buttons[static_cast<size_t>(button)];
        g_buttons[static_cast<size_t>(button)] = false;
        if (button == 0) ReleaseMouse();
        return ours;
    }
    switch (msg) {
    case WM_KEYDOWN:
        // Sharp Pictures, Borderless and Uncap Framerate, see duel_ui.cpp
        if (w == VK_F9 || w == VK_F11 || (w == VK_F8 && g_ctrl())) return false;
        Safely([&] { Key(w, repeat); });
        g_keys[vk] = true;
        return true;
    case WM_CHAR: case WM_DEADCHAR: return true;
    case WM_SETCURSOR:                  // the menu may have left a hand
        if (LOWORD(l) != HTCLIENT) return false;
        SetCursor(LoadCursorA(nullptr, MAKEINTRESOURCEA(32512)));   // IDC_ARROW
        return true;
    }
    if (msg < WM_MOUSEFIRST || msg > WM_MOUSELAST) return false;
    Safely([&] { Mouse(static_cast<HWND>(hwnd), msg, w, l); });
    return true;
}

void Frame() {
    if (!g.play) return;
    Safely([] {
        const double now = g_time();
        if (!Showing()) {               // one of the game's own windows is in front: everything waits
            Cancel();
            g.last = now;
            if (g.online) Happen(g.play->Now(), now);           // the other PC doesn't wait
            return;
        }
        if (std::exchange(g.click, false)) game::PlayClick();
        Pass(now);
        Remember(g.play->Now(), PlayedUntil(now));
        Happen(g.play->Now(), now);
        // After what happened: the other one's shot, which brings this, clears the line.
        if (std::exchange(g.differ, false)) Say("The two tables were not the same. The shooter's table counts for both.", kRed, now);
        const View& v = g.play->Now();
        Tick(v, now);
        if (!CanFineAim(v)) ClearFineInput();
        // Let the last ball fall first.
        const bool over = g.online ? g.net.over && g.front != Front::Result : v.phase == Phase::Over && g.front == Front::Table;
        if (over && now - g.overSince > 0.9) {
            g.front = Front::Result; g.focus = AgainBtn; g.pressed = None; g.overSince = now;
        }
        const int item = g.chosen;
        if (item == None || now - g.flashSince < kPressTime * 0.5) return;
        g.chosen = None;
        Do(item);
    });
}

void Draw(void* gr, bool between) {
    if (!gr || !Showing()) return;
    Safely([&] {
        const double now = g_time();
        if (!between) Pass(now);
        const View& v = g.play->Now();
        BallView balls[kBalls];         // as they are drawn. One that has fallen in is gone at once: its own picture goes on from there
        for (int i = 0; i < kBalls; ++i) {
            balls[i] = v.balls[i];      // and the cue ball that is put down stays at the mouse
            if (between && balls[i].in && !(i == 0 && v.phase == Phase::Placing)) balls[i] = Between(v.balls[i], i, now - kBehind);
        }
        const Table table(v.tuning.rollPerMille, v.tuning.powerPerMille, v.tuning.pocketPerMille);
        for (Box& b : g.rects) b = Box();
        for (int i = 0; i < kBalls; ++i) if (balls[i].in) { Roll(g.turned[i], balls[i]); g.shown[i] = balls[i].at; }

        DrawBackground(gr);
        DrawTable(gr, table, v.phase == Phase::Placing && v.game.breaking);
        DrawDrops(gr, now);
        const bool placing = v.phase == Phase::Placing;
        for (int i = 0; i < kBalls; ++i) if (balls[i].in) {
            const double up = placing && i == 0 ? 1.8 : 1;          // held above the cloth
            Disc(gr, balls[i].at.x + 2.2 * up, balls[i].at.y + 3.2 * up, kBallR * 0.98, 0x68000C14);
        }
        for (int i = kBalls - 1; i >= 1; --i) if (balls[i].in) Ball(gr, i, balls[i].at.x, balls[i].at.y, kBallR, &g.turned[i]);
        if (v.phase == Phase::Aiming) DrawAim(gr, v);
        if (balls[0].in) {
            const Point c = balls[0].at;
            Ball(gr, 0, c.x, c.y, kBallR, &g.turned[0], 1, placing && !v.placeOk ? 0.55 : 1);
            if (placing) for (int i = 0; i < 20; ++i)
                Disc(gr, c.x + std::cos(i * kPi / 10 + now * 1.2) * 14, c.y + std::sin(i * kPi / 10 + now * 1.2) * 14, 1.2, v.placeOk ? 0xF0D8FFB0 : 0xF0FF8A7A);
        }
        DrawFlashes(gr, now);
        const double after = now - g.struck;
        if (v.phase == Phase::Aiming) DrawCue(gr, v.balls[0].at, v.angle, 3 + 58 * v.power, 1);
        else if (v.phase == Phase::Rolling && after >= 0 && after < kStrikeTime)
            DrawCue(gr, g.strikeAt, g.strikeAngle, -kBallR + 6 * std::min(1.0, after / kStrikeTime), std::clamp((kStrikeTime - after) / (kStrikeTime * 0.6), 0.0, 1.0));

        DrawFrame(gr);
        DrawTube(gr, v, now);
        DrawPower(gr, v, now);
        DrawNames(gr, v, now);
        DrawMedal(gr, v, now);
        DrawClock(gr, v);
        DrawMenuButton(gr, now);
        if (g_panel) DrawPanel(gr, now);
        DrawLine(gr, v, now);
        if (g.front == Front::Table) DrawBanner(gr, now);
        else if (g.front == Front::Ask) DrawAsk(gr, now);
        else DrawResult(gr, v, now);
    });
}

bool TakeReport(Report& out) {
    if (!std::exchange(g_report, false)) return false;
    out.tuning = g_tuning;
    out.clock = g_shotClock;
    out.games = g_reportGames;
    out.failed = std::exchange(g_failed, false);
    return true;
}

} // namespace screen
} // namespace pool
