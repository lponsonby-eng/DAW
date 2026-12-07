// The harness must catch what it claims to catch, or every "no violations"
// result elsewhere means nothing.
#include <catch2/catch_test_macros.hpp>

#include "RealtimeGuard.h"
#include "engine/Realtime.h"

#include <memory>
#include <mutex>
#include <vector>

using namespace livedaw;

// Pointers parked in a global escape the test, so the optimiser can't
// remove the allocation and deallocation the tests rely on.
static std::unique_ptr<int> escaped;

TEST_CASE ("harness ignores allocations outside the audio thread", "[realtime]")
{
    test::resetRealtimeViolations();
    auto p = std::make_unique<int> (1);
    std::vector<float> v (128);
    p.reset();
    REQUIRE_FALSE (test::realtimeViolations().any());
}

TEST_CASE ("harness catches an allocation on the audio thread", "[realtime]")
{
    test::resetRealtimeViolations();
    {
        const rt::ScopedAudioThread audio;
        escaped = std::make_unique<int> (1);
    }
    REQUIRE (test::realtimeViolations().allocations == 1);
    escaped.reset();
}

TEST_CASE ("harness catches a deallocation on the audio thread", "[realtime]")
{
    escaped = std::make_unique<int> (1);
    test::resetRealtimeViolations();
    {
        const rt::ScopedAudioThread audio;
        escaped.reset();
    }
    REQUIRE (test::realtimeViolations().deallocations == 1);
}

TEST_CASE ("harness catches a mutex lock on the audio thread", "[realtime]")
{
    if (! test::lockChecksAvailable())
        SKIP ("lock checks only on Linux");
    std::mutex m;
    test::resetRealtimeViolations();
    {
        const rt::ScopedAudioThread audio;
        const std::lock_guard lock (m);
    }
    REQUIRE (test::realtimeViolations().locks == 1);
}

TEST_CASE ("audio-thread scopes nest and restore", "[realtime]")
{
    REQUIRE_FALSE (rt::isAudioThread());
    {
        const rt::ScopedAudioThread outer;
        {
            const rt::ScopedAudioThread inner;
            REQUIRE (rt::isAudioThread());
        }
        REQUIRE (rt::isAudioThread());
    }
    REQUIRE_FALSE (rt::isAudioThread());
}
