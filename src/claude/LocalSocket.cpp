#include "claude/LocalSocket.h"

#include <algorithm>
#include <cstring>
#include <utility>

#if defined(_WIN32)
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <winsock2.h>
  #include <ws2tcpip.h>
#else
  #include <arpa/inet.h>
  #include <cerrno>
  #include <netinet/in.h>
  #include <netinet/tcp.h>
  #include <poll.h>
  #include <sys/socket.h>
  #include <unistd.h>
#endif

namespace livedaw::net
{
namespace
{
#if defined(_WIN32)
    using Native = SOCKET;
    Native native (std::intptr_t h) { return static_cast<Native> (h); }

    struct WinsockInit
    {
        bool ok = false;
        WinsockInit() { WSADATA d {}; ok = WSAStartup (MAKEWORD (2, 2), &d) == 0; }
        ~WinsockInit() { if (ok) WSACleanup(); }
    };

    bool startNetworking()
    {
        static WinsockInit init;
        return init.ok;
    }

    std::string lastError (const char* what) { return std::string (what) + " failed (error " + std::to_string (WSAGetLastError()) + ")"; }
    void closeNative (Native s) { closesocket (s); }
    int pollOne (Native s, short events, int timeoutMs)
    {
        WSAPOLLFD p { s, events, 0 };
        return WSAPoll (&p, 1, timeoutMs);
    }
#else
    using Native = int;
    Native native (std::intptr_t h) { return static_cast<Native> (h); }
    bool startNetworking() { return true; }
    std::string lastError (const char* what) { return std::string (what) + " failed: " + std::strerror (errno); }
    void closeNative (Native s) { ::close (s); }
    int pollOne (Native s, short events, int timeoutMs)
    {
        pollfd p { s, events, 0 };
        int r;
        while ((r = ::poll (&p, 1, timeoutMs)) < 0 && errno == EINTR) {}
        return r;
    }
#endif

    sockaddr_in loopback (int port)
    {
        sockaddr_in a {};
        a.sin_family = AF_INET;
        a.sin_port = htons (static_cast<std::uint16_t> (port));
        a.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
        return a;
    }

    void noDelay (Native s)
    {
        int one = 1;
        setsockopt (s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*> (&one), sizeof one);
    }
}

Socket::~Socket() { close(); }

Socket::Socket (Socket&& other) noexcept : handle (std::exchange (other.handle, invalid)) {}

Socket& Socket::operator= (Socket&& other) noexcept
{
    if (this != &other)
    {
        close();
        handle = std::exchange (other.handle, invalid);
    }
    return *this;
}

Socket Socket::listenLocal (int& port, std::string& error)
{
    if (! startNetworking())
    {
        error = "couldn't start networking";
        return {};
    }
    const auto s = ::socket (AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Socket sock (static_cast<std::intptr_t> (s));
#if defined(_WIN32)
    if (s == INVALID_SOCKET) { error = lastError ("socket"); return {}; }
    // Nobody else may bind the same port while we listen.
    int exclusive = 1;
    setsockopt (s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*> (&exclusive), sizeof exclusive);
#else
    if (s < 0) { error = lastError ("socket"); return {}; }
#endif
    auto addr = loopback (0);
    if (::bind (s, reinterpret_cast<const sockaddr*> (&addr), sizeof addr) != 0) { error = lastError ("bind"); return {}; }
    if (::listen (s, 1) != 0) { error = lastError ("listen"); return {}; }
    socklen_t len = sizeof addr;
    if (::getsockname (s, reinterpret_cast<sockaddr*> (&addr), &len) != 0) { error = lastError ("getsockname"); return {}; }
    port = ntohs (addr.sin_port);
    return sock;
}

Socket Socket::connectLocal (int port, std::string& error)
{
    if (! startNetworking())
    {
        error = "couldn't start networking";
        return {};
    }
    const auto s = ::socket (AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Socket sock (static_cast<std::intptr_t> (s));
    if (! sock.valid()) { error = lastError ("socket"); return {}; }
    auto addr = loopback (port);
    if (::connect (s, reinterpret_cast<const sockaddr*> (&addr), sizeof addr) != 0) { error = lastError ("connect"); return {}; }
    noDelay (s);
    return sock;
}

Socket Socket::accept (int timeoutMs)
{
    if (! valid() || pollOne (native (handle), POLLIN, timeoutMs) <= 0)
        return {};
    const auto s = ::accept (native (handle), nullptr, nullptr);
    Socket sock (static_cast<std::intptr_t> (s));
#if defined(_WIN32)
    if (s == INVALID_SOCKET) return {};
#else
    if (s < 0) return {};
#endif
    noDelay (s);
    return sock;
}

bool Socket::sendAll (std::string_view bytes)
{
    while (! bytes.empty() && valid())
    {
#if defined(_WIN32)
        const int n = ::send (native (handle), bytes.data(), static_cast<int> (std::min<std::size_t> (bytes.size(), 1 << 20)), 0);
#else
        const auto n = ::send (native (handle), bytes.data(), bytes.size(), MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR)
            continue;
#endif
        if (n <= 0)
            return false;
        bytes.remove_prefix (static_cast<std::size_t> (n));
    }
    return bytes.empty();
}

bool Socket::waitReadable (int timeoutMs)
{
    return ! valid() || pollOne (native (handle), POLLIN, timeoutMs) != 0;
}

long Socket::receive (char* buffer, std::size_t size)
{
    if (! valid())
        return -1;
#if defined(_WIN32)
    return ::recv (native (handle), buffer, static_cast<int> (std::min<std::size_t> (size, 1 << 20)), 0);
#else
    for (;;)
    {
        const auto n = ::recv (native (handle), buffer, size, 0);
        if (n < 0 && errno == EINTR)
            continue;
        return static_cast<long> (n);
    }
#endif
}

void Socket::shutdown() noexcept
{
    if (! valid())
        return;
#if defined(_WIN32)
    ::shutdown (native (handle), SD_BOTH);
#else
    ::shutdown (native (handle), SHUT_RDWR);
#endif
}

void Socket::close() noexcept
{
    if (valid())
        closeNative (native (std::exchange (handle, invalid)));
}
}
