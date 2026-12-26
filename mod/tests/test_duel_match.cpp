// Tests for duel_wire.cpp, duel_match.cpp and the Duel frames in protocol.cpp and net.cpp:
// two matches with a small simulated Duel each, over a link with a delay.
#ifndef PVP_MATCH_OFFLINE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

#include "duel_match_rig.h"

static bool SameView(const View& a, const View& b) {
    for (int i = 0; i < 2; ++i) if (a.score[i].points != b.score[i].points || a.score[i].balls != b.score[i].balls) return false;
    return a.winner == b.winner && a.wins == b.wins && a.names == b.names && a.again == b.again && a.series == b.series && a.toWin == b.toWin;
}
static bool Done(DPhase p) { return p == DPhase::Over || p == DPhase::Ended || p == DPhase::Offline; }

// ---------------------------------------------------------------- tests
static size_t again_;       // where the Result with `again` is
static std::vector<Packet> Samples() {
    std::vector<Packet> v;
    Packet p = Pk(Kind::Setup);
    p.setup.id = 0xFFFFFFF0; p.setup.level = {10, 4, 0xDEADBEEF}; p.setup.character = {9, 3}; p.setup.first = 1; p.setup.inOrder = true;
    p.setup.rules = {1, 12, 4, 1, 3, 2, 2, 1, 8, 1, 4, 3, 1}; p.setup.series = {2, 1}; p.setup.played = chaos::kAllEffects - 2;
    v.push_back(p); p.kind = Kind::Start; v.push_back(p);
    p = Pk(Kind::Character); p.character = 9; v.push_back(p);
    for (Kind k : {Kind::Agree, Kind::LoadFailed, Kind::Leave}) { p = Pk(k); p.id = 77; v.push_back(p); }
    p = Pk(Kind::Loaded); p.id = 5; p.state = {123, {1, 2, 3, 4}}; v.push_back(p); p.state.bytes.clear(); v.push_back(p);
    p = Pk(Kind::Aim); p.aim = {3, -1.25f}; v.push_back(p);
    p = Pk(Kind::Shot); p.shot.turn = 9; p.shot.angle = std::numeric_limits<float>::denorm_min(); p.shot.before = {8, {9, 9}}; v.push_back(p);
    p = Pk(Kind::Input); p.input = {4, 0xFFFFFFFF, 255, -5}; v.push_back(p);
    p = Pk(Kind::Result); p.result.turn = 2; p.result.after = {1, {7}}; p.result.score = {Score{1000000000, 0}, Score{5, 6}};
    p.result.next = 1; v.push_back(p); p.result.over = true; p.result.winner = 0; v.push_back(p);
    p.result.over = false; p.result.winner = -1; p.result.again = true; again_ = v.size(); v.push_back(p);
    p = Pk(Kind::Done); p.turn = 6; v.push_back(p);
    p = Pk(Kind::Tick); p.turn = 6; p.tick = 100; v.push_back(p);
    return v;
}

static void TestWire() {
    for (const Packet& p : Samples()) {
        const std::vector<uint8_t> f = Encode(p);
        Packet q;
        CHECK(Decode(f, q) && q.kind == p.kind && Encode(q) == f);
        for (size_t n = 0; n < f.size(); ++n) CHECK(!Decode({f.begin(), f.begin() + ptrdiff_t(n)}, q));
        std::vector<uint8_t> more = f; more.push_back(0); CHECK(!Decode(more, q));
    }
    const auto all = Samples();
    Packet q; CHECK(Decode(Encode(all[0]), q) && q.setup.id == 0xFFFFFFF0 && q.setup.level.stage == 10 && q.setup.level.level == 4 &&
        q.setup.level.seed == 0xDEADBEEF && q.setup.character[0] == 9 && q.setup.character[1] == 3 && q.setup.first == 1 && q.setup.inOrder);
    CHECK(Decode(Encode(all[9]), q) && q.shot.angle == std::numeric_limits<float>::denorm_min() && q.shot.before.hash == 8 && q.shot.before.bytes.size() == 2);
    CHECK(Decode(Encode(all[10]), q) && q.input.tick == 0xFFFFFFFF && q.input.kind == 255 && q.input.value == -5);
    CHECK(Decode(Encode(all[12]), q) && q.result.over && q.result.winner == 0 && q.result.score[0].points == 1000000000 && q.result.score[1].balls == 6);

    const auto bad = [](const Packet& p, size_t at, std::vector<uint8_t> with) {
        std::vector<uint8_t> f = Encode(p);
        std::copy(with.begin(), with.end(), f.begin() + ptrdiff_t(at));
        Packet out = Pk(Kind::Done); out.turn = 42;
        const bool ok = Decode(f, out);
        CHECK(ok || (out.kind == Kind::Done && out.turn == 42));    // untouched
        return !ok;
    };
    for (int k : {0, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 255}) CHECK(bad(all[14], 0, {uint8_t(k)}));
    // The exact 106 setup and start packets. A flag appended
    // even to the end would cause older peers to reject the whole frame.
    std::vector<uint8_t> bytes{1, 0xF0, 0xFF, 0xFF, 0xFF, 10, 4, 0xEF, 0xBE, 0xAD, 0xDE,
                               9, 3, 1, 1, 0, 1, 12, 4, 1, 3, 2, 2, 1, 8, 1, 4, 3, 1, 2, 1, 0xFD, 0xFF, 0x1F, 0};
    for (size_t i : {0, 1}) {
        auto packet = all[i];
        bytes[0] = i ? 4 : 1;
        for (bool pool : {false, true}) {
            bytes[15] = pool;
            packet.setup.pool = pool;
            CHECK(Encode(packet) == bytes && Decode(bytes, q) && q.setup.pool == pool);
        }
    }
    CHECK(all[14].kind == Kind::Done && Decode(Encode(all[again_]), q) && q.result.again && !q.result.over && q.result.next == 1);
    // Setup: id at 1, stage 5, level 6, seed 7, characters 11 and 12, first 13, in order 14, pool 15.
    CHECK(bad(all[0], 5, {11}) && bad(all[0], 6, {5}) && bad(all[0], 11, {10}) && bad(all[0], 12, {10}) && bad(all[0], 13, {2}) && bad(all[0], 14, {2}));
    CHECK(bad(all[0], 15, {2}) && !bad(all[0], 15, {1}) && !q.setup.pool);
    { Packet pool = all[0]; pool.setup.pool = true; Packet got; CHECK(Decode(Encode(pool), got) && got.setup.pool && got.setup.rules == pool.setup.rules && got.setup.series == pool.setup.series); }
    // Then the settings from 16 on, the games won in the match at 29 and 30, and the effects it has had.
    CHECK(q.setup.played == all[0].setup.played || Decode(Encode(all[0]), q));
    CHECK(q.setup.played == chaos::kAllEffects - 2 && !bad(all[0], 31, {0xFF, 0xFF, 0x1F, 0}) && bad(all[0], 31, {0, 0, 0x20, 0}) && bad(all[0], 34, {1}));
    CHECK(Encode(all[0]).size() == 35 && Decode(Encode(all[0]), q) && q.setup.rules == all[0].setup.rules && q.setup.series == all[0].setup.series);
    for (int i = 0; i < RuleCount; ++i) for (int n = 0; n < 256; ++n) CHECK(bad(all[0], size_t(16 + i), {uint8_t(n)}) == (n >= kRules[i].count));
    for (size_t at : {29, 30}) CHECK(!bad(all[0], at, {0}) && !bad(all[0], at, {2}) && bad(all[0], at, {3}) && bad(all[0], at, {255}));
    CHECK(bad(all[2], 1, {10}));
    for (size_t i : {8, 9}) for (int top : {0x7F, 0xFF}) CHECK(bad(all[i], 5, {0, 0, 0x80, uint8_t(top)}) && bad(all[i], 5, {1, 0, 0xC0, uint8_t(top)}));
    CHECK(bad(all[6], 9, {3}) && bad(all[6], 9, {5}) && bad(all[6], 9, {0xFF, 0xFF, 0xFF, 0xFF}));    // the size lies
    // Result: turn at 1, points 5, balls 9, the same at 13 and 17, next 21, over 22, winner 23 (+1), again 24.
    CHECK(!bad(all[11], 5, {0xFF, 0xFF, 0xFF, 0x7F}) && bad(all[11], 8, {0x80}) && bad(all[11], 9, {100}) && bad(all[11], 20, {0xFF}));
    CHECK(bad(all[11], 21, {2}) && bad(all[11], 22, {2}) && bad(all[11], 23, {3}) && !bad(all[11], 23, {2}));
    CHECK(bad(all[11], 24, {2}) && !bad(all[11], 24, {1}));

    // What Encode is given in the worst case is limited.
    Packet p = Pk(Kind::Result); p.result.score[0] = {-5, -1}; p.result.score[1] = {2000000000, 500}; p.result.next = 9; p.result.winner = 77;
    p.result.after.bytes.assign(kMaxState + 1, 1);
    CHECK(Decode(Encode(p), q) && q.result.score[0].points == 0 && q.result.score[1].balls == 99 && q.result.after.bytes.empty());
    p = Pk(Kind::Setup); p.setup.level = {-1, 99, 0}; p.setup.character = {200, 0}; p.setup.first = 7; CHECK(Decode(Encode(p), q));

    int ok = 0;
    for (int i = 0; i < 200000; ++i) {
        std::vector<uint8_t> f = Encode(all[Below(uint32_t(all.size()))]);
        for (uint32_t k = Below(4); k; --k) f[Below(uint32_t(f.size()))] = uint8_t(g_rng());
        if (Below(4) == 0) f.resize(Below(60));
        if (!Decode(f, q)) continue;
        ++ok;
        const std::vector<uint8_t> again = Encode(q);
        Packet r;
        if (!Decode(again, r) || again.size() != f.size()) CHECK(!"what was accepted is not stable");
    }
    CHECK(ok > 1000);
}

static void TestFrames() {
    Packet p = Pk(Kind::Result);
    p.result.after.bytes.assign(kMaxState, 0xA5);
    const Message m = Wrap(p);
    std::vector<uint8_t> f = Encode(m), part(f.begin(), f.end() - 1), none;
    Message got;
    CHECK(Decode(part, got) == DecodeResult::NeedMore && Decode(f, got) == DecodeResult::Ok && f.empty() && got.data == m.data);
    Message big = m; big.data.assign(kMaxState + 1024, 1); CHECK(Encode(big).empty());
    big.data.pop_back(); f = Encode(big); CHECK(Decode(f, got) == DecodeResult::Ok);
    big.data.clear(); CHECK(Encode(big).empty());
    const auto head = [](uint32_t len, uint8_t type) {
        std::vector<uint8_t> b{uint8_t(len), uint8_t(len >> 8), uint8_t(len >> 16), uint8_t(len >> 24), type};
        Message x; return Decode(b, x);
    };
    for (int t = 1; t < 16; ++t) CHECK(head(32 * 1024 + 1, uint8_t(t)) == DecodeResult::Bad && head(32 * 1024, uint8_t(t)) == DecodeResult::NeedMore);
    CHECK(head(kMaxState + 1024, 16) == DecodeResult::NeedMore && head(kMaxState + 1025, 16) == DecodeResult::Bad);
    CHECK(head(1, 16) == DecodeResult::Bad && head(1, 17) == DecodeResult::Bad);
}

static void TestLobby() {
    {   // Another version says at the start what else it can play. That changes nothing here.
        Rig r;
        r.Run(200);
        for (int i : {0, 1}) { Packet hello = Pk(Kind::Tick); hello.tick = 0x474C4602u; r.Give(i, hello); }
        r.Run(200);
        CHECK(r.Both(DPhase::Lobby) && r.pc[0].V().end == DEnd::None && r.pc[1].V().end == DEnd::None);
    }
    // The joiner picks 3, then 5 before the host echoes 3. The older reply crosses the second click.
    for (const bool back : {true, false}) for (const int pause : {0, 200}) {
        Rig r;
        Pc& guest = r.pc[1];
        guest.m->ChooseCharacter(3); r.Run(40);
        guest.m->ChooseCharacter(5); r.Run(60);
        CHECK(guest.V().setup.character[1] == 5);
        if (back) guest.m->ChooseCharacter(3); // even though the last echo said 3
        r.Run(pause);              // agree straight away, or once the replies arrive
        guest.m->Agree(); r.Run(200);
        const int chosen = back ? 3 : 5;
        CHECK(guest.V().iAgreed && r.pc[0].V().theyAgreed);
        for (Pc& p : r.pc) CHECK(p.V().setup.character[1] == chosen);
        r.pc[0].m->Agree(); r.Run(100);
        CHECK(r.Both(DPhase::Loading));
        for (Pc& p : r.pc) CHECK(p.game.setup.character[1] == chosen);
    }
    { // A different choice by the host still cancels the agreement.
        Rig r;
        r.pc[0].m->ChooseCharacter(8);
        r.pc[1].m->ChooseCharacter(3); r.pc[1].m->Agree();
        r.Run(200);
        CHECK(!r.pc[1].V().iAgreed && !r.pc[0].V().theyAgreed);
        for (Pc& p : r.pc) CHECK(p.V().setup.character[0] == 8 && p.V().setup.character[1] == 3);
    }
    { // names, the host's choice, both characters
        Rig r(false);
        Setup s; s.level.stage = 3; s.character = {3, 9}; s.first = 1;
        r.pc[0].m->Choose(s); r.pc[1].m->ChooseCharacter(3);        // both before they are connected
        r.pc[0].m->Agree(); CHECK(!r.pc[0].V().iAgreed);
        for (Pc& p : r.pc) p.m->Connected();
        r.Run(300);
        CHECK(r.Both(DPhase::Lobby) && r.pc[0].V().names[1] == "Bob" && r.pc[1].V().names[0] == "Ann" && r.pc[1].V().me == 1);
        for (Pc& p : r.pc) { const Setup& x = p.V().setup; CHECK(x.level.stage == 3 && x.character[0] == 3 && x.character[1] == 3 && x.first == 1); }
        const uint32_t id = r.pc[0].V().setup.id;
        r.pc[0].m->Choose(r.pc[0].V().setup); CHECK(r.pc[0].V().setup.id == id);    // nothing new
        Setup x = s; x.first = 2; r.pc[0].m->Choose(x); x = s; x.level.level = 5; r.pc[0].m->Choose(x); r.pc[1].m->Choose(s);
        for (int c = 0; c < 256; ++c) if (!Playable(c)) for (Pc& p : r.pc) p.m->ChooseCharacter(uint8_t(c));
        x = s; x.character[0] = 4; r.pc[0].m->Choose(x); r.Run(100);
        for (Pc& p : r.pc) CHECK(p.V().setup.id == id && p.V().setup.character[0] == 3 && p.V().setup.character[1] == 3);

        r.pc[1].m->Agree(); r.Run(100); CHECK(r.pc[0].V().theyAgreed && r.pc[1].V().iAgreed && !r.pc[0].V().iAgreed);
        r.pc[0].m->ChooseCharacter(5); r.Run(100);                  // so it was for something else
        for (Pc& p : r.pc) CHECK(!p.V().theyAgreed && !p.V().iAgreed && p.V().setup.character[0] == 5);
        r.pc[1].m->ChooseCharacter(0); r.pc[1].m->Agree();          // at once, before the host has repeated it
        CHECK(r.pc[1].V().iAgreed); r.Run(200); CHECK(r.pc[1].V().iAgreed && r.pc[0].V().theyAgreed && r.pc[0].V().setup.character[1] == 0);
        r.pc[0].m->Agree(); r.pc[1].m->ChooseCharacter(3);          // crosses with Start: too late
        r.Run(100); CHECK(r.Both(DPhase::Loading) && r.pc[1].V().setup.character[1] == 0 && r.pc[1].V().setup.id == r.pc[0].V().setup.id);
        CHECK(r.pc[0].game.setup.level.seed == r.pc[1].game.setup.level.seed);
        CHECK(r.ToEnd() && r.pc[0].V().setup.character[1] == 3);    // but it counts for the next game
        r.Run(100); CHECK(r.pc[1].V().setup.character[1] == 3);
    }
    static_assert(kProtocolVersion == 106, "a new version: say below what the older ones lack");
    for (int side = 0; side < 2; ++side) for (int d : {-6, -5, -4, -3, -2, -1, 1}) { // another version: 100 to 103 have no pool, no settings, or the setup without them, 104 no Chaos Mode, and 105 none of its settings
        Rig r(false); r.pc[side].m->Connected();
        Message h; h.type = MsgType::Hello; h.name = "Zoe"; h.version = uint16_t(kProtocolVersion + d);
        r.pc[side].m->Receive(h);
        const View& v = r.pc[side].V();
        CHECK(v.phase == DPhase::Ended && v.end == DEnd::Refused && v.endText.find(d < 0 ? "Zoe has an older" : "Your version of the mod is older") == 0);
        CHECK(v.endText == (d < 0 ? std::string("Zoe has an older version of the mod. They need yours.") : std::string("Your version of the mod is older. Get the one Zoe has.")));
        const auto out = r.pc[side].m->TakeMessages(); CHECK(out.size() == 2 && out[1].type == MsgType::Bye);
    }
    for (int c = 0; c < kCharacters; ++c) for (int k = 0; k < 5; ++k) { // a character that can't play online: both are told
        Rig r; Packet p = Pk(k < 2 ? Kind::Setup : k < 4 ? Kind::Start : Kind::Character); const int to = k < 4;
        if (k == 2 || k == 3) r.pc[1].m->Agree();
        p.setup = r.pc[1].V().setup; ++p.setup.id; p.setup.character[k % 2] = p.character = uint8_t(c); r.Give(to, p); r.Run(200);
        const View& v = r.pc[to].V();
        CHECK((v.endText.find("chose a character that can't play online yet") != std::string::npos) == !Playable(c));
        if (!Playable(c)) CHECK(v.end == DEnd::Refused && r.pc[1 - to].V().end != DEnd::None && r.pc[0].game.starts + r.pc[1].game.starts == 0);
    }
    { // a Start nobody agreed to, garbage, and messages before Hello
        for (int k = 0; k < 4; ++k) {
            Rig r; Packet p = Pk(Kind::Start); p.setup = r.pc[1].V().setup; ++p.setup.id;
            if (k) r.pc[1].m->Agree();
            if (k == 2) ++p.setup.id; if (k == 3) p.setup.level.stage = 9;
            r.Give(1, p); CHECK((r.pc[1].V().phase == DPhase::Loading) == (k == 1) && (r.pc[1].V().end == DEnd::Refused) == (k != 1));
        }
        Rig r; Message m; m.type = MsgType::Duel; m.data = {99}; r.pc[0].m->Receive(m);
        CHECK(r.pc[0].V().phase == DPhase::Ended && r.pc[0].V().end == DEnd::Refused);
        Rig q(false); q.pc[1].m->Connected(); Packet s = Pk(Kind::Setup); s.setup.id = 5; q.Give(1, s); CHECK(q.pc[1].V().phase == DPhase::Waiting && q.pc[1].V().setup.id == 0);
    }
    { // a silent partner, and a fresh start after it
        Rig r(false); r.Run(60000); CHECK(r.Both(DPhase::Waiting));     // nobody there: hosting may take as long as it likes
        r.pc[0].m->Connected(); r.pc[0].cut = true; r.Run(9000); CHECK(!r.pc[0].V().slow); r.Run(2000); CHECK(r.pc[0].V().slow);
        r.Run(20000); CHECK(r.pc[0].V().phase == DPhase::Ended && r.pc[0].V().end == DEnd::Dropped);
        r.pc[0].cut = false; r.pc[0].closed = false; r.pc[0].m->Begin(true, "Ann"); for (Pc& p : r.pc) p.m->Connected();
        r.Run(200); CHECK(r.Both(DPhase::Lobby) && r.pc[0].V().end == DEnd::None && r.ToGame());
    }
}

static duel::Rules With(std::initializer_list<std::pair<Rule, int>> set) {       // by value
    duel::Rules r = NormalRules();
    for (const auto& s : set) for (int n = 0; n < kRules[s.first].count; ++n) if (kRules[s.first].options[n].value == s.second) r[s.first] = uint8_t(n);
    return r;
}

// Chaos Mode: the wheel is settled by the game's setup alone, and a match does not bring the same effect twice.
static void TestChaos() {
    std::array<int, chaos::EffectCount> won{};
    for (uint32_t seed = 0; seed < 21000; ++seed) {
        const uint32_t played = seed % 3 ? chaos::Mix(seed, 1) & chaos::kAllEffects : 0;
        const chaos::Spin a = chaos::SpinsFor({}, seed, played, 0).wheel[0];
        uint32_t seen = 0;
        for (const uint8_t e : a.slot) { CHECK(e < chaos::EffectCount && !(seen >> e & 1)); seen |= 1u << e; }
        CHECK(a.winner < 4);
        int left = 0; for (int e = 0; e < chaos::EffectCount; ++e) left += !(played >> e & 1);
        if (left >= 4) CHECK(!(seen & played));
        if (!played) ++won[a.Result()];
    }
    for (const int n : won) CHECK(n > 230 && n < 440);      // 7000 spins, 333 for each
    // More wheels: all different, never two that can't be together, and new ones as long as there are any.
    for (const int wheels : {1, 2, 4, 8}) for (const bool stack : {false, true}) for (uint32_t seed = 0; seed < 3000; ++seed) {
        chaos::Plan p; p.wheels = wheels; p.stack = stack; p.every = chaos::Every::Turn;
        uint32_t on = 0, had = 0;
        for (int spin = 0; spin < 12; ++spin) {
            const chaos::Spins s = chaos::SpinsFor(p, chaos::Mix(seed, uint32_t(spin)), had, on);
            const uint32_t got = s.Results(); int n = 0;
            for (int e = 0; e < chaos::EffectCount; ++e) n += got >> e & 1;
            CHECK(n == s.count && (stack ? n || spin : n == wheels));
            if (stack) CHECK(!(got & on)); else CHECK(!(got >> chaos::TugOfWar & 1));
            on = stack ? on | got : got; had |= got;
            CHECK(!(chaos::Clashing(on) & on));
            for (int i = 0; i < s.count; ++i) { uint32_t seen = 0; for (const uint8_t e : s.wheel[size_t(i)].slot) { CHECK(e < chaos::EffectCount && !(seen >> e & 1)); seen |= 1u << e; } }
        }
        if (stack && wheels == 8) { int n = 0; for (int e = 0; e < chaos::EffectCount; ++e) n += on >> e & 1; CHECK(n >= chaos::EffectCount - 2); }
    }
    for (int k = 0; k < 6; ++k) {
        Rig r; Setup s = r.pc[0].V().setup; s.rules = With({{Chaos, 1}, {BestOf, 5}}); r.pc[0].m->Choose(s); r.Run(200);
        uint32_t had = 0; int games = 0;
        do {
            CHECK(r.ToGame());
            const Setup& a = r.pc[0].game.setup; const Setup& b = r.pc[1].game.setup;
            const chaos::Spin x = SpinsOf(a).wheel[0], y = SpinsOf(b).wheel[0];
            CHECK(a.played == b.played && a.played == had && x.slot == y.slot && x.winner == y.winner && !(had >> x.Result() & 1));
            had |= 1u << x.Result();
            CHECK(r.ToEnd()); r.Run(500); ++games;
        } while (r.pc[0].V().setup.series != (std::array<uint8_t, 2>{}) && games < 12);
        const uint32_t now = r.pc[0].V().setup.played;
        CHECK(now && !(now & (now - 1)) && (had & now) && r.pc[1].V().setup.played == now);     // a new match, without the last one again
        s = r.pc[0].V().setup; s.rules[Chaos] = 0; r.pc[0].m->Choose(s); r.Run(200); CHECK(r.ToGame() && !ChaosDuel(r.pc[1].game.setup));
    }
}

static void TestRules() {
    { // the table: the normal ones are Peggle's, and each option is there once
        CHECK(ValidRules(NormalRules()) && NormalRules() == Setup().rules && RuleDigits(NormalRules()) == "1 3 2 0 0 0 0 0 0 0 0 0 0");
        const int normal[] = {1, 6, 2, 1, 0, 0, 1, 0, 0, 0, 0, 1, 0};
        for (int i = 0; i < RuleCount; ++i) {
            CHECK(ValueOf(NormalRules(), Rule(i)) == normal[i] && kRules[i].name && kRules[i].count >= 2);
            for (int a = 0; a < kRules[i].count; ++a) {
                CHECK(kRules[i].options[a].label && kRules[i].options[a].brief);
                for (int b = 0; b < a; ++b) CHECK(kRules[i].options[a].value != kRules[i].options[b].value);
            }
            duel::Rules r = NormalRules(); r[size_t(i)] = kRules[i].count; CHECK(!ValidRules(r) && ValueOf(r, Rule(i)) == normal[i]);
        }
        const duel::Rules ann = With({{HeadStart, 25000}}), bob = With({{HeadStart, -100000}});
        CHECK(HeadStartOf(ann, 0) == 25000 && !HeadStartOf(ann, 1) && !HeadStartOf(bob, 0) && HeadStartOf(bob, 1) == 100000);
        CHECK(WinsNeeded(With({{BestOf, 1}})) == 1 && WinsNeeded(With({{BestOf, 3}})) == 2 && WinsNeeded(With({{BestOf, 5}})) == 3);
    }
    // Every option of every setting: the friend sees it at once, it withdraws both "Ready", and a game with it works.
    for (int i = 0; i < RuleCount; ++i) for (int n = 0; n < kRules[i].count; ++n) {
        Rig r; Setup s = r.pc[0].V().setup; s.rules[size_t(i)] = uint8_t(n);
        const bool same = s.rules == NormalRules();
        r.pc[1].m->Agree(); r.Run(100); CHECK(r.pc[0].V().theyAgreed);
        r.pc[0].m->Choose(s); r.Run(100);
        for (Pc& p : r.pc) CHECK(p.V().setup.rules == s.rules && (p.V().iAgreed || p.V().theyAgreed) == same);
        Setup t = s; t.rules = With({{Balls, 15}}); r.pc[1].m->Choose(t); r.Run(100); CHECK(r.pc[0].V().setup.rules == s.rules);     // only the host
        CHECK(r.ToGame());
        for (Pc& p : r.pc) {
            CHECK(p.game.setup.rules == s.rules && p.V().toWin == WinsNeeded(s.rules));
            for (int k = 0; k < 2; ++k) CHECK(p.V().score[k].balls == ValueOf(s.rules, Balls) && p.V().score[k].points == HeadStartOf(s.rules, k));
        }
        CHECK(r.ToEnd()); r.Run(500); CHECK(SameView(r.pc[0].V(), r.pc[1].V()) && r.pc[0].V().repairs + r.pc[1].V().repairs == 0);
    }
    { // settings that do not exist are never sent
        Rig r; const uint32_t id = r.pc[0].V().setup.id; Setup s = r.pc[0].V().setup;
        for (int i = 0; i < RuleCount; ++i) { Setup x = s; x.rules[size_t(i)] = kRules[i].count; r.pc[0].m->Choose(x); }
        CHECK(r.pc[0].V().setup.id == id);
    }
    { // or, from a changed mod, refused with a reason: a match that is already won
        Rig r; Packet p = Pk(Kind::Setup); p.setup = r.pc[1].V().setup; ++p.setup.id; p.setup.series = {1, 0}; r.Give(1, p);
        CHECK(r.pc[1].V().phase == DPhase::Ended && r.pc[1].V().end == DEnd::Refused && r.pc[1].V().endText == "Ann's game sent settings that make no sense");
        Rig q; p.setup.rules = With({{BestOf, 3}}); q.Give(1, p); CHECK(q.pc[1].V().phase == DPhase::Lobby && q.pc[1].V().setup.series[0] == 1);
        Rig h; h.Give(0, p); CHECK(h.pc[0].V().phase == DPhase::Lobby && h.pc[0].V().setup.rules == NormalRules());   // the joiner has no say
    }
    // A match: it goes on until somebody has enough, the first shot alternates, and a change of the rules starts anew.
    int won = 0, ties = 0, longest = 0;
    for (int n = 0; n < 60; ++n) {
        const int needed = n % 2 ? 2 : 3;
        Rig r; r.delay = Below(200); Setup s; s.first = uint8_t(n / 2 % 2); s.rules = With({{BestOf, needed * 2 - 1}, {Balls, 3}}); s.level.stage = 4;
        r.pc[0].m->Choose(s); r.Run(700);
        int score[2] = {}, first = s.first, games = 0;
        for (; score[0] < needed && score[1] < needed && games < 40; ++games) {
            CHECK(r.ToGame());
            for (Pc& p : r.pc) CHECK(p.game.setup.first == first && p.V().series[0] == score[0] && p.V().series[1] == score[1] && p.V().toWin == needed);
            CHECK(r.ToEnd()); r.Run(700);
            const View& a = r.pc[0].V(); CHECK(SameView(a, r.pc[1].V()));
            if (a.winner >= 0) ++score[a.winner]; else ++ties;
            CHECK(a.series[0] == score[0] && a.series[1] == score[1]);
            first = 1 - first;
        }
        longest = std::max(longest, games); ++won;
        CHECK(games >= needed && r.pc[0].V().setup.series == (std::array<uint8_t, 2>{}));      // the next one is a new match
        CHECK(r.ToGame()); CHECK(r.pc[1].V().series == (std::array<int, 2>{})); CHECK(r.ToEnd()); r.Run(700);
        if (r.pc[0].V().winner < 0) continue;
        Setup x = r.pc[0].V().setup; CHECK(x.series[0] + x.series[1] == 1);
        x.level.level = 4; r.pc[0].m->Choose(x); r.Run(500); CHECK(r.pc[1].V().setup.series == x.series);       // another level is the same match
        x.rules[Balls] = 5; r.pc[0].m->Choose(x); r.Run(500); CHECK(r.pc[1].V().setup.series == (std::array<uint8_t, 2>{}));
    }
    std::printf("  %d matches, the longest of %d games, %d ties\n", won, longest, ties);
    { // whoever leaves loses that game of the match
        Rig r; Setup s; s.rules = With({{BestOf, 3}}); r.pc[0].m->Choose(s); r.Run(200); CHECK(r.ToGame()); r.Run(500);
        r.pc[1].game.level = false; r.pc[1].m->Aborted(); r.Run(8000);
        for (Pc& p : r.pc) CHECK(p.V().winner == 0 && p.V().series[0] == 1 && p.V().toWin == 2 && p.V().setup.series[0] == 1);
    }
    { // random levels: another one for each game, the same on both sides
        Rig r; Setup s; s.level.stage = 3; s.level.level = 2; s.inOrder = true; s.rules = With({{RandomLevel, 1}, {Balls, 3}}); r.pc[0].m->Choose(s); r.Run(200);
        int last = -1, seen = 0; bool was[kStages * kStageLevels] = {};
        for (int g = 0; g < 60; ++g) {
            CHECK(r.ToGame());
            const LevelRef &a = r.pc[0].game.setup.level, &b = r.pc[1].game.setup.level;
            const int now = a.stage * kStageLevels + a.level;
            CHECK(a.stage == b.stage && a.level == b.level && now != last && now >= 0 && now < kStages * kStageLevels);
            seen += !was[now]; was[now] = true; last = now;
            CHECK(r.ToEnd()); r.Run(500);
        }
        CHECK(seen > 25);
    }
}

static void TestTimeLimit() {
    for (int seconds : {15, 30, 60}) for (int k = 0; k < 3; ++k) {
        Rig r; r.delay = k == 1 ? 300 : 20; for (Pc& p : r.pc) p.plays = false;
        Setup s; s.first = uint8_t(k == 2); s.rules = With({{Seconds, seconds}}); r.pc[0].m->Choose(s); r.Run(700);
        Pc &a = r.pc[k == 2 ? 1 : 0], &b = r.pc[k == 2 ? 0 : 1];
        a.game.refusals = k;                                // Peggle would not shoot at once
        CHECK(r.ToGame()); r.Run(700);
        CHECK(a.V().timeLeft > seconds * 1000 - 1500 && a.V().timeLeft <= seconds * 1000 && std::abs(b.V().timeLeft - a.V().timeLeft) < 1000);
        r.Run(uint32_t(seconds) * 1000 - 2000); CHECK(a.game.timeUps == 0 && a.V().timeLeft > 0 && a.V().timeLeft < 2000 && b.V().timeLeft < 2700);
        CHECK(r.Until([&] { return a.V().shooting; }, uint32_t(2000 + 600 * k)));
        CHECK(a.game.timeUps == 1 + k && a.V().timeLeft == -1);
        CHECK(r.Until([&] { return b.game.fires == 1; }, 700)); CHECK(b.game.timeUps == 0 && b.V().timeLeft == -1);
        if (k) continue;
        for (int turn = 0; turn < 3; ++turn) CHECK(r.Until([&, t = a.V().turn] { return a.V().turn > t; }, 100000));    // and so on, for both
        CHECK(r.Until([&] { return r.Both(DPhase::Over); }, 2000000)); r.Run(500); CHECK(SameView(a.V(), b.V()) && a.V().timeLeft == -1 && b.V().timeLeft == -1);
        CHECK(a.game.timeUps == b.game.fires && b.game.timeUps == a.game.fires && a.game.timeUps > 1 && b.game.timeUps > 1);    // each shot was the clock's
        std::printf("  %d seconds: %d and %d shots by the clock\n", seconds, a.game.timeUps, b.game.timeUps);
    }
    { // no limit: no countdown, however long it takes
        Rig r; for (Pc& p : r.pc) p.plays = false; CHECK(r.ToGame());
        for (int i = 0; i < 20000; ++i) { r.Step(); if (r.pc[0].V().timeLeft != -1 || r.pc[0].game.timeUps) { CHECK(!"no limit was set"); break; } }
    }
    { // the clock waits while the player can't shoot yet, and a PC that stood still loses no turn at once
        Rig r; for (Pc& p : r.pc) p.plays = false; Setup s; s.rules = With({{Seconds, 15}}); r.pc[0].m->Choose(s); r.Run(200); CHECK(r.ToGame()); r.Run(300);
        const int left = r.pc[0].V().timeLeft; CHECK(left > 14000);
        r.pc[0].m->Update(r.now += 60000); CHECK(r.pc[0].game.timeUps == 0 && r.pc[0].V().timeLeft > left - 2000);
    }
}

// Whole games with random delays, boards that drift apart, slow boards and random players.
static void TestGames() {
    int again = 0, longest = 0;
    int games = 0, repairs = 0, ties = 0, twice = 0, inputs = 0;
    for (int n = 0; n < 150; ++n) {
        g_bucket = n % 5 == 0 ? 1 : 6;      // or: whoever hits something goes on until the last orange peg
        Rig r; r.delay = Below(400);
        const bool exact = n % 3 == 0;
        for (Pc& p : r.pc) { p.game.drift = n % 3 == 1; p.game.diverge = n % 3 == 2; p.game.openTicks = int(1 + Below(600)); }
        Setup s; s.level.stage = 10; s.level.level = 3; s.inOrder = n % 2 != 0; s.first = uint8_t(Below(2));
        r.pc[0].m->Choose(s); r.Run(1000);
        int lastShooter = -1; uint32_t lastTurn = 0; int row = 0;
        for (int g = 0; g < 3; ++g) {
            CHECK(r.ToGame());
            CHECK(r.pc[0].V().shooter == s.first && r.pc[0].V().setup.level.level == (s.inOrder ? (g == 0 ? 3 : g == 1 ? 4 : 0) : 3) &&
                  r.pc[0].V().setup.level.stage == (s.inOrder && g == 2 ? 0 : 10));
            CHECK(r.Until([&] {
                const View& v = r.pc[0].V();
                if (IsPlaying(v.phase) && v.turn != lastTurn) {
                    CHECK(!v.again || (v.turn == lastTurn + 1 && v.shooter == lastShooter));
                    twice += v.turn == lastTurn + 1 && v.shooter == lastShooter;
                    row = v.again ? row + 1 : 0; again += v.again; longest = std::max(longest, row);
                    lastTurn = v.turn; lastShooter = v.shooter;
                }
                const View& w = r.pc[1].V();
                if (IsPlaying(v.phase) && IsPlaying(w.phase) && v.turn == w.turn) CHECK(v.again == w.again && v.shooter == w.shooter);
                return r.Both(DPhase::Over);
            }, 400000));
            r.Run(1000); ++games;
            const View &a = r.pc[0].V(), &b = r.pc[1].V();
            CHECK(SameView(a, b) && a.repairs + b.repairs <= int(a.turn) && a.turn == b.turn);
            CHECK(r.pc[0].game.trace.size() == a.turn && r.pc[0].game.trace == r.pc[1].game.trace);   // the same shots from the same boards
            if (exact) CHECK(a.repairs == 0 && b.repairs == 0);
            CHECK(a.setup.id == b.setup.id && !a.slow && !b.slow);
            repairs += a.repairs + b.repairs; ties += a.winner < 0;
        }
        const auto w = r.pc[0].V().wins; CHECK(w[0] + w[1] <= 3);
        CHECK(r.pc[0].game.leaves == 0 && r.pc[1].game.leaves == 0);
        inputs += r.Count(0, Kind::Input) + r.Count(1, Kind::Input);
        if (g_bucket != 1) for (Pc& p : r.pc) CHECK(p.game.aims > 0);     // else one player may never have a turn
    }
    g_bucket = 6;
    CHECK(repairs > 0 && twice > 0 && inputs > 0 && again > 100 && longest >= 8);
    std::printf("  %d second goes by the bucket, at most %d in a row\n", again, longest);
    std::printf("  %d games, %d repairs, %d ties, %d turns kept by the same player, %d inputs\n", games, repairs, ties, twice, inputs);
}

static void TestTurns() {
    { // aim: about 20 a second, the last one always arrives, and never before the board is ready
        Rig r; for (Pc& p : r.pc) p.plays = false; CHECK(r.ToGame()); r.Run(200);
        Pc& me = r.pc[0]; const int before = r.Count(0, Kind::Aim);
        for (int i = 1; i <= 100; ++i) { me.m->Aimed(float(i)); r.Step(); }
        const int n = r.Count(0, Kind::Aim) - before; CHECK(n >= 18 && n <= 21);
        r.Run(200); Packet last;
        for (const Message& m : me.sent) if (m.type == MsgType::Duel && m.data[0] == uint8_t(Kind::Aim)) last = Open(m);
        CHECK(last.aim.angle == 100 && last.aim.turn == 1);
        const int still = r.Count(0, Kind::Aim); for (int i = 0; i < 100; ++i) { me.m->Aimed(100); r.Step(); } CHECK(r.Count(0, Kind::Aim) == still);
        me.m->Aimed(std::numeric_limits<float>::quiet_NaN()); r.pc[1].m->Aimed(5); r.Run(100);
        CHECK(r.Count(0, Kind::Aim) == still && r.Count(1, Kind::Aim) == 0);

        // The watcher's board is not ready when the shot comes. Ticks go out about 10 a second.
        r.pc[1].game.busy = 100; me.game.Click(0.5f); CHECK(me.m->TakeMessages().size() == 1);  // at once
    }
    { // a shot waits for the watcher's board, then runs no further than the shooter is known to be
        Rig r; for (Pc& p : r.pc) p.plays = false; CHECK(r.ToGame()); r.Run(200);
        Fake &a = r.pc[0].game, &b = r.pc[1].game;
        b.busy = 30; a.Click(0.5f); a.length = b.length = 1000; r.Run(200); CHECK(b.fires == 0);
        for (int i = 0; i < 60; ++i) { r.pc[0].m->Ticked(a.ticks); r.Step(); b.length = 1000; }
        CHECK(b.fires == 1 && b.ball && b.ticks > 0 && b.ticks + 4 <= a.ticks && r.pc[1].V().shooting && r.pc[1].V().phase == DPhase::TheirTurn);
        const uint32_t at = b.limit; r.Run(500); CHECK(b.ticks == at);      // no news: it waits there
        const int ticks = r.Count(0, Kind::Tick); CHECK(ticks >= 5 && ticks <= 7);
    }
    { // forged, late and repeated messages at every moment of a turn
        Rig r; CHECK(r.ToGame()); int tried = 0;
        for (int step = 0; step < 6000 && r.Both(DPhase::Over) == false; ++step) {
            r.Step();
            if (step % 7) continue;
            for (int i = 0; i < 2; ++i) {
                if (!IsPlaying(r.pc[i].V().phase)) continue;
                const View v = r.pc[i].V(); const bool locked = r.pc[i].game.locked; const int fires = r.pc[i].game.fires;
                State s; s.bytes.assign(sizeof(Board) + 1, 0); s.hash = 1;
                for (uint32_t turn : {0u, v.turn - 1, v.turn, v.turn + 1, 0xFFFFFFFFu}) {
                    const bool mine = v.shooter == i;
                    if (turn == v.turn && !mine) continue;          // that would be theirs to say
                    Packet p = Pk(Kind::Shot); p.shot.turn = turn; p.shot.before = s; r.Give(i, p);
                    p = Pk(Kind::Result); p.result.turn = turn; p.result.over = true; p.result.after = s; r.Give(i, p);
                    p = Pk(Kind::Input); p.input.turn = turn; r.Give(i, p);
                    p = Pk(Kind::Tick); p.turn = turn; p.tick = 5000; r.Give(i, p);
                    p = Pk(Kind::Aim); p.aim.turn = turn; r.Give(i, p);
                    if (turn != v.turn) { p = Pk(Kind::Done); p.turn = turn; r.Give(i, p); }
                }
                for (Kind k : {Kind::Leave, Kind::LoadFailed, Kind::Agree, Kind::Loaded}) { Packet p = Pk(k); p.id = v.setup.id - 1; r.Give(i, p); }
                Packet p = Pk(Kind::Loaded); p.id = v.setup.id; p.state = s; r.Give(i, p);
                p = Pk(Kind::Start); p.setup = v.setup; r.Give(i, p); ++p.setup.id; r.Give(i, p);
                const View& w = r.pc[i].V();
                CHECK(w.phase == v.phase && w.turn == v.turn && w.score[0].points == v.score[0].points && w.shooting == v.shooting);
                CHECK(r.pc[i].game.locked == locked && r.pc[i].game.fires == fires);
                ++tried;
            }
        }
        CHECK(tried > 100); CHECK(r.ToEnd()); r.Run(500); CHECK(SameView(r.pc[0].V(), r.pc[1].V()));
        CHECK(r.pc[0].V().repairs == 0 && r.pc[1].V().repairs == 0 && r.pc[0].game.trace == r.pc[1].game.trace);
    }
    for (int n = 0; n < 60; ++n) { // everything real arrives twice, or once more later
        Rig r; std::vector<Message> old[2];
        r.tap = [&](int from, Message& m) {
            if (m.type != MsgType::Duel || m.data[0] == uint8_t(Kind::Character)) return;
            if (m.data[0] == uint8_t(Kind::Start)) old[0].clear(), old[1].clear();    // turns count from 1 again
            old[from].push_back(m);
            Pc& to = r.pc[1 - from];
            to.in.emplace_back(r.now + r.delay, m);
            for (int k = 0; k < 3; ++k) to.in.emplace_back(r.now + r.delay, old[from][Below(uint32_t(old[from].size()))]);
        };
        for (int g = 0; g < 2; ++g) { CHECK(r.ToGame()); CHECK(r.ToEnd()); r.Run(500); }
        CHECK(SameView(r.pc[0].V(), r.pc[1].V()) && r.pc[0].game.trace == r.pc[1].game.trace && r.pc[0].V().repairs + r.pc[1].V().repairs == 0);
        CHECK(r.pc[0].game.starts == 2 && r.pc[1].game.starts == 2);
    }
    for (int k = 0; k < 2; ++k) { // another go after the end, or for the other player
        Rig r; for (Pc& p : r.pc) p.plays = false; CHECK(r.ToGame()); r.Run(200);
        r.pc[0].game.Click(1); r.Run(100);
        Packet p = Pk(Kind::Result); p.result.turn = 1; p.result.again = true; p.result.over = k == 0; p.result.next = uint8_t(k); r.Give(1, p);
        CHECK(r.pc[1].V().phase == DPhase::Ended && r.pc[1].V().end == DEnd::Refused);
    }
    { // a result that can't be: the winner does not have the higher score
        Rig r; for (Pc& p : r.pc) p.plays = false; CHECK(r.ToGame()); r.Run(200);
        r.pc[0].game.Click(1); r.Run(100);
        Packet p = Pk(Kind::Result); p.result.turn = 1; p.result.over = true; p.result.winner = 0; r.Give(1, p);
        CHECK(r.pc[1].V().phase == DPhase::Ended && r.pc[1].V().end == DEnd::Refused && r.pc[1].V().wins[0] == 0);
    }
}

static void TestFailures() {
    for (int k = 0; k < 6; ++k) { // a level that does not open, on either side: both are back in the lobby, and can go on
        Rig r; Fake& g = r.pc[k % 2].game;
        if (k < 2) g.startFails = true; else if (k < 4) g.openFails = true; else g.never = true;
        r.AgreeBoth(); r.Run(k < 4 ? 1000 : 62000);
        CHECK(r.Both(DPhase::Lobby) && r.pc[0].V().setup.id == r.pc[1].V().setup.id && !r.pc[0].V().iAgreed && !r.pc[1].V().iAgreed);
        for (Pc& p : r.pc) CHECK(!p.game.level && !p.game.locked && p.V().wins[0] + p.V().wins[1] == 0);
        g.startFails = g.openFails = g.never = false; CHECK(r.ToGame() && r.ToEnd());
    }
    { // the joiner can't load the host's board
        Rig r; r.pc[1].game.loadFails = true; r.AgreeBoth(); r.Run(1000); CHECK(r.Both(DPhase::Lobby) && r.pc[1].game.leaves == 1);
        r.pc[1].game.loadFails = false; CHECK(r.ToGame());
    }
    { // or later the board after a shot: both stop, and nobody wins
        Rig r; r.pc[1].plays = false; CHECK(r.ToGame()); r.pc[1].game.loadFails = true;
        CHECK(r.Until([&] { return r.Both(DPhase::Ended); }, 20000));
        for (Pc& p : r.pc) CHECK(p.V().end == DEnd::OutOfStep && p.V().wins[0] + p.V().wins[1] == 0 && !p.game.level && !p.game.locked && !p.V().endText.empty());
        CHECK(r.pc[1].game.fires == 0);
    }
    // One side, or both, never hears from the other again, or a game gets stuck, at any moment.
    int ended = 0; uint32_t longest = 0;
    for (int n = 0; n < 240; ++n) {
        Rig r; r.delay = Below(200); r.AgreeBoth(); r.Run(Below(n % 2 ? 1500 : 30000));
        const int k = n % 6; Pc &p = r.pc[n / 6 % 2], &o = r.pc[1 - n / 6 % 2];
        if (Done(p.V().phase) || Done(o.V().phase)) continue;
        p.slowSeen = o.slowSeen = false;
        if (k == 0) p.cut = o.cut = true; else if (k == 1) p.cut = true; else if (k == 2) p.game.stuck = true;
        else if (k == 3) p.game.never = true; else if (k == 4) p.plays = false; else p.game.level = false;
        const uint32_t from = r.now;
        const auto over = [&] { return (Done(p.V().phase) || p.V().phase == DPhase::Lobby) && (Done(o.V().phase) || o.V().phase == DPhase::Lobby); };
        CHECK(r.Until(over, 1000000)); longest = std::max(longest, r.now - from); ++ended;
        for (Pc* x : {&p, &o}) if (x->V().phase == DPhase::Ended) CHECK(p.slowSeen || o.slowSeen);
        for (Pc* x : {&p, &o}) if (x->V().phase == DPhase::Ended) CHECK(!x->game.locked && x->V().end != DEnd::None && !x->V().slow);
    }
    std::printf("  %d broken games ended, the longest after %u s\n", ended, longest / 1000);
    { // a long shot with Fever shows slow, but goes on
        Rig r; for (Pc& p : r.pc) p.plays = false; CHECK(r.ToGame()); r.Run(200);
        r.pc[0].game.Click(1); r.pc[0].game.length = 10000; bool slow = false, ends = false;
        for (int i = 0; i < 12000; ++i) { r.pc[0].m->Ticked(r.pc[0].game.ticks); r.Step(); slow |= r.pc[1].V().slow; ends |= r.pc[1].V().end != DEnd::None; if (i == 7000) CHECK(!slow); }
        CHECK(slow && !ends && r.pc[1].V().turn == 2 && !r.pc[1].V().slow);
    }
    { // our own PC stood still for minutes: no reason to end anything
        Rig r; for (Pc& p : r.pc) p.plays = false; CHECK(r.ToGame()); r.pc[0].game.Click(1); r.Run(100);
        r.pc[1].m->Update(r.now += 500000); r.pc[1].m->Update(r.now += 500000); CHECK(r.pc[1].V().phase == DPhase::TheirTurn && !r.pc[1].V().slow);
    }
}

static void TestLeaving() {
    int wins = 0, ties = 0, kept = 0, cancelled = 0;
    for (int n = 0; n < 900; ++n) {
        Rig r; r.delay = Below(300); for (Pc& p : r.pc) { p.game.drift = n % 2 != 0; p.game.openTicks = int(1 + Below(50)); }
        r.AgreeBoth(); r.Run(Below(n % 3 ? 90000 : 1500));
        r.Until([&] { return !r.Both(DPhase::Lobby); }, 1000);
        const int how = n % 5, side = int(Below(2)); Pc &a = r.pc[side], &b = r.pc[1 - side];
        const DPhase was[2] = {a.V().phase, b.V().phase}; const auto aBefore = a.V().wins;
        if (how == 0) a.m->Aborted();
        if (how == 1) { a.m->Aborted(); b.m->Aborted(); }
        if (how == 2) a.m->Leave();
        if (how == 3) { a.m->Leave(); b.m->Leave(); }
        if (how == 4) { a.in.clear(); b.in.clear(); a.cut = b.cut = true; a.m->Disconnected(); b.m->Disconnected(); }
        r.Run(8000);
        if (how == 4) {
            for (int i = 0; i < 2; ++i) { const View& v = (i ? b : a).V(); CHECK(v.end == DEnd::Dropped && (v.phase == DPhase::Over || v.phase == DPhase::Ended)); }
            CHECK(a.V().phase != DPhase::Over || was[0] == DPhase::Over || a.V().wins != aBefore || a.V().winner < 0 || a.V().turn);
            continue;
        }
        if (how == 2) {
            CHECK(a.V().phase == DPhase::Offline && !a.game.level && !a.game.locked && b.V().end == DEnd::Left);
            if (IsPlaying(was[0]) && IsPlaying(was[1]) && b.V().winner == b.V().me) ++wins;
            if (IsPlaying(was[1])) CHECK(b.V().phase == DPhase::Over && b.V().wins[0] + b.V().wins[1] == (b.V().winner >= 0));
            continue;
        }
        if (how == 3) { CHECK(a.V().phase == DPhase::Offline && b.V().phase == DPhase::Offline); continue; }
        if (was[0] == DPhase::Lobby) { CHECK(IsPlaying(a.V().phase) || how == 1); continue; }    // nothing to leave yet
        // Still connected: both agree on what happened, and can play on.
        CHECK(a.V().end == DEnd::None && b.V().end == DEnd::None);
        CHECK(a.V().winner == b.V().winner && a.V().wins == b.V().wins && a.V().setup.id == b.V().setup.id);
        CHECK(a.V().phase == b.V().phase && (a.V().phase == DPhase::Over || a.V().phase == DPhase::Lobby));
        if (a.V().phase == DPhase::Lobby) ++cancelled;
        else if (was[0] == DPhase::Over || was[1] == DPhase::Over) ++kept;
        else if (a.V().winner < 0) ++ties;
        else { ++wins; if (how == 0 && IsPlaying(was[0]) && a.V().winner == a.V().me) ++kept; }
        CHECK(r.ToGame() && r.ToEnd()); r.Run(700); CHECK(a.V().wins == b.V().wins);
    }
    CHECK(wins > 100 && ties > 10 && kept > 5 && cancelled > 10);
    std::printf("  %d wins, %d both left, %d kept, %d cancelled\n", wins, ties, kept, cancelled);
    // The last shot goes differently on one PC: the shooter's score counts, and both boards show it.
    int spoiled[2] = {};
    for (int n = 0; n < 40; ++n) {
        Rig r; r.delay = Below(300); r.pc[n % 2].game.spoil = 500; CHECK(r.ToGame()); CHECK(r.ToEnd()); r.Run(3000);
        const View &a = r.pc[0].V(), &b = r.pc[1].V(); CHECK(SameView(a, b)); ++spoiled[a.shooter == n % 2];
        for (Pc& p : r.pc) {
            for (int i = 0; i < 2; ++i) CHECK(p.game.b.score[i].points == a.score[i].points && p.game.b.score[i].balls == a.score[i].balls);
            const int watcher = p.V().me != a.shooter;
            CHECK(p.game.shown == watcher && p.V().repairs == watcher);
        }
    }
    CHECK(spoiled[0] && spoiled[1]);
    for (bool said : {true, false}) { // a finished game stays as it ended
        Rig r; CHECK(r.ToGame() && r.ToEnd()); r.Run(500); const View before = r.pc[0].V();
        Message m; m.type = MsgType::Bye; if (said) r.pc[0].m->Receive(m); else r.pc[0].m->Disconnected();
        const View& v = r.pc[0].V();
        CHECK(v.phase == DPhase::Over && v.winner == before.winner && v.wins == before.wins && v.end == (said ? DEnd::Left : DEnd::Dropped));
        r.pc[0].m->Agree(); r.pc[0].m->TakeMessages(); CHECK(!v.iAgreed); r.pc[0].m->Aborted(); CHECK(v.wins == before.wins && !r.pc[0].game.locked);
        r.pc[0].m->Leave(); CHECK(v.phase == DPhase::Offline && r.pc[0].game.leaves == 0);  // they had left the level already
    }
    { // the final result is in, the watcher's copy still runs, and the link breaks
        Rig r; CHECK(r.ToGame()); for (Pc& p : r.pc) p.game.b.orange = 0;
        CHECK(r.Until([&] { return r.pc[0].V().phase == DPhase::Over || r.pc[1].V().phase == DPhase::Over; }, 60000));
        Pc& w = r.pc[r.pc[0].V().phase == DPhase::Over ? 1 : 0]; w.game.stuck = true; r.Run(60); CHECK(IsPlaying(w.V().phase));
        w.m->Disconnected(); CHECK(w.V().phase == DPhase::Over && w.V().end == DEnd::Dropped);
    }
}

// 8-ball pool: the match only knows who plays, who breaks and who has won.
static void TestPool() {
    int breaks[2] = {};
    const auto choose = [](Rig& r, bool pool) { Setup s = r.pc[0].V().setup; s.pool = pool; s.level.seed = Below(0x7FFFFFFF) + 1; r.pc[0].m->Choose(s); r.Run(700); for (Pc& p : r.pc) CHECK(p.V().setup.pool == pool); };
    for (int n = 0; n < 60; ++n) {
        Rig r; r.delay = Below(300);
        if (n % 2) { CHECK(r.ToGame() && r.ToEnd()); r.Run(700); for (Pc& p : r.pc) CHECK(p.game.level); }     // after a Duel, with its board still there
        const int starts[2] = {r.pc[0].game.starts, r.pc[1].game.starts}; const auto wins = r.pc[0].V().wins;
        choose(r, true); int first = -1; int won[2] = {wins[0], wins[1]};
        for (int game = 0; game < 3; ++game) {
            r.AgreeBoth(); r.Run(1500); CHECK(r.Both(DPhase::Pool)); const View &a = r.pc[0].V(), &b = r.pc[1].V();
            for (int i = 0; i < 2; ++i) CHECK(r.pc[i].game.starts == starts[i] && !r.pc[i].game.level && !r.pc[i].game.locked);
            CHECK(a.shooter == b.shooter && a.setup.id == b.setup.id && a.setup.level.seed == b.setup.level.seed && a.winner == -1);
            CHECK(first < 0 || a.shooter == 1 - first); first = a.shooter; breaks[first] += game == 0;
            const int winner = int(Below(2)), early = int(Below(2));
            r.pc[early].m->PoolWon(7, true); r.pc[early].m->PoolWon(-1, true); CHECK(r.pc[early].V().phase == DPhase::Pool);
            r.pc[early].m->PoolWon(winner, false); r.Run(500); CHECK(r.Both(DPhase::Pool));      // the balls still roll
            r.pc[early].m->PoolWon(winner, true); CHECK(r.pc[early].V().phase == DPhase::Over); r.Run(500); CHECK(r.pc[1 - early].V().phase == DPhase::Pool);
            r.pc[1 - early].m->PoolWon(winner, true); r.pc[1 - early].m->PoolWon(winner, true); ++won[winner];
            for (Pc& p : r.pc) CHECK(p.V().phase == DPhase::Over && p.V().winner == winner && p.V().wins[0] == won[0] && p.V().wins[1] == won[1]);
            r.Run(500); CHECK(r.Both(DPhase::Over));
        }
        choose(r, false); r.AgreeBoth(); CHECK(r.Until([&] { return IsPlaying(r.pc[0].V().phase) && IsPlaying(r.pc[1].V().phase); }, 5000)); CHECK(r.ToEnd());        // and a Duel again
    }
    CHECK(breaks[0] > 10 && breaks[1] > 10);
    for (int how = 0; how < 6; ++how) for (int side = 0; side < 2; ++side) {
        Rig r; r.Run(500); choose(r, true); r.AgreeBoth(); r.Run(1500); CHECK(r.Both(DPhase::Pool)); Pc &a = r.pc[side], &b = r.pc[1 - side];
        if (how == 0) { a.m->Leave(); r.Run(500); CHECK(a.V().phase == DPhase::Offline && b.V().phase == DPhase::Over && b.V().end == DEnd::Left && b.V().winner == 1 - side && b.V().wins[1 - side] == 1); }
        if (how == 1) { b.m->PoolWon(side, false); a.m->Leave(); r.Run(500); CHECK(b.V().phase == DPhase::Over && b.V().winner == side && b.V().wins[side] == 1); }     // he had won, and left while the balls rolled here
        if (how == 2) { a.m->Disconnected(); b.m->Disconnected(); for (Pc& p : r.pc) CHECK(p.V().phase == DPhase::Ended && p.V().end == DEnd::Dropped && p.V().wins[0] + p.V().wins[1] == 0); }
        if (how == 3) { a.m->PoolBroken(DEnd::Refused, "Test"); r.Run(500); CHECK(a.V().phase == DPhase::Ended && a.V().end == DEnd::Refused && a.V().endText == "Test" && b.V().phase != DPhase::Pool && b.V().end != DEnd::None); }
        if (how == 4) { a.m->PoolWon(side, false); a.m->Disconnected(); CHECK(a.V().phase == DPhase::Over && a.V().winner == side); }
        if (how == 5) for (int i = 0; i < 300; ++i) {          // a Duel's messages in the middle of it change nothing or end it, and never start a board
            Packet q = Samples()[Below(uint32_t(Samples().size()))]; q.id = q.setup.id = a.V().setup.id + Below(3) - 1; q.turn = q.shot.turn = q.result.turn = Below(3); r.Give(side, q); CHECK(!a.game.level); if (a.V().phase != DPhase::Pool) break;
        }
        for (Pc& p : r.pc) { if (p.game.locked || p.game.level) printf("  how %d side %d: phase %d end %d locked %d level %d\n", how, side, int(p.V().phase), int(p.V().end), p.game.locked, p.game.level); CHECK(!p.game.locked && !p.game.level); }
    }
    // The settings are Duel's. A game of pool counts for no match, draws no level, gives no head start and has no shot clock
    // of Duel's. They wait as they are, with the match, and the next Duel goes on with them.
    int kept = 0;
    for (int n = 0; n < 24; ++n) {
        Rig r; r.delay = Below(200); Setup s = r.pc[0].V().setup; s.level.stage = 3; s.level.level = 2; s.first = uint8_t(n / 2 % 2);
        s.rules = With({{BestOf, 5}, {Balls, 3}, {HeadStart, n % 3 ? 25000 : -25000}, {Seconds, 15}, {RandomLevel, n % 2}, {GoAgain, 0}});
        r.pc[0].m->Choose(s); r.Run(700);
        CHECK(r.ToGame() && r.ToEnd()); r.Run(700);
        const Setup duel = r.pc[0].V().setup;       // the next Duel as the host has it in mind: 1 to 0 in the match, or a tie
        CHECK(duel.rules == s.rules && duel.series[0] + duel.series[1] <= 1 && (duel.series[0] + duel.series[1] == 0) == (r.pc[0].V().winner < 0));
        kept += duel.series[0] + duel.series[1];
        const int ups[2] = {r.pc[0].game.timeUps, r.pc[1].game.timeUps}, starts[2] = {r.pc[0].game.starts, r.pc[1].game.starts};
        choose(r, true);
        const auto same = [&](const View& v, bool pool) {
            return v.setup.pool == pool && v.setup.rules == s.rules && v.setup.series == duel.series && v.setup.first == duel.first &&
                   v.setup.inOrder == duel.inOrder && v.setup.level.stage == duel.level.stage && v.setup.level.level == duel.level.level;
        };
        for (int game = 0; game < 3; ++game) {
            for (Pc& p : r.pc) CHECK(same(p.V(), true));
            r.AgreeBoth(); r.Run(1500); CHECK(r.Both(DPhase::Pool));
            r.Run(20000);                           // longer than Duel's 15 seconds: nobody is made to shoot
            CHECK(r.Both(DPhase::Pool));
            for (int i = 0; i < 2; ++i) {
                const View& v = r.pc[i].V();
                CHECK(same(v, true) && v.toWin == 1 && v.series == (std::array<int, 2>{}) && v.timeLeft == -1);
                CHECK(v.score[0].points == 0 && v.score[1].points == 0 && v.score[0].balls == 0 && v.score[1].balls == 0);
                CHECK(r.pc[i].game.timeUps == ups[i] && r.pc[i].game.starts == starts[i]);
            }
            const int winner = int(Below(2));
            for (Pc& p : r.pc) p.m->PoolWon(winner, true);
            r.Run(700);
            for (Pc& p : r.pc) CHECK(p.V().phase == DPhase::Over && p.V().winner == winner && same(p.V(), true) && p.V().toWin == 1 && p.V().series == (std::array<int, 2>{}));
        }
        choose(r, false);
        for (Pc& p : r.pc) CHECK(same(p.V(), false));
        CHECK(r.ToGame());
        for (Pc& p : r.pc) {
            const View& v = p.V();
            CHECK(v.toWin == 3 && v.series[0] == duel.series[0] && v.series[1] == duel.series[1] && p.game.setup.rules == s.rules && p.game.setup.first == duel.first);
            CHECK(v.setup.series == duel.series && (n % 2 || (v.setup.level.stage == duel.level.stage && v.setup.level.level == duel.level.level)));
        }
        CHECK(r.ToEnd()); r.Run(700);
        const View& a = r.pc[0].V(); CHECK(SameView(a, r.pc[1].V()));
        CHECK(a.series[0] + a.series[1] == duel.series[0] + duel.series[1] + (a.winner >= 0) && a.setup.first == (a.setup.pool ? duel.first : 1 - duel.first));
    }
    CHECK(kept > 12);
}

// Random but well-formed messages from a hostile peer.
static void TestHostile() {
    const auto all = Samples();
    int over = 0;
    for (int n = 0; n < 400; ++n) {
        Rig r; if (n % 4) r.AgreeBoth(); r.Run(Below(3000));
        Pc& p = r.pc[n % 2]; p.game.limit = 0; p.game.never = false;
        for (int i = 0; i < 400; ++i) {
            const View v = p.V();
            Packet q = all[Below(uint32_t(all.size()))];
            const uint32_t turn = v.turn + Below(3) - 1;
            q.id = q.setup.id = v.setup.id + Below(4) - 1; q.turn = q.aim.turn = q.shot.turn = q.input.turn = q.result.turn = turn;
            q.tick = Below(1000); q.input.tick = 100000 + Below(1000);
            if (Below(2)) q.setup.level = v.setup.level, q.setup.character = v.setup.character, q.setup.first = v.setup.first, q.setup.inOrder = v.setup.inOrder, q.setup.rules = v.setup.rules, q.setup.series = v.setup.series;
            State& s = q.kind == Kind::Shot ? q.shot.before : q.kind == Kind::Loaded ? q.state : q.result.after;
            if (Below(2)) { Board b; b.score[0].balls = b.score[1].balls = 3; s.bytes.assign(sizeof b + 1, 0); std::memcpy(s.bytes.data(), &b, sizeof b); }
            r.Give(n % 2, q);
            const View& w = p.V();
            // Our own turn ends by our shot only, and their word never unlocks our input or counts a shot of ours.
            if (v.phase == DPhase::MyTurn && !Done(w.phase) && w.phase != DPhase::Lobby) CHECK(w.phase == DPhase::MyTurn && w.turn == v.turn);
            if (v.phase == DPhase::TheirTurn && w.phase == DPhase::MyTurn) CHECK(p.game.locked);
            CHECK(w.wins[0] + w.wins[1] <= p.game.starts && w.shooter >= 0 && w.shooter < 2);
            if (Below(3) == 0) { p.game.Step(); p.m->Update(r.now += 10); }
        }
        over += Done(p.V().phase);
    }
    CHECK(over > 0);
}

static double Ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

#ifndef PVP_MATCH_OFFLINE
// ---------------------------------------------------------------- the real connection
static uint16_t FreePort() {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int n = sizeof a;
    bind(s, reinterpret_cast<sockaddr*>(&a), n); getsockname(s, reinterpret_cast<sockaddr*>(&a), &n);
    closesocket(s);
    return ntohs(a.sin_port);
}
static SOCKET Socket29(uint16_t port, bool listen_) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    int size = 16 * 1024; setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&size), sizeof size);
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (listen_) { bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a); listen(s, 1); }
    else for (int i = 0; i < 20 && connect(s, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    return s;
}
// Carries bytes one way, at most `rate` a second.
static void Carry(SOCKET from, SOCKET to, int rate) {
    char buf[4096]; double due = Ms();
    for (;;) {
        const int n = recv(from, buf, rate ? 1024 : int(sizeof buf), 0);
        if (n <= 0 || send(to, buf, n, 0) != n) break;
        if (rate) { due = std::max(due, Ms() - 20) + n * 1000.0 / rate; while (Ms() < due) std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
    }
    shutdown(to, SD_SEND);
}

static void TestNet() {
    for (int rate : {0, 100 * 1024}) {                      // as fast as it goes, and about 0.8 Mbit/s up
        const uint16_t port = FreePort(), doorPort = FreePort();
        auto host = CreateNetForTest(200, 1500, 3000), join = CreateNetForTest(200, 1500, 3000);
        host->Host(port);
        SOCKET door = Socket29(doorPort, true), in = INVALID_SOCKET, out = INVALID_SOCKET;
        std::thread up, down;
        std::thread relay([&] { in = accept(door, nullptr, nullptr); out = Socket29(port, false);
                                up = std::thread(Carry, in, out, rate); down = std::thread(Carry, out, in, 0); });
        join->Join("127.0.0.1", doorPort); relay.join();
        const double giveUp = Ms() + 5000;
        while ((host->State() != NetState::Connected || join->State() != NetState::Connected) && Ms() < giveUp) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        CHECK(host->State() == NetState::Connected && join->State() == NetState::Connected);

        Packet big = Pk(Kind::Result); big.result.after.bytes.assign(kMaxState, 7);
        Packet small = Pk(Kind::Done);
        const double start = Ms();
        join->Send(Wrap(big)); join->Send(Wrap(small));     // the slow way
        double bigAt = 0, smallAt = 0, worst = 0, sent = 0; int got = 0, asked = 0; bool waiting = false;
        while (Ms() < start + 8000 && !(smallAt && got >= 5)) {
            if (!waiting && Ms() - sent > 50) { small.turn = uint32_t(++asked); host->Send(Wrap(small)); sent = Ms(); waiting = true; }  // the other way meanwhile
            Message m;
            while (host->Poll(m)) { const Packet p = Open(m); if (p.kind == Kind::Result) { bigAt = Ms(); CHECK(p.result.after.bytes == big.result.after.bytes); } else smallAt = Ms(); }
            while (join->Poll(m)) { ++got; worst = std::max(worst, Ms() - sent); waiting = false; }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(bigAt && smallAt >= bigAt && got >= 5 && host->State() == NetState::Connected && join->State() == NetState::Connected);
        CHECK(worst < 250);
        std::printf("  a 256 KB board %s: %.0f ms, the next message %.0f ms later, the other direction at most %.0f ms\n",
                    rate ? "at 100 KB/s" : "at full speed", bigAt - start, smallAt - bigAt, worst);
        host->Close(); join->Close();
        up.join(); down.join();
        for (SOCKET s : {door, in, out}) closesocket(s);
    }
}
#endif

int main() {
#ifndef PVP_MATCH_OFFLINE
    WSADATA d;
    if (WSAStartup(MAKEWORD(2, 2), &d) != 0) return 2;
#endif
    const struct { const char* name; void (*run)(); } tests[] = {
        {"packets", TestWire}, {"frames", TestFrames}, {"lobby", TestLobby}, {"settings", TestRules}, {"Chaos Mode", TestChaos}, {"a time limit", TestTimeLimit}, {"whole games", TestGames}, {"turns", TestTurns},
        {"failures and time limits", TestFailures}, {"leaving", TestLeaving}, {"8-ball pool", TestPool}, {"hostile peer", TestHostile},
#ifndef PVP_MATCH_OFFLINE
        {"connection", TestNet},
#endif
    };
    for (const auto& t : tests) {
        const int before = g_failed; const double start = Ms();
        std::printf("%s\n", t.name);
        t.run();
        std::printf("  %s (%.0f ms)\n", g_failed == before ? "ok" : "FAILED", Ms() - start);
        std::fflush(stdout);
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
#ifndef PVP_MATCH_OFFLINE
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    WSACleanup();
#endif
    return g_failed ? 1 : 0;
}
