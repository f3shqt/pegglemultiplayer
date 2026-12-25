// Match rules for 1v1 and co-op. Pure logic: see the contract in pvp.h.
// Everything up to the co-op section at the end describes 1v1.
//
// How both sides always reach the same result: the result is a function of
// facts each player reports about their own board (last board, "cleared all
// orange", "out of balls"). A player's facts freeze the moment their own match
// ends, and every fact that was not frozen is sent. The link is ordered, so
// once both queues drain, both sides evaluate the same facts.
//
// "Cleared all orange" is stored as orangeLeft == 0 in view_.mine / view_.theirs.
//
// Leaving or restarting the level is a third fact, "forfeited", stored as
// ballsLeft == kForfeited. A player can hold only one of the three.
//
// Cancelled starts: a Forfeit from a player who was not Ready yet means "I
// could not load the level", so nobody wins and both return to the lobby. Each
// side sends exactly one Forfeit per cancelled start. The side that began it
// waits in the lobby for the other's (mine.ballsLeft == kForfeited meanwhile),
// so nothing left over from the cancelled start can reach the next one.
//
// Clearing the board can be reported in either order:
//   OnBoardChanged + OnBoardCleared as the last orange peg is hit, and
//   OnShotFinished much later (Extreme Fever), or
//   OnShotFinished, then OnBoardCleared.
// Whichever comes first ends our side of the round: it sends our board and then
// Finished, and freezes that board. So both PCs break a tie with the same two
// scores, and the rest of the shot changes nothing.
// Out of balls is always OnShotFinished, then OnOutOfBalls.
//
// Boards are replaced whole, never merged: the game can bring a peg back.
//
// What comes next, and the score: only the host decides on the next level. Both
// sides work out the usual one (PlanNext); whenever the host's differs from what
// the other side may think, or changes, Next says so, with a new id. Agreeing
// (Rematch) names the deal, so it never counts for another one. Start repeats
// the deal, and the client accepts nothing else. The score is not sent: a client
// agrees only after its own result, and the host starts only after that, so by
// then both have counted the same games.
#include "pvp.h"

#include <algorithm>
#include <utility>

namespace pvp {
namespace {

// Numbers: a level has 25 orange pegs and 10 balls, so a player has to clear
// about 2.5 orange per ball. A weak shot (under 8 pegs) sends nothing, a good
// one 1-2 and only an exceptional one the cap of 4. In a real winning game of
// 11 shots this sends 7. No more than 4 land per shot taken, and no more than
// 8 can wait, so a fast or lucky opponent cannot bury someone still playing.
constexpr int kMaxAttack = 4;
constexpr int kMaxLandingPerShot = 4;
constexpr int kMaxQueued = 8;

constexpr size_t kMaxName = 24;
constexpr int kForfeited = -1; // in BoardState::ballsLeft

bool Forfeited(const BoardState& b) { return b.ballsLeft == kForfeited; }

bool IsOver(Phase p) {
    return p == Phase::Won || p == Phase::Lost || p == Phase::Draw;
}

bool IsLinked(Phase p) {
    return p != Phase::Offline && p != Phase::Disconnected;
}

std::string CleanName(const std::string& in, const char* fallback) {
    std::string out = in.substr(0, kMaxName);
    for (char& c : out)
        if (c < 32 || c > 126) c = '?';
    return out.empty() ? fallback : out;
}

Message Make(MsgType t) {
    Message m;
    m.type = t;
    return m;
}

Message MakeBoard(const BoardState& b) {
    Message m = Make(MsgType::Board);
    m.board = b;
    return m;
}

int BluePegsLeft(const BoardState& b) {
    return static_cast<int>(std::count_if(b.pegs.begin(), b.pegs.end(), [](const Peg& p) {
        return p.type == PegType::Blue && !p.cleared;
    }));
}

Phase Compare(int mine, int theirs) { // higher is better
    return mine > theirs ? Phase::Won : mine < theirs ? Phase::Lost : Phase::Draw;
}

bool ValidPick(const LevelRef& l, const Rules& r) {
    return l.stage >= 0 && l.stage < kStages && l.level >= 0 && l.level < kStageLevels && r.mode <= Mode::Coop &&
           r.bestOf == 1 && r.balls >= 1 && r.balls <= kMaxBalls;
}

bool SamePick(const Deal& a, const Deal& b) {
    return a.level.stage == b.level.stage && a.level.level == b.level.level && a.rules.mode == b.rules.mode &&
           a.rules.attacks == b.rules.attacks && a.rules.balls == b.rules.balls && a.rules.inOrder == b.rules.inOrder;
}

bool SameDeal(const Deal& a, const Deal& b) { return a.id == b.id && a.fresh == b.fresh && SamePick(a, b); }

Message MakeDeal(MsgType t, const Deal& d) {
    Message m = Make(t);
    m.level = d.level;
    m.rules = d.rules;
    m.deal = d.id;
    m.fresh = d.fresh;
    return m;
}

Deal DealOf(const Message& m) {
    Deal d;
    d.id = m.deal;
    d.level = m.level;
    d.rules = m.rules;
    d.fresh = m.fresh;
    return d;
}

// Works out what follows this game. `moveOn` is false for a level the team has to try
// again. Called when the game ends, and once more if the host left a co-op level that the
// partner then cleared alone.
void PlanNext(MatchView& v, MatchActions& a, bool moveOn) {
    LevelRun& run = v.run;
    Deal d;
    d.id = run.next.id + (v.isHost && run.planned ? 1 : 0);
    d.level = run.level;
    d.rules = v.rules;
    d.fresh = false;
    run.over = false;
    if (v.rules.inOrder && moveOn && ++d.level.level == kStageLevels) {
        d.level.level = 0;
        if (++d.level.stage == kStages) {   // the end: another go starts where this run did
            run.over = d.fresh = true;
            d.level = run.first;
        }
    }
    d.level.seed = run.level.seed * 1664525u + 1013904223u; // new peg colors
    run.usual = d;
    if (!v.isHost && run.planned) return;   // the host has already said what it will be
    run.next = d;
    run.iAgreed = false;
    run.theyAgreed = SameDeal(run.theirs, d);
    if (!v.isHost) return;
    run.planned = true;
    if (!v.linkLost) a.send.push_back(MakeDeal(MsgType::Next, d));
}

void CountGame(MatchView& v, Phase result, int n) { // a draw counts for neither
    if (result == Phase::Won) v.run.myWins += n;
    if (result == Phase::Lost) v.run.theirWins += n;
}

// Re-evaluates the result after any new fact. A result can be corrected once,
// when the opponent's "cleared" crossed ours on the wire.
void Resolve(MatchView& v, MatchActions& a, bool meOut, bool theyOut) {
    const bool iLeft = Forfeited(v.mine), theyLeft = Forfeited(v.theirs);
    if (v.phase != Phase::Playing && !IsOver(v.phase) && !iLeft && !theyLeft) return;

    const bool iCleared = v.mine.orangeLeft == 0;
    const bool theyCleared = v.theirs.orangeLeft == 0;
    Phase result;
    if (iLeft || theyLeft) {
        result = iLeft && theyLeft ? Phase::Draw : theyLeft ? Phase::Won : Phase::Lost;
    } else if (iCleared && theyCleared) {
        result = Compare(v.mine.score, v.theirs.score);
    } else if (iCleared || theyCleared) {
        result = iCleared ? Phase::Won : Phase::Lost;
    } else if (meOut && theyOut) {
        result = Compare(v.theirs.orangeLeft, v.mine.orangeLeft);
        if (result == Phase::Draw) result = Compare(v.mine.score, v.theirs.score);
    } else {
        return;
    }
    if (result == v.phase) return;

    const bool first = !IsOver(v.phase);
    CountGame(v, v.phase, -1);      // corrected
    CountGame(v, result, 1);
    v.phase = result;
    v.incoming = 0;
    a.convertBlue = 0;
    if (iLeft != theyLeft)
        a.notices.push_back((iLeft ? "You" : v.theirName) + " left the level");
    a.notices.push_back(result == Phase::Won    ? "You win!"
                        : result == Phase::Lost ? v.theirName + " wins!"
                                                : "Draw!");
    if (first) PlanNext(v, a, true);
}

// Co-op: the same pegs on both PCs. Purple is left out: each PC moves its own.
// Positions are not compared, because some levels have moving pegs.
bool SameLevel(const BoardState& a, const BoardState& b) {
    if (a.pegs.empty() || a.pegs.size() != b.pegs.size()) return false;
    const auto special = [](PegType t) { return t == PegType::Orange || t == PegType::Green ? t : PegType::Blue; };
    for (size_t i = 0; i < a.pegs.size(); ++i)
        if (a.pegs[i].id != b.pegs[i].id || special(a.pegs[i].type) != special(b.pegs[i].type)) return false;
    return true;
}

// Takes over score and cleared pegs. A cleared peg never comes back in co-op.
void MergeBoard(BoardState& into, const BoardState& from) {
    into.score = from.score;
    if (from.pegs.size() != into.pegs.size()) return;
    for (size_t i = 0; i < from.pegs.size(); ++i) {
        if (from.pegs[i].id != into.pegs[i].id) return;
        if (from.pegs[i].cleared) into.pegs[i].cleared = true;
    }
}

// Back to the lobby after a cancelled start.
void CancelStart(MatchView& v, MatchActions& a, bool waitForPeer) {
    // One of us may have left before the other's level failed: that was no game after all.
    LevelRun& run = v.run;
    if (v.rules.mode == Mode::Versus) CountGame(v, v.phase, -1);
    const bool movedOn = v.isHost && run.planned && IsOver(v.phase) && SameDeal(run.next, run.usual);
    const uint32_t id = run.next.id;
    v.phase = Phase::Lobby;
    v.mine = v.theirs = BoardState();
    if (waitForPeer) v.mine.ballsLeft = kForfeited;
    v.incoming = v.sentTotal = 0;
    v.partnerLeft = false;
    // The same level is up again, with the same score, unless the host has chosen since.
    run.usual = run.next;
    run.usual.level = run.level;
    run.usual.rules = v.rules;
    run.usual.fresh = false;
    if (!run.planned || movedOn) run.next = run.usual;
    if (movedOn) {                  // we had said what would follow: take that back
        run.next.id = run.usual.id = id + 1;
        a.send.push_back(MakeDeal(MsgType::Next, run.next));
    }
    run.planned = true;
    run.over = run.iAgreed = run.theyAgreed = false;
    run.theirs = Deal();
    a.convertBlue = 0;
    a.clearPegs.clear();
    a.loadLevel = false;
}

} // namespace

int Match::AttackFor(int pegsHit, int orangeHit) {
    int n = pegsHit >= 28 ? 4 : pegsHit >= 20 ? 3 : pegsHit >= 14 ? 2 : pegsHit >= 8 ? 1 : 0;
    if (orangeHit >= 5) ++n; // a precise shot counts too
    return std::min(n, kMaxAttack);
}

void Match::Begin(bool isHost, const std::string& myName) {
    *this = Match();
    view_.phase = Phase::Waiting;
    view_.isHost = isHost;
    view_.myName = CleanName(myName, "Player");
}

void Match::OnConnected() {
    if (view_.phase != Phase::Waiting && view_.phase != Phase::Disconnected) return;
    Begin(view_.isHost, std::string(view_.myName));
    Message m = Make(MsgType::Hello);
    m.name = view_.myName;
    actions_.send.push_back(std::move(m));
}

void Match::OnDisconnected() { Gone(false); }

void Match::Gone(bool said) {
    if (!IsLinked(view_.phase)) return;
    if (Coop() && view_.phase == Phase::Playing) { CoopPartnerGone(true); return; }
    if (view_.linkLost) return;
    // A game that is over stays as it ended, for as long as the player likes to look at it.
    if (IsOver(view_.phase)) view_.linkLost = true;
    else view_.phase = Phase::Disconnected;
    const std::string who = view_.theirName.empty() ? "The other player" : view_.theirName;
    view_.end = said ? End::Left : End::Dropped;
    view_.endText = said ? who + " left" : "";
    view_.incoming = 0;
    actions_.send.clear();
    actions_.convertBlue = 0;
    actions_.clearPegs.clear();
    actions_.loadLevel = false;
    actions_.notices.push_back(said ? view_.endText : "Connection lost");
}

void Match::HostPick(const LevelRef& level, const Rules& rules) {
    if (!view_.isHost || view_.linkLost || !ValidPick(level, rules)) return;
    if (view_.phase != Phase::Lobby && !IsOver(view_.phase)) return;
    LevelRun& run = view_.run;
    Deal d;
    d.id = run.next.id + 1;
    d.level = level;
    d.rules = rules;
    d.fresh = !SamePick(d, run.usual) || run.usual.fresh;   // choosing something else starts a new run
    if (run.planned && SamePick(d, run.next)) { run.next.level.seed = level.seed; return; }
    run.next = d;
    run.planned = true;
    run.iAgreed = run.theyAgreed = false;
    actions_.send.push_back(MakeDeal(MsgType::Next, d));
}

void Match::HostStart(const LevelRef& level, const Rules& rules) {
    if (!view_.isHost || view_.linkLost || !ValidPick(level, rules)) return;
    HostPick(level, rules);
    if (IsOver(view_.phase)) { RequestRematch(); return; } // starts once the opponent agrees
    if (view_.phase != Phase::Lobby) return;
    if (Forfeited(view_.mine)) {
        actions_.notices.push_back("Still cancelling the last start, try again");
        return;
    }
    StartNext();
}

void Match::StartNext() {
    Deal d = view_.run.next;
    ++d.id;
    actions_.send.push_back(MakeDeal(MsgType::Start, d));
    StartRound(d);
}

// The other side broke the rules of this protocol. Better to stop than to play different levels.
void Match::Refuse(const std::string& why) {
    actions_.send.push_back(Make(MsgType::Bye));
    view_.end = End::Refused;
    view_.endText = why;                // shown until the player does something
    view_.phase = Phase::Disconnected;
}

void Match::StartRound(const Deal& d) {
    const LevelRef level = d.level;     // copies: d may be part of view_
    const Rules rules = d.rules;
    LevelRun& run = view_.run;
    run.next = d;
    run.level = level;
    if (d.fresh) { run.first = level; run.myWins = run.theirWins = 0; }
    run.theirs = Deal();
    run.over = run.planned = run.iAgreed = run.theyAgreed = false;
    view_.phase = Phase::Loading;
    view_.mine = view_.theirs = BoardState();
    view_.incoming = view_.sentTotal = 0;
    view_.rules = rules;
    view_.pool = Coop() ? rules.balls : 0;
    view_.myShots = view_.theirShots = view_.theirLastShot = 0;
    view_.theyShooting = view_.partnerLeft = view_.linkLost = false;
    my_ = their_ = Tally();
    askedClear_.clear();
    meReady_ = theyReady_ = meOut_ = theyOut_ = false;
    actions_.convertBlue = 0;
    actions_.clearPegs.clear();
    actions_.loadLevel = true;
    actions_.level = level;
    actions_.rules = rules;
}

void Match::OnLevelLoaded(const BoardState& b) {
    if (view_.phase != Phase::Loading || meReady_) return;
    meReady_ = true;
    view_.mine = b;
    if (Coop()) view_.mine.ballsLeft = view_.rules.balls;
    actions_.send.push_back(MakeBoard(view_.mine));
    actions_.send.push_back(Make(MsgType::Ready));
    if (Coop()) {
        if (theyReady_) CoopBegin();
        return;
    }
    if (theyReady_) {
        view_.phase = Phase::Playing;
        actions_.notices.push_back("Go!");
        Resolve(view_, actions_, meOut_, theyOut_);
    }
}

void Match::OnShotFinished(const ShotResult& r) {
    if (Coop()) {
        if (!meReady_ || Forfeited(view_.mine)) return;
        my_.done = my_.shots;
        CoopMine(r.after);
        CoopSend(true);             // the pegs first: done == shots says they are known
        CoopUpdate();
        return;
    }
    // A shot taken after loading but before the opponent is ready still changes
    // our board, so it is reported, but it sends no attack.
    const bool playing = view_.phase == Phase::Playing;
    if (!playing && !(view_.phase == Phase::Loading && meReady_)) return;
    if (view_.mine.orangeLeft == 0) return;

    view_.mine = r.after;
    if (r.after.orangeLeft <= 0) {
        view_.mine.orangeLeft = 0;
        actions_.send.push_back(MakeBoard(view_.mine));
        actions_.send.push_back(Make(MsgType::Finished));
        Resolve(view_, actions_, meOut_, theyOut_);
        return;
    }

    int attack = 0;
    if (playing && view_.rules.attacks) {
        if (r.greenHit && view_.incoming > 0) {
            view_.incoming = 0;
            actions_.notices.push_back("Blocked!");
        }
        attack = AttackFor(r.pegsHit, r.orangeHit);
        const int cancelled = std::min(attack, view_.incoming);
        view_.incoming -= cancelled;
        attack -= cancelled;

        // What is left lands now, between shots. The board we report already
        // counts it, so both sides hold the same orange total.
        int landing = meOut_ ? 0 : std::min(view_.incoming, kMaxLandingPerShot);
        if (r.after.ballsLeft <= 0) landing = 0; // that was our last ball
        if (!r.after.pegs.empty()) landing = std::min(landing, BluePegsLeft(r.after));
        if (landing > 0) {
            view_.incoming -= landing;
            view_.mine.orangeLeft += landing;
            actions_.convertBlue += landing;
            actions_.notices.push_back("+" + std::to_string(landing) + " orange");
        }
    }

    actions_.send.push_back(MakeBoard(view_.mine));
    if (attack > 0 && !theyOut_) {
        Message m = Make(MsgType::Attack);
        m.count = static_cast<uint16_t>(attack);
        m.seq = nextSeq_++;
        actions_.send.push_back(std::move(m));
        view_.sentTotal += attack;
        actions_.notices.push_back("Sent " + std::to_string(attack));
    }
}

void Match::OnBoardCleared() {
    if (Coop()) {                   // the shot is still running
        if (!meReady_ || Forfeited(view_.mine)) return;
        bool changed = false;
        for (Peg& p : view_.mine.pegs)
            if (p.type == PegType::Orange && !p.cleared) p.cleared = changed = true;
        if (!changed) return;
        CoopSend(true);
        CoopUpdate();
        return;
    }
    if (view_.phase != Phase::Playing && !(view_.phase == Phase::Loading && meReady_)) return;
    if (view_.mine.orangeLeft == 0) return;
    view_.mine.orangeLeft = 0;
    actions_.send.push_back(Make(MsgType::Finished));
    Resolve(view_, actions_, meOut_, theyOut_);
}

void Match::OnOutOfBalls() {
    if (Coop()) return;             // the pool decides
    if (view_.phase != Phase::Playing && !(view_.phase == Phase::Loading && meReady_)) return;
    if (meOut_ || view_.mine.orangeLeft == 0) return;
    meOut_ = true;
    view_.incoming = 0;
    actions_.send.push_back(Make(MsgType::OutOfBalls));
    Resolve(view_, actions_, meOut_, theyOut_);
    if (view_.phase == Phase::Playing)
        actions_.notices.push_back("Out of balls, waiting for " + view_.theirName);
}

void Match::OnBoardChanged(const BoardState& b) {
    if (Coop()) {
        if (!meReady_ || Forfeited(view_.mine)) return;
        CoopMine(b);
        CoopSend(true);
        CoopUpdate();
        return;
    }
    if (view_.phase != Phase::Playing && !(view_.phase == Phase::Loading && meReady_)) return;
    if (meOut_ || view_.mine.orangeLeft == 0) return;
    view_.mine = b;
    view_.mine.orangeLeft = std::max(0, b.orangeLeft);
    view_.mine.ballsLeft = std::max(0, b.ballsLeft);
    actions_.send.push_back(MakeBoard(view_.mine));
    if (view_.mine.orangeLeft > 0) return;
    actions_.send.push_back(Make(MsgType::Finished));
    Resolve(view_, actions_, meOut_, theyOut_);
}

void Match::OnLevelAborted() {
    if (view_.phase == Phase::Loading && !meReady_) {
        OnLoadFailed("Start cancelled");
        return;
    }
    if (view_.phase != Phase::Playing && view_.phase != Phase::Loading) return;
    if (Coop()) {                   // the partner plays on
        view_.mine.ballsLeft = kForfeited;
        if (view_.linkLost) { view_.phase = Phase::Disconnected; return; }
        actions_.send.push_back(Make(MsgType::Forfeit));
        view_.phase = Phase::Lost;
        actions_.notices.push_back("You left the level");
        PlanNext(view_, actions_, false);
        return;
    }
    // Our result is already in: leaving changes nothing.
    if (meOut_ || view_.mine.orangeLeft == 0) return;
    view_.mine.ballsLeft = kForfeited;
    actions_.send.push_back(Make(MsgType::Forfeit));
    Resolve(view_, actions_, meOut_, theyOut_);
}

void Match::OnLoadFailed(const std::string& why) {
    if (view_.phase != Phase::Loading) return;
    if (meReady_) { OnLevelAborted(); return; }
    actions_.send.push_back(Make(MsgType::Forfeit));
    // A partner who already left the level will not answer.
    CancelStart(view_, actions_, !view_.partnerLeft);
    actions_.notices.push_back(why.empty() ? "The level could not be loaded" : why);
}

void Match::RequestRematch() {
    if (!IsOver(view_.phase) || view_.run.iAgreed) return;
    if (view_.linkLost) {
        actions_.notices.push_back(view_.theirName + " is gone");
        return;
    }
    view_.run.iAgreed = true;
    actions_.send.push_back(MakeDeal(MsgType::Rematch, view_.run.next));
    if (!view_.run.theyAgreed) actions_.notices.push_back("Waiting for " + view_.theirName);
    else if (view_.isHost) StartNext();
}

void Match::OnMessage(const Message& m) {
    if (!IsLinked(view_.phase)) return;

    // Facts about the opponent's board count from loading until the next game.
    const bool inGame = view_.phase == Phase::Loading || view_.phase == Phase::Playing || IsOver(view_.phase);

    switch (m.type) {
    case MsgType::Hello:
        if (view_.phase != Phase::Waiting) return;
        if (m.version != kProtocolVersion) {
            view_.theirName = CleanName(m.name, "Opponent");
            const std::string versions = " (version " + std::to_string(std::min(m.version, kProtocolVersion)) + ", not " +
                                         std::to_string(std::max(m.version, kProtocolVersion)) + ")";
            Refuse((m.version < kProtocolVersion ? view_.theirName + " has an older multiplayer mod" + versions + ". They need yours."
                                                 : "Your multiplayer mod is older" + versions + ". Get the one " + view_.theirName + " has."));
            return;
        }
        view_.theirName = CleanName(m.name, "Opponent");
        view_.phase = Phase::Lobby;
        actions_.notices.push_back(view_.theirName + " joined");
        return;

    case MsgType::Start: {
        if (view_.isHost) return;
        if (view_.phase != Phase::Lobby && !(IsOver(view_.phase) && view_.run.iAgreed)) return;
        const Deal d = DealOf(m);
        Deal agreed = view_.run.next;
        ++agreed.id;
        if (!ValidPick(d.level, d.rules) || !SameDeal(d, agreed)) {
            Refuse("The two games no longer agree on the level");
            return;
        }
        StartRound(d);
        return;
    }

    case MsgType::Next: {
        if (view_.isHost || (view_.phase != Phase::Lobby && !inGame)) return;
        LevelRun& run = view_.run;
        const Deal d = DealOf(m);
        if (!ValidPick(d.level, d.rules) || (d.id != run.next.id && d.id != run.next.id + 1)) return; // repeated, or nonsense
        run.planned = true;
        if (SameDeal(d, run.next)) return;
        if (run.iAgreed) actions_.notices.push_back(view_.theirName + " chose something else");
        run.next = d;
        run.iAgreed = false;
        run.theyAgreed = SameDeal(run.theirs, d);
        return;
    }

    case MsgType::Ready:
        if (!inGame || theyReady_) return;
        theyReady_ = true; // also after we forfeited while they were loading
        if (Coop()) {
            if (meReady_) CoopBegin();
            return;
        }
        if (meReady_ && view_.phase == Phase::Loading) {
            view_.phase = Phase::Playing;
            actions_.notices.push_back("Go!");
            Resolve(view_, actions_, meOut_, theyOut_);
        }
        return;

    case MsgType::Board:
        if (!inGame) return;
        if (Coop()) { CoopBoard(m.board); return; }
        // Once they have cleared the board, nothing may undo it.
        if (theyReady_ && view_.theirs.orangeLeft == 0) return;
        if (Forfeited(view_.theirs)) return;
        view_.theirs = m.board;
        view_.theirs.ballsLeft = std::max(0, m.board.ballsLeft);
        view_.theirs.orangeLeft = std::max(0, m.board.orangeLeft);
        Resolve(view_, actions_, meOut_, theyOut_);
        return;

    case MsgType::Tally:
        if (inGame && Coop()) CoopTally(m.tally);
        return;

    case MsgType::Attack: {
        if (view_.phase != Phase::Playing || meOut_ || Coop() || !view_.rules.attacks) return;
        if (m.seq <= lastSeqSeen_) return; // duplicate, or older than one we already took
        lastSeqSeen_ = m.seq;
        const int count = std::min<int>(m.count, kMaxAttack);
        view_.incoming = std::min(view_.incoming + count, kMaxQueued);
        if (count > 0) actions_.notices.push_back("Incoming: " + std::to_string(view_.incoming));
        return;
    }

    case MsgType::Finished:
        if (!inGame || Coop()) return;
        view_.theirs.orangeLeft = 0;
        Resolve(view_, actions_, meOut_, theyOut_);
        return;

    case MsgType::OutOfBalls:
        if (!inGame || theyOut_ || Coop()) return;
        theyOut_ = true;
        if (view_.phase == Phase::Playing)
            actions_.notices.push_back(view_.theirName + " is out of balls");
        Resolve(view_, actions_, meOut_, theyOut_);
        return;

    case MsgType::Forfeit:
        if (view_.phase == Phase::Lobby) { // the answer to our own cancelled start
            view_.mine = BoardState();
            return;
        }
        if (!inGame) return;
        if (!theyReady_) {
            if (!Forfeited(view_.mine)) actions_.send.push_back(Make(MsgType::Forfeit));
            CancelStart(view_, actions_, false);
            actions_.notices.push_back(view_.theirName + " could not load the level");
            return;
        }
        if (Coop()) { CoopPartnerGone(false); return; }
        if (theyOut_ || view_.theirs.orangeLeft == 0) return; // their result was already in
        view_.theirs.ballsLeft = kForfeited;
        Resolve(view_, actions_, meOut_, theyOut_);
        return;

    case MsgType::Rematch: {
        // A co-op partner who left the level may agree while we are still finishing it.
        if (!IsOver(view_.phase) && !(view_.partnerLeft && inGame)) return;
        LevelRun& run = view_.run;
        run.theirs = DealOf(m);
        if (!IsOver(view_.phase) || run.theyAgreed || !SameDeal(run.theirs, run.next)) return;
        run.theyAgreed = true;
        if (!run.iAgreed) actions_.notices.push_back(view_.theirName + " is ready to play on");
        else if (view_.isHost) StartNext();
        return;
    }

    case MsgType::Bye:
        Gone(true);
        return;

    case MsgType::Ping:
    case MsgType::Pong:
    case MsgType::Flight:       // only for drawing, see partner_ball.h
        return;
    }
}

MatchActions Match::TakeActions() {
    MatchActions out = std::move(actions_);
    actions_ = MatchActions();
    return out;
}

// ---------------------------------------------------------------- co-op
// Both sides reach the same result here too, from facts that only ever grow:
//
// Pegs: a peg is gone for the team once either player cleared it.
// Balls: pool = starting balls - all shots started + all free balls earned.
//   If both shoot the last ball at the same moment, both shots count and this
//   reaches -1. It is shown as 0, and the next free ball only makes it 0.
//
// Won: no orange peg is left for the team.
// Lost: the pool is empty and nobody can shoot again. That needs more than what
//   we see: the partner may just have shot a ball we don't know about. So wait
//   until the partner's own message says that no ball is in play and that they
//   had counted all our shots (seen). From then on they see an empty pool too.
//   A player answers every new shot of the partner, so this always comes.

void Match::CoopSend(bool board) {
    if (view_.linkLost || !IsLinked(view_.phase)) return;
    if (board) actions_.send.push_back(MakeBoard(view_.mine));
    Message m = Make(MsgType::Tally);
    m.tally = my_;
    m.tally.seen = their_.shots;
    actions_.send.push_back(std::move(m));
}

void Match::CoopBegin() {
    if (!SameLevel(view_.mine, view_.theirs)) { // both sides see this and cancel
        CancelStart(view_, actions_, false);
        actions_.notices.push_back("The two boards are different. Try another level.");
        return;
    }
    if (view_.phase == Phase::Loading) {
        view_.phase = Phase::Playing;
        actions_.notices.push_back("Go!");
    }
    CoopUpdate();
}

void Match::OnShotStarted() {
    if (!Coop() || view_.phase != Phase::Playing) return;
    ++my_.shots;
    CoopSend(false);
    CoopUpdate();
}

void Match::OnFreeBalls(int count) {
    if (!Coop() || view_.phase != Phase::Playing || count <= 0) return;
    my_.free += static_cast<uint32_t>(count);
    CoopSend(false);
    CoopUpdate();
}

void Match::CoopMine(const BoardState& b) {
    MergeBoard(view_.mine, b);
}

void Match::CoopBoard(const BoardState& b) {
    if (!theyReady_) { view_.theirs = b; return; }  // still loading: the last one counts
    if (view_.partnerLeft) return;
    const std::vector<Peg> before = view_.theirs.pegs;
    MergeBoard(view_.theirs, b);
    int fresh = 0;                                  // not counting pegs we cleared ourselves
    if (view_.theirs.pegs.size() == view_.mine.pegs.size())
        for (size_t i = 0; i < before.size(); ++i)
            if (view_.theirs.pegs[i].cleared && !before[i].cleared && !view_.mine.pegs[i].cleared) ++fresh;
    if (fresh > 0) {
        view_.theirLastShot = fresh;
        if (view_.phase == Phase::Playing)
            actions_.notices.push_back(view_.theirName + " cleared " + std::to_string(fresh) +
                                       (fresh == 1 ? " peg" : " pegs"));
    }
    CoopUpdate();
}

void Match::CoopTally(const Tally& t) {
    if (!theyReady_ || view_.partnerLeft) return;
    const bool shot = t.shots > their_.shots;
    if (t.free > their_.free && view_.phase == Phase::Playing)
        actions_.notices.push_back(view_.theirName + " won a free ball");
    their_.shots = std::max(their_.shots, t.shots);
    their_.free = std::max(their_.free, t.free);
    their_.done = std::min(their_.shots, std::max(their_.done, t.done));
    their_.seen = std::max(their_.seen, t.seen);
    if (shot && !Forfeited(view_.mine)) CoopSend(false);    // tell them we counted it
    CoopUpdate();
}

// The other player keeps the board and every ball that is left, including one
// that was still in play: it can clear nothing any more.
void Match::CoopPartnerGone(bool linkLost) {
    if (linkLost) {
        view_.linkLost = true;
        actions_.send.clear();
    }
    if (view_.partnerLeft || IsOver(view_.phase)) return;
    view_.partnerLeft = true;
    their_.free += their_.shots - their_.done;
    their_.done = their_.shots;
    if (view_.phase == Phase::Playing)
        actions_.notices.push_back(view_.theirName + " left. Finish the level alone!");
    CoopUpdate();
}

// Works out the pool, the pegs to remove and the result after any new fact.
void Match::CoopUpdate() {
    const int64_t left = static_cast<int64_t>(view_.rules.balls) - my_.shots - their_.shots + my_.free + their_.free;
    view_.pool = static_cast<int>(std::clamp<int64_t>(left, 0, 65535));
    view_.myShots = static_cast<int>(my_.shots);
    view_.theirShots = static_cast<int>(their_.shots);
    view_.theyShooting = their_.done < their_.shots;
    if (!Forfeited(view_.mine)) view_.mine.ballsLeft = view_.pool;
    view_.theirs.ballsLeft = view_.pool;
    if (!meReady_ || !theyReady_ || !IsLinked(view_.phase)) return;

    std::vector<Peg>& mine = view_.mine.pegs;
    const std::vector<Peg>& theirs = view_.theirs.pegs;
    if (mine.size() != theirs.size()) return;               // cannot happen after CoopBegin
    if (Forfeited(view_.mine)) {
        // We left and the partner cleared the rest: the team moves on after all.
        const LevelRun& run = view_.run;
        bool orangeLeft = false;
        for (size_t i = 0; i < mine.size(); ++i)
            orangeLeft |= mine[i].type == PegType::Orange && !mine[i].cleared && !theirs[i].cleared;
        if (!orangeLeft && view_.isHost && IsOver(view_.phase) && run.usual.rules.inOrder && !run.usual.fresh &&
            run.usual.level.stage == run.level.stage && run.usual.level.level == run.level.level &&
            SameDeal(run.next, run.usual)) PlanNext(view_, actions_, true);
        return;
    }
    askedClear_.resize(mine.size());
    int orange = 0;
    for (size_t i = 0; i < mine.size(); ++i) {
        if (theirs[i].cleared && !mine[i].cleared && !askedClear_[i]) {
            askedClear_[i] = true;
            actions_.clearPegs.push_back(mine[i].id);
        }
        if (mine[i].type == PegType::Orange && !mine[i].cleared && !theirs[i].cleared) ++orange;
    }
    view_.mine.orangeLeft = view_.theirs.orangeLeft = orange;

    if (view_.phase != Phase::Playing) return;
    if (orange == 0) {
        view_.phase = Phase::Won;
        actions_.notices.push_back("You cleared it together!");
        PlanNext(view_, actions_, true);
    } else if (left <= 0 && my_.done == my_.shots && their_.done == their_.shots &&
               (view_.partnerLeft || their_.seen == my_.shots)) {
        view_.phase = Phase::Lost;
        actions_.notices.push_back("No balls left!");
        PlanNext(view_, actions_, false);
    }
}

} // namespace pvp
