#include <catch2/catch_test_macros.hpp>

#include "RealtimeGuard.h"
#include "engine/Realtime.h"
#include "plugins/HostConnection.h"
#include "plugins/PluginSlot.h"
#include "plugins/TestSynth.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

using namespace livedaw;

namespace
{
constexpr double rate = 48000.0;
constexpr int blockSize = 128;

const std::uint8_t noteOn60[] = { 0x90, 60, 100 };
const std::uint8_t noteOff60[] = { 0x80, 60, 0 };

/** An app-side slot and a host-side connection in one process, so a test can step the host by hand. */
struct Rig
{
    PluginSlot slot;
    HostConnection host { slot.name() };
    TestSynth synth;
    std::vector<float> left = std::vector<float> (blockSize), right = std::vector<float> (blockSize);

    Rig()
    {
        slot.prepare (rate, blockSize);
        host.markReady (synth);
        slot.setOnline (true);
    }

    /** One audio block on the app side; then, if asked, the host serves whatever request is waiting. */
    std::vector<float> block (bool serveHost = true)
    {
        std::fill (left.begin(), left.end(), 0.0f);
        std::fill (right.begin(), right.end(), 0.0f);
        std::array<float*, 2> out { left.data(), right.data() };
        {
            rt::ScopedAudioThread audio;
            slot.process (out.data(), 2, blockSize);
        }
        if (serveHost)
            host.serviceOnce (synth, 0);
        return left;
    }
};

float peak (const std::vector<float>& x, std::size_t from = 0, std::size_t to = SIZE_MAX)
{
    float p = 0.0f;
    for (std::size_t i = from; i < std::min (to, x.size()); ++i)
        p = std::max (p, std::abs (x[i]));
    return p;
}

/** What the synth produces for this MIDI when run directly, to compare sample by sample. */
std::vector<float> directRender (const std::vector<ipc::MidiEvent>& midi)
{
    TestSynth synth;
    synth.prepare (rate, blockSize);
    std::vector<float> l (blockSize), r (blockSize);
    float* out[] = { l.data(), r.data() };
    synth.render (midi.data(), static_cast<int> (midi.size()), out, 2, blockSize);
    return l;
}
}

TEST_CASE ("slot audio arrives exactly one block late, sample-accurate", "[slot]")
{
    Rig rig;
    rig.slot.queueMidi (noteOn60, 3, 10);
    const auto first = rig.block();
    CHECK (peak (first) == 0.0f);  // block 0: nothing back yet

    const auto second = rig.block();
    const auto expected = directRender ({ ipc::MidiEvent { 10, 3, { 0x90, 60, 100 } } });
    CHECK (second == expected);  // block 1 plays what the host rendered for block 0, bit for bit
    CHECK (peak (second, 0, 10) == 0.0f);
    CHECK (peak (second, 11) > 0.05f);

    const auto s = rig.slot.stats();
    CHECK (s.lateBlocks == 0);
    CHECK (s.requests == 2);
    CHECK (s.replies == 1);
}

TEST_CASE ("a late host gives silence and a late block, and no MIDI is lost", "[slot]")
{
    Rig rig;
    rig.block (false);                     // block 0 sent; the host doesn't get to it in time
    rig.slot.queueMidi (noteOn60, 3, 5);   // played during block 1
    CHECK (peak (rig.block (false)) == 0.0f);
    CHECK (rig.slot.stats().lateBlocks == 1);
    CHECK (rig.slot.stats().requests == 1);  // nothing new sent while one is in flight

    rig.host.serviceOnce (rig.synth, 0);   // the host catches up with block 0
    rig.block();                           // block 2: reply for block 0 (silence), sends the carried note
    const auto out = rig.block();          // block 3: the note, moved to the start of its block
    CHECK (peak (out, 0, 4) > 0.0f);
    CHECK (out == directRender ({ ipc::MidiEvent { 0, 3, { 0x90, 60, 100 } } }));
    CHECK (rig.slot.stats().droppedMidi == 0);
}

TEST_CASE ("note off and all-notes-off reach the host", "[slot]")
{
    Rig rig;
    rig.slot.queueMidi (noteOn60, 3, 0);
    for (int i = 0; i < 10; ++i)
        rig.block();
    CHECK (peak (rig.block()) > 0.1f);

    rig.slot.queueAllNotesOff();
    rig.block();
    CHECK (rig.synth.activeVoices() == 0);  // all-sound-off stops voices at once
    rig.block();
    CHECK (peak (rig.block()) == 0.0f);

    rig.slot.queueMidi (noteOn60, 3, 0);
    rig.block();
    rig.slot.queueMidi (noteOff60, 3, 0);
    for (int i = 0; i < 20; ++i)  // 20 ms release is under 8 blocks
        rig.block();
    CHECK (rig.synth.activeVoices() == 0);
}

TEST_CASE ("an offline slot is silent, sends nothing and drops its MIDI", "[slot]")
{
    Rig rig;
    rig.slot.queueMidi (noteOn60, 3, 0);
    for (int i = 0; i < 5; ++i)
        rig.block();
    rig.slot.setOnline (false);
    const auto requestsBefore = rig.slot.stats().requests;
    rig.slot.queueMidi (noteOff60, 3, 0);
    CHECK (peak (rig.block()) == 0.0f);
    CHECK (rig.slot.stats().requests == requestsBefore);
    CHECK (rig.slot.stats().lateBlocks == 0);
}

TEST_CASE ("after a host restart the slot never plays a stale reply", "[slot]")
{
    std::optional<Rig> rig;
    rig.emplace();
    rig->slot.queueMidi (noteOn60, 3, 0);
    for (int i = 0; i < 5; ++i)
        rig->block();
    rig->block (false);  // a request is in flight when the host "dies"

    rig->slot.setOnline (false);  // what the watchdog does
    rig->block (false);

    // A new host attaches to the same slot.
    HostConnection newHost { rig->slot.name() };
    TestSynth newSynth;
    newHost.markReady (newSynth);
    CHECK (rig->slot.shared().doneSeq.load() == rig->slot.shared().requestSeq.load());
    rig->slot.setOnline (true);

    std::vector<float> l (blockSize), r (blockSize);
    std::array<float*, 2> out { l.data(), r.data() };
    rig->slot.process (out.data(), 2, blockSize);
    CHECK (peak (l) == 0.0f);  // the old host's half-written output is not played
    newHost.serviceOnce (newSynth, 0);
    rig->slot.process (out.data(), 2, blockSize);
    CHECK (peak (l) == 0.0f);  // new host, no notes held
    CHECK (rig->slot.stats().lateBlocks == 0);
}

TEST_CASE ("slot audio-thread side is real-time safe", "[slot][realtime]")
{
    Rig rig;
    test::resetRealtimeViolations();
    for (int i = 0; i < 2000; ++i)
    {
        if (i % 7 == 0)
            rig.slot.queueMidi (noteOn60, 3, i % blockSize);
        if (i % 11 == 0)
            rig.slot.queueMidi (noteOff60, 3, (i * 3) % blockSize);
        if (i % 500 == 0)
            rig.slot.queueAllNotesOff();
        rig.block (i % 13 != 0);  // the host is sometimes late
    }
    CHECK_FALSE (test::realtimeViolations().any());
    CHECK (rig.slot.stats().lateBlocks > 0);
}
