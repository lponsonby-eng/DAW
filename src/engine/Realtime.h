#pragma once

namespace livedaw::rt
{
/** True while the current thread is running audio-thread code. */
bool isAudioThread() noexcept;

/**
 * Marks the current thread as the audio thread for its lifetime. Engine
 * entry points that run in the audio callback open one of these, so debug
 * and test builds can catch allocations and locks made from inside them.
 * Nests safely and never allocates.
 */
class ScopedAudioThread
{
public:
    ScopedAudioThread() noexcept;
    ~ScopedAudioThread() noexcept;
    ScopedAudioThread (const ScopedAudioThread&) = delete;
    ScopedAudioThread& operator= (const ScopedAudioThread&) = delete;

private:
    bool previous;
};
}
