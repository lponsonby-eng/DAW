#pragma once

#include "engine/SpscQueue.h"

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>

namespace livedaw
{
/** Hands immutable snapshots (songs) from the message thread to the audio thread.

    The audio thread only ever sees raw pointers and never allocates or frees: snapshots it stops
    using go back on a return queue, and the message thread releases them in collect().

    Two kinds of publication:
      - publishNow: the audio thread switches at its next block;
      - publishAtBar: held until the audio thread calls applyPendingBar() at a bar line. A newer
        publishAtBar replaces an older one; cancelAtBar drops it.
    Each publication gets a sequence number; the audio thread reports the ones it has applied. */
template <typename T>
class SnapshotExchange
{
public:
    using Ptr = std::shared_ptr<const T>;
    static constexpr std::size_t capacity = 32;

    // --- Message thread ----------------------------------------------------------------------
    /** Each returns the publication's sequence number, or 0 if the queue to the audio thread is
        full (try again later; collect() makes room as the audio thread catches up). */
    std::uint64_t publishNow (Ptr snapshot) { return send (Kind::now, std::move (snapshot)); }
    std::uint64_t publishAtBar (Ptr snapshot) { return send (Kind::atBar, std::move (snapshot)); }
    std::uint64_t cancelAtBar() { return send (Kind::cancelBar, nullptr); }

    /** Releases snapshots the audio thread has finished with. */
    void collect()
    {
        const T* p = nullptr;
        while (retired.pop (p))
            release (p);
    }

    /** The newest bar publication the audio thread has applied (0 if none). */
    std::uint64_t appliedBarSeq() const noexcept { return appliedBar.load (std::memory_order_acquire); }
    /** The publication the audio thread is currently playing (0 if none yet). */
    std::uint64_t currentSeq() const noexcept { return currentPub.load (std::memory_order_acquire); }
    /** Number of snapshots kept alive for the audio thread; for tests. */
    std::size_t liveCount() const noexcept { return owned.size(); }

    // --- Audio thread -------------------------------------------------------------------------
    /** Takes in everything published since the last call. Call at the start of each block. */
    void receive() noexcept
    {
        Message m;
        while (incoming.pop (m))
        {
            switch (m.kind)
            {
                case Kind::now:
                    retire (current);
                    current = m.snapshot;
                    currentPub.store (m.seq, std::memory_order_release);
                    break;
                case Kind::atBar:
                    retire (pendingBar.snapshot);
                    pendingBar = m;
                    break;
                case Kind::cancelBar:
                    retire (pendingBar.snapshot);
                    pendingBar = {};
                    break;
            }
        }
    }

    const T* get() const noexcept { return current; }
    bool hasPendingBar() const noexcept { return pendingBar.snapshot != nullptr; }
    /** The snapshot waiting for the next bar line, or nullptr. Valid until the next receive(). */
    const T* peekPendingBar() const noexcept { return pendingBar.snapshot; }

    /** At a bar line: switch to the queued snapshot, if any. */
    void applyPendingBar() noexcept
    {
        if (pendingBar.snapshot == nullptr)
            return;
        retire (current);
        current = pendingBar.snapshot;
        currentPub.store (pendingBar.seq, std::memory_order_release);
        appliedBar.store (pendingBar.seq, std::memory_order_release);
        pendingBar = {};
    }

private:
    enum class Kind : std::uint8_t { now, atBar, cancelBar };
    struct Message
    {
        Kind kind = Kind::now;
        const T* snapshot = nullptr;
        std::uint64_t seq = 0;
    };

    std::uint64_t send (Kind kind, Ptr snapshot)
    {
        collect();
        if (incoming.space() == 0)
            return 0;
        const T* raw = snapshot.get();
        if (raw != nullptr)
        {
            auto& entry = owned[raw];
            entry.first = std::move (snapshot);
            ++entry.second;  // the same snapshot can be published more than once (undo hands it back)
        }
        const auto seq = ++lastSeq;
        incoming.push ({ kind, raw, seq });
        return seq;
    }

    void release (const T* p)
    {
        if (auto it = owned.find (p); it != owned.end() && --it->second.second == 0)
            owned.erase (it);
    }

    void retire (const T* p) noexcept
    {
        // Each message or bar switch retires at most one snapshot, and the message thread collects
        // before every send, so this queue (twice the size of the incoming one) can't fill up.
        if (p != nullptr)
            retired.push (p);
    }

    // Message thread.
    std::map<const T*, std::pair<Ptr, int>> owned;
    std::uint64_t lastSeq = 0;

    // Shared.
    SpscQueue<Message, capacity> incoming;
    SpscQueue<const T*, 2 * capacity + 4> retired;
    std::atomic<std::uint64_t> appliedBar { 0 }, currentPub { 0 };

    // Audio thread.
    const T* current = nullptr;
    Message pendingBar {};
};
}
