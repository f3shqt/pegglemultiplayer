// Shared contract between the parts of the Peggle Deluxe multiplayer mod.
// Target: 32-bit MSVC, C++17, Peggle Deluxe 1.01 (popcapgame1.exe).
//
// Threading rule: everything in pvp::game, the menu and the matches runs on the
// game's main thread (from the main-loop / draw hooks). Only net.cpp owns a
// background thread, and it talks to the main thread through queues.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace pvp {

// What the players see. It goes up with every zip.
constexpr unsigned kModVersion = 108;
// What the two mods tell each other: both players need the same. It goes up only when an older mod could not play with
// this one, to the version of that zip. Up to 6 it was another mod: a race and co-op.
constexpr uint16_t kProtocolVersion = 106;
constexpr uint16_t kDefaultPort = 27500;
constexpr uint16_t kLobbyPort = 27600;      // of server/peggle_lobby.py

// Player 1 is the host, player 2 the joiner. Neither color matches a peg color.
constexpr uint32_t kPlayer1Color = 0xFFFFE14D;  // yellow
constexpr uint32_t kPlayer2Color = 0xFFFF7AC8;  // pink

struct LevelRef {
    int stage = 0;              // zero-based
    int level = 0;              // zero-based
    uint32_t seed = 0;          // same seed -> same orange/green pegs on both PCs
};
constexpr int kStages = 11, kStageLevels = 5;   // 1-1 to 11-5

// ---------------------------------------------------------------- messages
// 2 to 8 and 12 to 15 were the race's and co-op's. Leave them free.
enum class MsgType : uint8_t {
    Hello = 1,      // version, name
    Bye = 9,
    Ping = 10,      // net.cpp handles Ping/Pong itself
    Pong = 11,
    Duel = 16,      // online Duel: `data` is a duel::Packet, see duel.h
    Pool = 17,      // online 8-ball pool: `data` is for pool::Session, see pool/pool_online.h
};

struct Message {
    MsgType type = MsgType::Ping;
    uint16_t version = kProtocolVersion;
    std::string name;           // Hello, at most 24 bytes
    std::vector<uint8_t> data;  // Duel, Pool
};

// ---------------------------------------------------------------- protocol.cpp
// Length-prefixed little-endian frames. Decode never trusts its input: bad
// sizes and types must fail cleanly. What is in `data` is up to its own part.
std::vector<uint8_t> Encode(const Message& m);
enum class DecodeResult { Ok, NeedMore, Bad };
// On Ok, removes the consumed frame from the front of buf.
DecodeResult Decode(std::vector<uint8_t>& buf, Message& out);

// ---------------------------------------------------------------- net.cpp
enum class NetState { Idle, Listening, Connecting, Connected, Failed, Closed };

// A lobby on a server that the players run themselves, see lobby.h. The password goes nowhere.
struct LobbyPlace {
    std::string server, name, password;
    uint16_t port = 0;
    bool open = false;                  // it has no password, and that is meant: anyone can join
    bool listed = false;                // to create it: in the server's public list, with its name and game
};
enum class LobbyGame : uint8_t { Later, Duel, Pool };   // as the list says it. Later: not chosen yet

// What anyone may see of the lobbies on a server. It comes from there, so nothing in it is certain.
struct ListedLobby {
    std::string name;                   // in small letters, and only signs that are harmless
    bool password = false, full = false;
    LobbyGame game = LobbyGame::Later;
};
struct LobbyList {
    bool asking = false;                // the answer is still to come. The rest is from before
    bool known = false;                 // `lobbies` is what the server said last
    std::vector<ListedLobby> lobbies;
    std::string error;                  // why there was no answer the last time
};
class ILobbyBrowser {
public:
    virtual ~ILobbyBrowser() = default;
    virtual void Ask(const std::string& server, uint16_t port) = 0;     // non-blocking. While it asks: nothing
    virtual LobbyList Get() const = 0;
};
std::unique_ptr<ILobbyBrowser> CreateLobbyBrowser();

class INet {
public:
    virtual ~INet() = default;
    virtual bool Host(uint16_t port) = 0;                           // accepts one peer
    virtual bool Join(const std::string& host, uint16_t port) = 0;  // non-blocking
    virtual void Send(const Message& m) = 0;
    virtual bool Poll(Message& out) = 0;                            // non-blocking
    virtual NetState State() const = 0;
    virtual std::string Error() const = 0;                          // while waiting: a note to show, or empty
    virtual void Close() = 0;
    // Both apply to the next Host or Join. With a code, only someone who has the same code
    // gets the seat; empty means no code. Returns false if it can't be a code, and Host and
    // Join then fail until it is fixed. It protects the seat, not the messages that follow.
    virtual bool SetJoinCode(const std::string& code) { return code.empty(); }
    // Host on 127.0.0.1 only, for a tunnel program on this PC. No port is opened to the network.
    // Without it other PCs can reach the port, perhaps from the whole internet. So Host then never
    // goes without a join code, takes IPv4 only, and has limits for each address.
    virtual void SetLocalOnly(bool on) { (void)on; }
    // Creates the lobby (then like Host) or joins it (like Join). Both only connect outwards, and need no code.
    virtual bool Lobby(bool /*create*/, const LobbyPlace&) { return false; }
    // For the one who created it. The game that the list tells; also before Lobby.
    virtual void SetLobbyGame(LobbyGame) {}
    // While it is on, a guest who goes leaves the lobby open: Connected becomes Listening again.
    virtual void KeepLobby(bool /*on*/) {}
    // Ends with this guest, counted as in Guests, and waits for the next one. Nothing happens if somebody else is here
    // by now. For good: they can't come back into this lobby.
    virtual void SendAway(uint32_t /*guest*/, bool /*forGood*/) {}
    virtual uint32_t Guests() const { return 0; }       // how many there were, with the one who is here
    // A lobby host starts one match per guest. Bind its incoming and
    // outgoing queues to this guest until the host accepts another one.
    virtual uint32_t AcceptGuest() { return Guests(); }
};
std::unique_ptr<INet> CreateNet();
std::string GenerateJoinCode();                         // like "K7PM4"; empty on failure: don't host
std::string FormatJoinCode(const std::string& typed);   // same form, or empty if it isn't a code

// ---------------------------------------------------------------- game.cpp
namespace game {
struct Events {
    void (*onFrame)() = nullptr;                      // once per main-loop tick
    void (*onDraw)(void* graphics) = nullptr;         // Sexy::Graphics*, after the board draws
};
// Verifies the game's build before hooking; returns false (hooking nothing) on mismatch.
bool Install(const Events& ev, std::string& error);
void Uninstall();
bool InLevel();
bool HasPlayer();                                     // a player name exists; without one no level opens
std::string LevelName(int stage, int level);          // as the game shows it; empty if not known
void LeaveLevel();                                    // back to the main menu from a held end screen

// Peggle's own Duel button on the main menu reads "Multiplayer" and opens our menu instead.
// Call once, after Install; if it fails, that button stays Peggle's and F8 opens our menu.
bool InstallMenuButton(std::string& error);
void UninstallMenuButton();                           // restore Duel after an error. Call from onFrame
bool TakeMenuClick();                                 // clicked since the last call
bool OnMainMenu();                                    // it is the screen in use, and no dialog is open
bool MainMenuFree();                                  // also in its place, with nothing on it
bool CanOpenDuel();                                   // that, and the button has been changed
void OpenDuel();                                      // what the button did before. Call from onFrame
// Drawing helpers, valid only inside onDraw. (x, y) is the top left corner.
void FillRect(void* g, int x, int y, int w, int h, uint32_t argb);
// The button and toggle entries share one font and differ in its outline colors.
enum class TextSize : uint8_t { Small, Medium, Plain, Large, Huge, Title,
                                Button, ButtonOver, ButtonDown, Toggle, ToggleOver, ToggleOn };
void DrawText(void* g, int x, int y, const std::string& s, uint32_t argb, TextSize size = TextSize::Medium);
int TextWidth(const std::string& s, TextSize size = TextSize::Medium);
// Peggle's own pictures, taken from the running game. Rows: Button and Toggle have
// normal, over, down (or selected); Peg has blue, orange, purple, green, then the same four lit.
enum class Art : uint8_t { Dialog, Frame, Plate, Button, Toggle, Peg, Ball };
// Frames, plates and buttons are extended to w x h, pegs and balls are scaled. Returns
// false and draws nothing if the picture is not loaded, is not the one we know, or does
// not fit in w x h: the caller then draws something plain.
bool DrawArt(void* g, Art art, int row, int x, int y, int w, int h, uint32_t tint = 0xFFFFFFFF);
void PlayClick();                                     // the sound of the game's own buttons
bool MouseToScreen(int clientX, int clientY, int& x, int& y); // window to 800x600
bool MouseToScreen(int clientX, int clientY, double& x, double& y); // the same, not rounded
bool FeverShowing();                                  // Extreme Fever is still playing on our board
} // namespace game

} // namespace pvp
