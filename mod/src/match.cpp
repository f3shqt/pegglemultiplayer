// Match rules for the 1v1 mode. Pure logic: see the contract in pvp.h.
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

    v.phase = result;
    v.incoming = 0;
    a.convertBlue = 0;
    if (iLeft != theyLeft)
        a.notices.push_back((iLeft ? "You" : v.theirName) + " left the level");
    a.notices.push_back(result == Phase::Won    ? "You win!"
                        : result == Phase::Lost ? v.theirName + " wins!"
                                                : "Draw!");
}

// Back to the lobby after a cancelled start.
void CancelStart(MatchView& v, MatchActions& a, bool waitForPeer) {
    v.phase = Phase::Lobby;
    v.mine = v.theirs = BoardState();
    if (waitForPeer) v.mine.ballsLeft = kForfeited;
    v.incoming = v.sentTotal = 0;
    a.convertBlue = 0;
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

void Match::OnDisconnected() {
    if (!IsLinked(view_.phase)) return;
    view_.phase = Phase::Disconnected;
    view_.incoming = 0;
    actions_.send.clear();
    actions_.convertBlue = 0;
    actions_.loadLevel = false;
    actions_.notices.push_back("Connection lost");
}

void Match::HostStart(const LevelRef& level) {
    if (!view_.isHost) return;
    if (IsOver(view_.phase) && !theyRematch_) {
        // Remember the pick; it starts once the opponent agrees.
        actions_.level = level;
        RequestRematch();
        return;
    }
    if (view_.phase != Phase::Lobby && !IsOver(view_.phase)) return;
    if (view_.phase == Phase::Lobby && Forfeited(view_.mine)) {
        actions_.notices.push_back("Still cancelling the last start, try again");
        return;
    }

    Message m = Make(MsgType::Start);
    m.level = level;
    actions_.send.push_back(std::move(m));

    view_.phase = Phase::Loading;
    view_.mine = view_.theirs = BoardState();
    view_.incoming = view_.sentTotal = 0;
    meReady_ = theyReady_ = meOut_ = theyOut_ = meRematch_ = theyRematch_ = false;
    actions_.convertBlue = 0;
    actions_.loadLevel = true;
    actions_.level = level;
}

void Match::OnLevelLoaded(const BoardState& b) {
    if (view_.phase != Phase::Loading || meReady_) return;
    meReady_ = true;
    view_.mine = b;
    actions_.send.push_back(MakeBoard(b));
    actions_.send.push_back(Make(MsgType::Ready));
    if (theyReady_) {
        view_.phase = Phase::Playing;
        actions_.notices.push_back("Go!");
        Resolve(view_, actions_, meOut_, theyOut_);
    }
}

void Match::OnShotFinished(const ShotResult& r) {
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
    if (playing) {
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
    if (view_.phase != Phase::Playing && !(view_.phase == Phase::Loading && meReady_)) return;
    if (view_.mine.orangeLeft == 0) return;
    view_.mine.orangeLeft = 0;
    actions_.send.push_back(Make(MsgType::Finished));
    Resolve(view_, actions_, meOut_, theyOut_);
}

void Match::OnOutOfBalls() {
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
    CancelStart(view_, actions_, true);
    actions_.notices.push_back(why.empty() ? "The level could not be loaded" : why);
}

void Match::RequestRematch() {
    if (!IsOver(view_.phase) || meRematch_) return;
    meRematch_ = true;
    actions_.send.push_back(Make(MsgType::Rematch));
    if (!theyRematch_) {
        actions_.notices.push_back("Rematch requested");
    } else if (view_.isHost) {
        LevelRef next = actions_.level;
        next.seed = next.seed * 1664525u + 1013904223u; // new peg colors
        HostStart(next);
    }
}

void Match::OnMessage(const Message& m) {
    if (!IsLinked(view_.phase)) return;

    // Facts about the opponent's board count from loading until the next game.
    const bool inGame = view_.phase == Phase::Loading || view_.phase == Phase::Playing || IsOver(view_.phase);

    switch (m.type) {
    case MsgType::Hello:
        if (view_.phase != Phase::Waiting) return;
        if (m.version != kProtocolVersion) {
            actions_.send.push_back(Make(MsgType::Bye));
            actions_.notices.push_back("Opponent has a different mod version");
            view_.phase = Phase::Disconnected;
            return;
        }
        view_.theirName = CleanName(m.name, "Opponent");
        view_.phase = Phase::Lobby;
        actions_.notices.push_back(view_.theirName + " joined");
        return;

    case MsgType::Start:
        if (view_.isHost) return;
        if (view_.phase != Phase::Lobby && !(IsOver(view_.phase) && meRematch_)) return;
        view_.phase = Phase::Loading;
        view_.mine = view_.theirs = BoardState();
        view_.incoming = view_.sentTotal = 0;
        meReady_ = theyReady_ = meOut_ = theyOut_ = meRematch_ = theyRematch_ = false;
        actions_.convertBlue = 0;
        actions_.loadLevel = true;
        actions_.level = m.level;
        return;

    case MsgType::Ready:
        if (!inGame || theyReady_) return;
        theyReady_ = true; // also after we forfeited while they were loading
        if (meReady_ && view_.phase == Phase::Loading) {
            view_.phase = Phase::Playing;
            actions_.notices.push_back("Go!");
            Resolve(view_, actions_, meOut_, theyOut_);
        }
        return;

    case MsgType::Board:
        if (!inGame) return;
        // Once they have cleared the board, nothing may undo it.
        if (theyReady_ && view_.theirs.orangeLeft == 0) return;
        if (Forfeited(view_.theirs)) return;
        view_.theirs = m.board;
        view_.theirs.ballsLeft = std::max(0, m.board.ballsLeft);
        view_.theirs.orangeLeft = std::max(0, m.board.orangeLeft);
        Resolve(view_, actions_, meOut_, theyOut_);
        return;

    case MsgType::Attack: {
        if (view_.phase != Phase::Playing || meOut_) return;
        if (m.seq <= lastSeqSeen_) return; // duplicate, or older than one we already took
        lastSeqSeen_ = m.seq;
        const int count = std::min<int>(m.count, kMaxAttack);
        view_.incoming = std::min(view_.incoming + count, kMaxQueued);
        if (count > 0) actions_.notices.push_back("Incoming: " + std::to_string(view_.incoming));
        return;
    }

    case MsgType::Finished:
        if (!inGame) return;
        view_.theirs.orangeLeft = 0;
        Resolve(view_, actions_, meOut_, theyOut_);
        return;

    case MsgType::OutOfBalls:
        if (!inGame || theyOut_) return;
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
        if (theyOut_ || view_.theirs.orangeLeft == 0) return; // their result was already in
        view_.theirs.ballsLeft = kForfeited;
        Resolve(view_, actions_, meOut_, theyOut_);
        return;

    case MsgType::Rematch:
        if (!IsOver(view_.phase) || theyRematch_) return;
        theyRematch_ = true;
        if (!meRematch_) {
            actions_.notices.push_back(view_.theirName + " wants a rematch");
        } else if (view_.isHost) {
            LevelRef next = actions_.level;
            next.seed = next.seed * 1664525u + 1013904223u;
            HostStart(next);
        }
        return;

    case MsgType::Bye:
        OnDisconnected();
        return;

    case MsgType::Ping:
    case MsgType::Pong:
        return;
    }
}

MatchActions Match::TakeActions() {
    MatchActions out = std::move(actions_);
    actions_ = MatchActions();
    actions_.level = out.level; // remembered for a rematch
    return out;
}

} // namespace pvp
