// Exercise the two halves of net.cpp sharing a session, on a single
// deterministic thread. No Host, Join, Lobby, browser or socket is used.
#include "../src/net.cpp"
#include <cstdio>

namespace pvp {
int TestGuestQueue() {
    int checks = 0, failures = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (false)
    const auto ss = std::make_shared<Session>();
    Net transport(Options{}, ss);
    INet& net = transport;
    ss->mine = true;
    net.KeepLobby(true);
    // Stand in for the worker replacing a guest between any two calls
    // from the game thread. Both guests can have the very same name.
    const auto arrive = [&] {
        std::lock_guard<std::mutex> lock(ss->mu);
        ss->NextGuest();
        ++ss->guests;
        ss->state = NetState::Connected;
        Message hello;
        hello.type = MsgType::Hello;
        hello.name = "Guest";
        ss->inBytes = Encode(hello).size();
        ss->in.emplace_back(hello, ss->inBytes);
    };
    Message read, write;
    write.type = MsgType::Duel; write.data = {3, 1, 0, 0, 0};
    const auto expected = Encode(write);

    ss->guests = 0xFFFFFFFEu;          // zero is a valid guest number after wrap
    arrive();
    CHECK(net.AcceptGuest() == 0xFFFFFFFFu);
    CHECK(net.Poll(read) && read.type == MsgType::Hello && !net.Poll(read));
    net.Send(write);
    CHECK(ss->out == expected);

    for (uint32_t i = 0; i < 1000; ++i) {
        const uint32_t before = net.Guests();
        CHECK(ss->keep && net.State() == NetState::Connected);
        arrive();
        const auto pending = ss->inBytes;
        // The previous frame has not noticed yet. It cannot consume the
        // new hello, send Ready, mark the lobby in play, or remove a guest.
        CHECK(net.Guests() == i && ss->out.empty() && pending > 0);
        CHECK(!net.Poll(read) && ss->inBytes == pending);
        net.Send(write);
        net.KeepLobby(false);
        net.SendAway(before, true);
        CHECK(ss->keep && ss->out.empty() && ss->sendAway == Session::Nobody);
        CHECK(net.AcceptGuest() == i && net.State() == NetState::Connected);
        CHECK(net.Poll(read) && read.name == "Guest" && !ss->inBytes && !net.Poll(read));
        net.Send(write);
        CHECK(ss->out == expected);
    }

    // A legitimate start or removal still works for the accepted guest.
    net.KeepLobby(false);
    CHECK(!ss->keep);
    net.KeepLobby(true);
    net.SendAway(net.Guests(), true);
    CHECK(net.State() == NetState::Listening && ss->sendAway == Session::ForGood);
    CHECK(ss->out.empty() && !net.Poll(read));

    // Existing users of INet do not have to opt in. In particular, a
    // connection that has already closed still yields its last messages.
    const auto one = std::make_shared<Session>();
    Net direct(Options{}, one);
    one->state = NetState::Connected; ++one->guests;
    direct.Send(write);
    CHECK(one->out == expected);
    one->in.emplace_back(write, expected.size()); one->inBytes = expected.size();
    one->state = NetState::Closed;
    CHECK(direct.Poll(read) && read.data == write.data && !direct.Poll(read));
    std::printf("1000 guest replacements, %d checks, %d failed\n", checks, failures);
    return failures != 0;
#undef CHECK
}
} // namespace pvp

int main() { return pvp::TestGuestQueue(); }
