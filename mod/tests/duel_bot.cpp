// PeggleBot: the bot of src/bot.h over the real connection, for our own tests. Players have it in the mod's menu.
// Here it can't ask Peggle for a good shot in Duel, so it shoots in a random direction.
#include "../src/bot.h"                 // before windows.h, which takes the words near and far
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <random>
#include <thread>

#ifndef BOT_HURRY
#define BOT_HURRY 1      // the test lets the balls roll faster
#endif

namespace {

using namespace pvp;
using bot::Bot;
using Clock = std::chrono::steady_clock;

volatile LONG g_stop = 0;
BOOL WINAPI OnCtrl(DWORD) { InterlockedExchange(&g_stop, 1); return TRUE; }

uint32_t Ticks() {
    return uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
}

struct Options {
    bot::Options bot;
    std::string address = "127.0.0.1";
    std::string code;           // join code, never shown
    LobbyPlace lobby;           // with a name: into that lobby. Its password is never shown
    uint16_t port = kDefaultPort;
};

void Say(const char* format, ...) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    char text[512];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);
    printf("%02u:%02u:%02u  %s\n", t.wHour, t.wMinute, t.wSecond, text);
    fflush(stdout);
}

class Runner {
public:
    explicit Runner(const Options& o) : opt_(o), bot_(o.bot, [this](const Message& m) { if (net_) net_->Send(m); }) {}

    int Run() {
        Say("%s, seed %u. Press Ctrl+C to stop.", opt_.bot.name.c_str(), opt_.bot.seed);
        if (!opt_.lobby.name.empty()) Say("Joining the lobby (retrying until it is there)...");
        else Say("Joining %s:%u (retrying until the host is up)...", opt_.address.c_str(), opt_.port);
        while (!g_stop && !done_) {
            Tick();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        if (net_) {
            if (connected_) { Message bye; bye.type = MsgType::Bye; net_->Send(bye); }
            net_->Close();
            std::this_thread::sleep_for(std::chrono::milliseconds(300)); // let Bye go out
        }
        Say("Stopped after %d game(s): %d won, %d lost, %d drawn.", bot_.Games(), bot_.Won(), bot_.Lost(), bot_.Drawn());
        return exitCode_;
    }

private:
    void Open() {
        net_ = CreateNet();
        net_->SetJoinCode(opt_.code);   // checked in main; Join fails if it is bad
        connected_ = false;
        if (opt_.lobby.name.empty()) net_->Join(opt_.address, opt_.port);
        else net_->Lobby(false, opt_.lobby);
    }

    void Drop(const std::string& why) {
        if (connected_) Say("Disconnected: %s", why.empty() ? "the connection ended" : why.c_str());
        else if (why != lastError_) Say("Not connected yet: %s", why.c_str());
        lastError_ = connected_ ? "" : why;
        net_->Close();
        net_.reset();
        connected_ = false;
        retryAt_ = Clock::now() + std::chrono::seconds(opt_.lobby.name.empty() ? 2 : 7);  // a lobby server only takes so many tries a minute
    }

    void Tick() {
        if (!net_) {
            if (Clock::now() >= retryAt_) Open();
            return;
        }
        const NetState state = net_->State();
        if (state == NetState::Connected && !connected_) {
            connected_ = true;
            Say("Connected.");
            bot_.Connected();
        }
        Message m;
        while (bot_.Ended() == Bot::End::No && net_->Poll(m)) {
            bot_.Receive(m);
            m = Message();
        }
        if (bot_.Ended() == Bot::End::No && (state == NetState::Failed || state == NetState::Closed)) { Drop(net_->Error()); return; }
        bot_.Step();
        switch (bot_.Ended()) {
        case Bot::End::No: break;
        case Bot::End::Enough: done_ = true; break;
        case Bot::End::Version: exitCode_ = 2; done_ = true; break;
        case Bot::End::Left: Drop("the other player left"); break;
        case Bot::End::Broken: Drop("the pool game was stopped"); break;
        }
    }

    Options opt_;
    std::unique_ptr<INet> net_;
    Bot bot_;
    std::string lastError_;
    Clock::time_point retryAt_;
    bool connected_ = false, done_ = false;
    int exitCode_ = 0;
};

// Accepts what a tunnel service shows, such as tcp://host.example:12345. A port in
// the address replaces --port.
bool ReadAddress(std::string a, Options& o) {
    const size_t scheme = a.find("://");
    if (scheme != std::string::npos) {
        if (_stricmp(a.substr(0, scheme).c_str(), "tcp") != 0) return false;
        a.erase(0, scheme + 3);
    }
    while (!a.empty() && a.back() == '/') a.pop_back();
    const size_t colon = a.find(':');
    if (colon != std::string::npos && a.find(':', colon + 1) == std::string::npos) { // else IPv6
        const std::string port = a.substr(colon + 1);
        if (port.empty() || port.size() > 5 || port.find_first_not_of("0123456789") != std::string::npos) return false;
        const int n = atoi(port.c_str());
        if (n < 1 || n > 65535) return false;
        o.port = uint16_t(n);
        a.erase(colon);
    }
    o.address = a;
    return !a.empty();
}

int Usage(const char* problem) {
    std::string can;
    for (const uint8_t c : duel::kPlayable) can += (can.empty() ? "" : ", ") + std::to_string(c + 1);
    if (problem) printf("%s\n\n", problem);
    printf("PeggleBot: a practice opponent for online Duel and 8-ball pool.\n\n"
           "In Peggle open Multiplayer, choose Host, run PeggleBot, then start the game.\n"
           "The host chooses the game. The bot always joins: it can't host.\n\n"
           "  --address A     host to join (default 127.0.0.1), also as tcp://host:port\n"
           "  --code C        join code (5 letters and digits), if the host uses one\n"
           "  --port N        port (default %u)\n"
           "  --lobby NAME    join this lobby instead; --address is then the lobby server's\n"
           "  --password P    the lobby's password; without it: a lobby that has none\n"
           "  --name NAME     up to 24 characters\n"
           "  --character N   in Peggle's order, now one of %s (default: any of them)\n"
           "  --level L       easy, normal (default) or hard, only for pool\n"
           "  --speed S       seconds it takes to aim (default 4)\n"
           "  --seed N        repeat the same shots\n"
           "  --games N       play N games in a row, then exit\n", kDefaultPort, can.c_str());
    return problem ? 64 : 0;
}

} // namespace

int main(int argc, char** argv) {
    Options o;
    o.bot.name = "PeggleBot";
    o.bot.seed = std::random_device{}();
    o.bot.clock = Ticks;
    o.bot.hurry = BOT_HURRY;
    o.bot.say = [](const std::string& s) { Say("%s", s.c_str()); };
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--help" || a == "-h") return Usage(nullptr);
        if (i + 1 >= argc) return Usage(("Unknown option or missing value: " + a).c_str());
        const std::string v = argv[++i];
        char* end = nullptr;
        const double n = strtod(v.c_str(), &end);
        const bool number = !v.empty() && *end == 0 && std::isfinite(n) && n >= 0;
        if (a == "--address") {
            if (!ReadAddress(v, o)) return Usage("--address must look like host, host:port or tcp://host:port.");
        } else if (a == "--code") {     // never repeated on screen
            o.code = FormatJoinCode(v);
            if (o.code.empty()) return Usage("A join code has exactly 5 letters and digits.");
        }
        else if (a == "--lobby" && !v.empty()) o.lobby.name = v;
        else if (a == "--password") o.lobby.password = v;
        else if (a == "--name" && !v.empty()) o.bot.name = v.substr(0, 24);
        else if (a == "--port" && number && n >= 1 && n <= 65535) o.port = uint16_t(n);
        else if (a == "--character" && number && n >= 1 && n <= duel::kCharacters && duel::Playable(int(n) - 1)) o.bot.character = int(n) - 1;
        else if (a == "--speed" && number && n <= 3600) o.bot.speed = n;
        else if (a == "--level" && (v == "easy" || v == "normal" || v == "hard")) o.bot.level = v == "easy" ? bot::Easy : v == "hard" ? bot::Hard : bot::Normal;
        else if (a == "--games" && number && n <= 1000000) o.bot.games = int(n);
        else if (a == "--seed" && number && n <= 4294967295.0) o.bot.seed = uint32_t(n);
        else return Usage(("Bad option or value: " + a + " " + v).c_str());
    }
    if (o.lobby.name.empty() && !o.lobby.password.empty()) return Usage("--password goes with --lobby.");
    o.lobby.open = o.lobby.password.empty();
    o.lobby.server = o.address;
    o.lobby.port = o.port == kDefaultPort ? kLobbyPort : o.port;
    SetConsoleCtrlHandler(OnCtrl, TRUE);
    return Runner(o).Run();
}
