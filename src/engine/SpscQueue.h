#pragma once

#include <array>
#include <atomic>
#include <cstddef>

namespace livedaw
{
/** A fixed-size, lock-free queue for one producer thread and one consumer thread.
    Neither side allocates, locks or waits; push fails when full. */
template <typename T, std::size_t Capacity>
class SpscQueue
{
public:
    bool push (const T& item) noexcept
    {
        const auto t = tail.load (std::memory_order_relaxed);
        const auto next = (t + 1) % size;
        if (next == head.load (std::memory_order_acquire))
            return false;
        buffer[t] = item;
        tail.store (next, std::memory_order_release);
        return true;
    }

    bool pop (T& item) noexcept
    {
        const auto h = head.load (std::memory_order_relaxed);
        if (h == tail.load (std::memory_order_acquire))
            return false;
        item = buffer[h];
        head.store ((h + 1) % size, std::memory_order_release);
        return true;
    }

    /** Free slots, as the producer sees them. */
    std::size_t space() const noexcept
    {
        const auto t = tail.load (std::memory_order_relaxed);
        const auto h = head.load (std::memory_order_acquire);
        return Capacity - ((t + size - h) % size);
    }

private:
    static constexpr std::size_t size = Capacity + 1;
    std::array<T, size> buffer {};
    std::atomic<std::size_t> head { 0 }, tail { 0 };
};
}
