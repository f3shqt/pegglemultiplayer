// A lobby on a server of the players' own (server/peggle_lobby.py): both connect outwards, and the
// server passes bytes on between them. net.cpp uses this; docs/LOBBY_SERVER.md is for the players.
//
// What the server and anyone listening may know: when somebody plays, from which addresses, and how
// much is sent. Not the lobby's password, and nothing of the game. Of a lobby in the public list also
// the name, which game, and whether it has a password. Of a hidden one not even the name.
//
//   id = PBKDF2(name)                      the server's number for the lobby
//   w  = PBKDF2(password, name)            slow on purpose
//   g  = (w stretched to 3072 bits)^2 mod p     p: group 15 of RFC 3526, a safe prime
//   guest -> host  X = g^x                 x and y are new for every try
//   host -> guest  Y = g^y, after the first bytes of X, so that an answer to somebody else is known
//   both have      Z = g^xy, and from it with HKDF two proofs and two keys
//   guest -> host  the guest's proof. Is it wrong, the host says so and sends the guest away
//   host -> guest  the host's proof
//   from then on   records of AES-256-GCM, numbered, with a key for each direction
//
// This is SPEKE (IEEE 1363.2, ISO/IEC 11770-4): Diffie-Hellman whose base is the password. Someone
// who listens has nothing to test guesses against. Someone in the middle, the server too, can try one
// password with each attempt of a player to connect, and the host stops after kMaxWrong. All of the
// cryptography is Windows' own (bcrypt.dll) except for the one squaring that makes g.
//
// A lobby without a password does the same with a w that anyone can work out: plain Diffie-Hellman.
// Who only listens still learns nothing, but someone in the middle, the server too, could play both
// sides and read along. Each player decides for himself whether there is a password. Nothing that
// comes over the line can take it away: with a different idea of it the proofs are wrong.
#pragma once
#include "pvp.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace pvp {
namespace lobby {

using Bytes = std::vector<uint8_t>;
using Key = std::array<uint8_t, 32>;

constexpr size_t kMinPassword = 6, kMaxPassword = 40, kMaxName = 24;
constexpr int kMaxWrong = 10;           // passwords, then the lobby is closed
constexpr uint8_t kVersion = 1;         // of what the two players say to each other here
constexpr size_t kGroupBytes = 384;

// As both players mean it: no spaces around it, single ones inside, small letters. Empty if it can't be one.
std::string CleanName(const std::string& typed);
// The same for a lobby in the public list: only letters, digits, spaces and _ - . , ! ? ' & + ( )
std::string ListName(const std::string& typed);
// Without spaces around it, and in small letters too: in Peggle's font nobody can tell them from
// capitals. Empty if it is too short or has characters that Peggle can't show.
std::string CleanPassword(const std::string& typed);

// The server in lobby-server.txt, the file next to the mod: one line with a name or an IPv4 address,
// and after a colon the port, if it is another one. Lines that begin with # and empty ones don't
// count. As "name" or "name:port"; empty if there is none, or anything in the file is not like that.
std::string FileServer(const std::string& text);

struct Secret {                         // what the two words become. Takes a moment
    std::array<uint8_t, 16> id{};
    Key w{};
    Secret(const std::string& name, const std::string& password);   // both clean. No password: open to anyone
    ~Secret();
    Secret(const Secret&) = delete;
    Secret& operator=(const Secret&) = delete;
};

Bytes Base(const Key& w);               // g, for the test

// One attempt to agree on keys. All of it throws std::runtime_error if Windows refuses something.
class Exchange {
public:
    Exchange(const Secret& s, bool host);
    ~Exchange();
    Exchange(const Exchange&) = delete;
    Exchange& operator=(const Exchange&) = delete;
    const Bytes& Public() const { return mine_; }
    bool Meet(const Bytes& theirs);     // their Public. False: it isn't one
    const Key& MyProof() const { return proof_[host_]; }
    bool Proves(const uint8_t* theirs) const;   // 32 bytes
    const Key& SendKey() const { return key_[host_]; }
    const Key& TakeKey() const { return key_[!host_]; }
private:
    void* alg_ = nullptr;
    void* pair_ = nullptr;
    Key w_{};
    std::array<uint8_t, 16> id_{};
    bool host_;
    Bytes mine_;
    Key proof_[2]{}, key_[2]{};         // 0: guest, 1: host
};

// One direction of the encrypted connection. A record that was changed, left out, repeated or put
// in another place does not open.
class Seal {
public:
    explicit Seal(const Key& key);
    ~Seal();
    Seal(const Seal&) = delete;
    Seal& operator=(const Seal&) = delete;
    static constexpr size_t kExtra = 16;
    void Close(const uint8_t* plain, size_t n, Bytes& out);     // appends n + kExtra bytes
    bool Open(const Bytes& record, Bytes& out);                 // appends
private:
    void Nonce(uint8_t* to);
    void* alg_ = nullptr;
    void* key_ = nullptr;
    uint64_t count_ = 0;
};

// ---------------------------------------------------------------- the server's side of it
enum What : uint8_t { kOpen = 1, kJoin = 2, kList = 3 };
enum Answer : uint8_t { kYes, kNoLobby, kTaken, kFull, kServerFull, kTooMany, kOtherVersion, kNotUnderstood, kTooManyLobbies, kNotAgain,
                        kOldServer = 254, kNewServer = 255 };       // these two: worked out here from its version
enum Frame : uint8_t { kData = 0, kPing = 1, kSendAway = 2, kGame = 3, kPong = 1, kCame = 16, kLeft = 17, kLobbies = 18, kEnd = 20 };
constexpr size_t kMaxFrame = 8192;
constexpr size_t kAnswerSize = 8;
constexpr size_t kMaxListed = 64;       // lobbies in one answer

// The server's list. False if anything in it is not as it should be; then nothing of it counts.
bool ReadList(const Bytes& said, std::vector<ListedLobby>& out);

std::string AnswerText(uint8_t answer);  // for the player; empty for kYes
std::string EndText(uint8_t reason);                // why the server ended the connection

// The frames of the server on a socket that never blocks.
class Wire {
public:
    explicit Wire(uintptr_t socket) : s_(socket) {}
    void Greet(What what, const std::array<uint8_t, 16>& id, const ListedLobby* shown = nullptr);
    void Tell(LobbyGame game);                      // of the lobby that was shown in Greet; only if it changed
    enum class Got { Nothing, Some, Gone, NotAServer };
    Got ReadAnswer(uint8_t& answer);
    Got Read(uint8_t& kind, Bytes& payload);        // one frame
    void Put(uint8_t kind, const Bytes& payload);   // sent by Flush
    bool Flush();                                   // false: the connection is gone
    bool Waiting() const { return sent_ < out_.size(); }
private:
    bool Fill();
    uintptr_t s_;                       // a SOCKET. Not that word: duel_ui.cpp has no Winsock
    Bytes in_, out_;
    size_t sent_ = 0;
    bool gone_ = false;
    bool shown_ = false;
    LobbyGame told_ = LobbyGame::Later;
};

// The connection to the other player. Send and Receive answer like Winsock's send and recv.
class Line {
public:
    Line(Wire& wire, const Exchange& e) : wire_(wire), send_(e.SendKey()), take_(e.TakeKey()) {}
    int Send(const char* data, int n);
    int Receive(char* to, int n);
    bool Flush() { return wire_.Flush(); }
    bool Waiting() const { return wire_.Waiting(); }
    void Tell(LobbyGame game) { wire_.Tell(game); }
    const std::string& Why() const { return why_; }     // it ended, if that isn't just the other player leaving
    bool Lost() const { return lost_; }     // the server itself is gone, or wants no more
    bool Left() const { return left_; }     // the server says that the other player went
private:
    Wire& wire_;
    Seal send_, take_;
    Bytes plain_;
    size_t at_ = 0;
    std::string why_;
    bool over_ = false, lost_ = false, left_ = false;
};

} // namespace lobby
} // namespace pvp
