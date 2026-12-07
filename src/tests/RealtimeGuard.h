#pragma once

#include <cstdint>

/**
 * Test-only checks for the real-time rules. This test executable replaces
 * the global allocator (and, on Linux, pthread_mutex_lock) with versions
 * that count every call made while livedaw::rt::isAudioThread() is true.
 */
namespace livedaw::test
{
struct RealtimeViolations
{
    std::uint64_t allocations = 0;
    std::uint64_t deallocations = 0;
    std::uint64_t locks = 0;

    bool any() const noexcept { return allocations + deallocations + locks > 0; }
};

/** Violations since the last reset. */
RealtimeViolations realtimeViolations() noexcept;
void resetRealtimeViolations() noexcept;

/** True if lock checks are active in this build (Linux only for now). */
bool lockChecksAvailable() noexcept;
}
