// The practice opponent. It has no Peggle and no board. It says so with Packet::noBoard, and the host's game then
// works out the bot's shots too. In 8-ball pool it has a whole table like anyone else.
//
// In the mod it sits on the other side of an INet that is no connection at all: "Play the bot" hosts on it, and the
// match, the pool table and the menu notice nothing. tests/duel_bot.cpp lets the same bot play over a real one.
#pragma once
#include "pool/pool_online.h"       // before windows.h, which takes the words near and far
#include "pool/pool_player.h"
#include <functional>
#include <memory>
#include <random>
#include <string>
#include "duel.h"
#include "duel_game.h"

namespace pvp {
namespace bot {

enum Level { Easy, Normal, Hard, Levels };

struct Options {
    std::string name = "Bot";
    Level level = Normal;
    double speed = 4;           // seconds between the start of its turn and its shot
    int character = -1;         // -1: any
    uint32_t seed = 0;
    uint32_t (*clock)() = nullptr;      // ms
    int games = 0;              // stops after so many; 0: never
    int hurry = 1;              // the tests let the balls of pool roll faster
    // Peggle's own computer player, see duel_game.h. Without it the bot shoots in a random direction in Duel.
    bool (*think)(int difficulty) = nullptr;
    duel::Thought (*thinking)(float& angle) = nullptr;
    std::function<void(const std::string&)> say;        // what happens, with the other player's name in it
    std::function<void(const char*)> note;              // for the mod's log
};

class Bot {
public:
    enum class End { No, Enough, Left, Broken, Version };       // Enough: Options::games. Left: the other one said goodbye

    Bot(const Options& o, std::function<void(const Message&)> send);
    void Connected();           // a new opponent
    void Receive(const Message& m);
    void Step();                // as often as possible
    End Ended() const { return end_; }
    int Won() const { return won_; }
    int Lost() const { return lost_; }
    int Drawn() const { return drawn_; }
    int Games() const { return won_ + lost_ + drawn_; }

private:
    double Rand(double lo, double hi) { return std::uniform_real_distribution<double>(lo, hi)(rng_); }
    uint32_t After(double seconds) const { return opt_.clock() + uint32_t(seconds * 1000); }
    bool Due(uint32_t at) const { return int32_t(opt_.clock() - at) >= 0; }
    void Say(const char* format, ...);
    void Send(const duel::Packet& p);
    void Follow(const duel::Packet& p);
    void Agree();
    void Read(const duel::Rules& rules);
    void Result(const duel::Result& r);
    void Turn(int shooter);
    void Play();
    void Shoot(float angle);
    void StartPool(const duel::Setup& s);
    void PlayPool();
    void Over(int winner);

    Options opt_;
    std::function<void(const Message&)> send_;
    std::mt19937 rng_;
    End end_ = End::No;
    std::string them_ = "Opponent";
    std::unique_ptr<pool::Session> pool_;   // the game of pool that is on, or was the last one
    int fine_;                  // the aim moves 25 times a second
    pool::Player player_;
    int breaks_ = -1;           // who broke in it
    uint32_t shootAt_ = 0, nextAim_ = 0, stepped_ = 0;
    double nextStep_ = 0;       // ms after stepped_
    double aimFor_ = 0;
    float from_, to_;
    enum class Mind { Pause, Thinking, Random } mind_ = Mind::Random;
    uint32_t thinkAt_ = 0, giveUp_ = 0;
    double limit_ = 0;          // seconds for a shot; 0: none
    std::string rules_ = "\n";  // what it said about them last
    uint32_t agreed_ = 0, game_ = 0, turn_ = 0;     // setup ids, and the turn in this game
    int first_ = 0;
    bool playing_ = false, myTurn_ = false;
    int won_ = 0, lost_ = 0, drawn_ = 0;
};

// The bot as the other end. Host is at once connected to it. Nothing here opens a socket, starts a thread or reaches
// another program: the bot thinks inside Poll, on the caller's thread, and is gone with Close.
std::unique_ptr<INet> CreateBotNet(const Options& o);

} // namespace bot
} // namespace pvp
