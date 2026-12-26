// Hosting on the open internet must not share its port with another program on this PC. Windows only
// shows the difference on a socket for all addresses, which a test must not open (the firewall
// would ask), so this looks at the listener itself. On 127.0.0.1; includes net.cpp to reach it.
#include "../src/net.cpp"

#include <cstdio>

static int g_failed = 0;
#define CHECK(x) do { if (!(x)) { ++g_failed; std::printf("  FAILED line %d: %s\n", __LINE__, #x); } } while (0)

int main() {
    pvp::WinsockScope ws;
    pvp::Options o;
    o.loopbackOnly = o.internet = true;
    pvp::Socket s;
    CHECK(ws.ok && pvp::Listen(o, 0, s) == 0 && s);
    sockaddr_in at{};
    int size = sizeof at;
    CHECK(getsockname(s.Get(), reinterpret_cast<sockaddr*>(&at), &size) == 0 && at.sin_addr.s_addr == htonl(INADDR_LOOPBACK) && at.sin_port);
    BOOL alone = FALSE;
    size = sizeof alone;
    CHECK(getsockopt(s.Get(), SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<char*>(&alone), &size) == 0 && alone);
    std::printf("%d failed\n", g_failed);
    return g_failed ? 1 : 0;
}
