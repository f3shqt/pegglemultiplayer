// 8-ball pool: the contract between the game (pool_play.cpp, no Windows, no Peggle)
// and the screen inside Peggle (pool_screen.cpp).
#pragma once
#include <memory>
#include <vector>
#include "pool_rules.h"
namespace pool {

// Everything on screen is in Peggle's 800x600 pixels, as doubles. The simulation keeps its whole numbers.
constexpr double kTableX = 120, kTableY = 172;          // screen place of the playing area's corner; it is 560 x 280
constexpr double kLineX = kTableX + 140;                // the line for the break: in Placing with game.breaking the cue ball stays left of it
struct Point { double x = 0, y = 0; };
constexpr double kShotSeconds = 30;                     // for SetClock

enum class Phase : uint8_t { Aiming, Placing, Rolling, Over };

// What can be changed while playing, to find out what feels right. Whole numbers: they go into the simulation.
struct Tuning {
    i32 rollPerMille = 1000, powerPerMille = 1000, pocketPerMille = 1000;   // of the values in pool_sim.h
    bool operator==(const Tuning& o) const { return rollPerMille == o.rollPerMille && powerPerMille == o.powerPerMille && pocketPerMille == o.pocketPerMille; }
};

struct BallView { Point at; bool in = true; double rolled = 0; Point heading; };    // rolled: distance, to turn the picture

struct View {
    Phase phase = Phase::Aiming;
    Game game;                                          // turn, colors, foul, winner
    BallView balls[kBalls];
    // Aiming
    double angle = 0;                                   // of the shot
    double power = 0;                                   // 0..1
    bool pulling = false;                               // the button is down and the power is being chosen
    bool aimHits = false;                               // the line ends at a ball, not at a cushion
    Point aimEnd;                                       // center of the cue ball where the line ends
    int aimBall = -1;                                   // the ball it hits, and which way that one goes
    Point aimBallTo;                                    // draw the short line from balls[aimBall].at to here
    Point aimCueTo;                                     // and one from aimEnd to here: where the cue ball goes after hitting aimBall
    // Placing
    bool placeOk = false;                               // the cue ball may lie where it is now
    std::vector<int> potted;                            // in the order they fell
    int turnNumber = 0;
    Tuning tuning;                                      // of the table as it is now; a new one waits while balls roll
    double timeLeft = -1;                               // seconds to place and shoot; -1 without a clock. Stands still while balls roll
};

// ball: which one was hit, touched a cushion or fell. For Foul the Foul, ColorsChosen the shooter's color, TurnChanged whose
// turn it is, GameOver the winner. At the end of a shot they come in this order: Foul, EightBack, ColorsChosen, TurnChanged, GameOver.
enum class What : uint8_t { Shot, BallHit, Cushion, Potted, CuePotted, Foul, TurnChanged, ColorsChosen, EightBack, GameOver };
struct Happened { What what; int ball = 0; double force = 0; Point at; };   // force 0..1. For sounds, texts and effects

class IPlay {
public:
    virtual ~IPlay() = default;
    virtual void New(uint32_t seed, int whoBreaks) = 0; // begins with Placing: the breaker puts the cue ball behind the line
    virtual void SetTuning(const Tuning&) = 0;          // takes effect with the next shot
    virtual Tuning GetTuning() const = 0;
    // The shot clock, for placing and aiming together. Off (0) until this is called; New keeps it. It is full again for every shot.
    // At the end the turn is over with Foul::Time, also in the middle of a pull. decides false: it only shows the time and waits
    // at 0 for TimeUp, for the PC that watches the other one's turn online. The same seconds again don't start it anew.
    virtual void SetClock(double seconds, bool decides) = 0;
    virtual void TimeUp() = 0;                          // the turn ends now, with or without a clock. Ignored while balls roll and after the game
    // Mouse, in 800x600 pixels. Ignored when it isn't allowed. In Placing: move the cue ball, click to put it down.
    // In Aiming: move to aim, hold and pull back for power, let go to shoot. Less than 5% power cancels.
    virtual void MouseMove(double x, double y) = 0;
    virtual void MouseDown(double x, double y) = 0;
    virtual void MouseUp(double x, double y) = 0;
    virtual void CancelPull() = 0;                      // right click, Esc, or the window lost the focus
    virtual void FineAim(int steps) = 0;               // tenths of a degree clockwise, before pulling
    // Time in seconds since the last call, for the balls and the clock. Runs whole ticks of 1/100 s and at most 10 of them, so a pause doesn't jump.
    // The clock too loses at most 1/10 s in one call.
    virtual void Advance(double seconds) = 0;
    virtual const View& Now() const = 0;                // balls are placed between two ticks, for smooth movement
    virtual std::vector<Happened> TakeHappened() = 0;   // since the last call, in order
};
std::unique_ptr<IPlay> CreatePlay();

// ---------------------------------------------------------------- a table that two PCs share, see pool_online.h
// Everything that can matter for a later shot: where the balls lie, all at rest, and what the rules remember.
struct Position { State balls; Game game; };
constexpr int kLastFoul = 6;                            // Foul::Time; what may come from the network
u64 HashOf(const Position& p);
// Could a game look like this? Balls inside and apart, and rules that go with them. For one that comes from the network.
bool Legal(const Position& p, const Tuning& t);
bool InLimits(const Tuning& t);

// A whole turn. The table it begins from follows from the end of the last shot and from the tuning alone, however often
// the tuning was changed in between.
struct Stroke {
    bool placed = false;                                // the cue ball was in hand, and was put down here
    Vec place;
    Vec v;                                              // of the cue ball
    Tuning tuning;
};
struct Pose {                                           // what the player is doing now, only for the other one's eyes
    bool placing = false, pulling = false;
    Vec cue;                                            // the middle of the cue ball
    i32 dx = 0, dy = 0;                                 // the way of the shot, of any length
    int pull = 0;                                       // thousandths
};

class ITable : public IPlay {
public:
    virtual void Watch(bool on) = 0;                    // somebody else plays: the mouse does nothing
    virtual Pose Posing() const = 0;
    virtual void Show(const Pose& p) = 0;               // of the other player. The next shot doesn't depend on it
    virtual bool TakeStroke(Stroke& s) = 0;             // the mouse has played this one since the last call
    // The table that this stroke would be played from. False if it isn't allowed now.
    virtual bool Ready(const Stroke& s, Position& before) const = 0;
    // Plays it, as if by the mouse, or from another table than ours. False: not allowed, and nothing has changed.
    virtual bool Strike(const Stroke& s, const Position* instead = nullptr) = 0;
    // Of the latest shot: the table it was played from, and how it will end, which is known at once.
    virtual const Position& Before() const = 0;
    virtual const Position& After() const = 0;
    virtual int Ticks() const = 0;                      // how long it rolls
    virtual void EndWith(const Position& p) = 0;        // another table instead of ours when this shot has ended
};
std::unique_ptr<ITable> CreateTable();

} // namespace pool
