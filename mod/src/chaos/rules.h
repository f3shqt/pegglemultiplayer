// What an effect of Chaos Mode can do, and what it can ask for. Each effect has a file of its own in this folder
// and a row in the table of rules.cpp. rules.cpp calls them from inside the game, on its main thread.
#pragma once
#include "chaos.h"
#include <string>
#include <vector>

namespace pvp {
namespace chaos {

struct Point { float x = 0, y = 0; };

// One for each effect and ability. Whatever is null does nothing. The ones marked (L) are logic: they run in
// the same order and in the same step on both PCs, with the same precision and the same Saved.
struct Part {
    void (*start)() = nullptr;      // (L) it comes on: before the first turn, or between two shots. It may have been on before
    void (*stop)() = nullptr;       // (L) it goes, between two shots, and leaves the board as if it had never been there
    void (*turn)() = nullptr;       // (L) a shot is over and the next turn is set up. Before the boards are compared
    void (*begin)() = nullptr;      // (L) the shot is about to leave the cannon
    void (*step)() = nullptr;       // (L while Flying()) before each step of the game, 100 a second. Also between the
                                    // shots, where each PC goes its own way until the next shot's board is loaded
    // (L) A ball or a power is about to hit this peg. False: it does not count, as if nothing had been hit.
    bool (*touch)(void* ball, void* peg, bool byPower) = nullptr;
    // (L) It has. `first`: it was not lit before.
    void (*hit)(void* ball, void* peg, bool byPower, bool first) = nullptr;
    void (*ended)() = nullptr;      // (L) all balls are gone, and the game is about to count the shot
    void (*over)() = nullptr;       // (L) the last orange peg is gone or the balls are, and nobody has won yet
    bool (*decided)() = nullptr;    // (L) the shot has been counted, and the board goes on. True: somebody has won already,
                                    // by points. Asked before the next turn, but not when the bucket gives a second go
    int (*oranges)() = nullptr;     // (L) how many orange pegs a new board gets. Null or 0: as Peggle does
    bool (*valid)(const Own&) = nullptr;    // whether data from the other PC makes sense. Null: all zero
    void (*loaded)() = nullptr;     // a board has just been read, also our own: every pointer into it is new
    void (*aiming)() = nullptr;     // only on the shooter's PC, each step before the shot
    void (*draw)(void* graphics) = nullptr;     // each picture, over the board. Must not touch the game
    // (L) A ball has just bounced off something that is not a peg, or lies on it. Once in a step for each such pair.
    void (*contact)(void* ball, void* object) = nullptr;
    // Each picture too, but in the middle of the board's: over its pegs and under its balls, texts and dialogs. It moves
    // and grows with the board, so everything is in the board's coordinates. Use Picture and Shown.
    void (*paint)(void* graphics) = nullptr;
    // (L) What a ball's speed gains in its next step, besides gravity. Also asked for the aim guide's ball and for the
    // bot's tries, so it must not change anything.
    Point (*pull)(void* ball) = nullptr;
    // (L) The share of its speed that a ball keeps as it bounces off this. Peggle's own counts if it is higher; 0: only that.
    // Also asked for the guide and the bot.
    float (*bounce)(void* ball, void* object) = nullptr;
    float (*slip)() = nullptr;      // what the bot's shot is off by, in radians
    // Only on the shooter's PC: the player has clicked while the balls are in play. True: `value` is their choice. It travels.
    bool (*click)(float& value) = nullptr;
    void (*chosen)(float value) = nullptr;      // (L) that choice, before the same step on both PCs
    bool (*takes)(float value) = nullptr;       // whether a choice from the other PC makes sense
    // The same, over the pegs, walls and balls, but under the cannon, the bucket, the frame and the texts. In the board's
    // coordinates: the game has moved `graphics` there, and it also zooms.
    void (*under)(void* graphics) = nullptr;
    void (*behind)(void* graphics) = nullptr;   // the same, but the pegs, walls and balls come over it
    bool (*calm)() = nullptr;       // (L) the ball comes close to the last orange peg. True: no slow motion and no zoom
    // For pictures. Draws a peg that is not lit its own way, and says so. `original` can be called with another `info`.
    using Draws = void (*)(void* info, void* peg, void* graphics);
    bool (*paintPeg)(void* peg, void* graphics, bool brick, Draws original) = nullptr;
    bool (*secret)(void* peg) = nullptr;        // True: the flash on this peg, as when it turns purple or green, is left out
    // The game makes a brick's picture from a straight one, once for each of the rows 0 to 7. Null: with its own.
    void* (*straight)(int row) = nullptr;
};

// ------------------------------------------------------------- the state
Own& Data();                        // of the effect that is being called
bool Started();                     // in `start`: the game is on already
bool Now(Ability a);                // this ability is on the current turn
bool Flying();                      // a shot that both PCs play is on
uint32_t Step();                    // of that shot, from 0
// A number that is the same on both PCs. It depends on the level's seed, the turn, during a shot also on the
// step, and on `what`: two draws in one step need two of those. Take a number below 0x1000 and one's own file.
uint32_t Random(uint32_t what);

// ------------------------------------------------------------- the board. It has its own coordinates: 650 x 560, with
// the side walls at x 0 and 650 and the middle at 325. On the 800x600 screen, where `draw` draws, it begins at (75, 40).
void* Board();
void* Logic();
inline Point OnScreen(Point board) { return {board.x + 75, board.y + 40}; }
struct Peg { void* object; void* info; int id; };   // id: its place in the level's own list. The same on both PCs
enum { Blue = 1, Orange, Purple, Green };
std::vector<Peg> Pegs(bool cleared = false);        // in that order. Without the ones that are lit or gone
Point Center(void* object);
int TypeOf(void* peg);
void SetType(void* peg, int type);                  // changes the color, with the game's own lists. It follows the purple peg
bool Lit(void* peg);
std::vector<void*> Balls();                         // in play, in the order in which they came
Point Speed(void* ball);                            // pixels in a step
void SetSpeed(void* ball, Point v);
void Move(void* object, Point p);
int Player();                                       // whose turn it is
int ScoreOf(int player);                            // before this shot
int OrangesLeft();
int ShotScore();                                    // so far, without the bonuses
int Multiplier();                                   // Fever's 1, 2, 3, 5 or 10
void Light(void* ball, void* peg);                  // as if a power had hit it: points, sound and glow
void AddToShot(int points);                         // plainly on top of this shot's points
void AddToPeg(int points);                          // as if the last peg had been worth that much more
bool Counts();                                      // the shot hit an orange peg, or doesn't need to: its points stay
bool Counting();                                    // the points of this shot are not yet in the score
int StylePoints();                                  // the bonuses of this shot
void AddStylePoints(int points);
int BallsOf(int player);                            // left
int TurnsLeft(int power);                           // of one of the game's powers, for the current player
std::vector<void*> Objects();                       // all of the level, walls and buckets too, in the level's order
bool Named(void* object, const char* begin);        // whether the level's name for it begins like this
void SayAt(const std::string& text, Point p, uint32_t color = 0xFFFFF27D);   // a floating text, on both PCs or on one

// ------------------------------------------------------------- objects of one's own, made in `start` like the level's.
// They collide, move, and are saved and loaded with the board, so they are found again by their name. Without a peg's
// color they don't count for anything.
void* AddBumper(const char* name, Point p, float radius, uint32_t color);    // Peggle's plain round one. Its name: at most 15 letters
enum { Across = 2, Around = 3 };                    // ways to move, as in the level files: from side to side, in a circle
void Drive(void* object, int way, Point middle, int reach, int period, int phase = 0);  // pixels and steps
void Steer(void* object, Point middle);             // moves the middle of its way
void Shift(void* object, float part);               // so much of its way further on, 0 to 1
// Each copy comes right behind its original, so it is also drawn right behind it.
std::vector<void*> Copy(const std::vector<void*>& objects);
std::vector<void*> Named(const char* name);         // the board's objects of this name, in their order
void Rename(void* object, const char* name);        // at most 15 letters
void Follow(void* object, void* other);             // to the same place on the same kind of way, and as visible
void Redraw(void* brick);                           // its picture is made anew
void ShowBucket();                                  // as the turn needs it, also the wide one
void Switch(void* object, bool on);                 // off: neither seen nor hit
void SwitchSolid(void* object, bool on);            // only whether it is hit
bool Solid(void* object);
std::vector<void*> Solids();                        // all that a ball bounces off now, also pegs. Without the balls
struct Box { float left = 0, top = 0, right = 0, bottom = 0; };
Box BoxOf(void* object);
bool Round(void* object);
bool Turns(void* object);                           // around itself, on its way
Point Later(void* object, float part);              // how far from here it will be after so much of its way, 0 to 1
int AddPeg(int points);                             // points as for one more peg that was hit. Returns what the shot got

// ------------------------------------------------------------- for `paint` and for the ears
Point Shown(void* object);                          // where this picture has it. More pictures than steps: a little before Center
// One of Peggle's pictures by the address of its variable, `radius` from its middle to its sides. part: x, y, width, height
void Picture(void* graphics, uint32_t image, Point middle, float radius, uint32_t tint = 0xFFFFFFFF, bool add = false,
             const int* part = nullptr);
// One of its sounds, by the address of its variable. volume 0 to 1. Not again within a tenth of a second.
void Sound(uint32_t sound, float volume, float halfTones = 0);

// ------------------------------------------------------------- balls and pegs during a shot
bool Fever();                                       // the last orange peg is gone: the rest is only the way to the buckets
bool Closeup();                                     // the picture of the board is enlarged, and `draw` would miss it
float Radius(void* ball);
float Height();                                     // of the board. A ball below it is out
Point Cannon();                                     // the point about which it turns
bool Waiting();                                     // a player may shoot, or the ball is still on its way into the cannon
// Knows a ball again in a later step. Its address alone does not: a new ball can get the place of one that is gone.
struct Mark { void* ball; int serial; bool operator==(const Mark& o) const { return ball == o.ball && serial == o.serial; } };
Mark MarkOf(void* ball);
void* AddBall(Point p, Point speed, void* like);    // one more, burning or with a hat if `like` is. As Multiball does it
void RemoveBall(void* ball);                        // for good. The shot ends with the last one
bool Returns(void* ball);                           // it is a Spooky Ball: it starts again at the top once it has fallen out
void MakeReturn(void* ball);                        // so it does, but the bucket stays open
void FallOut(void* ball);                           // and that is what happens to it now
bool CanBeOrange(void* peg);                        // the level's maker allows it, so it can be reached
int SinceHit(void* peg);                            // steps, for a lit peg
bool Unlight(void* peg);                            // a peg that this shot has lit comes back. False: it is already gone
enum { Multiball = 3, SpaceBlast = 5, SpookyBall = 6, FlowerPower = 9 };
int PowerOf(int player);
void StartPower(void* ball, void* peg, int power);  // from there and at once, with its name over the peg
void Explode(void* ball, void* peg);                // Space Blast from there: lights all within 100
void Glow(void* peg);                               // as on a peg that has just become purple or green
void Spark(Point p, Point speed, uint32_t color, int steps);    // a small star that flies
void Tone(float pitch, float volume, int delay = 0);    // the sound of a peg, `pitch` half tones higher. At most every 6 steps

// ------------------------------------------------------------- what moves, and what `draw` needs
void* Bucket();                                     // null while there is none, as in the fever
bool Moving();                                      // in `step`: false if Peggle leaves this step out, as in slow motion
// Where a peg stands. One that moves by itself does so around `at`, up to `wide` and `high` from it. `tied`: to another one.
struct Stand { Point at; float angle = 0, wide = 0, high = 0; bool tied = false; };
Stand StandOf(void* peg);
void SetStand(void* peg, Point at, float angle);    // in each step: the ball feels how fast it goes. No angle for round ones
bool Mine();                                        // the shot is this PC's player's own. The other PC must not notice
bool ByBot();                                       // (L) it is the bot's, whose shots only one PC plays
float ShotSpeed();                                  // of a ball that leaves the cannon, in pixels in a step
void Hold(void* ball, Point p);                     // it stays there and touches nothing. In each step until LetGo
void LetGo(void* ball, Point speed);
Point Mouse();                                      // on the board. Not for logic
bool Visible(void* object);
float Aim();                                        // the cannon's, in radians. These three only in `aiming`
float SetAim(float angle);                          // turns it there at once, as far as it goes. The angle that came of it
bool AimAtMouse();                                  // false: the mouse has not moved
bool Covered();                                     // a dialog is open, or the picture of the board is enlarged
double Seconds();                                   // by the clock. Only for looks

// ------------------------------------------------------------- one for each file. Listed in rules.cpp
extern const Part kRobinHood;
extern const Part kBumperCars;
extern const Part kBodyguard;
extern const Part kBucketBrigade;
extern const Part kRunawayPeg;
extern const Part kMusicalPegs;
extern const Part kEncore;
extern const Part kTwinCannons;
extern const Part kPowerShuffle;
extern const Part kHotPotato;
extern const Part kChainReaction;
extern const Part kPopcorn;
extern const Part kWindyDay;
extern const Part kMagnetBucket;
extern const Part kRubberRoom;
extern const Part kButterfingers;
extern const Part kPegParade;
extern const Part kSecondLaunch;
extern const Part kFeverRush;
extern const Part kTugOfWar;
extern const Part kFeverFloor;
extern const Part kLightsOut;
extern const Part kMysteryPegs;

} // namespace chaos
} // namespace pvp
