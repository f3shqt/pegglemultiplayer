// UI for the strictly local version of test_duel_practice. No sockets, clipboard,
// keyboard state, or loading screen hooks. Time advances with the simulated game.
#define NOMINMAX
#include <windows.h>
#include <stdexcept>
#include "../src/loading.h"

namespace pvp { ULONGLONG PracticeMilliseconds(); }
#define GetTickCount64() (::pvp::PracticeMilliseconds())
#define GetKeyState(vk) 0
#define PVP_UI_READ_CLIPBOARD(out) false
#define PVP_UI_WRITE_CLIPBOARD(text) false
#include "../src/duel_ui.cpp"
#undef GetTickCount64
#undef GetKeyState

namespace pvp {
std::unique_ptr<INet> CreateNet() { throw std::logic_error("Network in bot practice"); }
std::unique_ptr<ILobbyBrowser> CreateLobbyBrowser() { throw std::logic_error("Lobby in bot practice"); }
std::string GenerateJoinCode() { return {}; }
std::string FormatJoinCode(const std::string&) { return {}; }
namespace lobby {
std::string FileServer(const std::string&) { return {}; }
std::string CleanName(const std::string&) { return {}; }
std::string ListName(const std::string&) { return {}; }
std::string CleanPassword(const std::string&) { return {}; }
}
namespace loading {
bool Install(bool, Line, std::string&) { return true; }
}
}
