// The partner's ball on screen (partner_ball.h) and the practice bot's ball.
#include "../src/partner_ball.h"
#include "bot_ball.h"

#include <cstdio>
#include <random>
#include <set>

using namespace pvp;

static int g_checks = 0, g_failed = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static Flight One(uint32_t shot, uint32_t ms, float x, float y = 100) { return {shot, {{ms, {{1, x, y}}}}}; }

static void TestBasics() {
    PartnerBall b;
    CHECK(b.At(0).empty());
    b.Add(One(1, 0, 100), 5000); b.Add(One(1, 50, 200), 5050); b.Add(One(1, 100, 300), 5100); b.Add(One(1, 150, 200), 5150);
    CHECK(b.At(5140).empty());                                  // shown a little later
    auto at = b.At(5175);                                       // 25 ms into the shot: half way
    CHECK(at.size() == 1 && std::abs(at[0].trail[0].x - 150) < 2 && at[0].trail[0].y == 100);
    CHECK(at[0].trail.size() == 2);                             // no trail from before the start
    at = b.At(5250); CHECK(at.size() == 1 && std::abs(at[0].trail[0].x - 300) < 2 && at[0].trail.size() == 1 + PartnerBall::kTrail);
    b.Add(One(0, 160, 0), 5250);                                // an earlier shot
    b.Add(One(1, 120, 0), 5250);                                // the past
    at = b.At(5275); CHECK(at.size() == 1 && std::abs(at[0].trail[0].x - 250) < 2);
    b.Add({1, {{200, {}}}}, 5300);                              // gone
    CHECK(!b.At(5340).empty() && b.At(5360).empty() && b.At(9000).empty());
    b.Add(One(2, 0, 7), 20000); CHECK(b.At(20160).size() == 1); // the next shot
    b.Clear(); CHECK(b.At(20170).empty());
    b.Add(One(1, 0, 7), 20180); CHECK(b.At(20340).size() == 1); // a new level counts from 1 again
    b.Clear(); b.Add({1, {}}, 0); CHECK(b.At(200).empty());

    PartnerBall m;                                              // multiball: each keeps its own line
    m.Add({1, {{0, {{1, 0, 0}}}, {50, {{1, 50, 0}, {2, 300, 0}}}, {100, {{2, 400, 0}}}, {150, {{2, 500, 0}}}}}, 1000);
    at = m.At(1000 - 150 + 150 + 75); CHECK(!at.empty());
    PartnerBall w;                                              // the clock wraps around in the middle
    const uint32_t t = 0xFFFFFFB0;
    for (uint32_t i = 0; i <= 10; ++i) w.Add(One(1, i * 50, float(i * 50)), t + i * 50);
    for (uint32_t ms = 160; ms < 600; ms += 10) {
        at = w.At(t + ms);
        CHECK(at.size() == 1 && std::abs(at[0].trail[0].x - (ms - 150.0)) < 3);
    }
}

// A ball moving 300 units a second, sent as the mod sends it, over a connection with the
// given delay, jitter and stalls. Messages stay in order, as TCP keeps them.
static void Simulate(const char* name, double delay, double jitter, double stallEvery, double stall, double dropped,
                     int drawEvery, double maxHidden, double maxJump) {
    std::mt19937 rng(42);
    std::uniform_real_distribution<double> u(0, 1);
    struct Sent { double arrives; Flight f; };
    std::vector<Sent> sent;
    Flight f{1, {}};
    double last = 0;
    const int length = 6000;
    const auto position = [](double ms) { return float(std::abs(std::fmod(ms * 0.3, 1200) - 600)); };    // back and forth
    for (int ms = 10; ms <= length + 20; ms += 20) {
        f.steps.push_back({uint32_t(ms), {}});
        if (ms < length) f.steps.back().balls.push_back({1, position(ms), 100});
        if (ms < length && f.steps.size() < 3) continue;
        double arrives = ms + delay + u(rng) * jitter;
        if (stallEvery > 0 && std::fmod(ms, stallEvery) < stall) arrives += stall - std::fmod(ms, stallEvery);
        arrives = std::max(arrives, last);
        if (u(rng) >= dropped || ms >= length) { sent.push_back({arrives, f}); last = arrives; }
        f.steps.clear();
        if (ms >= length) break;
    }
    PartnerBall b;
    size_t next = 0;
    int hidden = 0, drawn = 0, after = 0;
    double worst = 0, before = -1, off = 0;
    for (int now = 0; now < length + 3000; now += drawEvery) {
        while (next < sent.size() && sent[next].arrives <= now) { b.Add(sent[next].f, uint32_t(now)); ++next; }
        const auto at = b.At(uint32_t(now));
        const double done = length + delay + jitter + stall + 400;
        if (now > done) { after += int(at.size()); continue; }
        if (now < delay + jitter + 250 || now > length + delay) { before = -1; continue; }
        ++drawn;
        if (at.empty()) { ++hidden; before = -1; continue; }
        CHECK(at.size() == 1 && at[0].trail[0].x >= 0 && at[0].trail[0].x <= 600);
        if (before >= 0) worst = std::max(worst, std::abs(at[0].trail[0].x - before) / drawEvery);
        before = at[0].trail[0].x;
        off = std::max(off, 0.0);
    }
    std::printf("  %-28s hidden %4.1f%%, fastest %.2f units per ms (real 0.30)\n", name, 100.0 * hidden / drawn, worst);
    CHECK(hidden <= drawn * maxHidden);
    CHECK(worst <= maxJump);
    CHECK(after == 0);
}

static void TestLinks() {
    Simulate("same room", 1, 1, 0, 0, 0, 16, 0, 0.37);
    Simulate("internet, 80 ms", 80, 25, 0, 0, 0, 16, 0, 0.37);
    Simulate("tunnel, 150 ms, uneven", 150, 60, 0, 0, 0, 16, 0, 0.37);
    Simulate("very uneven", 100, 150, 0, 0, 0, 16, 0, 1.5);
    Simulate("one in ten dropped", 80, 20, 0, 0, 0.1, 16, 0, 0.6);
    Simulate("stops 200 ms every 1.5 s", 80, 20, 1500, 200, 0, 16, 0.05, 6);
    Simulate("stops 900 ms every 2 s", 80, 20, 2000, 900, 0, 16, 0.5, 20);
    Simulate("drawn at 20 fps", 80, 25, 0, 0, 0, 50, 0, 0.37);
}

static void TestTaken() {
    TakenPegs t;
    const auto hits = [](uint32_t shot, std::vector<uint16_t> ids) { Flight f; f.shot = shot; f.hits = std::move(ids); return f; };
    t.Add(hits(0, {1}), 90); t.Add(hits(1, {1}), 90); CHECK(t.Pegs().empty());          // no shot is running
    t.Follow(3);
    t.Add(hits(3, {5, 5, 6}), 90); t.Add(hits(3, {6, 90, 91, 65535}), 90); t.Add(hits(2, {7}), 90); t.Add(hits(4, {8}), 90);
    CHECK(t.Pegs() == std::vector<uint16_t>({5, 6}) && t.Has(5) && !t.Has(7));
    t.Follow(3); CHECK(t.Pegs().size() == 2);
    t.Follow(4); CHECK(t.Pegs().empty());
    t.Add(hits(4, {8}), 90); t.Follow(0); t.Add(hits(4, {9}), 90); CHECK(t.Pegs().empty());
}

static void TestHostileFlood() {
    PartnerBall b;
    std::mt19937 rng(1);
    for (int i = 0; i < 200000; ++i) {
        Flight f{rng() % 3, {}};
        for (unsigned n = rng() % 5; n > 0; --n) {
            f.steps.push_back({rng() % 4000000, {}});
            for (unsigned k = rng() % 13; k > 0; --k) f.steps.back().balls.push_back({uint16_t(rng() % 4), float(rng() % 700), float(rng() % 600)});
        }
        b.Add(f, rng());
        if (i % 20 == 0) for (const auto& ball : b.At(rng()))
            CHECK(ball.trail.size() <= 1 + PartnerBall::kTrail && ball.trail[0].x >= 0 && ball.trail[0].x <= 700);
    }
}

// ------------------------------------------------------------- the bot's ball
static std::vector<Peg> Level(std::mt19937& rng, int kind) {
    std::vector<Peg> pegs;
    for (int i = 0; i < 100; ++i) {
        Peg p;
        p.id = uint16_t(i);
        if (kind == 0) { p.x = 45.f + (i % 16) * 36.f + (i / 16 % 2) * 18.f; p.y = 190.f + (i / 16) * 50.f; }
        else if (kind == 1) { p.x = 20.f + rng() % 610; p.y = 150.f + rng() % 380; }                          // anywhere
        else { p.x = 325 + (60 + i % 4 * 55) * std::cos(i * 0.25f); p.y = 330 + (60 + i % 4 * 45) * std::sin(i * 0.25f); }
        p.type = i < 97 ? PegType::Blue : PegType::Green;
        pegs.push_back(p);
    }
    for (int left = 25; left > 0;) {
        Peg& p = pegs[rng() % 97];
        if (p.type == PegType::Blue) { p.type = PegType::Orange; --left; }
    }
    return pegs;
}

static void TestBotBall() {
    std::mt19937 rng(9);
    const char* names[] = {"rows", "scattered", "rings"};
    for (int kind = 0; kind < 3; ++kind) {
        int shots = 0, simulated = 0, wantHits = 0, gotHits = 0, wantOrange = 0, gotOrange = 0;
        size_t longest = 0;
        for (int game = 0; game < 6; ++game) {
            std::vector<Peg> pegs = Level(rng, kind);
            for (int shot = 0; shot < 9; ++shot) {
                std::vector<int> open, wanted;
                for (int i = 0; i < 100; ++i) if (!pegs[i].cleared) open.push_back(i);
                std::shuffle(open.begin(), open.end(), rng);
                const size_t n = std::min<size_t>(open.size(), rng() % 14);
                wanted.assign(open.begin(), open.begin() + n);
                const bot::FlightPath f = bot::AimLike(pegs, wanted, rng);
                ++shots;
                longest = std::max(longest, f.path.size());
                wantHits += int(n); gotHits += int(f.hits.size());
                wantOrange += bot::CountOrange(pegs, wanted); gotOrange += bot::CountOrange(pegs, f.hits);
                CHECK(f.finished && !f.path.empty() && f.path.back().y > kBoardHeight);
                CHECK(std::set<int>(f.hits.begin(), f.hits.end()).size() == f.hits.size());
                // What the partner sees: smooth, on the board, and touching just the pegs that vanish.
                bool inside = true, smooth = true;
                std::vector<char> near(100);
                for (size_t i = 0; i < f.path.size(); ++i) {
                    const bot::Point p = f.path[i];
                    inside &= p.x >= 5.9 && p.x <= kBoardWidth - 5.9 && p.y >= -200 && p.y <= kBoardHeight + 40;
                    if (i) smooth &= std::hypot(p.x - f.path[i - 1].x, p.y - f.path[i - 1].y) < 14;
                    for (int k = 0; k < 100; ++k)
                        near[k] |= std::hypot(p.x - pegs[k].x, p.y - pegs[k].y) < bot::kBallR + bot::kPegR + 9;
                }
                CHECK(inside && smooth);
                for (int i : f.hits) CHECK(!pegs[i].cleared && near[i]);
                simulated += f.hits != wanted;
                for (int i : f.hits) pegs[i].cleared = true;
            }
        }
        std::printf("  %-10s %d shots, %d with a simulated ball: pegs %.1f (wanted %.1f), orange %.1f (wanted %.1f), longest %.1f s\n",
                    names[kind], shots, simulated, double(gotHits) / shots, double(wantHits) / shots,
                    double(gotOrange) / shots, double(wantOrange) / shots, longest / 100.0);
        CHECK(std::abs(gotHits - wantHits) < shots * 1.5 && std::abs(gotOrange - wantOrange) < shots * 0.7);
        CHECK(simulated > shots / 2);
    }
    std::vector<Peg> none;
    CHECK(bot::AimLike(none, {}, rng).finished);
    std::vector<Peg> pile(30);                                  // all in one place, right below the cannon
    for (Peg& p : pile) { p.x = 325; p.y = 300; }
    CHECK(!bot::AimLike(pile, {0, 1, 2}, rng).path.empty());
}

int main() {
    std::puts("smoothing"); TestBasics(); TestLinks(); TestTaken(); TestHostileFlood();
    std::puts("the bot's ball"); TestBotBall();
    std::printf("%s: %d checks, %d failed\n", g_failed ? "FAILED" : "PASSED", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
