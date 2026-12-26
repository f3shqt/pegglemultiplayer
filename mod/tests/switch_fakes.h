// Stand-ins for what the player's switches switch: for the tests of duel_main.cpp without a game.
#pragma once
#include "../src/bigpictures.h"
#include "../src/bigsurface.h"
#include "../src/borderless.h"
#include "../src/options.h"
#include "../src/widescreen.h"
#include <utility>

namespace pvp {
namespace options {
static bool g_known = true, g_in = false;
static Switch g_shown[Count];
static Requests g_clicked = Unchanged();
bool Install(std::string& error) { g_in = g_known; if (!g_known) error = "Another window."; return g_known; }
void Uninstall() { g_in = false; }
bool Installed() { return g_in; }
static bool g_fullTicked = false;
static int g_clickedFull = -1;
int TakeFullscreen() { return std::exchange(g_clickedFull, -1); }
void Set(const Switch (&now)[Count], bool full) { g_fullTicked = full; for (int i = 0; i < Count; ++i) g_shown[i] = now[i]; }
int Take(Which which) { return std::exchange(g_clicked[which], -1); }
} // namespace options
namespace borderless {
static bool g_known = true, g_wanted = false, g_on = false, g_full = false, g_small = false;
static int g_toWindow = 0;
static std::string g_refuse, g_why;
bool Known(std::string& error) { if (!g_known) error = "Test."; return g_known; }
void Want(bool on) { if (on && !g_wanted) g_why.clear(); g_wanted = on; }
void Tick() {
    if (g_wanted && !g_full && !g_refuse.empty()) { g_why = g_refuse; g_wanted = false; }
    g_on = g_wanted && !g_full;
}
bool On() { return g_on; }
bool Fullscreen() { return g_full; }
bool OnlyFullscreen() { return g_small; }
bool SetFullscreen(bool on) { g_toWindow += g_full && !on; g_full = on; return true; }
bool Picture(int&, int&) { return false; }
void SetBeside(int (*)(int, int, int)) {}
std::string Why() { return g_why; }
std::string News() { return {}; }
void Leave() { g_wanted = g_on = false; }
} // namespace borderless
namespace bigpictures {
static bool g_files = true;
bool HaveFiles(const std::wstring&) { return g_files; }
} // namespace bigpictures
namespace bigsurface {
static int g_larger = -1;
static bool (*g_window)(int&, int&) = nullptr;
void ShowLarger(bool larger) { g_larger = larger; }
void SetWindowPicture(bool (*of)(int&, int&)) { g_window = of; }
int BesidePicture(int, int, int) { return 0; }
} // namespace bigsurface
namespace widescreen {
static bool g_known = true, g_in = false, g_on = false;
static std::wstring g_folder;
bool Install(const std::wstring& folder, std::string& error) { g_folder = folder; g_in = g_known; if (!g_known) error = "Another Peggle."; return g_known; }
static bool g_optionsReady = false;
static bool g_classic = false;
void Want(bool on, bool classic) { g_on = on; g_classic = classic; if (on) g_optionsReady = options::Installed(); }
bool Classic() { return g_classic; }
std::string News() { return {}; }
} // namespace widescreen
} // namespace pvp
