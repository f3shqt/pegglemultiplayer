// Owners for the Winsock and Windows handles that net.cpp and lobby.cpp use.
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <utility>

namespace pvp {

class Socket {
public:
    Socket() = default;
    explicit Socket(SOCKET s) : s_(s) {}
    Socket(Socket&& o) noexcept : s_(o.s_) { o.s_ = INVALID_SOCKET; }
    Socket& operator=(Socket&& o) noexcept { std::swap(s_, o.s_); return *this; }
    ~Socket() { Reset(); }
    void Reset() { if (s_ != INVALID_SOCKET) closesocket(s_); s_ = INVALID_SOCKET; }
    SOCKET Get() const { return s_; }
    explicit operator bool() const { return s_ != INVALID_SOCKET; }
private:
    SOCKET s_ = INVALID_SOCKET;
};

class Event {
public:
    explicit Event(bool manual) : h_(CreateEventW(nullptr, manual, FALSE, nullptr)) {}
    ~Event() { if (h_) CloseHandle(h_); }
    Event(const Event&) = delete;
    Event& operator=(const Event&) = delete;
    HANDLE Get() const { return h_; }
private:
    HANDLE h_;
};

struct WinsockScope {
    bool ok;
    WinsockScope() { WSADATA d; ok = WSAStartup(MAKEWORD(2, 2), &d) == 0; }
    ~WinsockScope() { if (ok) WSACleanup(); }
};

} // namespace pvp
