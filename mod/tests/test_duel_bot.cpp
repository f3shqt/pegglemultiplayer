// Plays the practice bot against the real turn engine over TCP on this PC, with a simulated
// game on the host's side. Windows chooses the ports.
#include "../src/pool/pool_online.h"    // before windows.h, which takes the words near and far
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#define BOT_HURRY 25
#define main BotMain
#include "duel_bot.cpp"
#undef main
#include "duel_fake.h"

#include <atomic>

namespace pvp {
std::unique_ptr<INet> CreateNetForTest(uint32_t pingMs, uint32_t silenceMs, uint32_t handshakeMs);
}

namespace {

std::atomic<int> g_failed{0};
void Check(bool ok, int port, const char* what) {
    if (!ok) { ++g_failed; Say("FAIL %d: %s", port, what); }
}

static uint16_t FreePort() {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int n = sizeof a;
    bind(s, reinterpret_cast<sockaddr*>(&a), n); getsockname(s, reinterpret_cast<sockaddr*>(&a), &n);
    closesocket(s);
    return ntohs(a.sin_port);
}

// `seed` decides the games. quitTurn: the host leaves the first game on that turn; 0: never.
void Play(int seed, const char* code, int games, uint32_t quitTurn, bool extraTurns) {
    const int port = FreePort();
    const std::string portText = std::to_string(port), seedText = std::to_string(seed), gamesText = std::to_string(games);
    std::atomic<int> exitCode{-1};
    std::thread bot([&] {
        const char* args[] = {"bot", "--port", portText.c_str(), "--games", gamesText.c_str(), "--speed", "0.1",
                              "--seed", seedText.c_str(), "--character", "4", "--name", "Robo", "--code", code};
        exitCode = BotMain(*code ? 15 : 13, const_cast<char**>(args));
    });

    duel::FakeGame game;
    game.rules.level = uint32_t(seed);
    game.rules.extraTurns = extraTurns;
    game.rules.extraBalls = true;
    const auto match = duel::CreateMatch(game);
    game.match = match.get();
    const auto net = CreateNetForTest(2000, 10000, 5000);       // listens on 127.0.0.1 only
    Check(net->SetJoinCode(code) && net->Host(uint16_t(port)), port, "Could not host");
    match->Begin(true, "Host");

    std::mt19937 rng(static_cast<uint32_t>(seed));
    bool connected = false, chose = false, over = false;
    int finished = 0, theirShots = 0, aims = 0, fired = 0, wins = 0;
    float shown = 0;
    const auto start = Clock::now();
    while (exitCode < 0 && Clock::now() - start < std::chrono::seconds(50)) {
        if (!connected && net->State() == NetState::Connected) { connected = true; match->Connected(); }
        Message m;
        while (connected && net->Poll(m)) { match->Receive(m); m = Message(); }
        for (int i = 0; i < 20; ++i) game.Tick();
        const duel::View& v = match->Get();
        if (v.phase == duel::Phase::Lobby && !chose) {
            chose = true;
            duel::Setup s = v.setup;
            s.level.stage = 2;
            s.first = 1;
            if (extraTurns) s.rules = {0, 1, 1, 1, 1, 2, 1, 1, 6};      // 4 balls, 15 seconds, best of 3, random levels
            match->Choose(s);
        }
        if ((v.phase == duel::Phase::Lobby || v.phase == duel::Phase::Over) && v.theyAgreed && !v.iAgreed) match->Agree();
        if (v.phase == duel::Phase::MyTurn && !game.locked && game.CanShoot()) {
            if (quitTurn && v.turn >= quitTurn && !finished) game.Quit();
            else game.Click(duel::kDown + float(rng() % 2000) / 1000 - 1);
        }
        if (game.aim != shown) { shown = game.aim; ++aims; }
        if (game.fired != fired) {
            fired = game.fired;
            if (fired && game.Shooter() == 1) {
                ++theirShots;
                Check(std::fabs(shown - duel::kDown) <= 1.11f, port, "The bot aims outside the board");
            }
        }
        match->Update(GetTickCount());
        if (v.phase == duel::Phase::Over && !over) {
            ++finished;
            wins += v.winner == 1;
            Check(v.repairs == 0, port, "Repaired without a second board");
        }
        over = v.phase == duel::Phase::Over;
        if (connected) for (const Message& out : match->TakeMessages()) net->Send(out);
        match->TakeNotices();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (exitCode < 0) InterlockedExchange(&g_stop, 1);
    bot.join();
    const duel::View& v = match->Get();
    Check(exitCode == 0, port, "The bot did not finish its games");
    Check(finished == games, port, "The host counted other games than the bot");
    Check(theirShots >= (games - (quitTurn ? 1 : 0)) * (extraTurns ? 4 : 6), port, "The bot shot too rarely");
    Check(aims > theirShots, port, "The bot's aim was not shown");
    Check(!quitTurn || wins > 0, port, "The bot did not win when the host left");
    Check(v.names[1] == "Robo" && game.setup.character[1] == 3, port, "Wrong name or character");
    Check(game.misuse.empty(), port, game.misuse.c_str());
    Say("Port %d: %d games, %d shots by the bot, %d aims shown", port, finished, theirShots, aims);
    net->Close();
}

// The same with 8-ball pool. quitShot: the host leaves the first game after so many shots.
void PlayPool(int seed, const char* code, int games, int quitShot) {
    const int port = FreePort();
    const std::string portText = std::to_string(port), seedText = std::to_string(seed), gamesText = std::to_string(games);
    std::atomic<int> exitCode{-1};
    std::thread bot([&] {
        const char* args[] = {"bot", "--port", portText.c_str(), "--games", gamesText.c_str(), "--speed", "0.1",
                              "--seed", seedText.c_str(), "--name", "Robo", "--code", code};
        exitCode = BotMain(*code ? 13 : 11, const_cast<char**>(args));
    });
    duel::FakeGame game;
    const auto match = duel::CreateMatch(game);
    game.match = match.get();
    const auto net = CreateNetForTest(2000, 10000, 5000);
    Check(net->SetJoinCode(code) && net->Host(uint16_t(port)), port, "Could not host");
    match->Begin(true, "Host");
    std::unique_ptr<pool::Session> table;
    pool::Player me(uint32_t(seed) + 5);
    bool connected = false, chose = false, over = false, quit = false;
    int finished = 0, shots[2] = {}, wins = 0, breaks[2] = {}, poses = 0, inGame = 0;
    double angle = 0;
    const auto start = Clock::now();
    auto last = start;
    while (exitCode < 0 && Clock::now() - start < std::chrono::seconds(100)) {
        if (!connected && net->State() == NetState::Connected) { connected = true; match->Connected(); }
        const duel::View& v = match->Get();
        const auto follow = [&] {
            if (v.phase != duel::Phase::Pool || (table && table->Game() == v.setup.id)) return;
            table = std::make_unique<pool::Session>(v.setup.id, v.setup.level.seed, 0, v.shooter, pool::Tuning{2000, 1500, 1400});    // short games
            ++breaks[v.shooter]; inGame = 0;
        };
        Message m;
        while (connected && net->Poll(m)) { if (m.type == MsgType::Pool) { if (table) table->Receive(m.data.data(), m.data.size()); } else match->Receive(m); follow(); m = Message(); }
        if (v.phase == duel::Phase::Lobby && !chose) { chose = true; duel::Setup s = v.setup; s.pool = true; match->Choose(s); }
        if ((v.phase == duel::Phase::Lobby || v.phase == duel::Phase::Over) && v.setup.pool && v.theyAgreed && !v.iAgreed) match->Agree();
        match->Update(GetTickCount());
        follow();
        if (table && v.phase == duel::Phase::Pool) {
            const auto now = Clock::now();
            const auto passed = std::chrono::duration_cast<std::chrono::milliseconds>(now - last);
            last += passed;
            table->Update(uint32_t(passed.count()) * 35);       // faster than the bot's own table
            if (table->Mine()) for (int i = 0; i < 5 && table->Mine(); ++i) me.Step(*table);
            else if (table->Now().angle != angle) { angle = table->Now().angle; ++poses; }
            for (pool::Bytes& b : table->TakeOutgoing()) { Message o; o.type = MsgType::Pool; o.data = std::move(b); net->Send(o); }
            for (const pool::Record& r : table->TakeRecords()) { ++shots[r.shooter]; ++inGame; }
            Check(table->Broken() == pool::Trouble::None && table->Differences() == 0, port, "The two tables are not the same");
            if (table->Winner() >= 0) match->PoolWon(table->Winner(), table->Over());
            if (quitShot && !quit && inGame >= quitShot && table->Winner() < 0) {      // through the menu, and back for another try
                quit = true;
                match->Leave();
                for (const Message& out : match->TakeMessages()) net->Send(out);
                break;
            }
        } else last = Clock::now();
        if (v.phase == duel::Phase::Over && !over) { ++finished; wins += v.winner == 1; }
        over = v.phase == duel::Phase::Over;
        if (connected) for (const Message& out : match->TakeMessages()) net->Send(out);
        match->TakeNotices();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const auto end = Clock::now() + std::chrono::seconds(5);
    while (exitCode < 0 && Clock::now() < end) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    if (exitCode < 0) InterlockedExchange(&g_stop, 1);
    bot.join();
    Check(exitCode == 0, port, "The bot did not finish its games of pool");
    Check(quit || finished == games, port, "The host counted other games of pool than the bot");
    Check(quit || std::abs(breaks[0] - breaks[1]) <= 1, port, "They did not take turns to break");
    // Chance decides who breaks, and one player can go on for several shots: a game left early may have no shot by the other.
    if (quit) Check(shots[0] + shots[1] >= quitShot && (!shots[1] || poses > shots[1]), port, "The shots before leaving were not shown");
    else if (!quitShot) Check(shots[0] > 0 && shots[1] > 0 && poses > shots[1], port, "The bot's shots or its aim were not shown");
    Check(game.starts == 0 && game.misuse.empty(), port, "Pool opened a level");
    Say("Port %d: %d games of pool, %d shots by the bot and %d by the host, %d aims shown", port, finished, shots[1], shots[0], poses);
    net->Close();
}

} // namespace

int main() {
    WSADATA d;
    if (WSAStartup(MAKEWORD(2, 2), &d) != 0) return 2;
    std::thread a(Play, 29510, "", 3, 0u, false), b(Play, 29511, "K7PM4", 2, 0u, true), c(Play, 29512, "", 2, 4u, false);
    a.join();
    b.join();
    c.join();
    std::thread d1(PlayPool, 7, "K7PM4", 2, 0), e1(PlayPool, 8, "", 1, 3);
    d1.join();
    e1.join();
    printf("%s\n", g_failed ? "FAILED" : "All passed");
    return g_failed != 0;
}
