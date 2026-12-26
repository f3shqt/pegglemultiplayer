// Between Chaos Mode and duel_game.cpp, which knows the shots. Everything here does nothing while no effect is on.
#pragma once
#include "chaos.h"
#include <string>

namespace pvp {
namespace chaos {

struct Shots {                      // what only duel_game.cpp knows. All are set
    void* (*board)() = nullptr;     // of our Duel, or null
    bool (*flying)() = nullptr;
    uint32_t (*step)() = nullptr;
    uint32_t (*seed)() = nullptr;   // of this turn
    bool (*mine)() = nullptr;       // the flying shot is the player's on this PC
    bool (*byBot)() = nullptr;      // it is the bot's
};
bool Install(const Shots& shots, std::string& error);   // the hooks that only effects need
// How far from its place the picture that is being drawn shows an object. Without it: never.
void SetShift(bool (*shift)(void* object, float& dx, float& dy));
void Remove();

void Open(const Plan* plan);        // for the next board. Null: an ordinary Duel
uint32_t Active();                  // the effects that are on, as bits
bool On();
void Start();                       // see Part in rules.h for all of these
bool Turn(Spins& spins);            // true: the wheels have turned, and these effects are on now
void Begin();
void StepAll();
void Ended();
void Over();
bool Decided();                     // the turn is over, and somebody has won with it although the board is not empty
void Aiming();
bool HoldsAim();                    // the cannon is not where the mouse is, so a click must not look there again
bool Click(int32_t& value);         // while the balls are in play. True: this is a choice, for Chosen on both PCs
void Chosen(int32_t value);
bool Takes(int32_t value);          // could be a choice in this game
float Slip();                       // what the bot's shot is off by, in radians
int Oranges();
void Draw(void* graphics);

Saved& State();                     // of the board that is on
bool Valid(const Saved& s);         // could be a board of this game
void Restore(const Saved& s);       // a board has been read, and this belongs to it

} // namespace chaos
} // namespace pvp
