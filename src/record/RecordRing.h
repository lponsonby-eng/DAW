#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace livedaw::record
{
/**
 * The hand-off from the audio thread to the show recorder's writer thread
 * (docs/phase17b-cue-and-recording.md): a single-producer, single-consumer ring of stereo frames,
 * allocated once. The audio thread only copies into it: no locks, no allocation, no waiting. A
 * block that doesn't fit (the disk fell behind for the whole length of the ring) is dropped and
 * counted, never half-written.
 */
class RecordRing
{
public:
    /** Room for at least `frames` stereo frames (rounded up to a power of two). */
    explicit RecordRing (std::size_t frames)
    {
        std::size_t size = 1;
        while (size < frames + 1)
            size <<= 1;
        mask = size - 1;
        buffer.assign (size * 2, 0.0f);
    }

    std::size_t capacity() const noexcept { return mask; }

    /** Whether the audio thread copies into the ring. Any thread. */
    void arm (bool on) noexcept { armedFlag.store (on, std::memory_order_release); }
    bool armed() const noexcept { return armedFlag.load (std::memory_order_acquire); }

    /** Audio thread: one block of the output. right may equal left (a mono device). */
    void push (const float* left, const float* right, int n) noexcept
    {
        if (! armed() || n <= 0 || left == nullptr)
            return;
        if (right == nullptr)
            right = left;
        const auto w = writeIndex.load (std::memory_order_relaxed);
        const auto r = readIndex.load (std::memory_order_acquire);
        const auto count = static_cast<std::size_t> (n);
        if (mask - (w - r) < count)
        {
            droppedFrames.fetch_add (count, std::memory_order_relaxed);
            return;
        }
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto at = ((w + i) & mask) * 2;
            buffer[at] = left[i];
            buffer[at + 1] = right[i];
        }
        writeIndex.store (w + count, std::memory_order_release);
    }

    /** Writer thread: up to maxFrames frames, interleaved left/right. Returns the frames read. */
    std::size_t pop (float* interleaved, std::size_t maxFrames) noexcept
    {
        const auto r = readIndex.load (std::memory_order_relaxed);
        const auto w = writeIndex.load (std::memory_order_acquire);
        const auto count = std::min<std::size_t> (w - r, maxFrames);
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto at = ((r + i) & mask) * 2;
            interleaved[2 * i] = buffer[at];
            interleaved[2 * i + 1] = buffer[at + 1];
        }
        readIndex.store (r + count, std::memory_order_release);
        return count;
    }

    /** Writer thread: forget anything left from an earlier recording. */
    void discard() noexcept { readIndex.store (writeIndex.load (std::memory_order_acquire), std::memory_order_release); }

    /** Frames waiting to be written. Any thread. */
    std::size_t waiting() const noexcept
    {
        return writeIndex.load (std::memory_order_acquire) - readIndex.load (std::memory_order_acquire);
    }

    /** Frames dropped since the app started. Any thread. */
    std::uint64_t dropped() const noexcept { return droppedFrames.load (std::memory_order_relaxed); }

private:
    std::vector<float> buffer;
    std::size_t mask = 0;
    std::atomic<std::size_t> writeIndex { 0 }, readIndex { 0 };
    std::atomic<std::uint64_t> droppedFrames { 0 };
    std::atomic<bool> armedFlag { false };
};
}
