#include <catch2/catch_test_macros.hpp>

#include "RealtimeGuard.h"
#include "engine/Engine.h"
#include "plugins/HostConnection.h"
#include "plugins/PluginSlot.h"
#include "plugins/TestSynth.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using namespace livedaw;

namespace
{
constexpr int blockSize = 128;
const std::uint8_t noteOn[] = { 0x90, 69, 110 };

/** An engine playing a slot whose host is stepped by hand after each block. */
struct EngineRig
{
    PluginSlot slot;
    HostConnection host { slot.name() };
    TestSynth synth;
    Engine engine;
    std::vector<float> left = std::vector<float> (blockSize), right = std::vector<float> (blockSize);

    EngineRig()
    {
        engine.setPluginSlot (&slot);
        engine.prepare (48000.0, blockSize);
        host.markReady (synth);
        slot.setOnline (true);
    }

    float block()
    {
        std::array<float*, 2> out { left.data(), right.data() };
        engine.process (out.data(), 2, blockSize);
        host.serviceOnce (synth, 0);
        float p = 0.0f;
        for (auto s : left)
            p = std::max (p, std::abs (s));
        return p;
    }
};
}

TEST_CASE ("MIDI pushed into the engine plays on the plugin", "[engine][slot]")
{
    EngineRig rig;
    REQUIRE (rig.engine.pushMidi (noteOn, 3));
    CHECK (rig.block() == 0.0f);  // sent to the host this block
    float loudest = 0.0f;
    for (int i = 0; i < 10; ++i)
        loudest = std::max (loudest, rig.block());
    CHECK (loudest > 0.1f);
}

TEST_CASE ("PANIC silences the plugin within the block and stops its notes", "[engine][slot]")
{
    EngineRig rig;
    rig.engine.pushMidi (noteOn, 3);
    for (int i = 0; i < 10; ++i)
        rig.block();
    REQUIRE (rig.block() > 0.1f);

    rig.engine.panic();
    rig.block();
    CHECK (std::abs (rig.left.back()) == 0.0f);  // silent by the end of the PANIC block
    CHECK (rig.synth.activeVoices() == 0);       // all-sound-off reached the plugin

    // Muted: incoming MIDI is ignored, so nothing is left hanging for later.
    rig.engine.pushMidi (noteOn, 3);
    for (int i = 0; i < 5; ++i)
        CHECK (rig.block() == 0.0f);
    CHECK (rig.synth.activeVoices() == 0);

    rig.engine.unmute();
    rig.engine.pushMidi (noteOn, 3);
    float loudest = 0.0f;
    for (int i = 0; i < 10; ++i)
        loudest = std::max (loudest, rig.block());
    CHECK (loudest > 0.1f);
}

TEST_CASE ("engine with a plugin slot is real-time safe", "[engine][slot][realtime]")
{
    EngineRig rig;
    rig.engine.setToneEnabled (true);
    test::resetRealtimeViolations();
    for (int i = 0; i < 3000; ++i)
    {
        if (i % 5 == 0)
            rig.engine.pushMidi (noteOn, 3);
        if (i == 1000)
            rig.engine.panic();
        if (i == 1200)
            rig.engine.unmute();
        rig.block();
    }
    CHECK (rig.engine.stats().panics == 1);
    CHECK_FALSE (test::realtimeViolations().any());
}
