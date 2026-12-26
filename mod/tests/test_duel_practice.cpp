// "Play the bot", from the menu to the end: one whole mod (duel_side.h) with a simulated Duel in place of Peggle.
// No second program and no connection: this process must never have a socket.
//   test_duel_practice <duel_side.dll>
#ifndef PVP_PRACTICE_OFFLINE
#include <winsock2.h>
#include <iphlpapi.h>
#endif
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>
#include "../src/duel.h"
#include "duel_side.h"

using P = pvp::duel::Phase;
static int g_checks = 0, g_failed = 0, g_frames = 0;
#define CHECK(c) do { ++g_checks; if (!(c) && ++g_failed <= 40) std::printf("  FAILED line %d: %s\n", __LINE__, #c); } while (0)

static ISide* g_side;
static SideState g_now;
static P Phase() { return P(g_now.phase); }
#ifndef PVP_PRACTICE_OFFLINE
static bool HasSocket() {
    bool any = false;
    for (const bool tcp : {true, false}) {
        ULONG size = 0;
        const auto ask = [&](void* to) {
            return tcp ? GetExtendedTcpTable(to, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0) : GetExtendedUdpTable(to, &size, FALSE, AF_INET, UDP_TABLE_OWNER_PID, 0);
        };
        ask(nullptr);
        size += 4096;
        std::vector<DWORD> table(size / 4 + 1);
        if (ask(table.data()) != NO_ERROR) { CHECK(!"the list of sockets"); continue; }
        if (tcp) { const auto* t = reinterpret_cast<MIB_TCPTABLE_OWNER_PID*>(table.data()); for (DWORD i = 0; i < t->dwNumEntries; ++i) any |= t->table[i].dwOwningPid == GetCurrentProcessId(); }
        else { const auto* t = reinterpret_cast<MIB_UDPTABLE_OWNER_PID*>(table.data()); for (DWORD i = 0; i < t->dwNumEntries; ++i) any |= t->table[i].dwOwningPid == GetCurrentProcessId(); }
    }
    return any;
}
#endif
static void Tell() {
    char text[128];
    std::printf("    phase %d, turn %d, net %d, table %d, '%s'", g_now.phase, g_now.turn, g_now.net, g_now.table, g_now.endText);
    for (int k = 0; g_side->Text(k, text, sizeof text); ++k) std::printf(" [%s]", text);
    std::printf("\n");
}
static void Frame() {
    g_side->Frame();
    g_side->Get(g_now);
    ++g_frames;
#ifndef PVP_PRACTICE_OFFLINE
    if (g_frames % 500 == 0) CHECK(!HasSocket());
#endif
}
static bool Until(const std::function<bool()>& done, const char* what, int frames = 3000) {
    for (; frames > 0 && !done(); --frames) Frame();
    if (done()) return true;
    ++g_checks; ++g_failed;
    std::printf("  FAILED: waited in vain for %s\n", what);
    Tell();
    return false;
}
static void Press(const char* text) {
    int x = 0, y = 0;
    for (int i = 0; i < 60; ++i) Frame();                       // GetTickCount64 decides when a new page takes clicks
#ifdef PVP_PRACTICE_OFFLINE
    for (int i = 0; i < 75; ++i) Frame();                       // 750 ms on the simulated clock
#else
    Sleep(750);
#endif
    Frame();
    if (!g_side->Find(text, x, y)) { ++g_checks; ++g_failed; std::printf("  FAILED: no button %s\n", text); Tell(); return; }
    g_side->Click(x, y);
    Frame();
}
static bool Start(const char* level) {
    g_side->MenuButton();
    Press("Play the bot"); Press(level); Press("Start");
    return Until([] { return Phase() == P::Lobby && g_now.theyAgreed; }, "the lobby with the bot ready");
}
static bool GameOver(int frames) {
    int last = 0, bots = 0;
    const int before = g_now.thoughts;
    const bool ok = Until([&] {
        if (Phase() == P::TheirTurn && g_now.flying && g_now.turn != last) { last = g_now.turn; ++bots; CHECK(std::fabs(g_now.fired - 4.962389f) < .001f); }
        return Phase() == P::Over;
    }, "the end of the game", frames);
    CHECK(!g_now.repairs && !g_now.off && !g_now.misuse[0] && !g_now.late);
    if (bots) CHECK(g_now.thoughts - before == bots);           // every shot is one that Peggle found
    std::printf("  %d shots by the bot, winner %d\n", bots, g_now.winner);
    return ok;
}

int main(int c, char** v) {
    if (c < 2) return 2;
    const HMODULE dll = LoadLibraryA(v[1]);
    const auto get = dll ? reinterpret_cast<DuelSideFn>(GetProcAddress(dll, "DuelSide")) : nullptr;
    if (!get || !(g_side = get())->Ready()) { std::puts("FAILED: the mod did not start"); return 2; }
    SideRules rules; rules.think = 5; rules.seed = 3;
    g_side->Play(rules);
    Frame();

    std::puts("Duel, twice");
    CHECK(Start("Hard"));
    CHECK(g_side->Shows("Bot") && !g_side->Shows("Kick"));
    Press("Ready to play");
    CHECK(GameOver(200000) && g_now.difficulty == 10);
    { int x, y; Press(g_side->Find("Next level", x, y) ? "Next level" : "Play again"); }
    CHECK(Until([] { return Phase() != P::Over; }, "another game") && GameOver(200000));

    std::puts("then pool, twice");
    Press("Change");
    Press("8-ball pool"); CHECK(Until([] { return g_now.pool && g_now.theyAgreed; }, "the bot to agree to pool"));
    Press("Play pool");
    for (int game = 0; game < 2; ++game) {
        CHECK(Until([] { return g_now.table && !g_now.tableOver; }, "the table"));
        CHECK(Until([] { return g_now.table && g_now.tableOver; }, "the end of the pool game", 600000));
        CHECK(!g_now.differences && !g_now.off);
        std::printf("  %d turns, winner %d\n", g_now.turns, g_now.tableWinner);
        if (!game) g_side->Wish(1);                             // Again
    }
    g_side->Wish(3);                                            // Leave
    CHECK(Until([] { return !g_now.table && Phase() == P::Offline && !g_now.net; }, "the way out"));

    std::puts("left in the middle of a game, and then something else");
    CHECK(Start("Easy"));
    Press("Duel"); CHECK(Until([] { return !g_now.pool && g_now.theyAgreed; }, "the bot to agree to Duel"));
    Press("Ready to play");
    CHECK(Until([] { return Phase() == P::TheirTurn && g_now.difficulty == -1; }, "the bot's turn", 60000));
    g_side->Quit();
    CHECK(Until([] { return !g_now.onScreen && Phase() == P::Over && g_now.winner == 1; }, "the loss"));    // as with a friend
    Press("Leave");
    CHECK(Until([] { return !g_now.net && Phase() == P::Offline; }, "the way out"));
#ifndef PVP_PRACTICE_OFFLINE
    CHECK(!HasSocket());
#endif
    std::printf("%s: %d checks, %d failed, %d frames\n", g_failed ? "FAILED" : "PASSED", g_checks, g_failed, g_frames);
    std::fflush(stdout);
    TerminateProcess(GetCurrentProcess(), g_failed ? 1 : 0);
    return 0;
}
