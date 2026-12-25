// Shared contract between the parts of the Peggle Deluxe 1v1 mod.
// Target: 32-bit MSVC, C++17, Peggle Deluxe 1.01 (popcapgame1.exe).
//
// Threading rule: everything in pvp::game and pvp::ui, and Match, runs on the
// game's main thread (from the main-loop / draw hooks). Only net.cpp owns a
// background thread, and it talks to the main thread through queues.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace pvp {

constexpr uint16_t kProtocolVersion = 1;
constexpr uint16_t kDefaultPort = 27500;

// Player 1 is the host, player 2 the joiner. Neither color matches a peg color.
constexpr uint32_t kPlayer1Color = 0xFFFFE14D;  // yellow
constexpr uint32_t kPlayer2Color = 0xFFFF7AC8;  // pink

enum class PegType : uint8_t { Blue = 0, Orange = 1, Purple = 2, Green = 3 };

struct Peg {
    uint16_t id = 0;            // stable index within the level, same on both PCs
    PegType type = PegType::Blue;
    bool cleared = false;       // hit or removed
    float x = 0, y = 0;         // board coordinates
};

struct BoardState {
    std::vector<Peg> pegs;
    int orangeLeft = 0;
    int ballsLeft = 0;
    int score = 0;
};

struct LevelRef {
    int stage = 0;              // zero-based
    int level = 0;              // zero-based
    uint32_t seed = 0;          // same seed -> same orange/green pegs on both PCs
};

// ---------------------------------------------------------------- messages
enum class MsgType : uint8_t {
    Hello = 1,      // version, name
    Start = 2,      // host -> client: level
    Ready = 3,      // level is loaded
    Board = 4,      // full BoardState, sent after load and after each shot
    Attack = 5,     // count = blue pegs to turn orange, seq = unique per sender
    Finished = 6,   // sender cleared all orange pegs
    OutOfBalls = 7, // sender has no balls left
    Rematch = 8,
    Bye = 9,
    Ping = 10,      // net.cpp handles Ping/Pong itself
    Pong = 11,
    Forfeit = 12,   // sender restarted or left the level mid-match
};

struct Message {
    MsgType type = MsgType::Ping;
    uint16_t version = kProtocolVersion;
    std::string name;           // Hello, at most 24 bytes
    LevelRef level;             // Start
    BoardState board;           // Board
    uint16_t count = 0;         // Attack
    uint32_t seq = 0;           // Attack
};

// ---------------------------------------------------------------- protocol.cpp
// Length-prefixed little-endian frames. Decode never trusts its input: bad
// sizes, counts, enums or non-finite floats must fail cleanly.
std::vector<uint8_t> Encode(const Message& m);
enum class DecodeResult { Ok, NeedMore, Bad };
// On Ok, removes the consumed frame from the front of buf.
DecodeResult Decode(std::vector<uint8_t>& buf, Message& out);

// ---------------------------------------------------------------- net.cpp
enum class NetState { Idle, Listening, Connecting, Connected, Failed, Closed };

class INet {
public:
    virtual ~INet() = default;
    virtual bool Host(uint16_t port) = 0;                           // accepts one peer
    virtual bool Join(const std::string& host, uint16_t port) = 0;  // non-blocking
    virtual void Send(const Message& m) = 0;
    virtual bool Poll(Message& out) = 0;                            // non-blocking
    virtual NetState State() const = 0;
    virtual std::string Error() const = 0;
    virtual void Close() = 0;
};
std::unique_ptr<INet> CreateNet();

// ---------------------------------------------------------------- match.cpp
// Pure rules: no Windows, network or game calls, so it can be unit tested.
enum class Phase { Offline, Waiting, Lobby, Loading, Playing, Won, Lost, Draw, Disconnected };

struct ShotResult {
    int pegsHit = 0;
    int orangeHit = 0;
    bool greenHit = false;
    BoardState after;
};

// What the glue code must do after calling into Match. Drained with Take*.
struct MatchActions {
    std::vector<Message> send;
    int convertBlue = 0;        // blue pegs to turn orange on our board now
    bool loadLevel = false;     // load `level`
    LevelRef level;
    std::vector<std::string> notices; // short on-screen messages
};

struct MatchView {
    Phase phase = Phase::Offline;
    bool isHost = false;
    std::string myName, theirName;
    BoardState mine, theirs;
    int incoming = 0;           // queued attack pegs not applied yet
    int sentTotal = 0;
};

class Match {
public:
    void Begin(bool isHost, const std::string& myName);
    void OnConnected();
    void OnDisconnected();
    void OnMessage(const Message& m);
    void HostStart(const LevelRef& level);       // host picked a level
    void OnLevelLoaded(const BoardState& b);
    void OnShotFinished(const ShotResult& r);    // all balls gone, board settled
    // Called the moment the last orange peg is hit, so usually BEFORE OnShotFinished for
    // that shot (Extreme Fever can run for 10+ seconds). Report the current board through
    // OnBoardChanged first: if both players clear at once, those scores break the tie.
    // Must also work when called after OnShotFinished, and only counts once per level.
    void OnBoardCleared();
    void OnOutOfBalls();
    void OnBoardChanged(const BoardState& b);    // after an attack was applied: real board, resent to the peer
    void OnLevelAborted();                       // we restarted or left the level mid-match: forfeit
    void OnLoadFailed(const std::string& why);   // level did not load: both sides return to the lobby
    void RequestRematch();
    MatchActions TakeActions();
    const MatchView& View() const { return view_; }

    // Attack size for one shot, before blocking.
    static int AttackFor(int pegsHit, int orangeHit);

private:
    MatchView view_;
    MatchActions actions_;
    uint32_t nextSeq_ = 1;
    uint32_t lastSeqSeen_ = 0;
    bool meReady_ = false, theyReady_ = false;
    bool meOut_ = false, theyOut_ = false;
    bool meRematch_ = false, theyRematch_ = false;
};

// ---------------------------------------------------------------- game.cpp
namespace game {
struct Events {
    void (*onFrame)() = nullptr;                      // once per main-loop tick
    void (*onLevelLoaded)() = nullptr;                // pegs are in place, player can shoot
    void (*onLevelAborted)() = nullptr;               // match level restarted or left by the player
    void (*onShotStarted)() = nullptr;
    void (*onShotFinished)(const ShotResult&) = nullptr;
    void (*onBoardCleared)() = nullptr;               // last orange peg hit (StartFever), mid-shot
    void (*onOutOfBalls)() = nullptr;
    void (*onDraw)(void* graphics) = nullptr;         // Sexy::Graphics*, after the board draws
};
// Verifies the game's build before hooking; returns false (hooking nothing) on mismatch.
bool Install(const Events& ev, std::string& error);
void Uninstall();
bool InLevel();
bool CanModifyBoard();                                // waiting for the player to shoot
bool ReadBoard(BoardState& out);
int ConvertBlueToOrange(int count, uint32_t seed);    // returns how many were changed
bool StartLevel(const LevelRef& level);
bool CurrentLevel(LevelRef& out);
// Match mode: no profile, high score or save writes; no undo/replay; fixed character and
// power on both PCs; same green/purple pegs from the seed; keeps running without focus;
// holds the end-of-level dialog. Set before StartLevel, cleared after leaving the level.
void SetMatchMode(bool on);
void SetInputLocked(bool locked);                     // blocks shooting only, not menus
void LeaveLevel();                                    // back to the main menu from a held end screen
// Drawing helpers, valid only inside onDraw.
void FillRect(void* g, int x, int y, int w, int h, uint32_t argb);
void DrawText(void* g, int x, int y, const std::string& s, uint32_t argb);
} // namespace game

// ---------------------------------------------------------------- ui.cpp
namespace ui {
struct Commands {               // set by input, consumed by main.cpp
    bool host = false, join = false, start = false, rematch = false, leave = false;
    std::string address, name;
    uint16_t port = kDefaultPort;
};
void Init(void* hwnd);          // subclasses the window for F8 menu + text entry
void Shutdown();
void Notice(const std::string& text);
void Draw(void* graphics, const MatchView& v, NetState net, const std::string& netError);
Commands TakeCommands();
} // namespace ui

} // namespace pvp
