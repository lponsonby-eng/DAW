#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace livedaw::net
{
/** A TCP socket on 127.0.0.1 only: enough for the app and its sidecar to talk.
    Blocking calls; not for the audio thread. */
class Socket
{
public:
    Socket() = default;
    ~Socket();
    Socket (Socket&&) noexcept;
    Socket& operator= (Socket&&) noexcept;
    Socket (const Socket&) = delete;
    Socket& operator= (const Socket&) = delete;

    /** Listens on 127.0.0.1 at a port the OS picks; port is set to it. Invalid on failure (error says why). */
    static Socket listenLocal (int& port, std::string& error);
    /** Connects to 127.0.0.1:port. Invalid on failure. */
    static Socket connectLocal (int port, std::string& error);

    /** Listening socket: waits up to timeoutMs for a connection. Invalid if none came (or on error). */
    Socket accept (int timeoutMs);

    bool valid() const noexcept { return handle != invalid; }
    /** Sends every byte; false if the connection is gone. Never raises SIGPIPE. */
    bool sendAll (std::string_view bytes);
    /** Blocks for data: > 0 bytes read, 0 when the peer closed, < 0 on error. */
    long receive (char* buffer, std::size_t size);
    /** Waits up to timeoutMs: true if receive() won't block (data, the peer closed, or an error).
        Readers loop on this and a stop flag, because on Windows shutdown() doesn't wake a thread
        already blocked in receive(). */
    bool waitReadable (int timeoutMs);
    /** Ends the connection, so the peer sees it closed. On Linux it also wakes a thread blocked in
        receive() or accept(); on Windows it doesn't (see waitReadable). The socket stays open until close(). */
    void shutdown() noexcept;
    void close() noexcept;

private:
    static constexpr std::intptr_t invalid = -1;
    explicit Socket (std::intptr_t h) noexcept : handle (h) {}
    std::intptr_t handle = invalid;
};
}
