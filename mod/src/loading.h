// Peggle's loading screen lasts at least 12.5 seconds, however fast the files load: the logos
// take 2.5 or 5.5 seconds, and after them the bar may only fill at a fixed speed. This ends the
// wait once everything really is loaded. It skips no loading and leaves the click to the player.
//
// "Fast=0" under [Loading] in PegglePvP.ini turns it off. The times go to the log either way.
#pragma once
#include <string>

namespace pvp {
namespace loading {

using Line = void (*)(const char* text);

// Call it as early as possible; the mod must stay loaded from then on. Changes nothing and says
// why if this is not the loading screen of Peggle Deluxe 1.01.
bool Install(bool fast, Line log, std::string& error);
void Uninstall();

} // namespace loading
} // namespace pvp
