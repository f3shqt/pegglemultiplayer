// PeggleBot: a practice opponent for testing the 1v1 mod alone.
//
// It uses the mod's own network and match code, but has no Peggle: its shots
// are simulated on a copy of the board the real player sends after Start.
//
// Load order: Match::OnLevelLoaded sends Board and then Ready without waiting
// for the opponent, so the real mod always sends its board and waiting for it
// is safe. Two bots would wait for each other forever, so a bot that sees no
// board within --wait seconds makes up its own (--generate does so at once).
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "../src/pvp.h"

namespace pvp {
std::unique_ptr<INet> CreateNetForTest(uint32_t pingMs, uint32_t silenceMs, uint32_t handshakeMs);
}

using namespace pvp;
using Clock = std::chrono::steady_clock;

static volatile LONG g_stop = 0;
static BOOL WINAPI OnCtrl(DWORD) { InterlockedExchange(&g_stop, 1); return TRUE; }

struct Skill { const char* name; double hits, spread, aim, orangePull; };
static const Skill kSkills[] = {
    {"weak", 5, 2.5, 0.35, 1.0},
    {"normal", 8, 4.0, 0.60, 0.8},
    {"strong", 12, 6.0, 0.85, 0.55},
};

struct Options {
    bool host = false, loopback = false, generate = false;
    std::string address = "127.0.0.1", name = "PeggleBot";
    uint16_t port = kDefaultPort;
    double speed = 8, wait = 20;
    const Skill* skill = &kSkills[1];
    uint32_t seed = 0;
    int games = 0;              // 0 = play until stopped
    LevelRef level;             // only used with --host
};

static void Say(const char* format, ...) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    printf("%02u:%02u:%02u  ", t.wHour, t.wMinute, t.wSecond);
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    putchar('\n');
    fflush(stdout);
}

static int Count(const BoardState& b, PegType t) {
    return static_cast<int>(std::count_if(b.pegs.begin(), b.pegs.end(),
        [t](const Peg& p) { return p.type == t && !p.cleared; }));
}

static bool IsOver(Phase p) { return p == Phase::Won || p == Phase::Lost || p == Phase::Draw; }

class Bot {
public:
    explicit Bot(const Options& o) : opt_(o), rng_(o.seed) {}

    int Run() {
        Say("%s, %s skill, one shot about every %.3g s, seed %u. Press Ctrl+C to stop.",
            opt_.name.c_str(), opt_.skill->name, opt_.speed, opt_.seed);
        Open();
        while (!g_stop && !done_) {
            Tick();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        if (net_) {
            if (connected_) { Message bye; bye.type = MsgType::Bye; net_->Send(bye); }
            net_->Close();
            std::this_thread::sleep_for(std::chrono::milliseconds(300)); // let Bye go out
        }
        Say("Stopped after %d game(s): %d won, %d lost, %d drawn.", won_ + lost_ + drawn_, won_, lost_, drawn_);
        return exitCode_;
    }

private:
    double Rand(double lo, double hi) { return std::uniform_real_distribution<double>(lo, hi)(rng_); }
    bool Chance(double p) { return Rand(0, 1) < p; }
    static Clock::time_point After(double seconds) {
        return Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
    }

    void Open() {
        net_ = opt_.loopback ? CreateNetForTest(2000, 10000, 5000) : CreateNet();
        connected_ = false;
        loading_ = playing_ = false;
        match_.Begin(opt_.host, opt_.name);
        if (!quiet_) {
            if (opt_.host) Say("Hosting on port %u, waiting for a player...", opt_.port);
            else Say("Joining %s:%u (retrying until the host is up)...", opt_.address.c_str(), opt_.port);
            quiet_ = true;
        }
        if (opt_.host) net_->Host(opt_.port); else net_->Join(opt_.address, opt_.port);
    }

    void Drop(const std::string& why) {
        RecordResult();
        if (connected_) {
            Say("Disconnected: %s", why.empty() ? "the connection ended" : why.c_str());
            quiet_ = false;
        } else if (why != lastError_) {
            Say("Not connected yet: %s", why.c_str());
            lastError_ = why;
        }
        net_->Close();
        net_.reset();
        connected_ = false;
        loading_ = playing_ = false;
        if (opt_.games && finished_ >= opt_.games) { done_ = true; return; }
        retryAt_ = After(2);
    }

    void Tick() {
        if (!net_) {
            if (Clock::now() >= retryAt_) Open();
            return;
        }
        const NetState state = net_->State();
        if (state == NetState::Connected && !connected_) {
            connected_ = true;
            lastError_.clear();
            Say("Connected.");
            match_.OnConnected();
            Apply();
        }
        Message m;
        while (net_->Poll(m)) {
            Handle(m);
            if (done_) return;
            m = Message();
        }
        if (connected_ && match_.View().phase == Phase::Disconnected) { Drop("the other player left"); return; }
        if (state == NetState::Failed || state == NetState::Closed) {
            if (connected_) match_.OnDisconnected();
            Drop(net_->Error());
            return;
        }
        if (!connected_) return;

        if (opt_.host && match_.View().phase == Phase::Lobby) {
            LevelRef level = opt_.level;
            level.seed = rng_();
            match_.HostStart(level);
            Apply();
        }
        if (match_.View().phase != Phase::Loading) loading_ = false; // the other side called it off
        if (loading_ && (opt_.generate || Clock::now() >= loadDeadline_)) {
            if (!opt_.generate) Say("No board arrived from the other player, so the bot made one up.");
            board_ = MakeBoard();
            Loaded("generated");
        }
        if (match_.View().phase == Phase::Playing && playing_ && !out_ && Clock::now() >= nextShot_) Shoot();
        AfterGame();
    }

    void Handle(const Message& m) {
        const int incomingBefore = match_.View().incoming;
        match_.OnMessage(m);
        const MatchView& v = match_.View();
        switch (m.type) {
        case MsgType::Hello:
            if (m.version != kProtocolVersion) {
                Say("The other player has a different mod version (theirs %u, ours %u).", m.version, kProtocolVersion);
                exitCode_ = 2;
                Apply();
                done_ = true;
                return;
            }
            Say("Opponent: %s", v.theirName.c_str());
            break;
        case MsgType::Attack:
            if (v.incoming != incomingBefore)
                Say("  Attack received: +%u orange (%d waiting)", m.count, v.incoming);
            break;
        case MsgType::OutOfBalls:
            Say("  %s is out of balls with %d orange left.", v.theirName.c_str(), v.theirs.orangeLeft);
            break;
        case MsgType::Rematch:
            Say("%s wants a rematch. Accepted.", v.theirName.c_str());
            match_.RequestRematch();
            break;
        case MsgType::Board:
            if (loading_) CopyBoard(m.board);
            break;
        default:
            break;
        }
        Apply();
    }

    void CopyBoard(const BoardState& b) {
        const int listed = Count(b, PegType::Orange);
        if (b.pegs.empty() || listed == 0) {
            Say("The other player's board has no %s, so the bot will not copy it.", b.pegs.empty() ? "pegs" : "orange pegs");
            board_ = MakeBoard();
            Loaded("generated");
            return;
        }
        if (listed != b.orangeLeft)
            Say("Warning: that board says %d orange left but lists %d.", b.orangeLeft, listed);
        board_ = b;
        board_.orangeLeft = listed;
        board_.score = 0;
        if (board_.ballsLeft <= 0) {
            Say("Warning: that board says %d balls left. The bot uses 10.", b.ballsLeft);
            board_.ballsLeft = 10;
        }
        Loaded("copied from the other player");
    }

    // Carries out what Match asked for, like Apply in main.cpp.
    void Apply() {
        MatchActions act = match_.TakeActions();
        for (const Message& m : act.send)
            if (net_ && connected_) net_->Send(m);
        if (act.loadLevel) {
            RecordResult();
            loading_ = true;
            playing_ = false;
            out_ = false;
            shots_ = 0;
            loadDeadline_ = After(opt_.wait);
            Say("Level %d-%d started (seed %u).", act.level.stage + 1, act.level.level + 1, act.level.seed);
        }
        if (act.convertBlue > 0) Convert(act.convertBlue);
        ShowResult();
    }

    void Loaded(const char* from) {
        loading_ = false;
        playing_ = true;
        Say("Board %s: %d pegs, %d orange, %d green, %d purple, %d balls.", from, static_cast<int>(board_.pegs.size()),
            board_.orangeLeft, Count(board_, PegType::Green), Count(board_, PegType::Purple), board_.ballsLeft);
        nextShot_ = After(opt_.speed * Rand(0.7, 1.3));
        match_.OnLevelLoaded(board_);
        Apply();
    }

    void Convert(int count) {
        std::vector<Peg*> blue;
        for (Peg& p : board_.pegs)
            if (p.type == PegType::Blue && !p.cleared) blue.push_back(&p);
        std::shuffle(blue.begin(), blue.end(), rng_);
        const int n = std::min<int>(count, static_cast<int>(blue.size()));
        for (int i = 0; i < n; ++i) blue[i]->type = PegType::Orange;
        board_.orangeLeft += n;
        Say("  Attack landed: %d blue turned orange, %d orange left.", n, board_.orangeLeft);
        if (board_.orangeLeft != match_.View().mine.orangeLeft)
            Say("Warning: the match rules expected %d orange left.", match_.View().mine.orangeLeft);
        Message m;                      // show the new colors, like main.cpp
        m.type = MsgType::Board;
        m.board = board_;
        net_->Send(m);
    }

    void Shoot() {
        const Skill& s = *opt_.skill;
        std::vector<Peg*> open, orange;
        for (Peg& p : board_.pegs) {
            if (p.cleared) continue;
            open.push_back(&p);
            if (p.type == PegType::Orange) orange.push_back(&p);
        }
        double want = std::normal_distribution<double>(s.hits, s.spread)(rng_);
        if (Chance(0.08)) want *= 2;    // the odd great shot
        const int hits = std::clamp(static_cast<int>(std::lround(want)), 0, static_cast<int>(open.size()));

        // Start at an aimed or random peg, then bounce between nearby ones.
        ShotResult r;
        long base = 0;
        Peg* at = nullptr;
        for (int i = 0; i < hits; ++i) {
            Peg* next = nullptr;
            if (!at) {
                std::vector<Peg*>& from = !orange.empty() && Chance(s.aim) ? orange : open;
                next = from[rng_() % from.size()];
            } else {
                double best = 1e30;
                for (Peg* p : open) {
                    if (p->cleared) continue;
                    const double d = std::hypot(p->x - at->x, p->y - at->y) * Rand(0.6, 1.4) *
                                     (p->type == PegType::Orange ? s.orangePull : 1.0);
                    if (d < best) { best = d; next = p; }
                }
            }
            next->cleared = true;
            at = next;
            ++r.pegsHit;
            if (next->type == PegType::Orange) { ++r.orangeHit; base += 100; }
            else if (next->type == PegType::Purple) base += 500;
            else base += 10;
            if (next->type == PegType::Green) r.greenHit = true;
        }
        const int left = Count(board_, PegType::Orange);
        const int multiplier = left > 15 ? 1 : left > 10 ? 2 : left > 6 ? 3 : left > 3 ? 5 : 10;
        const bool freeBall = Chance(0.15);
        board_.orangeLeft = left;
        board_.score += static_cast<int>(base * multiplier * std::max(1, r.pegsHit));
        if (!freeBall) --board_.ballsLeft;
        MovePurple();

        r.after = board_;
        ++shots_;
        Say("  Shot %d: %d pegs, %d orange%s%s. %d orange and %d balls left, score %d.", shots_, r.pegsHit, r.orangeHit,
            r.greenHit ? ", green" : "", freeBall ? ", free ball" : "", board_.orangeLeft, board_.ballsLeft, board_.score);

        const int sentBefore = match_.View().sentTotal, waiting = match_.View().incoming;
        match_.OnShotFinished(r);
        const MatchView& v = match_.View();
        if (r.greenHit && waiting > 0 && !IsOver(v.phase)) Say("  Green peg blocked %d incoming.", waiting);
        if (v.sentTotal > sentBefore) Say("  Attack sent: %d", v.sentTotal - sentBefore);
        Apply();
        if (board_.orangeLeft == 0) {
            match_.OnBoardCleared();
            Apply();
        } else if (board_.ballsLeft <= 0) {
            out_ = true;
            match_.OnOutOfBalls();
            if (!IsOver(match_.View().phase)) Say("  Bot is out of balls, waiting for %s.", v.theirName.c_str());
            Apply();
        }
        nextShot_ = After(opt_.speed * Rand(0.7, 1.3));
    }

    void MovePurple() {
        std::vector<Peg*> blue;
        for (Peg& p : board_.pegs) {
            if (p.cleared) continue;
            if (p.type == PegType::Purple) p.type = PegType::Blue;
            if (p.type == PegType::Blue) blue.push_back(&p);
        }
        if (!blue.empty()) blue[rng_() % blue.size()]->type = PegType::Purple;
    }

    BoardState MakeBoard() {
        BoardState b;
        for (int row = 0; row < 6; ++row)
            for (int i = 0; i < 16; ++i) {
                Peg p;
                p.id = static_cast<uint16_t>(b.pegs.size());
                p.x = 130.f + i * 36.f + (row % 2) * 18.f;
                p.y = 190.f + row * 55.f + 14.f * std::sin(i * 0.7f + row);
                b.pegs.push_back(p);
            }
        std::vector<size_t> order(b.pegs.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::shuffle(order.begin(), order.end(), rng_);
        for (int i = 0; i < 28; ++i)
            b.pegs[order[i]].type = i < 25 ? PegType::Orange : i < 27 ? PegType::Green : PegType::Purple;
        b.orangeLeft = 25;
        b.ballsLeft = 10;
        return b;
    }

    // A result can be corrected once if both sides cleared at the same moment,
    // so it is counted only when the game is left behind.
    void ShowResult() {
        const MatchView& v = match_.View();
        if (!IsOver(v.phase) || v.phase == shown_) return;
        const std::string who = v.phase == Phase::Won ? "the bot wins"
                              : v.phase == Phase::Lost ? v.theirName + " wins" : "draw";
        Say("%s: %s. Orange left: bot %d, %s %d. Score: bot %d, %s %d.",
            shown_ == Phase::Offline ? "Result" : "Result corrected", who.c_str(), v.mine.orangeLeft,
            v.theirName.c_str(), v.theirs.orangeLeft, v.mine.score, v.theirName.c_str(), v.theirs.score);
        if (shown_ == Phase::Offline) { ++finished_; overAt_ = After(0.5); askedRematch_ = false; }
        shown_ = v.phase;
        playing_ = false;
    }

    void RecordResult() {
        if (shown_ == Phase::Won) ++won_;
        else if (shown_ == Phase::Lost) ++lost_;
        else if (shown_ == Phase::Draw) ++drawn_;
        shown_ = Phase::Offline;
    }

    void AfterGame() { // only with --games: keep going without a person
        if (!opt_.games || !IsOver(match_.View().phase) || Clock::now() < overAt_) return;
        if (finished_ >= opt_.games) { RecordResult(); done_ = true; return; }
        if (askedRematch_) return;
        askedRematch_ = true;
        match_.RequestRematch();
        Apply();
    }

    Options opt_;
    std::mt19937 rng_;
    std::unique_ptr<INet> net_;
    Match match_;
    BoardState board_;
    std::string lastError_;
    Clock::time_point retryAt_, loadDeadline_, nextShot_, overAt_;
    Phase shown_ = Phase::Offline;
    bool connected_ = false, loading_ = false, playing_ = false, out_ = false;
    bool quiet_ = false, done_ = false, askedRematch_ = false;
    int shots_ = 0, finished_ = 0, won_ = 0, lost_ = 0, drawn_ = 0, exitCode_ = 0;
};

static int Usage(const char* problem) {
    if (problem) printf("%s\n\n", problem);
    printf("PeggleBot: a practice opponent for the Peggle 1v1 mod.\n\n"
           "In Peggle press F8 and choose Host, run PeggleBot, then choose Start.\n\n"
           "  --address A     host to join (default 127.0.0.1)\n"
           "  --port N        port (default %u)\n"
           "  --name NAME     up to 24 characters\n"
           "  --speed S       seconds between shots (default 8)\n"
           "  --skill K       weak, normal or strong (default normal)\n"
           "  --seed N        repeat the same bot choices\n"
           "  --host          listen instead of joining, and start matches itself\n"
           "  --level S-L     level to start with --host (default 1-1)\n"
           "  --wait S        seconds to wait for the other board (default 20)\n"
           "  --games N       play N games in a row, then exit\n"
           "  --generate      make up a board instead of copying one\n"
           "  --loopback      with --host, accept only this PC\n", kDefaultPort);
    return problem ? 64 : 0;
}

int main(int argc, char** argv) {
    Options o;
    o.seed = std::random_device{}();
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--help" || a == "-h") return Usage(nullptr);
        if (a == "--host") { o.host = true; continue; }
        if (a == "--loopback") { o.loopback = true; continue; }
        if (a == "--generate") { o.generate = true; continue; }
        if (i + 1 >= argc) return Usage(("Unknown option or missing value: " + a).c_str());
        const std::string v = argv[++i];
        char* end = nullptr;
        const double n = strtod(v.c_str(), &end);
        const bool number = !v.empty() && *end == 0 && std::isfinite(n) && n >= 0;
        if (a == "--address" && !v.empty()) o.address = v;
        else if (a == "--name" && !v.empty()) o.name = v.substr(0, 24);
        else if (a == "--port" && number && n >= 1 && n <= 65535) o.port = static_cast<uint16_t>(n);
        else if (a == "--speed" && number && n <= 3600) o.speed = n;
        else if (a == "--wait" && number && n <= 3600) o.wait = n;
        else if (a == "--games" && number && n <= 1000000) o.games = static_cast<int>(n);
        else if (a == "--seed" && number && n <= 4294967295.0) o.seed = static_cast<uint32_t>(n);
        else if (a == "--level" && sscanf_s(v.c_str(), "%d-%d", &o.level.stage, &o.level.level) == 2 &&
                 o.level.stage >= 1 && o.level.stage <= 11 && o.level.level >= 1 && o.level.level <= 5) {
            --o.level.stage;
            --o.level.level;
        } else if (a == "--skill") {
            const Skill* found = nullptr;
            for (const Skill& s : kSkills) if (v == s.name) found = &s;
            if (!found) return Usage("--skill must be weak, normal or strong.");
            o.skill = found;
        } else return Usage(("Bad option or value: " + a + " " + v).c_str());
    }
    SetConsoleCtrlHandler(OnCtrl, TRUE);
    return Bot(o).Run();
}
