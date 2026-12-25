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
// The caller should report a finished shot in this order:
//   OnShotFinished, then OnBoardCleared or OnOutOfBalls.
// Other orders still agree on both sides, but may use the score and orange
// count from before that last shot.
#include "pvp.h"

#include <algorithm>
#include <utility>

namespace pvp {
namespace {

// Numbers: a level has 25 orange pegs and 10 balls, so a player has to clear
// about 2.5 orange per ball. An ordinary shot (under 12 pegs) sends nothing;
// a strong one sends 1-3 and only an exceptional one sends the cap of 4. No
// more than 4 land per shot taken, and no more than 8 can wait, so a fast or
// lucky opponent cannot bury someone who is still playing.
constexpr int kMaxAttack = 4;
constexpr int kMaxLandingPerShot = 4;
constexpr int kMaxQueued = 8;

constexpr size_t kMaxName = 24;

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
    if (v.phase != Phase::Playing && !IsOver(v.phase)) return;

    const bool iCleared = v.mine.orangeLeft == 0;
    const bool theyCleared = v.theirs.orangeLeft == 0;
    Phase result;
    if (iCleared && theyCleared) {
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
    a.notices.push_back(result == Phase::Won    ? "You win!"
                        : result == Phase::Lost ? v.theirName + " wins!"
                                                : "Draw!");
}

} // namespace

int Match::AttackFor(int pegsHit, int orangeHit) {
    int n = pegsHit >= 30 ? 4 : pegsHit >= 22 ? 3 : pegsHit >= 16 ? 2 : pegsHit >= 12 ? 1 : 0;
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
        if (view_.phase != Phase::Loading || theyReady_) return;
        theyReady_ = true;
        if (meReady_) {
            view_.phase = Phase::Playing;
            actions_.notices.push_back("Go!");
            Resolve(view_, actions_, meOut_, theyOut_);
        }
        return;

    case MsgType::Board:
        if (!inGame) return;
        // Once they have cleared the board, nothing may undo it.
        if (view_.phase != Phase::Loading && view_.theirs.orangeLeft == 0) return;
        view_.theirs = m.board;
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
