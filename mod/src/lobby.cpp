#include "socket.h"
#include "lobby.h"

#include <bcrypt.h>

#include <algorithm>
#include <cstring>
#include <stdexcept>

#pragma comment(lib, "bcrypt.lib")

namespace pvp {
namespace lobby {
namespace {

void Check(NTSTATUS s, const char* what) { if (s != 0) throw std::runtime_error(what); }

// ---------------------------------------------------------------- hashes
struct Hasher {                         // SHA-256, or HMAC with it
    BCRYPT_ALG_HANDLE alg = nullptr;
    explicit Hasher(bool hmac) { Check(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, hmac ? BCRYPT_ALG_HANDLE_HMAC_FLAG : 0), "no SHA-256"); }
    ~Hasher() { BCryptCloseAlgorithmProvider(alg, 0); }
    Hasher(const Hasher&) = delete;
    Hasher& operator=(const Hasher&) = delete;
    Key Of(const Bytes& data, const uint8_t* key = nullptr, size_t keySize = 0) const {
        BCRYPT_HASH_HANDLE h = nullptr;
        Key out;
        Check(BCryptCreateHash(alg, &h, nullptr, 0, PUCHAR(key), ULONG(keySize), 0), "no hash");
        const bool ok = BCryptHashData(h, PUCHAR(data.data()), ULONG(data.size()), 0) == 0 && BCryptFinishHash(h, out.data(), ULONG(out.size()), 0) == 0;
        BCryptDestroyHash(h);
        if (!ok) throw std::runtime_error("the hash failed");
        return out;
    }
    void Slow(const std::string& text, const Bytes& salt, ULONGLONG rounds, uint8_t* out, size_t n) const {
        Check(BCryptDeriveKeyPBKDF2(alg, PUCHAR(text.data()), ULONG(text.size()), PUCHAR(salt.data()), ULONG(salt.size()), rounds, out, ULONG(n), 0), "PBKDF2 failed");
    }
};

// Labels keep their terminating zero, so that they can't run into what follows.
Bytes Labelled(const char* label) { return Bytes(label, label + std::strlen(label) + 1); }
template <class C> void Add(Bytes& to, const C& more) { to.insert(to.end(), more.begin(), more.end()); }
void Wipe(Bytes& b) { if (!b.empty()) SecureZeroMemory(b.data(), b.size()); }

bool Same(const uint8_t* a, const uint8_t* b, size_t n) {
    volatile uint8_t diff = 0;
    for (size_t i = 0; i < n; ++i) diff = uint8_t(diff | (a[i] ^ b[i]));
    return diff == 0;
}

// ---------------------------------------------------------------- the group
// RFC 3526, group 15: 2^3072 - 2^3008 - 1 + 2^64 * ([2^2942 pi] + 1690314). tests/lobby/test_group.py
// works it out again and checks that it is a safe prime.
constexpr char kPrime[] =
    "FFFFFFFFFFFFFFFFC90FDAA22168C234C4C6628B80DC1CD129024E088A67CC74020BBEA63B139B22514A08798E3404DD"
    "EF9519B3CD3A431B302B0A6DF25F14374FE1356D6D51C245E485B576625E7EC6F44C42E9A637ED6B0BFF5CB6F406B7ED"
    "EE386BFB5A899FA5AE9F24117C4B1FE649286651ECE45B3DC2007CB8A163BF0598DA48361C55D39A69163FA8FD24CF5F"
    "83655D23DCA3AD961C62F356208552BB9ED529077096966D670C354E4ABC9804F1746C08CA18217C32905E462E36CE3B"
    "E39E772C180E86039B2783A2EC07A28FB5C55DF06F4C52C9DE2BCBF6955817183995497CEA956AE515D2261898FA0510"
    "15728E5A8AAAC42DAD33170D04507A33A85521ABDF1CBA64ECFB850458DBEF0A8AEA71575D060C7DB3970F85A6E1E4C7"
    "ABF5AE8CDB0933D71E8C94E04A25619DCEE3D2261AD2EE6BF12FFA06D98A0864D87602733EC86A64521F2B18177B200C"
    "BBE117577A615D6C770988C0BAD946E208E24FA074E5AB3143DB5BFCE0FD108E4B82D120A93AD2CAFFFFFFFFFFFFFFFF";
static_assert(sizeof kPrime == 2 * kGroupBytes + 1, "3072 bits");

const Bytes& Prime() {                  // the first byte is the highest, as in all of these numbers
    static const Bytes p = [] {
        const auto digit = [](char c) { return uint8_t(c <= '9' ? c - '0' : c - 'A' + 10); };
        Bytes b(kGroupBytes);
        for (size_t i = 0; i < b.size(); ++i) b[i] = uint8_t(digit(kPrime[2 * i]) << 4 | digit(kPrime[2 * i + 1]));
        return b;
    }();
    return p;
}

// h * h mod p, bit by bit: double, and add h where h has a one. A square is in the large subgroup, so
// that X and Y tell nothing about the password, not even one bit.
Bytes Squared(const Bytes& h) {
    constexpr size_t n = kGroupBytes / 4;
    using Number = std::array<uint32_t, n>;     // the lowest first
    const auto from = [](const Bytes& b) {
        Number a;
        for (size_t i = 0; i < n; ++i) {
            const uint8_t* at = b.data() + kGroupBytes - 4 * (i + 1);
            a[i] = uint32_t(at[0]) << 24 | uint32_t(at[1]) << 16 | uint32_t(at[2]) << 8 | at[3];
        }
        return a;
    };
    const Number p = from(Prime()), x = from(h);
    Number r{};
    const auto add = [&](const Number& b) {     // r = r + b mod p, for r and b below p
        uint64_t carry = 0;
        for (size_t i = 0; i < n; ++i) { carry += uint64_t(r[i]) + b[i]; r[i] = uint32_t(carry); carry >>= 32; }
        Number less;
        uint64_t borrow = 0;
        for (size_t i = 0; i < n; ++i) { const uint64_t d = uint64_t(r[i]) - p[i] - borrow; less[i] = uint32_t(d); borrow = d >> 63; }
        if (carry || !borrow) r = less;
    };
    for (size_t bit = kGroupBytes * 8; bit-- > 0;) {
        const Number twice = r;
        add(twice);
        if (x[bit / 32] >> bit % 32 & 1) add(x);
    }
    Bytes out(kGroupBytes);
    for (size_t i = 0; i < kGroupBytes; ++i) out[kGroupBytes - 1 - i] = uint8_t(r[i / 4] >> 8 * (i % 4));
    return out;
}

// their ^ (the secret number of `pair`) mod p
Bytes Power(BCRYPT_ALG_HANDLE alg, BCRYPT_KEY_HANDLE pair, const Bytes& their) {
    BCRYPT_DH_KEY_BLOB head{BCRYPT_DH_PUBLIC_MAGIC, ULONG(kGroupBytes)};
    Bytes blob(reinterpret_cast<uint8_t*>(&head), reinterpret_cast<uint8_t*>(&head + 1)), two(kGroupBytes);
    two.back() = 2;
    Add(blob, Prime());
    Add(blob, two);
    Add(blob, their);
    BCRYPT_KEY_HANDLE key = nullptr;
    Check(BCryptImportKeyPair(alg, nullptr, BCRYPT_DH_PUBLIC_BLOB, &key, blob.data(), ULONG(blob.size()), 0), "not a public key");
    BCRYPT_SECRET_HANDLE secret = nullptr;
    NTSTATUS s = BCryptSecretAgreement(pair, key, &secret, 0);
    BCryptDestroyKey(key);
    Check(s, "no agreement");
    Bytes raw(kGroupBytes);             // the lowest byte first
    ULONG got = 0;
    s = BCryptDeriveKey(secret, BCRYPT_KDF_RAW_SECRET, nullptr, raw.data(), ULONG(raw.size()), &got, 0);
    BCryptDestroySecret(secret);
    Check(s, "no secret");
    std::fill(raw.begin() + ptrdiff_t(std::min<size_t>(got, raw.size())), raw.end(), uint8_t(0));
    std::reverse(raw.begin(), raw.end());
    return raw;
}

std::string Trimmed(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}
std::string Small(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}
bool Shown(const std::string& s) { return std::all_of(s.begin(), s.end(), [](char c) { return c >= 32 && c < 127; }); }

} // namespace

// ---------------------------------------------------------------- the two words
std::string CleanName(const std::string& typed) {
    std::string out;
    for (char c : Small(Trimmed(typed))) if (c != ' ' || out.back() != ' ') out += c;
    return out.size() <= kMaxName && Shown(out) ? out : std::string();
}

std::string CleanPassword(const std::string& typed) {
    const std::string s = Small(Trimmed(typed));
    return s.size() >= kMinPassword && s.size() <= kMaxPassword && Shown(s) ? s : std::string();
}

std::string ListName(const std::string& typed) {
    const std::string s = CleanName(typed);
    const auto fine = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (c && std::strchr(" _-.,!?'&+()", c)); };
    return std::all_of(s.begin(), s.end(), fine) ? s : std::string();
}

std::string FileServer(const std::string& text) {
    std::string found;
    size_t at = text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;    // Notepad may put that in front
    while (at < text.size()) {
        const size_t end = std::min(text.find('\n', at), text.size());
        const std::string line = Trimmed(text.substr(at, end - at));
        at = end + 1;
        if (line.empty() || line[0] == '#') continue;
        if (!found.empty()) return {};      // which of the two?
        found = line;
    }
    const auto number = [](const std::string& s, size_t digits, int least, int most) {
        if (s.empty() || s.size() > digits || (s.size() > 1 && s[0] == '0')) return false;
        if (!std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; })) return false;
        const int n = std::stoi(s);
        return n >= least && n <= most;
    };
    const size_t colon = found.find(':');
    if (found.size() > 70 || (colon != std::string::npos && !number(found.substr(colon + 1), 5, 1, 65535))) return {};
    const std::string host = found.substr(0, colon);
    std::vector<std::string> parts(1);
    for (char c : host) if (c == '.') parts.emplace_back(); else parts.back() += c;
    for (const std::string& p : parts) {
        const auto fine = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-'; };
        if (p.empty() || p.size() > 63 || p.front() == '-' || p.back() == '-' || !std::all_of(p.begin(), p.end(), fine)) return {};
    }
    // No name on the internet ends in a number, so that is an address, or a mistake in one
    if (parts.back().find_first_not_of("0123456789") == std::string::npos &&
        (parts.size() != 4 || !std::all_of(parts.begin(), parts.end(), [&](const std::string& p) { return number(p, 3, 0, 255); }))) return {};
    return found;
}

Secret::Secret(const std::string& name, const std::string& password) {
    const Hasher hmac(true);
    hmac.Slow(name, Labelled("PegglePvP lobby 1 name"), 100000, id.data(), id.size());
    if (password.empty()) {             // nothing secret, but no password leads to it
        Bytes open = Labelled("PegglePvP lobby 2 no password");
        Add(open, name);
        w = Hasher(false).Of(open);
        return;
    }
    Bytes salt = Labelled("PegglePvP lobby 1 password");
    Add(salt, name);
    hmac.Slow(password, salt, 600000, w.data(), w.size());
}

Secret::~Secret() { SecureZeroMemory(w.data(), w.size()); }

Bytes Base(const Key& w) {
    const Hasher hmac(true);
    Bytes h;
    for (uint8_t i = 0; h.size() < kGroupBytes; ++i) {
        Bytes label = Labelled("PegglePvP lobby 1 base");
        label.push_back(i);
        Add(h, hmac.Of(label, w.data(), w.size()));
    }
    h[0] &= 0x7F;                       // below p, whose first 64 bits are ones
    return Squared(h);
}

// ---------------------------------------------------------------- the exchange
// Windows makes the secret number, together with 2^x, which nobody gets. X is then what Windows
// would call the agreement of x with somebody whose public number is g.
Exchange::Exchange(const Secret& s, bool host) : w_(s.w), id_(s.id), host_(host) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    Check(BCryptOpenAlgorithmProvider(&alg, BCRYPT_DH_ALGORITHM, nullptr, 0), "no Diffie-Hellman");
    alg_ = alg;
    BCRYPT_KEY_HANDLE pair = nullptr;
    try {
        Check(BCryptGenerateKeyPair(alg, &pair, ULONG(kGroupBytes * 8), 0), "no key pair");
        BCRYPT_DH_PARAMETER_HEADER head{ULONG(sizeof head + 2 * kGroupBytes), BCRYPT_DH_PARAMETERS_MAGIC, ULONG(kGroupBytes)};
        Bytes group(reinterpret_cast<uint8_t*>(&head), reinterpret_cast<uint8_t*>(&head + 1)), two(kGroupBytes);
        two.back() = 2;
        Add(group, Prime());
        Add(group, two);
        Check(BCryptSetProperty(pair, BCRYPT_DH_PARAMETERS, group.data(), ULONG(group.size()), 0), "the group was refused");
        Check(BCryptFinalizeKeyPair(pair, 0), "no key pair");
        mine_ = Power(alg, pair, Base(s.w));
    } catch (...) {
        if (pair) BCryptDestroyKey(pair);
        BCryptCloseAlgorithmProvider(alg, 0);
        throw;
    }
    pair_ = pair;
}

Exchange::~Exchange() {
    BCryptDestroyKey(pair_);
    BCryptCloseAlgorithmProvider(alg_, 0);
    SecureZeroMemory(w_.data(), w_.size());
    SecureZeroMemory(proof_, sizeof proof_);
    SecureZeroMemory(key_, sizeof key_);
}

bool Exchange::Meet(const Bytes& theirs) {
    // 1 < theirs < p - 1. With 0, 1 or p - 1 the result would not depend on the password.
    if (theirs.size() != kGroupBytes || theirs == mine_) return false;
    Bytes one(kGroupBytes), last = Prime();
    one.back() = 1;
    last.back() -= 1;
    if (theirs <= one || theirs >= last) return false;
    Bytes z = Power(alg_, pair_, theirs);
    if (z <= one || z >= last) return false;
    Add(z, w_);                         // not needed for SPEKE, and does it no harm

    Bytes said = Labelled("PegglePvP lobby 1");
    Add(said, id_);
    Add(said, host_ ? theirs : mine_);
    Add(said, host_ ? mine_ : theirs);
    const Hasher hash(false), hmac(true);
    const Key salt = hash.Of(said);
    Key root = hmac.Of(z, salt.data(), salt.size());    // HKDF (RFC 5869) from here
    Wipe(z);
    const auto expand = [&](const char* label) {
        Bytes info = Labelled(label);
        info.push_back(1);
        return hmac.Of(info, root.data(), root.size());
    };
    proof_[0] = expand("guest proof");
    proof_[1] = expand("host proof");
    key_[0] = expand("guest key");
    key_[1] = expand("host key");
    SecureZeroMemory(root.data(), root.size());
    return true;
}

bool Exchange::Proves(const uint8_t* theirs) const { return Same(theirs, proof_[!host_].data(), 32); }

// ---------------------------------------------------------------- the encrypted records
Seal::Seal(const Key& key) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    Check(BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0), "no AES");
    alg_ = alg;
    BCRYPT_KEY_HANDLE k = nullptr;
    if (BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, PUCHAR(BCRYPT_CHAIN_MODE_GCM), sizeof BCRYPT_CHAIN_MODE_GCM, 0) != 0 ||
        BCryptGenerateSymmetricKey(alg, &k, nullptr, 0, PUCHAR(key.data()), ULONG(key.size()), 0) != 0) {
        BCryptCloseAlgorithmProvider(alg, 0);
        throw std::runtime_error("no AES-GCM");
    }
    key_ = k;
}

Seal::~Seal() {
    BCryptDestroyKey(key_);
    BCryptCloseAlgorithmProvider(alg_, 0);
}

void Seal::Nonce(uint8_t* to) {         // 12 bytes, each only once: the number of the record
    std::memset(to, 0, 12);
    for (int i = 0; i < 8; ++i) to[11 - i] = uint8_t(count_ >> 8 * i);
    ++count_;
}

void Seal::Close(const uint8_t* plain, size_t n, Bytes& out) {
    uint8_t nonce[12];
    Nonce(nonce);
    const size_t at = out.size();
    out.resize(at + n + kExtra);
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = nonce;
    info.cbNonce = sizeof nonce;
    info.pbTag = out.data() + at + n;
    info.cbTag = ULONG(kExtra);
    ULONG got = 0;
    Check(BCryptEncrypt(key_, PUCHAR(plain), ULONG(n), &info, nullptr, 0, out.data() + at, ULONG(n), &got, 0), "could not encrypt");
}

bool Seal::Open(const Bytes& record, Bytes& out) {
    if (record.size() < kExtra) return false;
    uint8_t nonce[12];
    Nonce(nonce);
    const size_t n = record.size() - kExtra, at = out.size();
    out.resize(at + n);
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = nonce;
    info.cbNonce = sizeof nonce;
    info.pbTag = PUCHAR(record.data() + n);
    info.cbTag = ULONG(kExtra);
    ULONG got = 0;
    if (BCryptDecrypt(key_, PUCHAR(record.data()), ULONG(n), &info, nullptr, 0, out.data() + at, ULONG(n), &got, 0) == 0) return true;
    out.resize(at);
    return false;
}

// ---------------------------------------------------------------- the server
namespace {
constexpr uint8_t kMagic[4] = {'P', 'G', 'L', 'R'};
constexpr uint8_t kServerVersion = 2;
}

std::string AnswerText(uint8_t answer) {
    switch (answer) {
    case kYes:          return {};
    case kNoLobby:      return "There is no lobby with that name. Check the name, or pick one from the list.";
    case kTaken:        return "That name is taken. Choose another one. If it was yours, wait a minute.";
    case kFull:         return "That lobby is full.";
    case kServerFull:   return "The lobby server is full. Try again later.";
    case kTooMany:      return "Too many tries. Wait a minute.";
    case kTooManyLobbies: return "Too many lobbies from your connection. Close one first.";
    case kNotAgain:     return "The host kicked you from this lobby.";
    case kOldServer:    return "The lobby server is too old for this mod. Its owner has to update it.";
    case kNewServer:    return "This mod is too old for the lobby server. Get the newest version.";
    default:            return "The lobby server didn't understand this mod. Get the newest version.";
    }
}

std::string EndText(uint8_t reason) {
    switch (reason) {
    case 1:  return "The lobby server is stopping. Try again later.";
    case 2:  return "The lobby was open for too long and was closed. Create it again.";
    case 4:  return "The host kicked you from this lobby.";
    case 5:  return "The lobby server has reached its limit for today. Try again tomorrow.";
    default: return "The lobby server ended the connection. Try again.";
    }
}

bool ReadList(const Bytes& said, std::vector<ListedLobby>& out) {
    std::vector<ListedLobby> all;
    for (size_t at = 0; at < said.size();) {
        if (all.size() == kMaxListed || said.size() - at < 4) return false;
        const uint8_t password = said[at], game = said[at + 1], players = said[at + 2];
        const size_t n = said[at + 3];
        at += 4;
        if (password > 1 || game > uint8_t(LobbyGame::Pool) || players < 1 || players > 2 || n > kMaxName || said.size() - at < n) return false;
        ListedLobby l;
        l.name.assign(said.begin() + ptrdiff_t(at), said.begin() + ptrdiff_t(at + n));
        l.password = password != 0;
        l.full = players == 2;
        l.game = LobbyGame(game);
        if (l.name.empty() || ListName(l.name) != l.name) return false;
        all.push_back(std::move(l));
        at += n;
    }
    out = std::move(all);
    return true;
}

void Wire::Greet(What what, const std::array<uint8_t, 16>& id, const ListedLobby* shown) {
    out_.insert(out_.end(), kMagic, kMagic + sizeof kMagic);
    out_.insert(out_.end(), {kServerVersion, uint8_t(what), uint8_t(shown ? 2 + shown->name.size() : 0), 0});
    Add(out_, id);
    if (!shown) return;
    out_.insert(out_.end(), {uint8_t(shown->password), uint8_t(shown->game)});
    Add(out_, shown->name);
    shown_ = true;
    told_ = shown->game;
}

void Wire::Tell(LobbyGame game) {
    if (!shown_ || game == told_) return;
    told_ = game;
    Put(kGame, {uint8_t(game)});
}

// Takes what has arrived. What is in in_ still counts when the connection is gone.
bool Wire::Fill() {
    char tmp[16 * 1024];
    while (!gone_ && in_.size() < 2 * kMaxFrame) {
        const int n = recv(s_, tmp, sizeof tmp, 0);
        if (n > 0) in_.insert(in_.end(), tmp, tmp + n);
        else if (n == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) break;
        else gone_ = true;
    }
    return !gone_;
}

Wire::Got Wire::ReadAnswer(uint8_t& answer) {
    const bool open = Fill();
    if (std::memcmp(in_.data(), kMagic, std::min(in_.size(), sizeof kMagic)) != 0) return Got::NotAServer;
    if (in_.size() < kAnswerSize) return open ? Got::Nothing : Got::Gone;
    answer = in_[4] < kServerVersion ? uint8_t(kOldServer) : in_[4] > kServerVersion ? uint8_t(kNewServer) : in_[5];
    in_.erase(in_.begin(), in_.begin() + kAnswerSize);
    return Got::Some;
}

Wire::Got Wire::Read(uint8_t& kind, Bytes& payload) {
    const bool open = Fill();
    if (in_.size() < 3) return open ? Got::Nothing : Got::Gone;
    const size_t n = size_t(in_[0]) | size_t(in_[1]) << 8;
    if (n > kMaxFrame) return Got::NotAServer;
    if (in_.size() < 3 + n) return open ? Got::Nothing : Got::Gone;
    kind = in_[2];
    payload.assign(in_.begin() + 3, in_.begin() + ptrdiff_t(3 + n));
    in_.erase(in_.begin(), in_.begin() + ptrdiff_t(3 + n));
    return Got::Some;
}

void Wire::Put(uint8_t kind, const Bytes& payload) {
    out_.insert(out_.end(), {uint8_t(payload.size()), uint8_t(payload.size() >> 8), kind});
    Add(out_, payload);
}

bool Wire::Flush() {
    while (sent_ < out_.size()) {
        const int n = send(s_, reinterpret_cast<const char*>(out_.data() + sent_), int(out_.size() - sent_), 0);
        if (n == SOCKET_ERROR) return WSAGetLastError() == WSAEWOULDBLOCK;
        sent_ += size_t(n);
    }
    out_.clear();
    sent_ = 0;
    return true;
}

// ---------------------------------------------------------------- the other player
int Line::Send(const char* data, int n) {
    if (!wire_.Flush()) { WSASetLastError(WSAECONNRESET); return SOCKET_ERROR; }
    if (wire_.Waiting()) { WSASetLastError(WSAEWOULDBLOCK); return SOCKET_ERROR; }
    n = std::min(n, int(kMaxFrame - Seal::kExtra));
    Bytes record;
    send_.Close(reinterpret_cast<const uint8_t*>(data), size_t(n), record);
    wire_.Put(kData, record);
    if (!wire_.Flush()) { WSASetLastError(WSAECONNRESET); return SOCKET_ERROR; }
    return n;                           // taken, even if some of it still waits here
}

int Line::Receive(char* to, int n) {
    while (at_ == plain_.size()) {
        plain_.clear();
        at_ = 0;
        if (over_) return 0;
        uint8_t kind = 0;
        Bytes payload;
        switch (wire_.Read(kind, payload)) {
        case Wire::Got::Nothing: WSASetLastError(WSAEWOULDBLOCK); return SOCKET_ERROR;
        case Wire::Got::Some: break;
        default: over_ = lost_ = true; why_ = "The connection to the lobby server was lost."; return 0;
        }
        if (kind == kData) {
            if (take_.Open(payload, plain_)) continue;
            why_ = "The data was changed on the way, so the connection was ended. Try again.";
            over_ = true;
        } else if (kind == kEnd) {
            why_ = EndText(payload.empty() ? uint8_t(0) : payload[0]);
            over_ = lost_ = true;
        } else if (kind == kLeft) {
            over_ = left_ = true;
        }
    }
    const int have = std::min(n, int(plain_.size() - at_));
    std::memcpy(to, plain_.data() + at_, size_t(have));
    at_ += size_t(have);
    return have;
}

} // namespace lobby
} // namespace pvp
