// Robin Hood: whoever is behind when they shoot scores double.
#include "rules.h"

namespace pvp {
namespace chaos {
namespace {

enum { Behind };                    // in Data().data

void Begin() {
    const int me = Player();
    Data().data[Behind] = ScoreOf(me) < ScoreOf(1 - me);
}
// Before the game counts the shot, so the total that it shows is the doubled one. The bonuses are counted apart from it.
void Ended() {
    const int points = ShotScore();
    if (!Data().data[Behind] || points <= 0 || !Counts()) return;
    AddStylePoints(StylePoints());
    AddToShot(points);
    SayAt("Robin Hood! Double score", {325, 122});      // above the game's own count, which begins at 150
}
bool Valid(const Own& s) {
    for (size_t i = 1; i < s.data.size(); ++i) if (s.data[i]) return false;
    return s.data[Behind] == 0 || s.data[Behind] == 1;
}
Part Make() {
    Part p;
    p.begin = Begin;
    p.ended = Ended;
    p.valid = Valid;
    return p;
}

} // namespace
const Part kRobinHood = Make();
} // namespace chaos
} // namespace pvp
