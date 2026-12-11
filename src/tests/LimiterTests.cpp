// The master safety limiter and the bad-number guard (docs/phase11-gig-safety.md).

#include <catch2/catch_test_macros.hpp>

#include "RealtimeGuard.h"
#include "commands/Command.h"
#include "engine/Engine.h"
#include "engine/Limiter.h"
#include "plugins/HostConnection.h"
#include "plugins/PluginSlot.h"

#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <numbers>
#include <vector>

using namespace livedaw;

namespace
{
constexpr double rate = 48000.0;

std::vector<float> sine (float amplitude, int samples, double hz = 440.0)
{
    std::vector<float> v (static_cast<std::size_t> (samples));
    for (int i = 0; i < samples; ++i)
        v[static_cast<std::size_t> (i)] = amplitude * static_cast<float> (std::sin (2.0 * std::numbers::pi * hz * i / rate));
    return v;
}

/** A plugin that outputs whatever the test sets. */
struct Source final : Renderer
{
    std::vector<float> left, right;
    std::size_t pos = 0;
    void prepare (double, int) override {}
    void render (const ipc::MidiEvent*, int, float* const* output, int numChannels, int numSamples) override
    {
        for (int i = 0; i < numSamples; ++i, ++pos)
        {
            const float l = pos < left.size() ? left[pos] : 0.0f;
            const float r = pos < right.size() ? right[pos] : l;
            output[0][i] = l;
            if (numChannels > 1)
                output[1][i] = r;
        }
    }
    bool loadPreset (const std::string&, std::string&) override { return true; }
};

/** The engine with no song, so the plugin plays as it is: the limiter is all that's between it and the output. */
struct Rig
{
    PluginSlot slot;
    HostConnection host { slot.name() };
    Source plugin;
    Engine engine;
    std::vector<float> outLeft, outRight;

    Rig()
    {
        engine.setPluginSlot (&slot);
        engine.prepare (rate, 128);
        host.markReady (plugin);
        slot.setOnline (true);
    }
    void render (int blocks)
    {
        std::array<float, 128> l {}, r {};
        for (int b = 0; b < blocks; ++b)
        {
            std::array<float*, 2> out { l.data(), r.data() };
            engine.process (out.data(), 2, 128);
            host.serviceOnce (plugin, 0);
            outLeft.insert (outLeft.end(), l.begin(), l.end());
            outRight.insert (outRight.end(), r.begin(), r.end());
        }
    }
};

float peakOf (const std::vector<float>& v, std::size_t from = 0, std::size_t to = std::numeric_limits<std::size_t>::max())
{
    float p = 0.0f;
    for (std::size_t i = from; i < std::min (to, v.size()); ++i)
        p = std::max (p, std::abs (v[i]));
    return p;
}
}

TEST_CASE ("the limiter: a +12 dB sine never goes over -1 dBFS, from its first sample", "[limiter]")
{
    Limiter lim;
    lim.prepare (rate);
    const auto loud = sine (4.0f, 4800);
    float peak = 0.0f;
    for (auto x : loud)
    {
        float l = x, r = x;
        lim.process (l, r);
        peak = std::max (peak, std::abs (l));
    }
    CHECK (peak <= Limiter::ceiling);
    CHECK (peak > 0.85f);  // and it isn't simply muting it
}

TEST_CASE ("the limiter: audio under the ceiling passes bit for bit", "[limiter]")
{
    Limiter lim;
    lim.prepare (rate);
    for (auto x : sine (0.8f, 4800))
    {
        float l = x, r = -x;
        lim.process (l, r);
        REQUIRE (l == x);
        REQUIRE (r == -x);
    }
}

TEST_CASE ("the limiter: after a peak, the gain recovers in about 100 ms, then passes bit for bit again", "[limiter]")
{
    Limiter lim;
    lim.prepare (rate);
    float l = 4.0f, r = 4.0f;
    lim.process (l, r);
    CHECK (lim.currentGain() < 0.25f);
    const auto quiet = sine (0.1f, 96000);  // 2 s: back to exactly 1 takes about 1.1 s
    int recoveredAt = -1;
    for (int i = 0; i < static_cast<int> (quiet.size()); ++i)
    {
        float a = quiet[static_cast<std::size_t> (i)], b = a;
        lim.process (a, b);
        if (recoveredAt < 0 && lim.currentGain() > 0.95f)
            recoveredAt = i;
        if (lim.currentGain() == 1.0f)
            REQUIRE (a == quiet[static_cast<std::size_t> (i)]);
    }
    // From 0.22 to 0.95 takes about 3 time constants of 100 ms.
    CHECK (recoveredAt > static_cast<int> (0.2 * rate));
    CHECK (recoveredAt < static_cast<int> (0.4 * rate));
    CHECK (lim.currentGain() == 1.0f);
}

TEST_CASE ("the limiter: both channels get the same gain, so the stereo image holds", "[limiter]")
{
    Limiter lim;
    lim.prepare (rate);
    float l = 2.0f, r = 0.5f;
    lim.process (l, r);
    CHECK (std::abs (l - Limiter::ceiling) < 1e-6f);
    CHECK (std::abs (r / l - 0.25f) < 1e-6f);
}

TEST_CASE ("a hot plugin is limited at the engine's output, and the status shows it", "[limiter][engine]")
{
    Rig rig;
    rig.plugin.left = sine (3.0f, 48000);
    rig.render (300);
    CHECK (peakOf (rig.outLeft) <= Limiter::ceiling);
    CHECK (peakOf (rig.outRight) <= Limiter::ceiling);
    const auto s = rig.engine.stats();
    CHECK (s.limiterLowestGain < 0.35f);
    CHECK (s.limiterGain < 1.0f);
    rig.engine.resetPeak();
    CHECK (rig.engine.stats().limiterLowestGain == 1.0f);
}

TEST_CASE ("NaN and infinity from a plugin become silence, and are counted", "[limiter][engine]")
{
    Rig rig;
    rig.plugin.left = sine (0.5f, 128 * 20);
    rig.plugin.left[128 * 5 + 7] = std::numeric_limits<float>::quiet_NaN();
    rig.plugin.left[128 * 9 + 100] = std::numeric_limits<float>::infinity();
    rig.render (20);
    for (auto x : rig.outLeft)
        REQUIRE (std::isfinite (x));
    CHECK (rig.engine.stats().badBlocks == 2);
    // The plugin's audio is one block late: its bad blocks are output blocks 6 and 10, silent.
    CHECK (peakOf (rig.outLeft, 128 * 6, 128 * 7) == 0.0f);
    CHECK (peakOf (rig.outLeft, 128 * 10, 128 * 11) == 0.0f);
    CHECK (peakOf (rig.outLeft, 128 * 7, 128 * 8) > 0.4f);  // and the next block plays again
}

TEST_CASE ("the limiter and the guard are real-time safe", "[limiter][realtime]")
{
    Rig rig;
    rig.plugin.left = sine (5.0f, 128 * 40);
    rig.plugin.left[128 * 20] = std::numeric_limits<float>::quiet_NaN();
    rig.render (2);
    test::resetRealtimeViolations();
    rig.outLeft.reserve (128 * 60);
    rig.outRight.reserve (128 * 60);
    rig.render (38);
    const auto v = test::realtimeViolations();
    CHECK (v.allocations == 0);
    CHECK (v.locks == 0);
}
