// Lobbies on a server: the words, the exchange, the encryption, and two INets through the real server.
//   test_lobby                  without a network
//   test_lobby words <name> <password>          prints the numbers made from them; test_mod.py compares
//   test_lobby net <port>       two players through the server at 127.0.0.1:port
//   test_lobby create|join <port> <name> <password> [listed]     one player; prints what happens until a line comes in.
//                               A password "-": without one
//   test_lobby list <port>      prints the public list, or why there is none
//   test_lobby both <port> <seconds>            two players who are connected until the line is lost
#include "../src/socket.h"
#include "../src/lobby.h"
#include "../src/pvp.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <thread>

using namespace pvp;
using lobby::Bytes;

static int g_checks, g_failed;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("  FAILED line %d: %s\n", __LINE__, #c); } } while (0)

static void TestWords() {
    CHECK(lobby::CleanName("  My   Lobby ") == "my lobby" && lobby::CleanName("a") == "a");
    CHECK(lobby::CleanName("").empty() && lobby::CleanName("   ").empty() && lobby::CleanName("a\tb").empty() && lobby::CleanName("\xE4h").empty());
    CHECK(lobby::CleanName(std::string(24, 'x')).size() == 24 && lobby::CleanName(std::string(25, 'x')).empty());
    CHECK(lobby::CleanPassword(" Secret 1\r\n") == "secret 1" && lobby::CleanPassword("12345").empty() && lobby::CleanPassword("123456") == "123456");
    CHECK(lobby::CleanPassword(std::string(41, 'x')).empty() && lobby::CleanPassword("\xFF\xFE\xFDxxxx").empty());
    const lobby::Secret a("name", "password"), b("name", "passworD"), c("other", "password");
    CHECK(a.id == b.id && a.w != b.w && a.id != c.id && a.w != c.w);        // the server's number says nothing about the password
}

static void TestList() {
    for (const char* good : {"a", "our lobby", "it's 5-0, ok? yes! (a+b) & c_d.", "0"}) CHECK(std::strlen(good) > 24 || lobby::ListName(good) == good);
    CHECK(lobby::ListName(" Our  Lobby ") == "our lobby");
    for (const char* bad : {"", " ", "100%", "a^b", "a/b", "a\\b", "a|b", "<a>", "a:b", "\"a\"", "a#b", "a~b", "a\nb", "\xE4"}) CHECK(lobby::ListName(bad).empty());
    CHECK(lobby::ListName(std::string("a\0b", 3)).empty());

    const auto entry = [](int password, int game, int players, const std::string& name) {
        Bytes b{uint8_t(password), uint8_t(game), uint8_t(players), uint8_t(name.size())};
        b.insert(b.end(), name.begin(), name.end());
        return b;
    };
    std::vector<ListedLobby> l{{"old"}};
    CHECK(lobby::ReadList({}, l) && l.empty());
    Bytes two = entry(1, 0, 1, "our lobby");
    const Bytes second = entry(0, 2, 2, std::string(24, 'w'));
    two.insert(two.end(), second.begin(), second.end());
    CHECK(lobby::ReadList(two, l) && l.size() == 2 && l[0].name == "our lobby" && l[0].password && !l[0].full && l[0].game == LobbyGame::Later);
    CHECK(l[1].name == std::string(24, 'w') && !l[1].password && l[1].full && l[1].game == LobbyGame::Pool);
    for (size_t n = 1; n < two.size(); ++n) if (n != 13) CHECK(!lobby::ReadList(Bytes(two.begin(), two.begin() + ptrdiff_t(n)), l) && l.size() == 2);    // cut off: nothing of it counts
    for (const Bytes& bad : {entry(2, 0, 1, "a"), entry(0, 3, 1, "a"), entry(0, 0, 0, "a"), entry(0, 0, 3, "a"), entry(0, 0, 1, ""), entry(0, 0, 1, std::string(25, 'a')),
                             entry(0, 0, 1, "A"), entry(0, 0, 1, " a"), entry(0, 0, 1, "a "), entry(0, 0, 1, "a  b"), entry(0, 0, 1, "%s"), entry(0, 0, 1, "^ff0000^a"),
                             entry(0, 0, 1, std::string(1, '\0')), entry(0, 0, 1, "a\nb")}) CHECK(!lobby::ReadList(bad, l) && l.size() == 2);
    Bytes many;
    for (int i = 0; i < 65; ++i) {
        const Bytes e = entry(0, 0, 1, "lobby " + std::to_string(i));
        many.insert(many.end(), e.begin(), e.end());
        CHECK(lobby::ReadList(many, l) == (i < 64));
    }
    CHECK(l.size() == 64);
}

static void TestServerFile() {
    for (const char* good : {"lobby.example.com", "192.0.2.7", "192.0.2.7:27601", "my-server", "LOBBY.Example.com:1", "a.b:65535", "3com.example", "0x7f.example"}) CHECK(lobby::FileServer(good) == good);
    CHECK(lobby::FileServer("\xEF\xBB\xBF# put it here\r\n\r\n  lobby.example.com:27600 \r\n#x\r\n") == "lobby.example.com:27600");
    CHECK(lobby::FileServer("# only this").empty() && lobby::FileServer("").empty() && lobby::FileServer("\r\n\r\n").empty());
    for (const char* bad : {"a.example\nb.example", "a b", "a.example 27600", "tcp://a.example", "a.example/", "a.example:", "a.example:0", "a.example:65536", "a.example:027600",
                            "a.example:1:2", ":27600", "[::1]", "::1", "a..b", ".a", "a.", "-a.example", "a-.example", "a_b.example", "192.0.2", "192.0.2.256", "192.0.2.07", "1.2.3.4.5",
                            "12345", "192.0.2.7x:1:", "a.example # home", "a%s", "\xE4.example", "a.123"}) CHECK(lobby::FileServer(bad).empty());
    CHECK(lobby::FileServer(std::string(71, 'a')).empty() && lobby::FileServer(std::string(64, 'a') + ".b").empty() && lobby::FileServer(std::string(63, 'a') + ".b").size() == 65);
    CHECK(lobby::FileServer(std::string("a\0.example", 10)).empty() && lobby::FileServer(std::string("a\0.\0b\0", 6)).empty() && lobby::FileServer(std::string(4096, '.')).empty());
}

static void TestExchange() {
    const lobby::Secret s("name", "password"), wrong("name", "passwort");
    lobby::Exchange host(s, true), guest(s, false), other(wrong, false);
    CHECK(host.Public() != guest.Public() && host.Public().size() == lobby::kGroupBytes);
    CHECK(host.Meet(guest.Public()) && guest.Meet(host.Public()));
    CHECK(host.Proves(guest.MyProof().data()) && guest.Proves(host.MyProof().data()));
    CHECK(!host.Proves(host.MyProof().data()) && !guest.Proves(guest.MyProof().data()));    // sent back as it came
    CHECK(host.SendKey() == guest.TakeKey() && host.TakeKey() == guest.SendKey() && host.SendKey() != host.TakeKey());

    // Without a password: it works, and neither meets anybody who has one
    const lobby::Secret none("name", ""), elsewhere("other", "");
    lobby::Exchange openHost(none, true), openGuest(none, false), openElse(elsewhere, false), withOne(s, false), hostWithOne(s, true);
    CHECK(none.id == s.id && none.w != s.w && none.w != elsewhere.w);
    CHECK(openHost.Meet(openGuest.Public()) && openGuest.Meet(openHost.Public()) && openHost.Proves(openGuest.MyProof().data()) && openHost.SendKey() == openGuest.TakeKey());
    CHECK(withOne.Meet(openHost.Public()) && openHost.Meet(withOne.Public()) && !openHost.Proves(withOne.MyProof().data()) && !withOne.Proves(openHost.MyProof().data()));
    CHECK(openElse.Meet(openHost.Public()) && openHost.Meet(openElse.Public()) && !openHost.Proves(openElse.MyProof().data()));
    CHECK(hostWithOne.Meet(openGuest.Public()) && openGuest.Meet(hostWithOne.Public()) && !hostWithOne.Proves(openGuest.MyProof().data()) && !openGuest.Proves(hostWithOne.MyProof().data()));

    lobby::Exchange again(s, true);         // another attempt: nothing is the same
    CHECK(again.Public() != host.Public() && again.Meet(guest.Public()) && again.SendKey() != host.SendKey());
    CHECK(!again.Proves(guest.MyProof().data()));
    CHECK(other.Meet(host.Public()) && host.Meet(other.Public()) && !host.Proves(other.MyProof().data()) && !other.Proves(host.MyProof().data()));

    // Numbers that would make the result known without the password
    Bytes zero(lobby::kGroupBytes), one = zero, ones(lobby::kGroupBytes, 0xFF);
    one.back() = 1;
    CHECK(!host.Meet(zero) && !host.Meet(one) && !host.Meet(ones) && !host.Meet(host.Public()) && !host.Meet({}) && !host.Meet(Bytes(383, 5)));
    lobby::Exchange p1(s, true);
    Bytes prime = [] {                      // from the exchange itself: p - 1 is refused, p - 2 is not
        const char* top = "FFFFFFFFFFFFFFFFC90FDAA22168C234";
        Bytes b;
        for (int i = 0; i < 16; ++i) { unsigned v; sscanf_s(top + 2 * i, "%2x", &v); b.push_back(uint8_t(v)); }
        return b;
    }();
    CHECK(prime.size() == 16);
    Bytes above(prime);
    above.resize(lobby::kGroupBytes, 0xFF);
    CHECK(!p1.Meet(above));
}

static void TestSeal() {
    lobby::Key k{}, other{};
    k[3] = 7;
    lobby::Seal out(k), in(k), stranger(other);
    const Bytes text(1000, 'x');
    Bytes a, b, plain;
    out.Close(text.data(), text.size(), a);
    out.Close(text.data(), text.size(), b);
    CHECK(a.size() == text.size() + lobby::Seal::kExtra && a != b);
    CHECK(!stranger.Open(a, plain) && plain.empty());
    CHECK(in.Open(a, plain) && plain == text && in.Open(b, plain) && plain.size() == 2 * text.size());
    CHECK(!in.Open(b, plain));              // repeated
    { lobby::Seal x(k); CHECK(!x.Open(b, plain)); }                             // one left out
    for (size_t at : {size_t(0), size_t(500), a.size() - 1}) { lobby::Seal x(k); Bytes c = a; c[at] ^= 1; CHECK(!x.Open(c, plain)); }
    { lobby::Seal x(k); CHECK(!x.Open({}, plain) && !x.Open(Bytes(15), plain) && !x.Open(Bytes(16), plain)); }
}

// ---------------------------------------------------------------- through the server
struct Player {
    std::unique_ptr<INet> net = CreateNet();
    bool Go(bool create, int port, const std::string& name, const std::string& password, bool listed = false) {
        LobbyPlace p{"127.0.0.1", name, password, uint16_t(port)};
        p.open = password == "-";
        if (p.open) p.password.clear();
        p.listed = listed;
        return net->Lobby(create, p);
    }
    bool Until(const std::function<bool()>& f, int ms = 20000) {
        for (int i = 0; i < ms / 10; ++i) {
            if (f()) return true;           // asked no more: f may take a message
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    }
    bool Reaches(NetState s) { return Until([&] { const NetState n = net->State(); return n == s || n == NetState::Failed || n == NetState::Closed; }) && net->State() == s; }
    std::string Fails() { return Reaches(NetState::Failed) ? net->Error() : "(no failure)"; }
};
static bool Says(const std::string& text, const char* part) {
    const bool yes = text.find(part) != std::string::npos;
    if (!yes) std::printf("  it said: %s\n", text.c_str());
    return yes;
}
static Message Block(size_t n, uint8_t first) {
    Message m;
    m.type = MsgType::Duel;
    m.data.resize(n);
    for (size_t i = 0; i < n; ++i) m.data[i] = uint8_t(first + i * 31);
    return m;
}

static LobbyList Look(int port, const char* server = "127.0.0.1") {
    const auto browser = CreateLobbyBrowser();
    CHECK(!browser->Get().asking && !browser->Get().known);
    browser->Ask(server, uint16_t(port));
    browser->Ask(server, uint16_t(port));   // while it asks: nothing more
    for (int i = 0; i < 2000 && browser->Get().asking; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(!browser->Get().asking);
    return browser->Get();
}
static bool Shows(int port, const std::string& name, bool password, LobbyGame game, bool full) {
    LobbyList l;
    for (int i = 0; i < 40; ++i) {          // what a player did a moment ago may still be on its way
        l = Look(port);
        if (l.known && l.error.empty() && l.lobbies.size() == 1 && l.lobbies[0].name == name && l.lobbies[0].password == password && l.lobbies[0].game == game && l.lobbies[0].full == full) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    std::printf("  the list: known %d, %d lobbies, %s\n", l.known, int(l.lobbies.size()), l.error.c_str());
    return false;
}

// The public list, lobbies without a password, and guests who come and go
static void TestPublic(int port) {
    Player a, b, c;
    CHECK(Look(port).known && Look(port).lobbies.empty());
    CHECK(!a.Go(true, port, "x", "") && Says(a.net->Error(), "at least 6"));       // forgotten is not the same as none
    CHECK(!a.Go(true, port, "100%", "secret 1", true) && Says(a.net->Error(), "letters, digits"));
    CHECK(a.Go(true, port, "100%", "secret 1") && a.Reaches(NetState::Listening) && Look(port).lobbies.empty());   // hidden: any name, and nothing is told
    a.net->SetLobbyGame(LobbyGame::Duel);
    a.net->Close();
    CHECK(a.Go(true, port, "Open  House", "-", true) && a.Reaches(NetState::Listening) && Shows(port, "open house", false, LobbyGame::Duel, false));
    a.net->SetLobbyGame(LobbyGame::Pool);
    CHECK(Shows(port, "open house", false, LobbyGame::Pool, false));
    CHECK(b.Go(false, port, "open house", "secret 1") && Says(b.Fails(), "no password"));
    CHECK(a.net->State() == NetState::Listening && a.net->Error().empty());         // no wrong password: there is none
    a.net->KeepLobby(true);
    for (int i = 0; i < 3; ++i) {           // guests come and go
        CHECK(b.Go(false, port, "open house", "-") && b.Reaches(NetState::Connected) && a.Reaches(NetState::Connected) && a.net->Guests() == uint32_t(i + 1));
        CHECK(Shows(port, "open house", false, LobbyGame::Pool, true));
        a.net->Send(Block(5000, 1)); b.net->Send(Block(70000, 2));
        Message m;
        CHECK(b.Until([&] { return b.net->Poll(m); }) && m.data == Block(5000, 1).data);
        if (i == 0) CHECK(a.Until([&] { return a.net->Poll(m); }) && m.data == Block(70000, 2).data);  // otherwise nobody hears it any more
        if (i == 1) {                       // also while someone is there
            a.net->SetLobbyGame(LobbyGame::Duel);
            CHECK(Shows(port, "open house", false, LobbyGame::Duel, true));
            a.net->SetLobbyGame(LobbyGame::Pool);
        }
        b.net->Close();
        CHECK(a.Reaches(NetState::Listening) && !a.net->Poll(m) && a.net->Error().empty());
    }
    CHECK(b.Go(false, port, "open house", "-") && b.Reaches(NetState::Connected) && a.Reaches(NetState::Connected));
    a.net->SendAway(a.net->Guests() - 1, true);                                     // the one before: not this one
    CHECK(a.net->State() == NetState::Connected);
    a.net->SendAway(a.net->Guests(), true);
    CHECK(a.net->State() == NetState::Listening);                                   // at once
    a.net->SendAway(a.net->Guests(), true);                                                          // nobody there: nothing happens
    CHECK(b.Reaches(NetState::Closed) && Says(b.net->Error(), "kicked you"));
    CHECK(b.Go(false, port, "open house", "-") && Says(b.Fails(), "kicked you"));    // not again
    CHECK(Shows(port, "open house", false, LobbyGame::Pool, false));
    a.net->Close();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(a.Go(true, port, "locked", "secret 1", true) && a.Reaches(NetState::Listening) && Shows(port, "locked", true, LobbyGame::Pool, false));
    CHECK(b.Go(false, port, "locked", "-") && Says(b.Fails(), "needs a password"));     // never without it
    CHECK(a.Until([&] { return a.net->Error().find("far: 1.") != std::string::npos; }));
    CHECK(c.Go(true, port, "LOCKED", "other one", true) && Says(c.Fails(), "name is taken"));
    CHECK(b.Go(false, port, "locked", "secret 1") && b.Reaches(NetState::Connected) && a.Reaches(NetState::Connected));
    a.net->SendAway(a.net->Guests(), false);
    CHECK(b.Until([&] { return b.net->State() == NetState::Closed; }));
    CHECK(b.Go(false, port, "locked", "secret 1") && b.Reaches(NetState::Connected) && a.Reaches(NetState::Connected));     // not for good
    a.net->KeepLobby(false);                // a game has begun: now the end is the end
    b.net->Close();
    CHECK(a.Until([&] { return a.net->State() == NetState::Closed; }) && Says(a.net->Error(), "disconnected"));
    CHECK(Look(1).error.find("isn't running") != std::string::npos && !Look(1).known);
    CHECK(Says(Look(5, "no such host.invalid").error, "Couldn't find") && Says(Look(5, "").error, "Enter the address"));
    { const auto gone = CreateLobbyBrowser(); gone->Ask("127.0.0.1", uint16_t(port)); }     // closed while it asks
}

static void TestNet(int port) {
    Player a, b, c;
    CHECK(a.Go(true, port, "First Lobby", "secret 1") && a.Reaches(NetState::Listening) && a.net->Error().empty());
    CHECK(c.Go(true, port, "first  lobby ", "else else") && Says(c.Fails(), "name is taken"));
    CHECK(b.Go(false, port, "another", "secret 1") && Says(b.Fails(), "no lobby with that name"));
    CHECK(b.Go(false, port, "first lobby", "secret 2") && Says(b.Fails(), "Wrong password."));
    CHECK(a.Until([&] { return a.net->State() == NetState::Listening && a.net->Error().find("far: 1.") != std::string::npos; }));
    CHECK(b.Go(false, port, "FIRST lobby", " Secret 1 ") && b.Reaches(NetState::Connected) && a.Reaches(NetState::Connected));
    CHECK(c.Go(false, port, "first lobby", "secret 1") && Says(c.Fails(), "lobby is full"));
    CHECK(!c.Go(true, port, "x", "short") && Says(c.net->Error(), "at least 6"));
    CHECK(!c.Go(true, port, " ", "long enough") && Says(c.net->Error(), "name for the lobby"));

    // Both ways at once, small and as large as a saved board
    const size_t sizes[] = {1, 100, 8175, 8176, 8177, 50000, 200000, 3, 60000};
    for (Player* p : {&a, &b}) for (size_t n : sizes) p->net->Send(Block(n, p == &a ? 1 : 2));
    for (Player* p : {&a, &b}) for (size_t n : sizes) {
        Message m;
        CHECK(p->Until([&] { return p->net->Poll(m); }) && m.type == MsgType::Duel && m.data == Block(n, p == &a ? 2 : 1).data);
    }
    Message last = Block(300, 9);           // what is sent just before leaving still arrives
    b.net->Send(last);
    b.net->Close();
    Message m;
    CHECK(a.Until([&] { return a.net->Poll(m); }) && m.data == last.data);
    CHECK(a.Until([&] { return a.net->State() == NetState::Closed; }) && Says(a.net->Error(), "disconnected"));
    a.net->Close();
    // The name is free again, also after the one who created it left without a guest
    for (int i = 0; i < 2; ++i) {
        CHECK(a.Until([&] { return a.Go(true, port, "First Lobby", "another one") && a.Reaches(NetState::Listening); }, 3000));
        a.net->Close();
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }
    CHECK(a.Go(true, 1, "x", "long enough") && Says(a.Fails(), "isn't running"));
    CHECK(a.net->Lobby(true, {"no such host.invalid", "x", "long enough", 5}) && Says(a.Fails(), "Couldn't find"));
}

static int Wait(bool create, int port, const char* name, const char* password, bool listed) {
    Player a;
    a.Go(create, port, name, password, listed);
    std::string before;
    bool stop = false;
    std::thread([&] { std::getchar(); stop = true; }).detach();
    for (;;) {
        const std::string now = std::to_string(int(a.net->State())) + " " + a.net->Error();
        if (now != before) { std::printf("%s\n", now.c_str()); before = now; }
        if (stop || a.net->State() == NetState::Failed || a.net->State() == NetState::Closed) return 0;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

static int Both(int port, int seconds) {
    Player a, b;
    a.Go(true, port, "both", "long enough");
    if (!a.Reaches(NetState::Listening)) { std::printf("failed: %s\n", a.net->Error().c_str()); return 1; }
    b.Go(false, port, "both", "long enough");
    if (!b.Reaches(NetState::Connected) || !a.Reaches(NetState::Connected)) { std::printf("failed: %s\n", b.net->Error().c_str()); return 1; }
    std::printf("connected\n");
    a.Until([&] { return a.net->State() == NetState::Closed && b.net->State() == NetState::Closed; }, seconds * 1000);
    std::printf("host %d %s\nguest %d %s\n", int(a.net->State()), a.net->Error().c_str(), int(b.net->State()), b.net->Error().c_str());
    return 0;
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    const std::string what = argc > 1 ? argv[1] : "";
    if (what == "words" && argc > 3) {
        const lobby::Secret s(argv[2], argv[3]);
        const auto show = [](const auto& b) { for (uint8_t c : b) std::printf("%02x", c); std::printf("\n"); };
        show(s.id); show(s.w); show(lobby::Base(s.w));
        return 0;
    }
    if ((what == "create" || what == "join") && argc > 4) return Wait(what == "create", std::atoi(argv[2]), argv[3], argv[4], argc > 5);
    if (what == "list" && argc > 2) {
        const LobbyList l = Look(std::atoi(argv[2]));
        for (const ListedLobby& x : l.lobbies) std::printf("%s|%d|%d|%d\n", x.name.c_str(), x.password, int(x.game), x.full);
        std::printf("%s\n", l.known ? "that is all" : l.error.c_str());
        return 0;
    }
    if (what == "both" && argc > 3) return Both(std::atoi(argv[2]), std::atoi(argv[3]));
    if (what == "net" && argc > 2) { TestNet(std::atoi(argv[2])); TestPublic(std::atoi(argv[2])); }
    else { TestWords(); TestList(); TestServerFile(); TestExchange(); TestSeal(); }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
