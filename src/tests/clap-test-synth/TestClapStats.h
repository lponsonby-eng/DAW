#pragma once

// What the test CLAP synth saw, for tests to check. Shared by the plugin and the tests.

#include <clap/plugin.h>

#include <atomic>
#include <cstdint>

inline constexpr char testClapStatsExtensionId[] = "livedaw.test-stats";

struct TestClapStats
{
    std::atomic<long long> blocks { 0 };
    std::atomic<double> sampleRate { 0.0 };
    std::atomic<int> activations { 0 }, starts { 0 }, stops { 0 };
    std::atomic<int> clapNoteOns { 0 }, clapNoteOffs { 0 }, chokes { 0 };
    std::atomic<int> midiNoteOns { 0 }, midiNoteOffs { 0 }, midiAllOffs { 0 };
    std::atomic<int> wrongDialectEvents { 0 };
    std::atomic<int> stateLoads { 0 }, flushes { 0 }, callbacks { 0 };
    // Calls made on the wrong thread, by CLAP's threading rules. All should stay 0.
    std::atomic<int> processOffAudioThread { 0 }, activationsOffMainThread { 0 }, stateLoadsOffMainThread { 0 },
        flushesOffMainThread { 0 }, callbacksOffMainThread { 0 };
};

struct TestClapStatsExtension
{
    TestClapStats* (*get) (const clap_plugin_t*);
};
