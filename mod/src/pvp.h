// Shared contract between the parts of the Peggle Deluxe multiplayer mod.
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

constexpr uint16_t kProtocolVersion = 5;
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
constexpr int kStages = 11, kStageLevels = 5;   // 1-1 to 11-5

enum class Mode : uint8_t { Versus = 0, Coop = 1 };

// Chosen by the host and sent with Start.
struct Rules {
    Mode mode = Mode::Versus;
    bool attacks = true;        // 1v1 only
    uint8_t bestOf = 1;         // only 1 for now
    uint8_t balls = 10;         // co-op: balls in the shared pool. 1v1: always Peggle's own 10
    bool inOrder = false;       // go on to the next level after each game (co-op: after a win)
};
constexpr uint8_t kCoopBalls = 12;
constexpr uint8_t kMaxBalls = 25; // what Peggle's ball tube can hold

// Co-op: one player's running totals for this level. They only ever go up, so a late
// or repeated message changes nothing and both PCs work out the same ball pool.
struct Tally {
    uint32_t shots = 0;         // shots started
    uint32_t done = 0;          // shots finished; a ball is in play while this is below shots
    uint32_t free = 0;          // free balls earned
    uint32_t seen = 0;          // the partner's shots this player knew of when sending
};

// Co-op: where a player's balls are, only so that the partner can see them. Board
// coordinates, like Peg. The rules never use this, and any of it may get lost.
constexpr float kBoardWidth = 650, kBoardHeight = 560;
constexpr int kBoardLeft = 75, kBoardTop = 40;  // where the board starts on the 800x600 screen
constexpr size_t kMaxFlying = 12;       // balls shown at once
constexpr size_t kMaxFlightSteps = 4;   // moments in one message
constexpr size_t kMaxFlightHits = 32;   // pegs in one message
struct BallAt {
    uint16_t id = 0;            // the same ball keeps its id while it is in play
    float x = 0, y = 0;
};
struct FlightStep {
    uint32_t ms = 0;            // since the shot started
    std::vector<BallAt> balls;  // empty: none in play any more
};
struct Flight {
    uint32_t shot = 0;          // the sender's Tally::shots
    std::vector<FlightStep> steps;  // oldest first
    std::vector<uint16_t> hits;     // pegs hit since the last message, for marking them. The board
                                    // sent after the shot decides, and nothing is lost if it differs
};

// What the host wants to play next. Both players agree to one and the same deal before
// it starts, so a late or repeated message about another one changes nothing.
struct Deal {
    uint32_t id = 0;            // goes up by one with every start and every change by the host
    LevelRef level;             // the seed only counts in Start
    Rules rules;
    bool fresh = true;          // a new run: the games won start again at 0
};

// Where the two players are in their run of levels.
struct LevelRun {
    LevelRef level, first;      // the current or last level, and the one the run began with
    int myWins = 0, theirWins = 0;  // 1v1 games won in this run, with the current result
    bool over = false;          // in order: that was the last level
    Deal next;                  // the current one while loading and playing
    Deal usual;                 // what comes next unless the host chooses something else
    Deal theirs;                // the last one the other player agreed to
    bool planned = false;       // `next` is known to be the host's choice
    bool iAgreed = false, theyAgreed = false;   // to `next`
};

// ---------------------------------------------------------------- messages
enum class MsgType : uint8_t {
    Hello = 1,      // version, name
    Start = 2,      // host -> client: a deal that both agreed to, or that the client saw in the lobby
    Ready = 3,      // level is loaded
    Board = 4,      // full BoardState, sent after load and after each shot
    Attack = 5,     // count = blue pegs to turn orange, seq = unique per sender
    Finished = 6,   // sender cleared all orange pegs
    OutOfBalls = 7, // sender has no balls left
    Rematch = 8,    // sender agrees to this deal
    Bye = 9,
    Ping = 10,      // net.cpp handles Ping/Pong itself
    Pong = 11,
    Forfeit = 12,   // sender restarted or left the level mid-match
    Tally = 13,     // co-op: sent when a shot starts or ends and when a free ball is earned
    Flight = 14,    // co-op: moving balls, about 20 times a second. On a slow link net.cpp drops those without hits
    Next = 15,      // host -> client: the deal the host has in mind now
};

struct Message {
    MsgType type = MsgType::Ping;
    uint16_t version = kProtocolVersion;
    std::string name;           // Hello, at most 24 bytes
    LevelRef level;             // Start, Next, Rematch: these four are a Deal
    Rules rules;
    uint32_t deal = 0;
    bool fresh = true;
    Tally tally;                // Tally
    Flight flight;              // Flight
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
    virtual std::string Error() const = 0;                          // while waiting: a note to show, or empty
    virtual void Close() = 0;
    // Both apply to the next Host or Join. With a code, only someone who has the same code
    // gets the seat; empty means no code. Returns false if it can't be a code, and Host and
    // Join then fail until it is fixed. It protects the seat, not the messages that follow.
    virtual bool SetJoinCode(const std::string& code) { return code.empty(); }
    // Host on 127.0.0.1 only, for a tunnel program on this PC. No port is opened to the network.
    virtual void SetLocalOnly(bool on) { (void)on; }
};
std::unique_ptr<INet> CreateNet();
std::string GenerateJoinCode();                         // like "K7PM4"; empty on failure: don't host
std::string FormatJoinCode(const std::string& typed);   // same form, or empty if it isn't a code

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
    std::vector<uint16_t> clearPegs; // co-op: pegs the partner cleared, to remove from our board
    bool loadLevel = false;     // load `level`
    LevelRef level;
    Rules rules;
    std::vector<std::string> notices; // short on-screen messages
};

enum class End { Dropped, Left, Refused };  // why the connection ended

struct MatchView {
    Phase phase = Phase::Offline;
    bool isHost = false;
    std::string myName, theirName;
    BoardState mine, theirs;
    int incoming = 0;           // queued attack pegs not applied yet
    int sentTotal = 0;

    End end = End::Dropped;
    std::string endText;        // Left, Refused: what to tell the player

    // The rules of the current or last level.
    Rules rules;
    LevelRun run;
    // Co-op only. mine and theirs then both show the shared balls and the orange pegs left
    // for the team; their scores add up to the team score.
    int pool = 0;               // balls left for the team
    int myShots = 0, theirShots = 0;
    int theirLastShot = 0;      // pegs the partner's latest shot cleared for the team
    bool theyShooting = false;  // the partner's ball is in play
    bool partnerLeft = false;   // finishing alone
    bool linkLost = false;      // the connection is gone: co-op is finished alone, a result stands
};

class Match {
public:
    void Begin(bool isHost, const std::string& myName);
    void OnConnected();
    void OnDisconnected();
    void OnMessage(const Message& m);
    void HostPick(const LevelRef& level, const Rules& rules);   // host chose what to play next; the partner sees it
    void HostStart(const LevelRef& level, const Rules& rules = Rules()); // the same, and play it now or once the partner agrees
    void OnLevelLoaded(const BoardState& b);
    void OnShotStarted();                        // co-op: takes a ball from the pool. Report it at once
    void OnFreeBalls(int count);                 // co-op: earned by this player, goes into the pool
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
    void RequestRematch();                       // agree to run.next; it starts when both have
    MatchActions TakeActions();
    const MatchView& View() const { return view_; }

    // Attack size for one shot, before blocking.
    static int AttackFor(int pegsHit, int orangeHit);

private:
    void StartNext();
    void StartRound(const Deal& d);
    void Refuse(const std::string& why);
    void Gone(bool said);                        // said: with a Bye, not a lost connection
    bool Coop() const { return view_.rules.mode == Mode::Coop; }
    void CoopBegin();
    void CoopMine(const BoardState& b);
    void CoopBoard(const BoardState& b);
    void CoopTally(const Tally& t);
    void CoopPartnerGone(bool linkLost);
    void CoopSend(bool board);
    void CoopUpdate();

    MatchView view_;
    MatchActions actions_;
    uint32_t nextSeq_ = 1;
    uint32_t lastSeqSeen_ = 0;
    bool meReady_ = false, theyReady_ = false;
    bool meOut_ = false, theyOut_ = false;
    Tally my_, their_;                           // co-op
    std::vector<bool> askedClear_;               // co-op: pegs already put in clearPegs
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
bool HasPlayer();             // a player name exists; without one no level opens
bool CurrentLevel(LevelRef& out);
std::string LevelName(int stage, int level);          // as the game shows it; empty if not known
// Match mode: no profile, high score or save writes; no undo/replay; fixed character and
// power on both PCs; same green/purple pegs from the seed; keeps running without focus;
// holds the end-of-level dialog. Set before StartLevel, cleared after leaving the level.
void SetMatchMode(bool on);
void SetInputLocked(bool locked);                     // blocks shooting only, not menus
void LeaveLevel();                                    // back to the main menu from a held end screen

// coop.cpp. Co-op on a match level: the ball counter shows the shared pool, and running out
// never ends the level, because the partner may still earn a ball. Call InstallCoop once,
// after Install; if it fails, co-op is not available and nothing else changes.
bool InstallCoop(std::string& error);
void SetCoop(bool on);                                // before StartLevel; off again after leaving
int ClearPegs(const std::vector<uint16_t>& ids);      // only while CanModifyBoard(); returns how many
bool SetSharedBalls(int balls);                       // false: not possible right now, try next frame
int TakeFreeBalls();                                  // earned on our board since the last call
bool ReadBalls(std::vector<BallAt>& out);             // co-op: our balls in play. Changes nothing in the game
bool BoardShowing();                                  // co-op level on screen, not paused by a dialog
// Peggle's own Duel button on the main menu reads "Multiplayer" and opens our menu instead.
// Call once, after Install; if it fails, that button stays Peggle's and F8 opens our menu.
bool InstallMenuButton(std::string& error);
bool TakeMenuClick();                                 // clicked since the last call
bool CanOpenDuel();                                   // the main menu is up, with nothing on it
void OpenDuel();                                      // what the button did before. Call from onFrame
// Drawing helpers, valid only inside onDraw. (x, y) is the top left corner.
void FillRect(void* g, int x, int y, int w, int h, uint32_t argb);
// The button and toggle entries share one font and differ in its outline colors.
enum class TextSize : uint8_t { Small, Medium, Plain, Large, Huge, Title,
                                Button, ButtonOver, ButtonDown, Toggle, ToggleOver, ToggleOn };
void DrawText(void* g, int x, int y, const std::string& s, uint32_t argb, TextSize size = TextSize::Medium);
int TextWidth(const std::string& s, TextSize size = TextSize::Medium);
// Peggle's own pictures, taken from the running game. Rows: Button and Toggle have
// normal, over, down (or selected); Peg has a row per PegType, then the same four lit.
enum class Art : uint8_t { Dialog, Frame, Plate, Button, Toggle, Peg, Ball };
// Frames, plates and buttons are extended to w x h, pegs and balls are scaled. Returns
// false and draws nothing if the picture is not loaded, is not the one we know, or does
// not fit in w x h: the caller then draws something plain.
bool DrawArt(void* g, Art art, int row, int x, int y, int w, int h, uint32_t tint = 0xFFFFFFFF);
void PlayClick();                                     // the sound of the game's own buttons
bool MouseToScreen(int clientX, int clientY, int& x, int& y); // window to 800x600
bool FeverShowing();                                  // Extreme Fever is still playing on our board
} // namespace game

// ---------------------------------------------------------------- ui.cpp
namespace ui {
struct Commands {               // set by input, consumed by main.cpp
    bool host = false, join = false, start = false, rematch = false, leave = false;
    std::string address, name;
    uint16_t port = kDefaultPort;
    bool haveRules = false;     // with start: the menu has a mode row, use `rules`
    Rules rules;
    LevelRef level;             // always the level in the menu, without a seed; so are `rules`
    bool pick = false;          // the player changed one of them
    std::string code;           // join code; empty = no code
    bool localOnly = false;     // host for a tunnel program on this PC only; never without a code
    bool newCode = false;       // "New code" chosen: main.cpp generates one and calls SetCode
};
void Init(void* hwnd);          // subclasses the window for F8 menu + text entry
void Shutdown();
void Notice(const std::string& text);
void Draw(void* graphics, const MatchView& v, NetState net, const std::string& netError);
Commands TakeCommands();
void SetCode(const std::string& code);          // shows a generated join code in the menu
void SetLevel(const LevelRef& level, bool inOrder); // the choice to begin with
} // namespace ui

} // namespace pvp
