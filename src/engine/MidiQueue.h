#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace livedaw
{
/** Short MIDI messages from input threads to the audio thread.
    Several producers (each MIDI device may call back on its own thread) take a mutex among
    themselves; the single consumer, the audio thread, never locks or waits. */
class MidiQueue
{
public:
    struct Message
    {
        std::uint8_t size = 0;
        std::uint8_t bytes[3] {};
    };

    static constexpr std::size_t capacity = 1024;

    /** Any non-audio thread. Returns false if the message is too long or the queue is full. */
    bool push (const std::uint8_t* bytes, int size)
    {
        if (size < 1 || size > 3)
            return false;
        std::lock_guard<std::mutex> lock (producers);
        const auto t = tail.load (std::memory_order_relaxed);
        const auto next = (t + 1) % capacity;
        if (next == head.load (std::memory_order_acquire))
            return false;
        auto& m = buffer[t];
        m.size = static_cast<std::uint8_t> (size);
        for (int i = 0; i < size; ++i)
            m.bytes[i] = bytes[i];
        tail.store (next, std::memory_order_release);
        return true;
    }

    /** Audio thread: hands every waiting message to fn, oldest first. */
    template <typename Fn>
    void drain (Fn&& fn) noexcept
    {
        auto h = head.load (std::memory_order_relaxed);
        const auto t = tail.load (std::memory_order_acquire);
        while (h != t)
        {
            fn (buffer[h]);
            h = (h + 1) % capacity;
        }
        head.store (h, std::memory_order_release);
    }

private:
    std::array<Message, capacity> buffer {};
    std::atomic<std::size_t> head { 0 }, tail { 0 };
    std::mutex producers;
};
}
