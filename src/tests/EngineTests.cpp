#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "RealtimeGuard.h"
#include "engine/Engine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <limits>
#include <vector>

using namespace livedaw;
using Catch::Approx;

namespace
{
constexpr double sampleRate = 48000.0;

/** Two output channels, allocated outside the audio thread. */
struct Buffers
{
    explicit Buffers (int n) : left (static_cast<size_t> (n)), right (static_cast<size_t> (n)) {}
    std::vector<float> left, right;
    std::array<float*, 2> channels() { return { left.data(), right.data() }; }
};

std::vector<float> run (Engine& engine, int blocks, int blockSize)
{
    Buffers buf (blockSize);
    std::vector<float> out;
    out.reserve (static_cast<size_t> (blocks * blockSize));
    for (int b = 0; b < blocks; ++b)
    {
        auto ch = buf.channels();
        engine.process (ch.data(), 2, blockSize);
        out.insert (out.end(), buf.left.begin(), buf.left.end());
    }
    return out;
}

float peak (const std::vector<float>& x, size_t from = 0)
{
    float p = 0.0f;
    for (size_t i = from; i < x.size(); ++i)
        p = std::max (p, std::abs (x[i]));
    return p;
}

/** An engine prepared at 48 kHz. Engines can't be moved (they hold atomics), so build in place. */
struct PreparedEngine : Engine
{
    PreparedEngine() { prepare (::sampleRate, 512); }
};
}

TEST_CASE ("engine is silent until the tone is switched on", "[engine]")
{
    PreparedEngine e;
    REQUIRE (peak (run (e, 10, 128)) == 0.0f);
}

TEST_CASE ("tone plays at the requested pitch and level", "[engine]")
{
    PreparedEngine e;
    e.setToneFrequency (1000.0f);
    e.setToneLevel (0.25f);
    e.setToneEnabled (true);
    const auto out = run (e, 375, 128);  // one second

    // Skip the fade-in, then count upward zero crossings: about 1000 per second.
    int crossings = 0;
    for (size_t i = 1000; i < out.size(); ++i)
        if (out[i - 1] < 0.0f && out[i] >= 0.0f)
            ++crossings;
    const double seconds = static_cast<double> (out.size() - 1000) / sampleRate;
    REQUIRE (crossings / seconds == Approx (1000.0).margin (2.0));
    REQUIRE (peak (out, 1000) == Approx (0.25f).margin (0.001f));
}

TEST_CASE ("tone fades in and out without jumps", "[engine]")
{
    PreparedEngine e;
    e.setToneLevel (0.5f);
    e.setToneEnabled (true);
    auto out = run (e, 20, 128);
    e.setToneEnabled (false);
    const auto tail = run (e, 20, 128);
    out.insert (out.end(), tail.begin(), tail.end());

    // A 440 Hz sine at 0.5 moves at most ~0.029 per sample; a click would jump further.
    for (size_t i = 1; i < out.size(); ++i)
        REQUIRE (std::abs (out[i] - out[i - 1]) < 0.035f);
    REQUIRE (peak (tail, 128) == 0.0f);  // silent after one block
}

TEST_CASE ("PANIC silences the output by the end of the next block", "[engine][panic]")
{
    const int blockSize = GENERATE (16, 32, 64, 128, 256, 1024);
    PreparedEngine e;
    e.setToneLevel (0.5f);
    e.setToneEnabled (true);
    run (e, 40, blockSize);

    e.panic();
    const auto panicBlock = run (e, 1, blockSize);
    REQUIRE (panicBlock.back() == 0.0f);
    REQUIRE (peak (run (e, 10, blockSize)) == 0.0f);
    REQUIRE (e.stats().panics == 1);
}

TEST_CASE ("after PANIC the engine stays muted until unmuted", "[engine][panic]")
{
    PreparedEngine e;
    e.setToneEnabled (true);
    e.panic();
    run (e, 2, 128);
    REQUIRE (e.isMuted());
    REQUIRE_FALSE (e.isToneEnabled());

    e.setToneEnabled (true);  // turning the tone back on is not enough
    REQUIRE (peak (run (e, 10, 128)) == 0.0f);

    e.unmute();
    REQUIRE (peak (run (e, 10, 128), 256) > 0.05f);
}

TEST_CASE ("stats count blocks and PANICs", "[engine]")
{
    PreparedEngine e;
    run (e, 25, 64);
    e.panic();
    e.panic();  // two requests before the audio thread sees them: one PANIC
    run (e, 5, 64);
    const auto s = e.stats();
    REQUIRE (s.blocks == 30);
    REQUIRE (s.panics == 1);
    REQUIRE (s.lastLoad >= 0.0);
    REQUIRE (s.peakLoad >= s.lastLoad);
}

TEST_CASE ("engine never allocates or locks on the audio thread", "[engine][realtime]")
{
    PreparedEngine e;
    Buffers buf (1024);
    std::mt19937 rng (42);
    std::uniform_int_distribution<int> sizes (1, 1024), action (0, 9);

    test::resetRealtimeViolations();
    for (int i = 0; i < 5000; ++i)
    {
        // Change settings from "another thread" between blocks, in random order.
        switch (action (rng))
        {
            case 0: e.setToneEnabled (true); break;
            case 1: e.setToneEnabled (false); break;
            case 2: e.setToneFrequency (static_cast<float> (sizes (rng))); break;
            case 3: e.setToneLevel (0.3f); break;
            case 4: e.panic(); break;
            case 5: e.unmute(); break;
            default: break;
        }
        auto ch = buf.channels();
        e.process (ch.data(), 2, sizes (rng));
    }
    const auto v = test::realtimeViolations();
    INFO ("allocations " << v.allocations << ", deallocations " << v.deallocations << ", locks " << v.locks);
    REQUIRE_FALSE (v.any());
}

TEST_CASE ("engine skips null output channels and copes with none", "[engine]")
{
    PreparedEngine e;
    e.setToneEnabled (true);
    std::vector<float> right (256, 0.0f);
    std::array<float*, 2> channels { nullptr, right.data() };
    for (int b = 0; b < 4; ++b)
        e.process (channels.data(), 2, 256);
    CHECK (peak (right) > 0.05f);

    e.process (nullptr, 0, 256);  // a device with no outputs open
    CHECK (e.stats().blocks == 5);
}

TEST_CASE ("a microphone joins the mix only when switched on, and PANIC switches it off", "[engine][input]")
{
    PreparedEngine e;
    constexpr int n = 512;
    std::vector<float> mic (n, 0.25f);
    const float* in[] = { mic.data() };
    Buffers buf (n);
    const auto block = [&] {
        auto ch = buf.channels();
        e.process (in, 1, ch.data(), 2, n);
        return std::pair { buf.left[n - 1], buf.right[n - 1] };
    };
    e.setInput (1.0f, 0.0f);
    CHECK (block() == std::pair { 0.0f, 0.0f });
    CHECK (e.takeInputPeak() == 0.25f);  // the meter shows it even while off
    CHECK (e.takeInputPeak() == 0.0f);

    e.setInputOn (true);
    block();
    auto [l, r] = block();
    CHECK (std::abs (l - 0.25f) < 1e-4f);
    CHECK (std::abs (r - 0.25f) < 1e-4f);  // one input: in the middle

    mic[100] = std::numeric_limits<float>::quiet_NaN();
    block();
    CHECK (std::isfinite (buf.left[n - 1]));
    CHECK (e.stats().badBlocks == 0);
    mic[100] = 0.25f;

    e.setInput (2.0f, 0.0f);
    std::fill (mic.begin(), mic.end(), 1.0f);
    for (int i = 0; i < 4; ++i)
        block();
    CHECK (peak (buf.left) <= 0.892f);  // through the limiter

    e.panic();
    block();
    CHECK (buf.left[n - 1] == 0.0f);
    e.unmute();
    for (int i = 0; i < 4; ++i)
        block();
    CHECK (peak (buf.left) == 0.0f);  // Unmute doesn't reopen it
    CHECK_FALSE (e.isInputOn());
}
