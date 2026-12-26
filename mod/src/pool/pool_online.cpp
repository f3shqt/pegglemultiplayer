// 8-ball pool between two PCs, see pool_online.h.
#include "pool_online.h"
#include <algorithm>
namespace pool {
namespace {
constexpr uint32_t kPoseEvery = 40, kTuningEvery = 100; // ms: what moves is sent at most so often
constexpr uint32_t kMostStep = 1000;                    // ms: a longer pause of the picture goes on where it was
constexpr uint32_t kStuck = 180000;                     // ms without word that my shot has been seen
constexpr int kMostClock = 3600;                        // seconds
constexpr size_t kMostTunings = 100000;                 // almost three hours of moving the sliders without a stop

// Every message: kind, game (4 bytes), number of the shot or of the tuning (4), and then
enum Kind : uint8_t {
    kPose = 1,      // what I am doing: flags, cue ball, direction, pull
    kTuning,        // host: from now on, with the seconds for a shot
    kShot,          // the stroke, its tuning with its number, the table before and after
    kSeen,          // your shot has ended here, with this fingerprint
    kTime           // my time is over: this was my turn, and the fingerprint of the table now
};

struct Writer {
    Bytes b;
    void Put(u64 v, int bytes) { for (int k = 0; k < bytes; ++k) b.push_back(uint8_t(v >> (8 * k))); }
    void U8(int v) { Put(u64(v), 1); }
    void U32(uint32_t v) { Put(v, 4); }
    void I32(i32 v) { Put(uint32_t(v), 4); }
    void Of(const Vec& v) { I32(v.x); I32(v.y); }
    void Of(const Tuning& t) { I32(t.rollPerMille); I32(t.powerPerMille); I32(t.pocketPerMille); }
    void Of(const Position& p) {
        uint32_t in = 0; for (int i = 0; i < kBalls; ++i) in |= uint32_t(p.balls.b[i].in ? 1 : 0) << i;
        Put(in, 2); for (const Ball& b1 : p.balls.b) if (b1.in) Of(b1.at);
        const pool::Game& g = p.game;
        U8(g.turn); U8(g.color[0]); U8(g.color[1]); U8(g.breaking); U8(g.inHand); U8(g.over); U8(g.winner + 1); U8(int(g.foul));
    }
};
struct Reader {                                         // never reads past the end; ok says whether all of it made sense
    const uint8_t* p; size_t left; bool ok = true;
    u64 Get(int bytes) {
        if (left < size_t(bytes)) { ok = false; left = 0; return 0; }
        u64 v = 0; for (int k = 0; k < bytes; ++k) v |= u64(p[k]) << (8 * k);
        p += bytes; left -= size_t(bytes); return v;
    }
    int U8(int most) { const int v = int(Get(1)); if (v > most) { ok = false; return 0; } return v; }
    uint32_t U32() { return uint32_t(Get(4)); }
    i32 I32() { return i32(U32()); }
    Vec V() { const i32 x = I32(), y = I32(); return {x, y}; }
    Tuning T() { Tuning t; t.rollPerMille = I32(); t.powerPerMille = I32(); t.pocketPerMille = I32(); ok = ok && InLimits(t); return t; }
    Position P() {
        Position r; const uint32_t in = uint32_t(Get(2));
        for (int i = 0; i < kBalls; ++i) { r.balls.b[i].in = in >> i & 1; if (r.balls.b[i].in) r.balls.b[i].at = V(); }
        pool::Game& g = r.game;
        g.turn = U8(1); g.color[0] = U8(2); g.color[1] = U8(2); g.breaking = U8(1) != 0; g.inHand = U8(1) != 0; g.over = U8(1) != 0;
        g.winner = U8(2) - 1; g.foul = Foul(U8(kLastFoul));
        return r;
    }
};
bool Same(const Position& a, const Position& b) { return HashOf(a) == HashOf(b); }
bool Same(const Pose& a, const Pose& b) {
    return a.placing == b.placing && a.pulling == b.pulling && a.cue.x == b.cue.x && a.cue.y == b.cue.y && a.dx == b.dx && a.dy == b.dy && a.pull == b.pull;
}
// Could a shot lead from one to the other? No potted ball comes back but the cue ball and the eight, and colors stay.
bool Follows(const Position& before, const Position& after) {
    for (int i = 1; i < kBalls; ++i) if (i != 8 && after.balls.b[i].in && !before.balls.b[i].in) return false;
    return !before.game.color[0] || before.game.color[0] == after.game.color[0];
}
} // namespace

Session::Session(uint32_t game, uint32_t seed, int me, int whoBreaks, const Tuning& tuning)
    : m_table(CreateTable()), m_game(game), m_seed(seed), m_me(me == 1), m_tunings{Tuning()} {
    if (m_me == 0) m_table->SetTuning(tuning);
    m_table->New(seed, whoBreaks);
    if (m_me == 0) SendTuning();
    Follow();
}

bool Session::Mine() const {
    const View& v = m_table->Now();
    return m_trouble == Trouble::None && m_seen && (v.phase == Phase::Aiming || v.phase == Phase::Placing) && v.game.turn == m_me;
}
bool Session::Waiting() const {
    const View& v = m_table->Now();
    return !m_seen && v.phase != Phase::Rolling && v.phase != Phase::Over;
}
int Session::Winner() const { return m_shots && m_table->After().game.over ? m_table->After().game.winner : -1; }
bool Session::Over() const { return m_table->Now().phase == Phase::Over; }
std::vector<Bytes> Session::TakeOutgoing() { std::vector<Bytes> o; o.swap(m_out); return o; }
std::vector<Record> Session::TakeRecords() { std::vector<Record> r; r.swap(m_records); return r; }

void Session::Follow() { m_table->Watch(!Mine()); }

void Session::SetTuning(const Tuning& t) { if (m_me == 0 && m_trouble == Trouble::None) m_table->SetTuning(t); }

void Session::SetClock(double seconds, bool) {
    if (m_me != 0 || m_trouble != Trouble::None) return;
    m_clock = seconds >= 1 ? int(std::min(seconds, double(kMostClock))) : 0; m_table->SetClock(m_clock, false);
}

void Session::SendTuning() {
    const Tuning t = m_table->GetTuning();
    if ((m_tunings.back() == t && m_clock == m_sentClock) || m_tunings.size() >= kMostTunings) return;
    Writer w; w.U8(kTuning); w.U32(m_game); w.U32(uint32_t(m_tunings.size())); w.Of(t); w.Put(u64(m_clock), 2);
    m_tunings.push_back(t); m_sentClock = m_clock; m_out.push_back(w.b); m_sinceTuning = 0;
}

void Session::SendPose() {
    const Pose p = m_table->Posing();
    if (m_sentPose && Same(p, m_shown)) return;
    Writer w; w.U8(kPose); w.U32(m_game); w.U32(m_shots + 1); w.U8((p.placing ? 1 : 0) + (p.pulling ? 2 : 0)); w.Of(p.cue); w.I32(p.dx); w.I32(p.dy); w.Put(u64(p.pull), 2);
    m_out.push_back(w.b); m_shown = p; m_sentPose = true; m_sincePose = 0;
}

void Session::Note(const Stroke* s, const Position& before, bool otherBefore, bool otherAfter) {
    Record r; r.game = m_game; r.seed = m_seed; r.number = m_shots; r.shooter = m_shooter; r.me = m_me; r.timeUp = !s; if (s) r.stroke = *s;
    r.before = before; r.after = m_table->After(); r.ticks = m_table->Ticks(); r.otherBefore = otherBefore; r.otherAfter = otherAfter;
    m_records.push_back(r);
}

void Session::MouseUp(double x, double y) {
    m_table->MouseUp(x, y);
    Stroke s;
    if (m_table->TakeStroke(s)) SendShot(s);
}

void Session::SendShot(const Stroke& s) {
    if (m_me == 0) SendTuning();
    ++m_shots; m_shooter = m_me; m_seen = false; m_told = true; m_quiet = 0; m_sentPose = false;
    Writer w; w.U8(kShot); w.U32(m_game); w.U32(m_shots); w.U8(s.placed); w.Of(s.placed ? s.place : Vec{}); w.Of(s.v); w.Of(s.tuning);
    w.U32(m_me ? m_tuning : uint32_t(m_tunings.size()) - 1); w.Of(m_table->Before()); w.Of(m_table->After());
    m_out.push_back(w.b); Note(&s, m_table->Before(), false, false); Follow();
}

void Session::TimeUp() {
    if (!Mine()) return;
    m_table->TimeUp();
    ++m_shots; m_shooter = m_me; m_told = true; m_quiet = 0; m_sentPose = false;       // m_seen stays: no balls roll, so there is nothing to wait for
    Writer w; w.U8(kTime); w.U32(m_game); w.U32(m_shots); w.Put(HashOf(m_table->After()), 8);
    m_out.push_back(w.b); Note(nullptr, m_table->Before(), false, false); Follow();
}

void Session::RunClock(uint32_t ms) {                   // only while the one whose turn it is can really play
    if (!m_clock || !m_seen || m_next.here || Rolling() || Over()) return;
    for (uint32_t left = ms; left;) { const uint32_t part = std::min(left, 100u); left -= part; m_table->Advance(part / 1000.); }
    if (Mine() && m_table->Now().timeLeft == 0) TimeUp();
}

void Session::Receive(const uint8_t* data, size_t size) {
    if (m_trouble != Trouble::None) return;
    if (!data || size < 9 || size > kMaxMessage) { Refuse(); return; }
    Reader r{data, size}; const int kind = int(r.Get(1)); const uint32_t game = r.U32(), number = r.U32();
    if (game != m_game) return;                         // of the game before
    const int turn = m_shots ? m_table->After().game.turn : m_table->Now().game.turn;      // whose shot is next
    const bool his = Winner() < 0 && turn != m_me && m_seen && !m_next.here && number == m_shots + 1;
    if (m_seen) m_quiet = 0;
    switch (kind) {
    case kPose: {
        Pose p; const int flags = r.U8(3); p.placing = flags & 1; p.pulling = (flags & 2) != 0; p.cue = r.V(); p.dx = r.I32(); p.dy = r.I32(); p.pull = int(r.Get(2));
        if (!r.ok || r.left || !his || p.pull > 1000 || p.cue.x < 0 || p.cue.y < 0 || p.cue.x > kW || p.cue.y > kH) break;
        m_pose = p; m_posed = true; return;             // shown at the next frame, if no newer one has come by then
    }
    case kTuning: {
        const Tuning t = r.T(); const int clock = int(r.Get(2));
        if (!r.ok || r.left || m_me == 0 || number != m_newNumber + 1 || clock > kMostClock) break;
        m_newTuning = t; m_newNumber = number; m_clock = clock; return;
    }
    case kShot: {
        Shot& s = m_next; Stroke& k = s.stroke;
        k.placed = r.U8(1) != 0; k.place = r.V(); k.v = r.V(); k.tuning = r.T(); s.tuning = r.U32(); s.before = r.P(); s.after = r.P();
        if (!r.ok || r.left || !his) break;
        if (m_me == 0 && (s.tuning < m_leastTuning || s.tuning >= m_tunings.size() || !(m_tunings[s.tuning] == k.tuning))) break;
        s.number = number; s.here = true; s.timeUp = false; m_posed = false;
        if (!Rolling()) PlayNext();
        return;
    }
    case kTime: {
        m_next.hash = r.Get(8);
        if (!r.ok || r.left || !his) break;
        m_next.number = number; m_next.here = m_next.timeUp = true; m_posed = false;
        if (!Rolling()) PlayNext();
        return;
    }
    case kSeen: {
        const u64 hash = r.Get(8);
        if (!r.ok || r.left || m_shooter != m_me || m_seen || number != m_shots) break;
        m_seen = true; m_quiet = 0; m_differences += hash != HashOf(m_table->After()); Follow(); return;
    }
    default: break;
    }
    Refuse();
}

void Session::PlayNext() {
    const Shot s = m_next; m_next.here = false; m_posed = false;
    UseNewTuning();
    Position mine;
    const int shooter = 1 - m_me;
    if (s.timeUp) {
        m_table->TimeUp();
        ++m_shots; m_shooter = shooter; m_told = true; m_sentPose = false;
        const bool after = HashOf(m_table->After()) != s.hash;      // then the table that comes with the next shot settles it
        m_differences += after; Note(nullptr, m_table->Before(), false, after); Follow(); return;
    }
    if (!m_table->Ready(s.stroke, mine)) { Refuse(); return; }
    const bool before = !Same(mine, s.before);
    if (before && (s.before.game.turn != shooter || !Follows(s.before, s.after))) { Refuse(); return; }
    if (!m_table->Strike(s.stroke, before ? &s.before : nullptr)) { Refuse(); return; }
    const bool after = !Same(m_table->After(), s.after);
    if (after && (!Legal(s.after, s.stroke.tuning) || !Follows(s.before, s.after))) { Refuse(); return; }
    ++m_shots; m_shooter = shooter; m_seen = true; m_told = false; m_leastTuning = s.tuning; m_sentPose = false;
    Note(&s.stroke, mine, before, after); m_hash = HashOf(m_table->After());       // what this PC worked out
    if (before || after) ++m_differences;
    if (after) m_table->EndWith(s.after);
    Follow();
}

void Session::UseNewTuning() {
    if (m_me == 0 || m_tuning == m_newNumber) return;
    m_tuning = m_newNumber; m_table->SetTuning(m_newTuning); m_table->SetClock(m_clock, false);
}

void Session::Update(uint32_t ms) {
    if (m_trouble != Trouble::None) return;
    ms = std::min(ms, kMostStep);
    m_sincePose = std::min(m_sincePose + ms, kMostStep); m_sinceTuning = std::min(m_sinceTuning + ms, kMostStep);
    UseNewTuning(); RunClock(ms);
    for (uint32_t left = ms; left && Rolling();) {
        const uint32_t part = std::min(left, 100u); left -= part; m_table->Advance(part / 1000.);
    }
    if (!Rolling() && !m_told) {                        // his shot has ended here too
        m_told = true;
        Writer w; w.U8(kSeen); w.U32(m_game); w.U32(m_shots); w.Put(m_hash, 8); m_out.push_back(w.b);
    }
    if (!Rolling() && m_next.here) PlayNext();
    if (m_trouble != Trouble::None) return;
    Follow();
    if (Mine()) { m_quiet = 0; if (m_sincePose >= kPoseEvery) SendPose(); }
    else if (!Rolling() && !Over()) {
        m_quiet += ms;
        if (m_posed) { m_posed = false; m_table->Show(m_pose); }
        if (!m_seen && m_quiet >= kStuck) { m_trouble = Trouble::Stuck; m_table->Watch(true); return; }
    }
    if (m_me == 0 && m_sinceTuning >= kTuningEvery) SendTuning();
}
} // namespace pool
