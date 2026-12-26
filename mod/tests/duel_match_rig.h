// Two games on a simulated ordered link. This rig never opens a connection.
#pragma once
#if defined(PVP_LEGACY_PEER) || defined(PVP_PREVIOUS_PEER)
#include <duel.h>   // from the selected historical worktree
#else
#include "../src/duel.h"
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <limits>
#include <random>
#include <thread>

namespace pvp {
std::unique_ptr<INet> CreateNetForTest(uint32_t pingMs, uint32_t silenceMs, uint32_t handshakeMs);
}
using namespace pvp;
using namespace pvp::duel;
using DPhase = duel::Phase;
using DEnd = duel::End;

static int g_checks = 0, g_failed = 0;
#define CHECK(c) do { ++g_checks; if (!(c) && ++g_failed <= 30) std::printf("  FAILED line %d: %s\n", __LINE__, #c); } while (0)

static std::mt19937 g_rng(1);
static uint32_t Below(uint32_t n) { return g_rng() % n; }
static uint32_t Mix(uint32_t h, uint32_t v) { h = (h ^ v) * 0x01000193u; return h ^ (h >> 15); }

static inline Packet Pk(Kind k) { Packet p; p.kind = k; return p; }
static Message Wrap(const Packet& p) { Message m; m.type = MsgType::Duel; m.data = Encode(p); return m; }
static Packet Open(const Message& m) { Packet p; CHECK(Decode(m.data, p)); return p; }

static bool IsPlaying(DPhase p) { return p == DPhase::MyTurn || p == DPhase::TheirTurn || p == DPhase::Settling; }

// ---------------------------------------------------------------- a small Duel
static int g_bucket = 6;            // one shot in so many that hit something lands in the bucket; 1: every one
struct Board { uint32_t player = 0; Score score[2]{{0, 6}, {0, 6}}; int32_t orange = 25; uint32_t purple = 0, clock = 0; };

struct Fake : IGame {
    IMatch* m = nullptr;
    Setup setup;
    Board b;
    bool level = false, locked = false, ball = false, over = false;
    bool drift = false, diverge = false, stuck = false, startFails = false, openFails = false, loadFails = false, never = false;
    int timeUps = 0, refusals = 0;                      // refusals: so many times it does not shoot when it should
    int shown = 0, spoil = 0;                           // spoil: points too many in the last shot, on this PC only
    int opening = 0, openTicks = 20, busy = 0, starts = 0, leaves = 0, aims = 0, fires = 0, runsFree = 0;
    uint32_t ticks = 0, limit = kNoLimit, length = 0, luck = 0;
    std::vector<duel::Input> inputs, played;
    std::vector<uint8_t> loaded;
    std::vector<uint32_t> trace;                        // what each shot began with

    bool Start(const Setup& s, const std::array<std::string, kPlayers>&) override {
        ++starts;
        if (startFails) return false;
        setup = s; level = true; ball = over = false; opening = openTicks; busy = 0; trace.clear();
        return true;
    }
    void Leave() override { ++leaves; level = ball = false; opening = 0; }
    bool Still() const { return level && !opening && !ball && !over && !busy; }
    bool CanShoot() const override { return Still() && !never; }
    uint32_t Hash() const {
        uint32_t h = Mix(Mix(Mix(7, b.player), uint32_t(b.orange)), b.purple);
        for (const Score& s : b.score) h = Mix(Mix(h, uint32_t(s.points)), uint32_t(s.balls));
        return h;
    }
    bool Save(State& out) override {
        if (!Still()) return false;
        out.hash = Hash();
        out.bytes.resize(sizeof b + 1);
        std::memcpy(out.bytes.data(), &b, sizeof b);
        out.bytes.back() = uint8_t(g_rng());            // equal boards, other bytes
        return true;
    }
    bool Load(const State& s) override {
        if (loadFails || !level || s.bytes.size() != sizeof b + 1) return false;
        std::memcpy(&b, s.bytes.data(), sizeof b);
        loaded = s.bytes;
        over = false;
        return true;
    }
    void ShowScores(const std::array<Score, kPlayers>& s) override {
        CHECK(level && !ball && !opening);
        for (int p = 0; p < 2; ++p) b.score[p] = s[p];
        ++shown;
    }
    void LockInput(bool on) override { locked = on; }
    void ShowAim(float) override { CHECK(CanShoot()); ++aims; }
    void RunTo(uint32_t t) override { CHECK(t == kNoLimit || t >= limit || !ball); limit = t; runsFree += t == kNoLimit; }
    bool Fire(const Shot& s) override {
        CHECK(CanShoot() && loaded == s.before.bytes);
        ++fires;
        Launch(s);
        if (diverge && Below(2)) luck ^= 0x55;
        return true;
    }
    void Play(const duel::Input& i) override {
        CHECK(ball && i.tick >= ticks);                 // never too late
        inputs.push_back(i);
    }
    void FireNow() override {
        CHECK(!locked);
        ++timeUps;
        if (refusals) { --refusals; return; }
        if (CanShoot()) Click(1.5f);
    }
    void Launch(const Shot& s) {
        uint32_t bits; std::memcpy(&bits, &s.angle, 4);
        luck = Mix(Mix(Mix(Mix(Hash(), bits), setup.level.seed), s.turn), b.clock);
        trace.push_back(luck);
        ball = true; ticks = 0; length = 30 + luck % 300; inputs.clear(); played.clear();
    }
    void Click(float angle) {
        CHECK(!locked && CanShoot());
        Shot s; s.angle = angle; s.turn = m->Get().turn;
        CHECK(Save(s.before) && Load(s.before));
        limit = kNoLimit;
        Launch(s);
        m->Fired(s);
    }
    void Step() {
        if (!level) return;
        if (opening) {
            if (--opening == 0) {
                b = Board(); b.player = setup.first;
                for (int p = 0; p < 2; ++p) b.score[p] = {HeadStartOf(setup.rules, p), ValueOf(setup.rules, Balls)}; b.purple = g_rng();     // each PC picks its own
                m->Loaded(!openFails, openFails ? "No such level" : "");
            }
            return;
        }
        if (busy) { --busy; return; }
        if (!ball) { ++b.clock; return; }
        if (ticks >= limit) return;
        for (const duel::Input& i : inputs) if (i.tick == ticks) { luck = Mix(luck, uint32_t(i.value)); played.push_back(i); }
        if (++ticks >= length && !stuck) End();
    }
    void End() {
        ball = false;
        Score& me = b.score[b.player];
        const int hit = std::min<int>(b.orange, luck % 6);
        b.orange -= hit;
        const bool again = ValueOf(setup.rules, GoAgain) && hit && b.orange && luck / 6 % uint32_t(g_bucket) == 0;
        if (luck % 9 && !again) --me.balls;             // or a free ball
        me.points += hit ? 100 * hit * hit : ValueOf(setup.rules, MissCosts) ? -5 * (me.points / 20) : 0;
        over = b.orange == 0 || b.score[0].balls + b.score[1].balls == 0;
        if (over) me.points += spoil;
        if (b.score[1 - b.player].balls && !again) b.player = 1 - b.player;
        b.purple = drift ? g_rng() : Mix(luck, 3);
        duel::Result r;
        r.turn = m->Get().turn; r.next = uint8_t(b.player); r.over = over; r.again = again;
        r.score = {b.score[0], b.score[1]};
        if (over && r.score[0].points != r.score[1].points) r.winner = r.score[0].points > r.score[1].points ? 0 : 1;
        if (!over) CHECK(Save(r.after));
        m->Settled(r);
    }
};

struct Pc {
    Fake game;
    std::unique_ptr<IMatch> m = CreateMatch(game);
    std::deque<std::pair<uint32_t, Message>> in;
    std::vector<Message> sent;
    bool cut = false;                   // what it sends gets lost
    bool closed = false, plays = true, slowSeen = false;
    int think = 0;
    const View& V() const { return m->Get(); }
};

struct Rig {
    Pc pc[2];
    uint32_t now = 0xFFFFF000, delay = 40;      // the clock wraps around early on
    const uint32_t* matchClock = nullptr;       // paired pictures can pause both PCs during delivery
    std::function<void(int, Message&)> tap;     // sees every message, by sender

    explicit Rig(bool join = true) {
        for (int i = 0; i < 2; ++i) { pc[i].game.m = pc[i].m.get(); pc[i].m->Begin(i == 0, i ? "Bob" : "Ann"); }
        if (!join) return;
        for (Pc& p : pc) p.m->Connected();
        Run(200);
    }
    void Move(int i) {
        for (Message& m : pc[i].m->TakeMessages()) {
            if (tap) tap(i, m);
            pc[i].sent.push_back(m);
            if (pc[i].cut) continue;
            std::vector<uint8_t> f = Encode(m);
            Message got;
            CHECK(Decode(f, got) == DecodeResult::Ok && f.empty());
            pc[1 - i].in.emplace_back(now + delay, std::move(got));
        }
        // As the glue does: the connection is closed once the match is done with it.
        const View& v = pc[i].V();
        if (!pc[i].closed && !pc[i].cut && (v.end != DEnd::None || v.phase == DPhase::Offline)) {
            pc[i].closed = true;
            Message bye; bye.type = MsgType::Ping;      // stands for the end of the link
            pc[1 - i].in.emplace_back(now + delay, bye);
        }
    }
    void Step() {
        now += 10;
        for (int i = 0; i < 2; ++i) {
            Pc& p = pc[i];
            while (!p.in.empty() && int32_t(now - p.in.front().first) >= 0) {
                const Message m = std::move(p.in.front().second);
                p.in.pop_front();
                if (m.type == MsgType::Ping) p.m->Disconnected(); else p.m->Receive(m);
            }
            Fake& g = p.game;
            g.Step();
            const View& v = p.V();
            if (v.phase == DPhase::MyTurn && p.plays) {
                if (g.ball) {
                    if (Below(40) == 0) {
                        duel::Input in; in.tick = g.ticks; in.kind = 1; in.value = int32_t(g_rng());
                        g.inputs.push_back(in);
                        p.m->Pressed(in);
                    }
                    p.m->Ticked(g.ticks);
                } else if (!g.locked && g.CanShoot()) {
                    // Both are ready for this turn: the other side's ball is not moving any more.
                    if (IsPlaying(pc[1 - i].V().phase)) CHECK(!pc[1 - i].game.ball && pc[1 - i].game.locked);
                    p.m->Aimed(float(Below(1000)) / 500);
                    if (--p.think < 0) { p.think = int(Below(60)); g.Click(float(g_rng()) / 4e9f); }
                }
            }
            p.m->Update(matchClock ? *matchClock : now);
            p.slowSeen |= p.V().slow;
            Move(i);
        }
    }
    void Run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 10) Step(); }
    bool Until(const std::function<bool()>& f, uint32_t ms) {
        for (uint32_t t = 0; t < ms; t += 10) { if (f()) return true; Step(); }
        return f();
    }
    void Give(int to, const Packet& p) { pc[to].m->Receive(Wrap(p)); }
    bool Both(DPhase p) const { return pc[0].V().phase == p && pc[1].V().phase == p; }
    void AgreeBoth() { pc[1].m->Agree(); pc[0].m->Agree(); }
    bool ToGame() { AgreeBoth(); return Until([&] { return IsPlaying(pc[0].V().phase) && IsPlaying(pc[1].V().phase); }, 10000); }
    bool ToEnd() { return Until([&] { return Both(DPhase::Over); }, 400000); }
    int Count(int from, Kind k) const {
        int n = 0;
        for (const Message& m : pc[from].sent) n += m.type == MsgType::Duel && m.data[0] == uint8_t(k);
        return n;
    }
};
