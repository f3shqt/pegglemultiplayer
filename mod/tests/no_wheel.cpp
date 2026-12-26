// In place of src/chaos/wheel.cpp for tests that play boards: a show of three frames, without pictures or sounds.
#include "../src/chaos/wheel.h"

namespace pvp {
namespace chaos {
namespace wheel {

static int g_left = 0;
void Start(const Spins&, bool) { g_left = 3; }
void Stop() { g_left = 0; }
bool Showing() { return g_left > 0; }
void Update() { if (g_left > 0) --g_left; }
void Draw(void*) {}
void Quiet(bool) {}

} // namespace wheel
} // namespace chaos
} // namespace pvp
