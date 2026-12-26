// One whole Duel mod with a simulated Peggle around it, for test_duel_online.cpp. Every side is
// a DLL of its own, as in the game, so two copies in one program share nothing. Only plain
// values cross the border: each side has its own C++ library.
#pragma once
#include <cstdint>

struct SideRules {              // see duel_fake.h
    uint32_t board = 1;         // the same on both sides
    bool extraTurns = false;
    int bucket = 50;            // 640: catches every ball
    int spoil = 0;              // points too many after the last shot, on this side only
    bool noEndBoard = false;    // no board after the last shot, as in Peggle
    int drift = 0;              // shots in 1000 that go differently on this side only
    bool startDiffers = false;
    bool cannotOpen = false;    // this Peggle does not open the level
    int loadTicks = 20;
    bool sleeps = false;        // never shoots: only the time limit does
    int think = 40;             // frames before a shot, at most
    bool hasty = false;         // clicks in the very first moment that the game allows it
    int presses = 0;            // one in so many frames of a shot; 0: never
    uint32_t seed = 1;          // of what this player does
};

struct SideBoard { int turn, shooter, points[2], balls[2]; uint32_t hash; };

struct SideState {              // after the latest frame
    bool again;                 // the bucket gave this turn
    int phase, me, turn, shooter, winner, end, repairs, net;
    int points[2], balls[2], wins[2];
    bool iAgreed, theyAgreed, slow, off;    // off: an error switched the mod off
    uint32_t id;                // of the setup, and what is in it
    int stage, level, character[2], first;
    bool inOrder;
    uint8_t rules[16];          // duel::Rules, and those that the game was opened with
    uint8_t startedRules[16];
    int series[2], toWin, timeLeft, timeUps;
    // The simulated game
    bool onScreen, locked, flying, over;
    int starts, shots, boardShooter, boardPoints[2], boardBalls[2];
    int startedStage, startedLevel, startedCharacter[2];
    uint32_t seed, hash;        // of the level; of the board without its bucket
    SideBoard shotFrom;         // the board at the latest shot, before it. A turn can begin and be shot in one frame
    int late;                   // inputs that came after their tick
    char misuse[120], endText[256], names[2][32];
    // Pool. The screen is simulated, the game behind it is the real one
    bool pool;                  // chosen in the setup
    bool table;                 // the table is open; the rest is what the screen was told
    int turns, differences, breaker, tableWinner;
    bool mine, rolling, tableOver;
    uint32_t tableHash;         // where the balls lie
    char ended[64];
    int thoughts, difficulty;   // shots found by Peggle's computer player for the bot, and how it was asked
    float fired;                // the angle of the latest shot that was not this player's
};

class ISide {
public:
    virtual bool Ready() = 0;                       // once, after loading
    virtual void Play(const SideRules& r) = 0;      // from the next game on
    virtual void Frame() = 0;                       // 10 ms of Peggle: tick, player, mod, drawing
    virtual void Get(SideState& out) = 0;
    virtual void Quit() = 0;                        // the player closes the board with Peggle's own menu
    virtual void MenuButton() = 0;
    virtual void Wish(int wish) = 0;                // a button on the pool screen: pool::screen::Wish
    // What the player sees and does: 800x600
    virtual bool Find(const char* text, int& x, int& y) = 0;        // the middle of exactly this text
    virtual bool Shows(const char* part) = 0;
    virtual int Text(int i, char* out, int size) = 0;               // all texts, one by one; 0: no more
    virtual void Click(int x, int y) = 0;
    virtual void Key(int vk) = 0;
    virtual void Type(const char* text) = 0;
protected:
    ~ISide() = default;
};
using DuelSideFn = ISide* (__cdecl*)();     // exported as "DuelSide"
