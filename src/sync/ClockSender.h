#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <thread>

namespace livedaw::sync
{
/**
 * Sends MIDI clock (docs/phase17c-clock-and-macros.md). The audio thread stamps each clock
 * message with its time; this thread takes them in order and sends each when it's due, plus a
 * delay (the audio output's latency), so the clock lines up with what's heard. Late messages
 * go at once, still in order. Pure C++: the MIDI output is a callback.
 */
class ClockSender
{
public:
    /** pop: the next message and its steady_clock time in nanoseconds, or false if none. */
    using Pop = std::function<bool (std::uint8_t& status, std::int64_t& nanos)>;
    using Send = std::function<void (std::uint8_t status)>;

    ClockSender (Pop, Send);
    ~ClockSender();

    void start();
    void stop();
    bool running() const noexcept { return thread.joinable(); }

    /** Any thread. */
    void setDelayNanos (std::int64_t nanos) noexcept { delay.store (nanos); }
    std::uint64_t sent() const noexcept { return sentCount.load(); }

private:
    void run();

    Pop pop;
    Send send;
    std::thread thread;
    std::atomic<bool> stopping { false };
    std::atomic<std::int64_t> delay { 0 };
    std::atomic<std::uint64_t> sentCount { 0 };
};
}
