// Two whole Duel mods play each other: the real menu, glue, match, messages and connection, with
// a simulated Duel in place of Peggle (duel_side.h). Everything starts with a key or a click on a
// text that the player sees. Between the two is a relay on this PC that can hold bytes back or
// cut the line. One frame is 10 ms of game time and takes at least 0.12 ms.
//
//   test_duel_online <duel_side.dll>
//   test_duel_online <duel_side.dll of the host> with <that of the joiner> ...      two versions that must play together
//
// At the end this program itself is an older mod that one of them meets. Ports come from Windows;
// nothing listens outside this PC and no window is shown.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "../src/duel.h"
#include "duel_side.h"
#define POOL_TRACE_TEST
#include "../tools/pool_trace_diff.cpp"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <sstream>

using namespace pvp;
using P = duel::Phase;
using E = duel::End;

static int g_checks = 0, g_failed = 0;
static const char* g_test = "";
#define CHECK(c) do { ++g_checks; if (!(c) && ++g_failed <= 40) std::printf("  FAILED line %d (%s): %s\n", __LINE__, g_test, #c); } while (0)

static double Ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// ---------------------------------------------------------------- the line between the two
static SOCKET Listen(uint16_t& port) {      // on a free port; port 0 asks for one
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int n = sizeof a;
    if (bind(s, reinterpret_cast<sockaddr*>(&a), n) || getsockname(s, reinterpret_cast<sockaddr*>(&a), &n) || listen(s, 1)) return INVALID_SOCKET;
    port = ntohs(a.sin_port);
    return s;
}
static uint16_t FreePort() { uint16_t p = 0; closesocket(Listen(p)); return p; }

class Relay {
public:
    int delay = 0;                          // frames
    long carried = 0;
    bool Open(uint16_t to) { to_ = to; door_ = Listen(port); return door_ != INVALID_SOCKET && NonBlocking(door_); }
    void Pump(int now) {
        const SOCKET in = accept(door_, nullptr, nullptr);
        if (in != INVALID_SOCKET) {
            Cut();
            sockaddr_in a{};
            a.sin_family = AF_INET;
            a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            a.sin_port = htons(to_);
            const SOCKET out = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (connect(out, reinterpret_cast<sockaddr*>(&a), sizeof a)) { closesocket(in); closesocket(out); return; }
            const int on = 1;
            for (SOCKET s : {in, out}) { NonBlocking(s); setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof on); }
            way_[0].from = way_[1].to = in;
            way_[0].to = way_[1].from = out;
        }
        for (Way& w : way_) if (w.from != INVALID_SOCKET && !Move(w, now)) { Cut(); return; }
        if (way_[0].closed && way_[1].closed) Cut();
    }
    void Cut() {                            // both sides lose the other without a word
        for (SOCKET s : {way_[0].from, way_[0].to}) if (s != INVALID_SOCKET) closesocket(s);
        way_[0] = way_[1] = Way();
    }
    uint16_t port = 0;
private:
    struct Part { int due; std::vector<char> bytes; };
    struct Way { SOCKET from = INVALID_SOCKET, to = INVALID_SOCKET; std::deque<Part> parts; bool ended = false, closed = false; };
    static bool NonBlocking(SOCKET s) { u_long on = 1; return ioctlsocket(s, FIONBIO, &on) == 0; }
    static bool Later() { return WSAGetLastError() == WSAEWOULDBLOCK; }
    bool Move(Way& w, int now) {
        char buf[16384];
        while (!w.ended) {
            const int n = recv(w.from, buf, sizeof buf, 0);
            if (n < 0) { if (Later()) break; return false; }
            if (n == 0) w.ended = true;
            else { w.parts.push_back({now + delay, std::vector<char>(buf, buf + n)}); carried += n; }
        }
        while (!w.parts.empty() && w.parts.front().due <= now) {
            std::vector<char>& b = w.parts.front().bytes;
            const int n = send(w.to, b.data(), static_cast<int>(b.size()), 0);
            if (n < 0) return Later();
            b.erase(b.begin(), b.begin() + n);
            if (b.empty()) w.parts.pop_front();
        }
        if (w.ended && w.parts.empty() && !w.closed) { w.closed = true; shutdown(w.to, SD_SEND); }
        return true;
    }
    SOCKET door_ = INVALID_SOCKET;
    uint16_t to_ = 0;
    Way way_[2];
};

// ---------------------------------------------------------------- the two players
static ISide* g_side[2];                    // 0 hosts
static SideState g_now[2];
static Relay g_relay;
static uint16_t g_hostPort = 0;
static int g_frame = 0;
static bool g_only[2] = {true, true};       // which sides run

// The board of each side as it enters each turn. Both must be the same, whatever happened.
struct Marks { std::map<int, SideBoard> side[2]; };
static std::map<uint32_t, Marks> g_games;   // by the seed of the level, which is new for each game
static int g_turns = 0, g_twice = 0;        // turns compared; how often a player had two in a row

static P PhaseOf(int i) { return P(g_now[i].phase); }
static bool Playing(int i) { return PhaseOf(i) == P::MyTurn || PhaseOf(i) == P::TheirTurn || PhaseOf(i) == P::Settling; }
static bool Both(P p) { return PhaseOf(0) == p && PhaseOf(1) == p; }

static void Watch(int i) {
    const SideState& s = g_now[i];
    static bool told = false;
    if (!told && (s.misuse[0] || s.late || s.off)) {
        told = true;
        CHECK(!s.off);
        CHECK(!s.late);
        CHECK(!s.misuse[0]);
        std::printf("  side %d: %s\n", i, s.misuse);
    }
    if (PhaseOf(i) != P::MyTurn && PhaseOf(i) != P::TheirTurn) return;
    if (s.flying && s.shotFrom.turn != s.turn) return;
    Marks& m = g_games[s.seed];
    if (m.side[i].count(s.turn)) return;
    SideBoard& a = m.side[i][s.turn];
    a = {s.turn, s.boardShooter, {s.boardPoints[0], s.boardPoints[1]}, {s.boardBalls[0], s.boardBalls[1]}, s.hash};
    if (s.flying) a = s.shotFrom;           // shot in the frame that began the turn
    bool ok = s.shooter == a.shooter && (PhaseOf(i) == P::MyTurn) == (s.shooter == s.me) && s.me == i &&
              s.turn == static_cast<int>(m.side[i].size());
    if (s.turn > 1) for (int p = 0; p < 2; ++p) ok = ok && s.points[p] == a.points[p] && s.balls[p] == a.balls[p];
    CHECK(ok);                              // what the player reads is what is on the board
    if (i == 0 && s.turn > 1 && m.side[0].count(s.turn - 1)) g_twice += m.side[0][s.turn - 1].shooter == s.shooter;
    const auto it = m.side[1 - i].find(s.turn);
    if (it == m.side[1 - i].end()) return;
    const SideBoard& b = it->second;
    const bool same = a.hash == b.hash && a.shooter == b.shooter && !std::memcmp(a.points, b.points, sizeof a.points) &&
                      !std::memcmp(a.balls, b.balls, sizeof a.balls);
    CHECK(same);
    ++g_turns;
}

static void Frame() {
    static double due = 0;
    ++g_frame;
    g_relay.Pump(g_frame);
    for (int i = 0; i < 2; ++i) {
        if (!g_only[i]) continue;
        g_side[i]->Frame();
        g_side[i]->Get(g_now[i]);
        Watch(i);
    }
    CHECK(!(PhaseOf(0) == P::MyTurn && PhaseOf(1) == P::MyTurn && g_now[0].seed == g_now[1].seed));
    while (Ms() < due) YieldProcessor();    // SwitchToThread can take 40 ms on a busy PC
    due = Ms() + 0.12;
}
static void Frames(int n) { for (int i = 0; i < n; ++i) Frame(); }
static void Real(double ms) { for (const double end = Ms() + ms; Ms() < end;) Frame(); }

static void Tell() {
    static const char* const names[] = {"Offline", "Waiting", "Lobby", "Loading", "MyTurn", "TheirTurn", "Settling", "Over", "Ended", "Pool"};
    for (int i = 0; i < 2; ++i) {
        const SideState& s = g_now[i];
        std::printf("    side %d: %s, turn %d, shooter %d (board %d), %d:%d, net %d, setup %u, agreed %d %d, flying %d, locked %d, on screen %d, '%s'\n",
                    i, names[s.phase], s.turn, s.shooter, s.boardShooter, s.points[0], s.points[1], s.net, s.id, s.iAgreed, s.theyAgreed,
                    s.flying, s.locked, s.onScreen, s.endText);
        char text[128];
        if (s.table) std::printf("    pool: turn %d, mine %d, rolling %d, over %d, winner %d, differences %d, '%s'\n", s.turns, s.mine, s.rolling, s.tableOver, s.tableWinner, s.differences, s.ended);
        std::printf("     ");
        for (int k = 0; g_side[i]->Text(k, text, sizeof text); ++k) std::printf(" [%s]", text);
        std::printf("\n");
    }
}
static bool Until(const std::function<bool()>& done, const char* what, double ms = 8000) {
    // On a busy PC the frames come slower. Then the time alone is not up yet.
    const double end = Ms() + ms;
    const int frames = g_frame + int(4 * ms);
    while (!done() && (Ms() < end || g_frame < frames)) Frame();
    if (done()) return true;
    ++g_checks;
    if (++g_failed > 40) return false;
    std::printf("  FAILED (%s): waited in vain for %s\n", g_test, what);
    Tell();
    return false;
}
#define UNTIL(c) Until([&] { return (c); }, #c)

static bool Click(int i, const char* label) {
    int x, y;
    if (!g_side[i]->Find(label, x, y)) return false;
    g_side[i]->Click(x, y);
    return true;
}
// A new screen takes no clicks for a moment, so this tries again, as a person would.
static bool Press(int i, std::initializer_list<const char*> labels, const std::function<bool()>& done) {
    return Until([&] {
        if (done()) return true;
        for (const char* l : labels) if (Click(i, l)) break;
        Real(20);
        return done();
    }, *labels.begin());
}
static bool ClickAgree(int i) { return Click(i, "Play pool") || Click(i, "Play Duel") || Click(i, "Ready to play") || Click(i, "Next level") || Click(i, "Play again") || Click(i, "Next game"); }
static bool Agree(int i) {
    return Press(i, {"Ready to play", "Next level", "Next game", "Play again", "Play pool", "Play Duel"}, [&] { return g_now[i].iAgreed || PhaseOf(i) == P::Pool || (PhaseOf(i) >= P::Loading && PhaseOf(i) <= P::Settling); });
}
static void Fill(int i, const char* label, int dx, int dy, const std::string& text) {
    int x = 0, y = 0;
    CHECK(g_side[i]->Find(label, x, y));
    x -= static_cast<int>(std::strlen(label)) * 5 / 2;  // where the label begins
    g_side[i]->Click(x + dx, y + dy);
    g_side[i]->Key(VK_DELETE);
    g_side[i]->Type(text.c_str());
    Frame();
}
static void ConnectScreen(int i) {
    Until([&] {
        if (g_side[i]->Shows("You host")) return true;
        g_side[i]->Key(VK_F8);
        Frames(3);
        return g_side[i]->Shows("You host");
    }, "the menu");
    Real(420);                              // a menu that was just opened takes no clicks
}

static std::string g_code;
static void ReadCode() {
    char text[128];
    g_code.clear();
    for (int k = 0; g_side[0]->Text(k, text, sizeof text); ++k)
        if (std::strlen(text) == 5 && FormatJoinCode(text) == text) g_code = text;
    CHECK(g_code.size() == 5);
}
// The same through the real lobby server (tests/lobby/test_games.py starts it). g_relay is between
// it and one of the two, so the line can be cut on either side.
static int g_lobby = 0;                     // its port; 0: directly
static bool g_cutCreator = false;
static bool g_hidden = false, g_open = false;   // not in the public list; without a password
static const char kLobbyName[] = "Zebra Lobby", kLobbyPassword[] = "Quokka-77";
static bool ShowsMenu(int i) { return g_side[i]->Shows("You host") || g_side[i]->Shows("Lobby name"); }
static bool LobbyPage(int i, const char* button) {
    return Until([&] {
        if (g_side[i]->Shows("Lobby name")) return true;
        if (!Click(i, button)) g_side[i]->Key(VK_F8);
        Real(60);
        return g_side[i]->Shows("Lobby name");
    }, button);
}
static bool ConnectLobby(bool typeAll) {
    static const char* const button[2] = {"Create lobby", "Join lobby"};
    for (int i = 0; i < 2; ++i) {
        if (typeAll) { ConnectScreen(i); Fill(i, "Name", 70, 0, i ? "Robert" : "Annabel"); }
        if (!LobbyPage(i, button[i])) return false;
        Real(420);
        if (!typeAll) continue;             // it kept everything
        Fill(i, "Server", 110, 0, "127.0.0.1:" + std::to_string((i == 0) == g_cutCreator ? int(g_relay.port) : g_lobby));
        if (i == 0) CHECK(!g_side[0]->Shows("Annabel"));                // the name that is offered for the list
        Fill(i, "Lobby name", 110, 0, i ? "zebra  LOBBY" : kLobbyName);
        if (i || !g_open) Fill(i, "Password", 110, 0, i ? "Wrong one" : kLobbyPassword);
        if (i == 0 && g_hidden && !Press(0, {"Show in the list: on"}, [] { return g_side[0]->Shows("Show in the list: off"); })) return false;
        if (i == 0 && g_open && !Press(0, {"Password: on"}, [] { return g_side[0]->Shows("can join!"); })) return false;
    }
    const auto listening = [] { return g_now[0].net == int(NetState::Listening); };
    const auto gone = [] { return g_now[1].net != int(NetState::Idle) && g_now[1].phase != int(P::Offline); };
    if (typeAll) {                          // Robert comes too early, and then with a wrong password
        if (!Press(1, {"Join lobby"}, [] { return g_side[1]->Shows("There is no lobby"); })) return false;
        if (!Press(0, {"Create lobby"}, listening)) return false;
        if (!Press(1, {"Join lobby"}, [] { return g_side[1]->Shows(g_open ? "This lobby has no password." : "Wrong password."); })) return false;
        if (!g_open) CHECK(UNTIL(g_side[0]->Shows("Wrong passwords so far: 1")) && g_now[0].phase == int(P::Waiting));
        Real(420);
        // The list comes by itself, and tells of this lobby only if its host wants that
        if (g_hidden) CHECK(UNTIL(g_side[1]->Shows("No lobbies right now.")) && !g_side[1]->Shows("1 lobby"));
        else CHECK(UNTIL(g_side[1]->Shows("1 lobby") && g_side[1]->Shows("zebra lobby") && g_side[1]->Shows("Not chosen yet") && g_side[1]->Shows(g_open ? "No" : "Yes") && g_side[1]->Shows("1/2")));
        if (!g_hidden) CHECK(Click(1, "zebra lobby"));                  // takes the password away if there is none
        Frame();
        if (!g_open) Fill(1, "Password", 110, 0, kLobbyPassword);
        else if (g_hidden) Fill(1, "Password", 110, 0, "");
        else CHECK(g_side[1]->Shows("This lobby has none"));
    } else if (!Press(0, {"Create lobby"}, listening)) return false;
    return Press(1, {"Join lobby"}, gone) && UNTIL(Both(P::Lobby));
}
// From the menu to the lobby.
static bool Connect(bool typeAll) {
    if (g_lobby) return ConnectLobby(typeAll);
    ConnectScreen(0);
    ConnectScreen(1);
    if (typeAll) {
        Fill(0, "Name", 70, 0, "Annabel");
        Fill(0, "Your port", 140, 0, std::to_string(g_hostPort));
    }
    if (!Press(0, {"Host"}, [] { return g_now[0].net == int(NetState::Listening); })) return false;
    Frame();
    if (typeAll) {
        ReadCode();                         // Annabel reads it out, Robert types it
        Fill(1, "Name", 70, 0, "Robert");
        Fill(1, "Code", 70, 0, g_code);
        Fill(1, "Friend's address", 10, 22, "127.0.0.1:" + std::to_string(g_relay.port));
    }
    return Press(1, {"Join"}, [] { return g_now[1].net != int(NetState::Idle) && g_now[1].phase != int(P::Offline); }) &&
           UNTIL(Both(P::Lobby));
}

static bool StartGame() {
    const int before[2] = {g_now[0].starts, g_now[1].starts};
    if (!Agree(1) || !Agree(0)) return false;
    if (!UNTIL(Playing(0) && Playing(1) && g_now[0].seed == g_now[1].seed)) return false;
    for (int i = 0; i < 2; ++i) CHECK(g_now[i].starts == before[i] + 1 && g_now[i].onScreen);
    CHECK(g_now[0].id == g_now[1].id && g_now[0].seed && g_now[0].startedStage == g_now[1].startedStage &&
          g_now[0].startedLevel == g_now[1].startedLevel && !std::memcmp(g_now[0].startedRules, g_now[1].startedRules, 16) &&
          !std::memcmp(g_now[0].startedCharacter, g_now[1].startedCharacter, sizeof(int[2])));
    for (const SideState& s : g_now) CHECK(!std::strcmp(s.names[0], "Annabel") && !std::strcmp(s.names[1], "Robert"));
    return true;
}
static int g_repairs = 0;
// To the result. Returns how many boards had to be repaired.
static int PlayOut() {
    if (!Until([] { return Both(P::Over); }, "the end of the game", 15000)) return -1;
    const SideState &a = g_now[0], &b = g_now[1];
    CHECK(a.over && b.over && a.onScreen && b.onScreen);
    CHECK(a.winner == b.winner && !std::memcmp(a.points, b.points, sizeof a.points) && !std::memcmp(a.wins, b.wins, sizeof a.wins));
    CHECK(a.winner == (a.points[0] == a.points[1] ? -1 : a.points[0] > a.points[1] ? 0 : 1));
    for (const SideState& s : g_now) CHECK(!std::memcmp(s.boardPoints, s.points, sizeof s.points));  // also behind the result
    CHECK(a.hash == b.hash);
    CHECK(g_games[a.seed].side[0].size() == g_games[b.seed].side[1].size() && g_games[a.seed].side[0].size() >= 2);
    Real(750);
    CHECK(a.toWin == b.toWin && !std::memcmp(a.series, b.series, sizeof a.series));
    const bool match = a.toWin > 1 && a.winner >= 0 && a.series[a.winner] >= a.toWin;
    CHECK(g_side[0]->Shows(a.winner < 0 ? "It's a tie!" : a.winner == 0 ? match ? "You win the match!" : "You win!" : match ? "Robert wins the match!" : "Robert wins!"));
    CHECK(g_side[1]->Shows(a.winner < 0 ? "It's a tie!" : a.winner == 1 ? match ? "You win the match!" : "You win!" : match ? "Annabel wins the match!" : "Annabel wins!"));
    g_repairs += a.repairs + b.repairs;
    return a.repairs + b.repairs;
}
static void NextGame(const std::function<void(SideRules&, int)>& set) {
    static uint32_t seed = 100;
    SideRules r[2];
    ++seed;
    for (int i = 0; i < 2; ++i) {
        r[i].board = seed;
        r[i].seed = seed * 2 + i;
        r[i].presses = 60;
        if (set) set(r[i], i);
        g_side[i]->Play(r[i]);
    }
}

// ---------------------------------------------------------------- whole games
static void TestGames() {
    NextGame(nullptr);
    if (!Connect(true)) return;
    CHECK(g_side[0]->Shows("Annabel (you)") && g_side[0]->Shows("Robert") && g_side[1]->Shows("Robert (you)") && g_side[1]->Shows("Annabel"));
    if (!StartGame()) return;
    CHECK(PlayOut() == 0);                  // equal games need no repair, although the seeds are only sent
    const int level = g_now[0].startedLevel, stage = g_now[0].startedStage;

    // The rematch, with everything changed in the lobby, while Robert was already ready.
    CHECK(Agree(1));
    UNTIL(g_now[0].theyAgreed);
    CHECK(Press(0, {"Change"}, [] { return g_side[0]->Shows("First shot"); }));
    Real(420);
    CHECK(Click(0, "Level >") && ClickAgree(0));    // both in one frame
    UNTIL(g_now[0].iAgreed && g_now[1].level == level + 1);
    Frames(300);
    CHECK(Both(P::Over) && g_now[0].iAgreed && !g_now[0].theyAgreed && !g_now[1].iAgreed && g_now[1].theyAgreed);
    CHECK(Click(0, "Robert") && Click(0, "In order"));
    UNTIL(g_now[1].first == 1 && g_now[1].inOrder);
    CHECK(!g_now[0].iAgreed && !g_now[1].theyAgreed);
    CHECK(Press(1, {"Change"}, [] { return g_side[1]->Shows("Your character"); }));
    Real(420);
    CHECK(Click(1, "Next >"));
    UNTIL(g_now[0].character[1] == 1 && g_now[1].character[1] == 1);
    CHECK(ClickAgree(0) && Click(0, "Level >"));    // the other way round: not ready
    UNTIL(g_now[1].level == level + 2);
    Frames(50);
    CHECK(!g_now[0].iAgreed && !g_now[1].theyAgreed);
    NextGame(nullptr);
    if (!StartGame()) return;
    CHECK(g_now[0].startedLevel == level + 2 && g_now[0].startedStage == stage && g_now[1].startedCharacter[1] == 1);
    CHECK(g_games[g_now[0].seed].side[0][1].shooter == 1);
    CHECK(PlayOut() == 0);

    std::printf("  in order: the next level without choosing anything\n");
    NextGame(nullptr);
    if (!StartGame()) return;
    CHECK(g_now[0].startedLevel == level + 3 && g_now[1].startedLevel == level + 3);
    CHECK(PlayOut() == 0);
}

static void TestCharacters() {              // Robert goes through all of them and plays with the last
    CHECK(Press(1, {"Change"}, [] { return g_side[1]->Shows("Your character"); }));
    Real(420);
    const struct { int id; const char *name, *power; } all[] = {{0, "Bjorn", "Super Guide"}, {1, "Jimmy Lightning", "Multiball"},
        {2, "Kat Tut", "Pyramid"}, {3, "Splork", "Space Blast"}, {5, "Renfield", "Spooky Ball"}, {6, "Tula", "Flower Power"}, {8, "Lord Cinderbottom", "Fireball"}};
    int seen = 0;
    for (int i = 0; i < 14; ++i) {
        const int was = g_now[1].character[1];
        CHECK(Click(1, "Next >"));
        if (!UNTIL(g_now[1].character[1] != was && g_now[0].character[1] == g_now[1].character[1])) return;
        Frame();
        for (const auto& c : all) if (c.id == g_now[0].character[1]) { ++seen; CHECK(g_side[1]->Shows(c.name) && g_side[1]->Shows(c.power)); }
    }
    CHECK(seen == 14);
    for (int i = 0; i < 7 && g_now[1].character[1] != 5; ++i) { const int was = g_now[1].character[1]; Click(1, "< Previous"); UNTIL(g_now[1].character[1] != was); }
    UNTIL(g_now[0].character[1] == 5);
    NextGame(nullptr);
    if (!StartGame()) return;
    CHECK(g_now[0].startedCharacter[1] == 5 && PlayOut() == 0);
}

static void TestDelay() {
    for (int delay : {5, 40}) {             // 50 and 400 ms each way
        g_relay.delay = delay;
        NextGame(nullptr);
        if (!StartGame()) return;
        CHECK(PlayOut() == 0);
    }
}

static void TestRepairs() {
    for (int who = 0; who < 3; ++who) {     // the host's game goes wrong, the joiner's, both
        g_relay.delay = who == 1 ? 0 : 8;
        NextGame([&](SideRules& r, int i) { r.drift = who == 2 || who == i ? 1000 : 0; r.startDiffers = i == 1; });
        if (!StartGame()) return;
        const int repairs = PlayOut();
        CHECK(repairs > 3);
        std::printf("  %d boards repaired\n", repairs);
    }
    g_relay.delay = 0;
}

static void TestLastShot() {               // it goes differently on one PC, and its board is not sent
    for (int who = 0; who < 2; ++who) for (int k = 0; k < 2; ++k) {
        g_relay.delay = k * 8;
        NextGame([&](SideRules& r, int i) { r.noEndBoard = true; r.spoil = i == who ? 12345 : 0; });
        if (!StartGame()) return;
        CHECK(PlayOut() == 1);              // PlayOut looks at the scores on both boards
    }
    g_relay.delay = 0;
}

static void TestTwoTurns() {                // a player who gets another turn and clicks at once
    const int before = g_twice;
    for (int k = 0; k < 4; ++k) {
        g_relay.delay = k * 3;
        NextGame([](SideRules& r, int) { r.extraTurns = r.hasty = true; });
        if (!StartGame()) return;
        CHECK(PlayOut() == 0);
    }
    CHECK(g_twice > before);
    g_relay.delay = 0;
}

static void TestGoAgain() {                // the bucket catches every ball: long rows of turns
    int longest = 0, seen[2] = {};
    for (int k = 0; k < 4; ++k) {
        g_relay.delay = k * 4;
        NextGame([&](SideRules& r, int i) { r.bucket = 640; r.hasty = k % 2; r.drift = k == 3 && i == 1 ? 300 : 0; });
        if (!StartGame()) return;
        int turn = 0, row = 0, shooter = -1;
        if (!Until([&] {
            const SideState& s = g_now[0];
            if (Playing(0) && s.turn != turn) {
                CHECK(!s.again || !turn || (s.turn == turn + 1 && s.shooter == shooter));  // it may have begun unseen
                row = s.again ? row + 1 : 0;
                longest = std::max(longest, row);
                turn = s.turn;
                shooter = s.shooter;
            }
            for (int i = 0; i < 2; ++i) {
                if (!Playing(i) || !g_now[i].again) continue;
                const bool said = g_now[i].shooter == i ? g_side[i]->Shows("Bucket! Go again")
                                                        : g_side[i]->Shows(i ? "Bucket! Annabel goes again" : "Bucket! Robert goes again");
                seen[i] += said;
            }
            return Both(P::Over);
        }, "the end of a game with long rows", 20000)) return;
        CHECK((PlayOut() == 0) == (k < 3));
    }
    CHECK(longest >= 5 && seen[0] && seen[1]);
    std::printf("  at most %d goes in a row by the bucket\n", longest);
    g_relay.delay = 0;
}

// The host changes the settings with the mouse; the friend sees each change at once.
static bool Turn(duel::Rule rule, int value) {      // with ">", until the option has this value
    for (int n = 0; n <= duel::kRules[rule].count; ++n) {
        if (duel::kRules[rule].options[g_now[0].rules[rule]].value == value) return UNTIL(!std::memcmp(g_now[1].rules, g_now[0].rules, 16));
        int x, y;
        const char* name = duel::kRules[rule].name;
        if (!g_side[0]->Find(name, x, y)) return false;
        const uint8_t was = g_now[0].rules[rule];
        g_side[0]->Click(x - int(std::strlen(name)) * 5 / 2 + 410, y);      // the button at the right end of its row
        if (!UNTIL(g_now[0].rules[rule] != was)) return false;
    }
    return false;
}
static bool OpenSettings(int i) {
    if (!g_side[i]->Shows("Your character") && !Press(i, {"Change"}, [=] { return g_side[i]->Shows("Your character"); })) return false;
    return Press(i, {g_side[i]->Shows("Duel rules") ? "Duel rules" : "Settings"}, [=] { return g_side[i]->Shows("Missing every orange"); });
}
static void TestSettings() {
    using namespace duel;
    CHECK(OpenSettings(0) && OpenSettings(1));
    CHECK(!g_side[1]->Shows("<") && !g_side[1]->Shows("Normal rules"));     // Robert only looks
    Real(420);
    for (int i = 0; i < kListedRules; ++i) for (int n = 0; n < kRules[i].count; ++n) {     // all the way round
        const int next = (g_now[0].rules[i] + 1) % kRules[i].count;
        const Option& o = kRules[i].options[next];
        if (!Turn(Rule(i), o.value)) { CHECK(!"a setting did not change"); return; }
        Frame();
        for (ISide* s : g_side) CHECK(s->Shows(i == HeadStart && next ? o.brief : o.label));
    }
    std::printf("  a change withdraws \"Ready\"\n");
    g_side[0]->Key(VK_ESCAPE);
    g_side[1]->Key(VK_ESCAPE);
    CHECK(UNTIL(g_side[0]->Shows("First shot") && g_side[1]->Shows("Your character") && g_side[1]->Shows("Normal rules")));
    CHECK(Agree(1) && UNTIL(g_now[0].theyAgreed) && OpenSettings(0) && Turn(Balls, 3));
    CHECK(UNTIL(!g_now[1].iAgreed && !g_now[0].theyAgreed) && UNTIL(g_side[1]->Shows("3 balls")));

    std::printf("  best of 3 on random levels, 3 balls, 15 seconds, and nobody shoots by hand\n");
    CHECK(Turn(BestOf, 3) && Turn(RandomLevel, 1) && Turn(Seconds, 15) && Turn(BucketSpeed, 160) && Turn(HeadStart, -25000));
    g_side[0]->Key(VK_ESCAPE);
    CHECK(UNTIL(g_side[0]->Shows("First shot")));
    int won[2] = {}, games = 0, last = -1;
    for (; won[0] < 2 && won[1] < 2 && games < 9; ++games) {
        g_relay.delay = games * 5;
        NextGame([](SideRules& r, int) { r.sleeps = true; });
        if (!StartGame()) return;
        CHECK(g_now[1].startedRules[Balls] == 0 && g_now[1].toWin == 2 && g_now[0].series[0] == won[0] && g_now[1].series[1] == won[1]);
        CHECK(g_now[0].points[1] == 25000 && g_now[1].points[1] == 25000 && g_now[0].balls[0] == 3 && g_now[1].balls[0] == 3);
        const int level = g_now[0].startedStage * 5 + g_now[0].startedLevel;
        CHECK(level != last);
        last = level;
        CHECK(UNTIL(g_now[0].timeLeft > 0 && g_now[1].timeLeft > 0) && g_now[0].timeLeft <= 15000);
        CHECK(Until([] { return g_now[0].timeLeft > 0 && g_now[0].timeLeft < 4000 && g_now[1].timeLeft > 0 && g_now[1].timeLeft < 4000; }, "the last seconds", 15000));
        CHECK(g_side[0]->Shows("0:0") && g_side[1]->Shows("0:0"));
        if (!Until([] { return Both(P::Over); }, "the end of a game against the clock", 60000)) return;
        CHECK(PlayOut() == 0);
        if (g_now[0].winner >= 0) ++won[g_now[0].winner];
        CHECK(g_now[0].series[0] == won[0] && g_now[1].series[1] == won[1]);
        CHECK(g_side[1]->Shows("Won in this match: ") && g_side[1]->Shows("Next: a random level") && g_side[1]->Shows("3 balls"));
        for (const SideState& s : g_now) CHECK(s.timeUps > 0);
    }
    CHECK(won[0] == 2 || won[1] == 2);

    std::printf("  the usual rules again\n");
    g_relay.delay = 0;
    CHECK(OpenSettings(0));
    Real(420);
    CHECK(Click(0, "Normal rules") && UNTIL(g_now[1].rules[Balls] == 3 && g_now[1].rules[BestOf] == 0 && g_now[1].rules[HeadStart] == 0));
    g_side[0]->Key(VK_ESCAPE);
    CHECK(UNTIL(g_side[0]->Shows("First shot")));
    NextGame(nullptr);
    if (!StartGame()) return;
    CHECK(PlayOut() == 0 && g_now[0].toWin == 1);
}

static void TestLeaving() {
    for (int who = 0; who < 2; ++who) for (bool shooter : {true, false}) {
        g_relay.delay = who * 10;
        NextGame(nullptr);
        if (!StartGame()) return;
        if (!Until([&] { return Playing(0) && Playing(1) && g_now[who].turn >= 3 && g_now[who].flying && (g_now[who].shooter == who) == shooter; }, "a shot")) return;
        const int wins = g_now[1 - who].wins[1 - who];
        g_side[who]->Quit();
        if (!UNTIL(Both(P::Over))) return;
        for (const SideState& s : g_now) CHECK(s.winner == 1 - who && s.wins[1 - who] == wins + 1 && s.net == int(NetState::Connected));
        CHECK(!g_now[who].onScreen && !g_now[who].locked);     // back in an ordinary game
    }
    std::printf("  while the level is loading: back to the lobby, nobody wins\n");
    const int wins[2] = {g_now[0].wins[0], g_now[0].wins[1]};
    NextGame([](SideRules& r, int i) { r.loadTicks = i ? 400 : 20; });
    if (!Agree(1) || !Agree(0) || !UNTIL(PhaseOf(1) == P::Loading && g_now[1].onScreen)) return;
    Frames(100);
    g_side[1]->Quit();
    if (!UNTIL(Both(P::Lobby) && !g_now[0].onScreen)) return;
    CHECK(g_now[0].wins[0] == wins[0] && g_now[0].wins[1] == wins[1]);
    NextGame(nullptr);
    if (!StartGame()) return;
    CHECK(PlayOut() == 0);

    std::printf("  through the menu: the other wins and hears it, and both can meet again\n");
    NextGame(nullptr);
    if (!StartGame() || !UNTIL(g_now[0].turn >= 2 && g_now[1].turn >= 2)) return;
    CHECK(Press(1, {"Leave"}, [] { if (!g_side[1]->Shows("Do you want to leave") && PhaseOf(1) != P::Offline) { g_side[1]->Key(VK_F8); Frame(); } return PhaseOf(1) == P::Offline; }));
    if (!UNTIL(PhaseOf(0) == P::Over && !g_now[1].onScreen)) return;
    CHECK(g_now[0].winner == 0 && g_now[0].end == int(E::Left) && !std::strcmp(g_now[0].endText, "Robert left"));
    Real(750);
    CHECK(g_side[0]->Shows("You win!") && g_side[0]->Shows("Robert left"));
    if (!Connect(false)) return;
    CHECK(g_now[0].wins[0] == 0 && !g_now[0].onScreen);
    NextGame(nullptr);
    if (!StartGame()) return;
    CHECK(PlayOut() == 0);
}

static void TestLostLine() {
    NextGame(nullptr);
    if (!StartGame() || !UNTIL(g_now[0].turn >= 3 && g_now[1].turn >= 3)) return;
    g_relay.Cut();
    if (!UNTIL(Both(P::Ended))) return;
    for (int i = 0; i < 2; ++i) CHECK(g_now[i].end == int(E::Dropped) && g_side[i]->Shows("Connection lost"));
    if (!UNTIL(!g_now[0].onScreen && !g_now[1].onScreen)) return;
    Frame();                                // the mod sees that Peggle has left
    for (const SideState& s : g_now) CHECK(!s.locked);
    std::printf("  the menu opens by itself and says why\n");
    for (int i = 0; i < 2; ++i) CHECK(UNTIL(ShowsMenu(i) && g_side[i]->Shows("was lost")));
    Real(3500);                             // longer than a notice stays
    for (int i = 0; i < 2; ++i) {
        CHECK(ShowsMenu(i) && g_side[i]->Shows("was lost"));
        g_side[i]->Key(VK_F8);              // read
        CHECK(UNTIL(PhaseOf(i) == P::Offline && !ShowsMenu(i) && !g_side[i]->Shows("was lost")));
    }
    Frames(1000);
    CHECK(!ShowsMenu(0) && !ShowsMenu(1));

    std::printf("  a level that does not open: both are in the lobby and read why\n");
    if (!Connect(false)) return;
    NextGame([](SideRules& r, int i) { r.cannotOpen = i == 1; });
    if (!Agree(1) || !Agree(0) || !UNTIL(PhaseOf(0) == P::Loading)) return;
    if (!UNTIL(Both(P::Lobby) && !g_now[0].onScreen)) return;
    Real(3500);
    CHECK(g_side[0]->Shows("Robert could not open the level") && g_side[1]->Shows("Peggle could not open that level"));
    CHECK(!ShowsMenu(0) && !ShowsMenu(1));
    NextGame(nullptr);
    if (!StartGame()) return;
    CHECK(PlayOut() == 0);

    std::printf("  the one who leaves sees no menu, the other one learns of it\n");
    if (!Agree(1) || !Agree(0) || !UNTIL(Playing(0) && Playing(1))) return;
    CHECK(Press(0, {"Leave"}, [] { if (!g_side[0]->Shows("Do you want to leave") && PhaseOf(0) != P::Offline) { g_side[0]->Key(VK_F8); Frame(); } return PhaseOf(0) == P::Offline; }));
    Frames(1000);
    CHECK(!ShowsMenu(0) && !g_now[0].onScreen);
    CHECK(g_now[1].end == int(E::Left) && g_side[1]->Shows("You win!") && g_side[1]->Shows("Annabel left"));
}

// ---------------------------------------------------------------- 8-ball pool
static std::wstring g_folder[2];
enum Wish { Again = 1, Change, LeaveTable };
static int g_pools = 0;

// The host opens the lobby and chooses a game.
static bool ChooseGame(bool pool) {
    if (g_now[0].table) g_side[0]->Wish(Change);
    if (!Press(0, {"Change"}, [] { return g_side[0]->Shows("8-ball pool"); })) return false;
    Real(420);
    if (g_now[0].pool != pool) CHECK(Click(0, pool ? "8-ball pool" : "Duel"));
    return UNTIL(g_now[0].pool == pool && g_now[1].pool == pool);
}
static bool PoolOpen() {
    if (!UNTIL(Both(P::Pool) && g_now[0].table && g_now[1].table && g_now[0].id == g_now[1].id)) return false;
    if (!UNTIL(!g_now[0].onScreen && !g_now[1].onScreen && !g_now[0].locked && !g_now[1].locked)) return false;     // the board of a Duel before it closes
    for (int i = 0; i < 2; ++i) CHECK(g_now[i].breaker == g_now[0].breaker && g_now[i].turns >= 1);
    CHECK(UNTIL(g_now[0].mine || g_now[1].mine));
    return true;
}
static bool StartPool() { return Agree(1) && Agree(0) && PoolOpen(); }
static bool PlayPool() {
    static uint32_t last = 0;
    const int was[2] = {g_now[0].wins[0], g_now[0].wins[1]};
    if (!Until([] { CHECK(!(g_now[0].mine && g_now[1].mine)); return Both(P::Over) && !g_now[0].rolling && !g_now[1].rolling; }, "the end of a game of pool", 60000)) return false;
    const SideState &a = g_now[0], &b = g_now[1];
    CHECK(a.table && b.table && a.tableOver && b.tableOver && a.winner >= 0 && a.winner == b.winner && a.tableWinner == a.winner && b.tableWinner == a.winner);
    CHECK(a.tableHash == b.tableHash && a.turns == b.turns && !a.differences && !b.differences);
    CHECK(a.tableHash != last || a.tableHash == 0x0B2AE445);       // of an empty table: the last ball and the cue ball fell together
    if (a.tableHash != b.tableHash || a.turns != b.turns || a.differences || b.differences)
        std::printf("  tables %08X and %08X, before %08X, turns %d and %d, differences %d and %d\n", a.tableHash, b.tableHash, last, int(a.turns), int(b.turns), int(a.differences), int(b.differences));
    CHECK(!std::memcmp(a.wins, b.wins, sizeof a.wins) && a.wins[a.winner] == was[a.winner] + 1 && a.wins[1 - a.winner] == was[1 - a.winner]);
    CHECK(!a.ended[0] && !b.ended[0]);
    last = a.tableHash;
    ++g_pools;
    return true;
}
static void TestPool() {
    NextGame(nullptr);
    CHECK(g_now[0].onScreen && g_now[1].onScreen);          // the board of the last Duel
    if (!ChooseGame(true)) return;
    if (!StartPool() || !PlayPool()) return;
    const int first = g_now[0].breaker;
    std::printf("  again on the table, with a slow line\n");
    for (int k = 0; k < 2; ++k) {
        g_relay.delay = 5 + 35 * k;
        g_side[k]->Wish(Again);
        if (!UNTIL(g_now[1 - k].theyAgreed)) return;
        Frames(200); CHECK(Both(P::Over));                  // not before both want to
        g_side[1 - k]->Wish(Again);
        if (!PoolOpen()) return;
        CHECK(g_now[0].breaker == (k ? first : 1 - first)); // they take turns to break
        if (!PlayPool()) return;
    }
    g_relay.delay = 0;
    std::printf("  a Duel, and pool again\n");
    if (!ChooseGame(false) || !UNTIL(!g_now[0].table && !g_now[1].table)) return;
    if (!StartGame()) return;
    CHECK(PlayOut() == 0);
    if (!ChooseGame(true) || !StartPool() || !PlayPool()) return;
}
// From the result of the game before, or from the lobby.
static bool NextPool() {
    if (!g_now[0].tableOver) return (g_now[0].pool || ChooseGame(true)) && StartPool();
    if (!UNTIL(Both(P::Over) && g_now[1].tableOver)) return false;
    g_side[0]->Wish(Again);
    if (!UNTIL(g_now[1].theyAgreed)) return false;
    g_side[1]->Wish(Again);
    return PoolOpen();
}
// The games are short and by chance: one can end before the moment that is wanted. Then another one.
static bool PoolMoment(const std::function<bool()>& now, const char* what) {
    for (int games = 0; games < 20; ++games) {
        if (!Until([&] { return PhaseOf(0) == P::Over || PhaseOf(1) == P::Over || now(); }, what)) return false;
        if (PhaseOf(0) == P::Pool && PhaseOf(1) == P::Pool) return true;
        if (!UNTIL(g_now[0].tableOver) || !NextPool()) return false;
    }
    return false;
}
static void TestPoolLeaving() {
    std::printf("  leaving while aiming, watching, with rolling balls and at the end\n");
    for (int who = 0; who < 2; ++who) for (int when = 0; when < 4; ++when) {
        const int other = 1 - who;
        if (PhaseOf(0) == P::Offline && !Connect(false)) return;
        NextGame(nullptr);
        if (!NextPool()) return;
        const SideState& s = g_now[who];
        if (when == 3 && !PlayPool()) return;
        if (when < 3 && !PoolMoment([&] { return s.turns >= 2 && (when == 0 ? s.mine : when == 1 ? !s.mine && !s.rolling && g_now[other].mine : s.rolling); }, "the moment to leave")) return;
        const int winner = g_now[other].winner;
        g_side[who]->Wish(LeaveTable);
        if (!UNTIL(PhaseOf(who) == P::Offline && g_now[other].end == int(E::Left))) return;
        CHECK(!s.table && !s.locked && PhaseOf(other) == P::Over && g_now[other].table && g_now[other].tableOver);
        // Whoever leaves loses, unless their shot was rolling and was the winning one: that shot still counts
        CHECK((g_now[other].winner == (when == 3 ? winner : other) || (when == 2 && g_now[other].tableWinner == who && g_now[other].winner == who)) && !std::strcmp(g_now[other].ended, who ? "Robert left the game" : "Annabel left the game"));
        g_side[other]->Wish(LeaveTable);
        if (!UNTIL(PhaseOf(other) == P::Offline && !g_now[other].table)) return;
    }
    std::printf("  the line is cut: both learn of it, nobody hangs\n");
    for (int when = 0; when < 3; ++when) {
        if (!Connect(false)) return;
        NextGame(nullptr);
        if (!NextPool()) return;
        if (!PoolMoment([&] { return g_now[0].turns >= 2 && (when == 0 ? g_now[0].mine : when == 1 ? g_now[1].mine : g_now[0].rolling && g_now[1].rolling); }, "the moment to cut")) return;
        g_relay.Cut();
        if (!UNTIL(PhaseOf(0) != P::Pool && PhaseOf(1) != P::Pool)) return;
        for (int i = 0; i < 2; ++i) CHECK(g_now[i].end == int(E::Dropped));
        Frames(20);
        for (int i = 0; i < 2; ++i) {
            if (g_now[i].tableOver) {       // the last shot ended the game: the result stays, and says why nobody plays again
                CHECK(!std::strcmp(g_now[i].ended, "The connection was lost"));
                g_side[i]->Wish(LeaveTable);
                CHECK(UNTIL(PhaseOf(i) == P::Offline && !g_now[i].table));
                continue;
            }
            CHECK(UNTIL(!g_now[i].table && ShowsMenu(i) && g_side[i]->Shows("was lost")));
            g_side[i]->Key(VK_F8);
            CHECK(UNTIL(PhaseOf(i) == P::Offline && !ShowsMenu(i)));
        }
    }
    // A Duel is still possible afterwards, as the tests after this one need
    if (!Connect(false) || !ChooseGame(false)) return;
    NextGame(nullptr);
    if (!StartGame()) return;
    CHECK(PlayOut() == 0);
}
// What two people do without thinking: the same button at the same moment, a line that stands still, a game that is
// minimized, the winner who leaves at once, and one game after the other.
static void TestPoolMoments() {
    if (PhaseOf(0) == P::Offline && !Connect(false)) return;    // after the tests that end without a connection
    NextGame(nullptr);
    std::printf("  both are ready in the same frame, and both play again in the same frame, with a slow line\n");
    g_relay.delay = 30;
    if (g_now[0].tableOver && g_now[1].tableOver) { g_side[0]->Wish(Again); g_side[1]->Wish(Again); }
    else { if (!ChooseGame(true)) return; Real(420); CHECK(ClickAgree(0) && ClickAgree(1)); }
    if (!PoolOpen() || !PlayPool()) return;
    for (int k = 0; k < 2; ++k) {
        const int first = g_now[0].breaker;
        g_side[0]->Wish(Again); g_side[1]->Wish(Again);
        if (!UNTIL(Both(P::Pool) && g_now[0].turns == 1 && g_now[1].turns == 1) || !PoolOpen()) return;
        CHECK(g_now[0].breaker == 1 - first);
        std::printf("  the line stands still for 5 seconds, twice\n");
        for (int stall = 0; stall < 2; ++stall) {
            if (!PoolMoment([&] { return g_now[0].turns >= 2 + stall && (stall ? g_now[0].rolling : g_now[1].mine); }, "the moment for a stall")) return;
            g_relay.delay = 500; Frames(100); g_relay.delay = 30;
        }
        if (!PlayPool()) return;
    }
    std::printf("  one of them does not run for a minute while the other one plays\n");
    for (int who = 0; who < 2; ++who) {
        if (!NextPool()) return;
        if (!PoolMoment([&] { return g_now[who].turns >= 2 && g_now[1 - who].mine; }, "the other one's turn")) return;
        g_only[who] = false; Frames(6000); g_only[who] = true;
        CHECK(PhaseOf(1 - who) == P::Pool || PhaseOf(1 - who) == P::Over);
        if (!PlayPool()) return;
    }
    g_relay.delay = 0;
    std::printf("  the one who wins leaves while the other one's picture stands still\n");
    if (!NextPool()) return;
    for (int shots = 0; shots < 2000; ++shots) {
        if (!Until([] { return g_now[0].mine || g_now[1].mine; }, "a turn")) return;
        const int y = g_now[0].mine ? 0 : 1, x = 1 - y;
        if (!Until([&] { return g_now[y].rolling || !g_now[y].mine || PhaseOf(y) != P::Pool; }, "the shot")) return;
        g_only[x] = false;                              // the shot is on its way, and the one who watches has not looked at it
        if (!Until([&] { return PhaseOf(y) != P::Pool || !g_now[y].rolling; }, "the end of the shot", 60000)) return;
        if (PhaseOf(y) != P::Over) { g_only[x] = true; Frames(3); continue; }
        const int winner = g_now[y].winner;
        g_side[y]->Wish(LeaveTable);
        if (!UNTIL(PhaseOf(y) == P::Offline)) return;
        Real(500);                                      // the shot and the word that he left are both there now
        g_only[x] = true;
        if (!UNTIL(g_now[x].end == int(E::Left))) return;
        CHECK(PhaseOf(x) == P::Over && g_now[x].winner == winner && g_now[x].table);
        std::printf("    player %d won and left, the other one reads that player %d won\n", winner + 1, g_now[x].winner + 1);
        g_side[x]->Wish(LeaveTable);
        if (!UNTIL(PhaseOf(x) == P::Offline && !g_now[x].table)) return;
        break;
    }
    std::printf("  one plays again and the other one leaves, in the same frame\n");
    for (int who = 0; who < 2; ++who) {
        if (!Connect(false)) return;
        NextGame(nullptr);
        if (!NextPool() || !PlayPool()) return;
        g_side[who]->Wish(Again); g_side[1 - who]->Wish(LeaveTable);
        if (!UNTIL(PhaseOf(1 - who) == P::Offline && g_now[who].end == int(E::Left))) return;
        CHECK(PhaseOf(who) == P::Over && g_now[who].table && !g_now[who].iAgreed && !std::strcmp(g_now[who].ended, who ? "Annabel left the game" : "Robert left the game"));
        g_side[who]->Wish(Again); Frames(50); CHECK(PhaseOf(who) == P::Over);
        g_side[who]->Wish(LeaveTable);
        if (!UNTIL(PhaseOf(who) == P::Offline && !g_now[who].table)) return;
    }
    std::printf("  Duel, pool, Duel, pool, Duel\n");
    if (!Connect(false)) return;
    for (int k = 0; k < 5; ++k) {
        NextGame(nullptr);
        if (!ChooseGame(k % 2 != 0)) return;
        if (k % 2) { Real(420); CHECK(ClickAgree(0) && ClickAgree(1)); if (!PoolOpen() || !PlayPool()) return; }       // both in the same frame
        else { if (!UNTIL(!g_now[0].table && !g_now[1].table) || !StartGame()) return; CHECK(PlayOut() == 0); }
    }
}

static void TestPoolRecords() {
    const auto r = pool::tracediff::Compare(g_folder[0] + L"\\trace", g_folder[1] + L"\\trace");
    std::printf("  %d whole games of pool; %s", g_pools, r.text.substr(r.text.rfind('\n', r.text.size() - 2) + 1).c_str());
    CHECK(r.text.find(" 0 different") != std::string::npos && r.code != 2);
}

// An older mod, version 6, on the other side: it says Hello, and goes when it sees another version.
static void TestOldMod() {
    for (bool oldHosts : {true, false}) {
        const int us = oldHosts ? 1 : 0;    // today's mod
        g_only[0] = !oldHosts;
        g_only[1] = oldHosts;
        auto net = CreateNet();
        net->SetLocalOnly(oldHosts);
        if (!g_lobby) { CHECK(net->SetJoinCode(g_code)); ConnectScreen(us); }
        else if (!LobbyPage(us, us ? "Join lobby" : "Create lobby")) return;
        LobbyPlace place;                   // with a lobby the message comes the same way, encrypted
        place.server = "127.0.0.1"; place.port = static_cast<uint16_t>(g_lobby); place.name = kLobbyName;
        if (g_open) place.open = true; else place.password = kLobbyPassword;
        place.listed = !g_hidden;
        Real(420);
        bool up = false, gone = false;
        const auto run = [&] {
            Message m;
            if (net->State() == NetState::Connected && !up) { up = true; m.type = MsgType::Hello; m.version = 6; m.name = "Oldie"; net->Send(m); }
            while (up && !gone && net->Poll(m))
                if (m.type == MsgType::Hello) {
                    CHECK(m.version == 106 && m.name == (us ? "Robert" : "Annabel"));
                    gone = true;
                    Message bye; bye.type = MsgType::Bye; net->Send(bye);
                }
            Frame();
        };
        if (oldHosts) CHECK(g_lobby ? net->Lobby(true, place) : net->Host(g_hostPort));
        if (oldHosts && g_lobby) while (net->State() == NetState::Connecting) run();    // until the server has the lobby
        if (!oldHosts) CHECK(Press(0, {g_lobby ? "Create lobby" : "Host"}, [] { return g_now[0].net == int(NetState::Listening); }));
        if (oldHosts) CHECK(Press(1, {g_lobby ? "Join lobby" : "Join"}, [&] { run(); return PhaseOf(1) == P::Waiting || PhaseOf(1) == P::Ended; }));
        else CHECK(g_lobby ? net->Lobby(false, place) : net->Join("127.0.0.1", g_relay.port));
        const double end = Ms() + 5000;
        while (Ms() < end && !((PhaseOf(us) == P::Ended || (g_open && !oldHosts)) && gone)) run();
        for (int i = 0; i < 20; ++i) run();
        if (g_open && !oldHosts) {          // anyone can come into this lobby, so nobody can close it like that: only a notice
            CHECK(gone);
            CHECK(PhaseOf(0) == P::Waiting && g_now[0].net == int(NetState::Listening) && g_side[0]->Shows("Oldie has an older version of the mod") && g_side[0]->Shows("still open"));
            net->Close();
            CHECK(Press(0, {"Cancel"}, [] { return PhaseOf(0) == P::Offline; }));
            continue;
        }
        CHECK(g_now[us].end == int(E::Refused) && g_now[us].endText == std::string("Oldie has an older version of the mod. They need yours."));
        CHECK(g_side[us]->Shows("Can't play") && g_side[us]->Shows("Oldie has an older version of the mod"));
        CHECK(gone);
        std::printf("  %s: \"%s\"\n", oldHosts ? "the old mod hosts" : "today's mod hosts", g_now[us].endText);
        net->Close();
        // The dialog makes way for the menu, which says the same until the player closes it.
        CHECK(UNTIL(ShowsMenu(us) && g_side[us]->Shows("Oldie has an older version of the mod")));
        g_side[us]->Key(VK_F8);
        CHECK(UNTIL(PhaseOf(us) == P::Offline && !ShowsMenu(us) && !g_side[us]->Shows("Oldie")));
    }
}

// Guests of a lobby who come and go before a game. The lobby stays, and the host decides who plays.
static void TestGuests() {
    CHECK(g_lobby != 0);
    g_only[0] = g_only[1] = true;
    for (int i = 0; i < 2; ++i) if (PhaseOf(i) != P::Offline) CHECK(Press(i, {"Leave"}, [&] { if (PhaseOf(i) != P::Offline && !g_side[i]->Shows("Leave")) { g_side[i]->Key(VK_F8); Frame(); } return PhaseOf(i) == P::Offline; }));
    const auto waits = [] { return g_now[0].net == int(NetState::Listening) && PhaseOf(0) == P::Waiting; };
    const auto joins = [] { return Press(1, {"Join lobby"}, [] { return PhaseOf(1) == P::Lobby; }) && UNTIL(Both(P::Lobby)); };
    const auto page = [] { return LobbyPage(1, "Join lobby"); };
    if (!Connect(false)) return;
    std::printf("  the guest leaves, and comes back\n");
    for (int k = 0; k < 3; ++k) {
        CHECK(Press(1, {"Leave"}, [] { return PhaseOf(1) == P::Offline; }) && UNTIL(waits()));
        CHECK(UNTIL(g_side[0]->Shows("Robert left. Your lobby is still open.")));
        if (!page() || (Real(420), !joins())) return;
    }
    std::printf("  the guest's line is cut\n");
    if (!g_cutCreator) {
        g_relay.Cut();
        CHECK(UNTIL(waits()) && UNTIL(ShowsMenu(1) && g_side[1]->Shows("was lost")));
        if (!page() || (Real(420), !joins())) return;
    }
    std::printf("  a game with a guest who came later\n");
    NextGame(nullptr);
    if (!StartGame()) return;
    CHECK(PlayOut() == 0);
    for (int i = 1; i >= 0; --i) CHECK(Press(i, {"Leave"}, [&] { return PhaseOf(i) == P::Offline; }));
    std::printf("  the host sends the guest away: no way back into this lobby, but into the next one\n");
    if (!Connect(false)) return;
    CHECK(Press(0, {"Kick"}, waits) && UNTIL(ShowsMenu(1) && g_side[1]->Shows("The host kicked you from this lobby.")));
    CHECK(UNTIL(g_side[0]->Shows("Robert can't come back into this lobby. Your lobby is still open.")));
    if (!page()) return;
    Real(420);
    g_side[1]->Key(VK_F8); Frames(3);       // read, so that the same words are new below
    CHECK(UNTIL(!g_side[1]->Shows("kicked you")));
    if (!page()) return;
    Real(420);
    CHECK(Press(1, {"Join lobby"}, [] { return g_side[1]->Shows("The host kicked you from this lobby."); }) && waits());
    CHECK(Press(0, {"Cancel"}, [] { return PhaseOf(0) == P::Offline; }));
    if (!page() || !Connect(false)) return;
    for (int i = 1; i >= 0; --i) CHECK(Press(i, {"Leave", "Cancel"}, [&] { return PhaseOf(i) == P::Offline; }));
}

// ---------------------------------------------------------------- start
static std::string ReadAll(const std::wstring& path) {
    std::ifstream file(path);
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}
static void TestFiles() {
    for (const std::wstring& f : g_folder) {
        const std::string log = ReadAll(f + L"\\PegglePvP.log");
        CHECK(log == ReadAll(f + L"\\trace\\log.txt"));                     // what a player sends to compare
        // Different builds can play together. The old build logged only its version.
        const std::string protocol = std::to_string(pvp::kProtocolVersion);
        CHECK((log.find(", protocol " + protocol + "\n") != std::string::npos || log.find("version " + protocol + "\n") != std::string::npos) &&
              log.find("loading level") != std::string::npos);
        for (const std::string& secret : {std::string("Annabel"), std::string("Robert"), std::string("Oldie"), g_code, std::string("127.0.0")})
            CHECK(secret.empty() || log.find(secret) == std::string::npos);
        CHECK(log.find("error in") == std::string::npos);
    }
    // Each game and shot that both have must be the same, except where a test made them differ.
    std::map<std::string, std::string> shots[2];
    for (int i = 0; i < 2; ++i) {
        std::istringstream log(ReadAll(g_folder[i] + L"\\trace\\log.txt"));
        std::string game;
        for (std::string line; std::getline(log, line);) {
            if (const size_t at = line.find(", game "); at != std::string::npos) game = line.substr(at + 7);
            if (const size_t at = line.find(" shot "); at != std::string::npos) shots[i][game + line.substr(at, line.find(':', at) - at)] = line.substr(at);
        }
    }
    int both = 0, differ = 0;
    for (const auto& [name, text] : shots[0]) if (const auto it = shots[1].find(name); it != shots[1].end()) { ++both; differ += it->second != text; }
    std::printf("  %d shots in both logs, %d differ, %d boards were repaired\n", both, differ, g_repairs);
    CHECK(both >= g_turns * 9 / 10 && differ > 0 && differ <= g_repairs);
}

static bool Load(const std::wstring& dll, const std::wstring& other) {
    const std::wstring base = dll.substr(0, dll.find_last_of(L"\\/") + 1) + L"duel_online";
    CreateDirectoryW(base.c_str(), nullptr);
    for (int i = 0; i < 2; ++i) {
        g_folder[i] = base + (i ? L"\\joiner" : L"\\host");
        CreateDirectoryW(g_folder[i].c_str(), nullptr);
        for (const wchar_t* f : {L"\\PegglePvP.log", L"\\PegglePvP.old.log", L"\\PegglePvP.ini", L"\\trace\\log.txt"}) DeleteFileW((g_folder[i] + f).c_str());
        CreateDirectoryW((g_folder[i] + L"\\trace").c_str(), nullptr);
        std::error_code error;
        for (const auto& [name, lines] : pool::tracediff::Read(g_folder[i] + L"\\trace")) std::filesystem::remove(std::filesystem::path(g_folder[i]) / L"trace" / name, error);
        const std::wstring copy = g_folder[i] + L"\\PegglePvP.dll";
        if (!CopyFileW((i ? other : dll).c_str(), copy.c_str(), FALSE)) { std::printf("Cannot copy the DLL (%lu). Is this test already running?\n", GetLastError()); return false; }
        const HMODULE m = LoadLibraryW(copy.c_str());
        const auto get = m ? reinterpret_cast<DuelSideFn>(GetProcAddress(m, "DuelSide")) : nullptr;
        if (!get || !(g_side[i] = get())->Ready()) { std::puts("The side does not start."); return false; }
    }
    return g_side[0] != g_side[1];
}

int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);   // never open a window
    if (argc < 2) { std::puts("test_duel_online <duel_side.dll>"); return 2; }
    WSADATA d;
    const bool two = argc > 3 && !std::wcscmp(argv[2], L"with");
    if (WSAStartup(MAKEWORD(2, 2), &d) || !Load(argv[1], argv[two ? 3 : 1])) return 2;
    if (two) { argv += 2; argc -= 2; }
    // test_duel_online <dll> lobby[2][h][o] <port of the lobby server> <number>...; 2 has the other way round who creates
    // it, h: a hidden lobby, o: one without a password
    if (argc > 3 && !std::wcsncmp(argv[2], L"lobby", 5)) {
        g_lobby = _wtoi(argv[3]);
        g_hidden = std::wcschr(argv[2] + 5, L'h') != nullptr;
        g_open = std::wcschr(argv[2] + 5, L'o') != nullptr;
        if (argv[2][5] == L'2') { std::swap(g_side[0], g_side[1]); std::swap(g_folder[0], g_folder[1]); g_cutCreator = true; }
        argv += 2;
        argc -= 2;
    }
    g_hostPort = g_lobby ? static_cast<uint16_t>(g_lobby) : FreePort();
    if (!g_relay.Open(g_hostPort)) return 2;
    const struct { const char* name; void (*run)(); } tests[] = {
        {"from the menu to the result and a rematch", TestGames}, {"characters", TestCharacters}, {"a slow connection", TestDelay}, {"boards that differ", TestRepairs},
        {"a last shot that differs", TestLastShot}, {"two turns in a row", TestTwoTurns}, {"another go by the bucket", TestGoAgain}, {"settings", TestSettings},
        {"8-ball pool", TestPool}, {"8-ball pool: the same moment, a line that stands still, a minute without pictures", TestPoolMoments},
        {"8-ball pool: leaving and a lost line", TestPoolLeaving}, {"leaving", TestLeaving}, {"a lost line", TestLostLine},
        {"an older mod on the other side", TestOldMod}, {"files", TestFiles}, {"records of pool", TestPoolRecords},
        {"guests of a lobby", TestGuests}};
    // Only some of them: test_duel_online <dll> <number>..., counted from 0. "files" (14) needs 3, "records of pool" (15) needs 8, "guests of a lobby" (16) a lobby.
    std::vector<int> some;
    for (int i = 2; i < argc; ++i) some.push_back(std::clamp(_wtoi(argv[i]), 0, static_cast<int>(std::size(tests)) - 1));
    if (some.empty()) for (int i = 0; i < static_cast<int>(std::size(tests)) - 1; ++i) some.push_back(i);
    if (some[0] > 0) { g_test = "a first Duel"; if (!Connect(true) || !StartGame()) return 1; CHECK(PlayOut() == 0); }
    for (const int i : some) {
        const auto& t = tests[i];
        const double start = Ms();
        const int before = g_failed;
        g_test = t.name;
        std::printf("%s\n", t.name);
        t.run();
        std::printf("  %s (%.1f s)\n", g_failed == before ? "ok" : "FAILED", (Ms() - start) / 1000);
        if (g_failed != before) break;      // the rest needs what this one left behind
    }
    std::printf("%d games, %d turns compared, %d of them second turns in a row, %ld bytes\n%d checks, %d failed\n",
                static_cast<int>(g_games.size()), g_turns, g_twice, g_relay.carried, g_checks, g_failed);
    return g_failed ? 1 : 0;
}
