// The show before a game in Chaos Mode, and a shorter one during it: Peggle's Lucky Spin wheel, up to eight at once. Only looks and sounds, so it may use the clock.
// Which effects are on it and which one wins is settled before it starts, see SpinsFor.
#pragma once
#include "chaos.h"

namespace pvp {
namespace chaos {
namespace wheel {

void Start(const Spins& spins, bool quick = false);     // from the frame. The board is there and stands still behind it
void Stop();                        // the board is gone, or there is no more need for it
bool Showing();                     // from Start until its end. The turn waits for that
void Update();                      // each frame while it shows: the sounds, and its end
void Draw(void* graphics);          // inside Events::onDraw, over the board
void Quiet(bool on);                // tests only: no sound at all

} // namespace wheel
} // namespace chaos
} // namespace pvp
