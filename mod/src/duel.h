// Shared contract for online Duel: Peggle's own turn-based Duel between two PCs.
//
// Both PCs run the game's real Duel on the same board. Only the player whose turn it is can
// shoot. Their PC sends the aim and the shot, and the other PC fires the same shot with the
// game's own physics. When the shot is over, the shooter's board is the truth: the other PC
// compares it with its own and repairs any difference before the next turn starts.
//
// Peggle itself applies Duel's rules (scores, balls, powers, who is next, who wins). Match
// only keeps the two games in step, so it never works out a score.
//
// Threads as in pvp.h: everything here runs on the game's main thread.
#pragma once
#include "pvp.h"
#include "duel_rules.h"
#include "chaos/chaos.h"
#include "options.h"
#include <array>
#include <optional>

namespace pvp {
namespace duel {

constexpr int kPlayers = 2;             // 0 = host, 1 = joiner. The same number on both PCs
constexpr int kCharacters = 10;         // Peggle's own order; the exact list is up to IGame
// The characters whose powers have been tried and play the same on two PCs. This list is the only
// one: the lobby, the match, the game and the practice bot all go by it.
constexpr uint8_t kPlayable[] = {0, 1, 2, 3, 5, 6, 8};  // Bjorn, Jimmy, Kat Tut, Splork, Renfield, Tula, Cinderbottom
constexpr bool Playable(int character) {
    for (const uint8_t c : kPlayable) if (c == character) return true;
    return false;
}
constexpr size_t kMaxState = 256 * 1024;// bytes of one saved board
constexpr size_t kMaxInputs = 256;      // extra inputs in one shot
constexpr uint32_t kNoLimit = 0xFFFFFFFF;   // for IGame::RunTo

// What the host chose. Both players agree to one and the same setup before it starts.
struct Setup {
    uint32_t id = 0;                    // goes up by one with every change and every start
    LevelRef level;                     // the seed only counts in Start
    std::array<uint8_t, kPlayers> character{};  // each player picks their own
    uint8_t first = 0;                  // who shoots first
    bool inOrder = false;               // go on to the next level after each game
    bool pool = false;                  // 8-ball pool instead of Duel. The rest waits for the next Duel
    Rules rules = NormalRules();        // of Duel. Pool has its own
    std::array<uint8_t, kPlayers> series{};     // games of Duel won in this match so far. Up to Match
    uint32_t played = 0;                // Chaos Mode: the effects that this match has had. Up to Match
};

// Match and the menus must agree on what a Ready click means. The id,
// seed and a level that is drawn anew do not change the player's choice.
inline bool IsDuel(const Setup& s) { return !s.pool; }
inline bool ChaosDuel(const Setup& s) { return IsDuel(s) && ValueOf(s.rules, Chaos) != 0; }
inline chaos::Plan PlanOf(const Setup& s) {
    return {s.level.seed, s.played, static_cast<chaos::Every>(ValueOf(s.rules, ChaosEvery)), ValueOf(s.rules, ChaosWheels), ValueOf(s.rules, ChaosStack) != 0};
}
// The wheels before this game, and what they stop at. Only for a ChaosDuel.
inline chaos::Spins SpinsOf(const Setup& s) { return chaos::FirstSpins(PlanOf(s)); }
inline bool RandomDuel(const Setup& s) { return IsDuel(s) && ValueOf(s.rules, RandomLevel) != 0; }
inline bool SameChoice(const Setup& a, const Setup& b) {
    return (RandomDuel(a) || (a.level.stage == b.level.stage && a.level.level == b.level.level && a.inOrder == b.inOrder)) &&
           a.character == b.character && a.first == b.first && a.pool == b.pool &&
           a.rules == b.rules && a.series == b.series;
}
inline bool SameHostChoice(Setup shown, const Setup& now) {
    shown.character[1] = now.character[1];    // a guest may still be waiting for their own echo
    return SameChoice(shown, now);
}


// A board as the game saves it. Opaque here; only IGame looks inside, and it must treat
// one from the network as hostile. `hash` covers everything that affects later shots, and
// only that: the bytes of two equal boards can differ, so never compare those.
struct State {
    uint32_t hash = 0;
    std::vector<uint8_t> bytes;         // may be empty when only the hash is sent
};

struct Aim { uint32_t turn = 0; float angle = 0; };     // for show only, may get lost

// Everything needed to fire the same shot again. The game also seeds its random numbers from
// Setup::level.seed and `turn`, which are the same on both PCs.
struct Shot {
    uint32_t turn = 0;                  // counts from 1 in each game
    float angle = 0;                    // exact bits, never rounded or converted to text
    State before;                       // saved by the game at the click. Both PCs load these bytes and
                                        // then fire, the shooter too: a loaded board differs in the last digits
    bool byBot = false;                 // stays on this PC: the practice bot's, which sends nothing during the shot
};

// Something the shooter did while the ball was moving, such as pressing the flippers. It
// happens before the step that follows `tick`, a count that is the same on both PCs.
struct Input { uint32_t turn = 0; uint32_t tick = 0; uint8_t kind = 0; int32_t value = 0; };

struct Score { int32_t points = 0; int32_t balls = 0; };

// The shooter's result, which decides.
struct Result {
    uint32_t turn = 0;
    State after;                        // may be empty when over: the real game can't save such a board. A
                                        // watcher's game that went differently then gets only the score
    std::array<Score, kPlayers> score{};
    uint8_t next = 0;                   // who shoots next
    bool over = false;
    int8_t winner = -1;                 // when over: 0, 1, or -1 for a tie
    bool again = false;                 // the bucket caught a ball: the shooter keeps it and goes again
};

// ---------------------------------------------------------------- duel_wire.cpp
// Travels in pvp::Message as MsgType::Duel with the bytes in Message::data. Decode never
// trusts its input: sizes, players, characters, levels and non-finite angles must fail cleanly.
enum class Kind : uint8_t {
    Setup = 1,      // host -> joiner: what the host has in mind
    Character = 2,  // joiner -> host: their own character
    Agree = 3,      // ready to play setup `id`
    Start = 4,      // host -> joiner: load it now
    Loaded = 5,     // level is ready; carries the hash, and from the host the whole State
    Aim = 6,
    Shot = 7,
    Input = 8,
    Result = 9,
    Done = 10,      // the watcher has caught up with turn n; the next turn may start
    LoadFailed = 11,// before the first turn: back to the lobby. During a game: no longer in step
    Leave = 12,     // left or restarted the game: the other player wins
    Tick = 13,      // how far the shooter's shot has run: about 10 a second, and before every Input
    // 14 to 25 belong to other versions and must stay unused.
};
struct Packet {
    Kind kind = Kind::Aim;
    Setup setup;                        // Setup, Start
    uint32_t id = 0;                    // Agree, Loaded, LoadFailed, Leave: the setup it is about
    uint8_t character = 0;              // Character
    // Character: the joiner has no game (a practice bot), so the host's board decides every turn.
    // Their Shot has no `before`, and they send no Tick, Input or Result: the host shows the shot from
    // its own board, sends the Result itself, and waits for Done as after a shot of its own.
    bool noBoard = false;
    State state;                        // Loaded; from the joiner only the hash
    Aim aim; Shot shot; Input input; Result result;
    uint32_t turn = 0;                  // Done, Tick
    uint32_t tick = 0;                  // Tick
};
std::vector<uint8_t> Encode(const Packet& p);
bool Decode(const std::vector<uint8_t>& bytes, Packet& out);

// ---------------------------------------------------------------- the game side
// duel_game.cpp does this with the real game; tests use a simulated one.
class IGame {
public:
    virtual ~IGame() = default;
    // Opens a two-player Duel without Peggle's own setup screens. Loaded() follows.
    virtual bool Start(const Setup& s, const std::array<std::string, kPlayers>& names) = 0;
    virtual void Leave() = 0;                               // back to the main menu
    // True once the board is still and the player whose turn it is could shoot.
    virtual bool CanShoot() const = 0;
    virtual bool Save(State& out) = 0;                      // only while CanShoot()
    // Makes this board equal to `s`. On false the board is as it was before. Also when the game
    // has ended, for the board of its end: that one cannot be played on, only looked at.
    virtual bool Load(const State& s) = 0;
    // Puts these points and balls on a board that is still, once the game has ended.
    virtual void ShowScores(const std::array<Score, kPlayers>& s) = 0;
    virtual void LockInput(bool locked) = 0;                // aiming and shooting, not menus
    virtual void ShowAim(float angle) = 0;                  // moves the cannon; does not shoot
    // Only while CanShoot(). Match has called Load(s.before) just before, with no step between.
    virtual bool Fire(const Shot& s) = 0;
    // The shown shot may run up to this tick and no further, so that an Input always comes in
    // time. Set before Fire, raised during the shot, and kNoLimit from the Result on.
    virtual void RunTo(uint32_t tick) = 0;
    // The time is up: the player's own shot, now and wherever the cannon points. As after a click,
    // Fired follows. Does nothing if they could not shoot either.
    virtual void FireNow() = 0;
    virtual void Play(const Input& i) = 0;                  // at i.tick of the shot being shown
};

// ---------------------------------------------------------------- duel_match.cpp
// Keeps two games in step. No Windows, network or game calls besides IGame.
enum class Phase { Offline, Waiting, Lobby, Loading, MyTurn, TheirTurn, Settling, Over, Ended,
    Pool,                               // a game of 8-ball pool is on: pool::Session has the turns. Then Over
};
enum class End { None, Dropped, Left, Refused, OutOfStep };

struct View {
    Phase phase = Phase::Offline;
    int me = 0;                         // 0 = host, 1 = joiner
    std::array<std::string, kPlayers> names;
    std::array<Score, kPlayers> score{};
    std::array<int, kPlayers> wins{};   // games won since they connected
    std::array<int, kPlayers> series{}; // and in this match, with the game that has just ended
    int toWin = 1;                      // how many win the match; 1: every game is one
    int timeLeft = -1;                  // ms to shoot; for the watcher about. -1: no limit, or no matter now
    Setup setup;                        // being played, or the host's choice so far
    bool iAgreed = false, theyAgreed = false;
    uint32_t turn = 0;
    int shooter = 0;                    // in Pool: who breaks
    bool shooting = false;              // a ball is in play
    bool again = false;                 // the shooter has this turn because of the bucket
    int8_t winner = -1;                 // Over
    int repairs = 0;                    // boards that had to be corrected in this game
    bool slow = false;                  // waiting unusually long for the other player
    End end = End::None;
    std::string endText;                // in the lobby: why the last start did not work
};

class IMatch {
public:
    virtual ~IMatch() = default;
    virtual void Begin(bool host, const std::string& name) = 0;
    virtual void Connected() = 0;
    virtual void Disconnected() = 0;
    virtual void Receive(const Message& m) = 0;             // Hello, Bye and Duel
    virtual std::vector<Message> TakeMessages() = 0;
    virtual std::vector<std::string> TakeNotices() = 0;
    virtual void Update(uint32_t nowMs) = 0;                // every frame; time limits live here
    virtual const View& Get() const = 0;
    // From the menu
    virtual void Choose(const Setup& s) = 0;                // host: level, first, inOrder, own character
    virtual void ChooseCharacter(uint8_t c) = 0;
    virtual void Agree() = 0;                               // play, or play on; starts when both have
    virtual void Leave() = 0;
    // From the game
    virtual void Loaded(bool ok, const std::string& why) = 0;
    virtual void Aimed(float angle) = 0;                    // my turn, at most once a frame
    // My shot, before the ball has moved. The game has loaded s.before itself; Match fills in
    // the turn.
    virtual void Fired(const Shot& s) = 0;
    virtual void Ticked(uint32_t tick) = 0;                 // my shot has run this far; every frame will do
    virtual void Pressed(const Input& i) = 0;
    virtual void Settled(const Result& r) = 0;              // a shot ended here, mine or a shown one
    virtual void Aborted() = 0;                             // the player left or restarted the level
    // From a game of pool. It can be decided before the balls have stopped; `ended` when they have.
    virtual void PoolWon(int /*winner*/, bool /*ended*/) {}
    virtual void PoolBroken(End /*why*/, const std::string& /*text*/) {}
};
std::unique_ptr<IMatch> CreateMatch(IGame& game);

// ---------------------------------------------------------------- duel_ui.cpp
namespace ui {
struct Commands {
    bool host = false, join = false, agree = false, leave = false, newCode = false, ownDuel = false;
    bool pool = false;                  // open the 8-ball pool table
    bool chose = false;                 // host: `setup` changed. Joiner: only their character counts
    Setup setup;
    std::string name, address, code;
    uint16_t port = kDefaultPort;       // host's own port, or the one to join
    bool localOnly = true;              // for a tunnel. Hosting never goes without a code
    bool lobby = false;                 // with host or join: through a lobby server
    LobbyPlace place;                   // and which one there; with `list` only the server
    std::string server;                 // its address as typed, to remember; empty: the one that came with the mod
    bool forgetServer = false;          // back to that one
    bool browsing = false;              // the page with the list of lobbies is open
    bool list = false;                  // ask the server for it now
    LobbyGame lobbyGame = LobbyGame::Later;     // what the list tells of our own lobby
    bool sendAway = false;              // the guest of our lobby, for good
    bool bot = false;                   // with host: against the bot on this PC, without any connection
    int botLevel = 1;                   // 0 easy, 1 normal, 2 hard
    options::Requests want = options::Unchanged();    // the player's switches, by key or on the page "Settings": 1 on, 0 off, -1 as it is
    bool fullscreen = false;            // F11: Fullscreen on or off, in the way that the switch Borderless says
    bool display = false;               // Windows says that a display has changed
};
void Init(void* hwnd);
void Shutdown();
void Open(bool open);
// Everywhere includes the pool table. Lobby notices expire with the lobby
// or the specific Ready state that caused the message.
enum class NoticeLife { Timed, Lobby, IAgreed, TheyAgreed };
void Notice(const std::string& text, bool everywhere = false, NoticeLife life = NoticeLife::Timed);
void DrawEverywhere(void* graphics);    // those notices only, while another screen covers all
void Draw(void* graphics, const View& v, NetState net, const std::string& netError);
void See(const View& v, NetState net);  // what Draw does before it draws: instead of it while another screen covers all
// The player's switches, whenever they may have changed. inPeggle: they are in Peggle's own Options
// window, so the menu has no page for them.
void SetSwitches(const options::Switch (&now)[options::Count], bool inPeggle);
Commands TakeCommands();
void SetCode(const std::string& code);
void SetSetup(const Setup& s);
void SetBotLevel(int level);            // as Commands::botLevel
void SetServer(const std::string& address);     // of the lobbies, as remembered
void SetDefaultServer(const std::string& address);      // what is used unless the player types another; may be empty
void SetLobbies(const LobbyList& l);    // while `browsing`
// A screen that covers everything, such as the pool table. `first` sees every message of the
// game's window before the menu does; true keeps it from the menu and from Peggle. While that
// screen is drawn instead of Draw, call Follow for each picture.
void SetFirst(bool (*first)(void* hwnd, unsigned msg, uintptr_t w, intptr_t l));
void Follow();                          // the game's window, which it may replace
} // namespace ui

} // namespace duel
} // namespace pvp
