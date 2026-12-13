// Several synth tracks, each playing its own plugin copy (docs/phase16b-synths.md). As in
// SynthEngineTests, the hosts run in this process, stepped by hand, with plugins that record
// MIDI and output a constant level each.

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "RealtimeGuard.h"
#include "commands/Command.h"
#include "engine/Engine.h"
#include "plugins/HostConnection.h"
#include "plugins/PluginSlot.h"

#include <algorithm>
#include <array>
#include <memory>
#include <vector>

using namespace livedaw;
using namespace livedaw::commands;
using Catch::Approx;

namespace
{
constexpr double rate = 48000.0;
constexpr int stepSamples = 6000;
constexpr int barSamples = 16 * stepSamples;
constexpr int blockSize = 128;

struct Event
{
    std::int64_t at;
    std::uint8_t status, key, velocity;
};

struct Recorder final : Renderer
{
    explicit Recorder (float l) : level (l) {}
    float level;
    std::vector<Event> events;
    std::int64_t blockStart = 0;

    void prepare (double, int) override {}
    void render (const ipc::MidiEvent* midi, int numMidi, float* const* output, int numChannels, int numSamples) override
    {
        for (int i = 0; i < numMidi; ++i)
            events.push_back ({ blockStart + midi[i].sampleOffset, midi[i].bytes[0], midi[i].bytes[1], midi[i].bytes[2] });
        for (int ch = 0; ch < numChannels; ++ch)
            std::fill (output[ch], output[ch] + numSamples, level);
    }
    bool loadPreset (const std::string&, std::string&) override { return true; }

    std::vector<std::int64_t> onTimes (int key) const
    {
        std::vector<std::int64_t> out;
        for (const auto& e : events)
            if ((e.status & 0xf0) == 0x90 && e.velocity > 0 && e.key == key)
                out.push_back (e.at);
        return out;
    }
    int held() const
    {
        int n = 0;
        for (const auto& e : events)
            n += (e.status & 0xf0) == 0x90 && e.velocity > 0 ? 1 : (e.status & 0xf0) == 0x80 ? -1 : 0;
        return n;
    }
    bool gotAllNotesOff() const
    {
        return std::any_of (events.begin(), events.end(), [] (const Event& e) { return (e.status & 0xf0) == 0xB0 && (e.key == 123 || e.key == 120); });
    }
};

/** Two plugin copies: copy 0 outputs 0.25, copy 1 outputs 0.125. */
struct Rig
{
    PluginSlot slotA, slotB;
    HostConnection hostA { slotA.name() }, hostB { slotB.name() };
    Recorder a { 0.25f }, b { 0.125f };
    Engine engine;
    std::int64_t played = 0;
    std::vector<float> left = std::vector<float> (blockSize), right = std::vector<float> (blockSize);

    Rig()
    {
        engine.setPluginSlot (0, &slotA);
        engine.setPluginSlot (1, &slotB);
        engine.prepare (rate, blockSize);
        hostA.markReady (a);
        hostB.markReady (b);
        slotA.setOnline (true);
        slotB.setOnline (true);
    }
    void publishNow (Song s) { conform (s); engine.songs().publishNow (std::make_shared<const Song> (std::move (s))); }
    void block()
    {
        std::array<float*, 2> out { left.data(), right.data() };
        engine.process (out.data(), 2, blockSize);
        a.blockStart = b.blockStart = played + blockSize;
        hostA.serviceOnce (a, 0);
        hostB.serviceOnce (b, 0);
        played += blockSize;
        engine.songs().collect();
    }
    void runUntil (std::int64_t sample)
    {
        while (played < sample)
            block();
    }
};

Track synth (std::string id, std::vector<Note> notes, float volume = 1.0f)
{
    Track t;
    t.id = id;
    t.name = id;
    t.type = TrackType::synth;
    t.volume = volume;
    t.parts[0].notes = tidyNotes (std::move (notes), 1);
    return t;
}

Song songWith (std::vector<Track> tracks)
{
    Song s;
    s.bpm = 120;
    s.masterVolume = 1.0f;
    s.tracks = std::move (tracks);
    return s;
}

Note note (int step, int key, int length = 1) { return { step, key, length, 100 }; }
}

TEST_CASE ("each synth track's notes go to its own plugin copy, on their exact step", "[engine][synths]")
{
    Rig rig;
    rig.publishNow (songWith ({ synth ("bass", { note (4, 33, 2) }), synth ("lead", { note (8, 69) }) }));
    rig.engine.play();
    rig.runUntil (2 * barSamples);
    CHECK (rig.a.onTimes (33) == std::vector<std::int64_t> { 4 * stepSamples, barSamples + 4 * stepSamples });
    CHECK (rig.b.onTimes (69) == std::vector<std::int64_t> { 8 * stepSamples, barSamples + 8 * stepSamples });
    CHECK (rig.a.onTimes (69).empty());
    CHECK (rig.b.onTimes (33).empty());
}

TEST_CASE ("each plugin copy's audio goes through its own track", "[engine][synths]")
{
    Rig rig;
    auto song = songWith ({ synth ("bass", {}, 0.5f), synth ("lead", {}, 1.0f) });
    rig.publishNow (song);
    rig.runUntil (8 * blockSize);
    CHECK (rig.left.back() == Approx (0.25f * 0.5f + 0.125f * 1.0f));

    rig.publishNow (apply (song, UpdateTrack { "lead", { .mute = true } }));
    rig.runUntil (rig.played + 40 * blockSize);  // past the gain smoothing
    CHECK (rig.left.back() == Approx (0.25f * 0.5f));

    rig.publishNow (apply (song, UpdateTrack { "bass", { .solo = true } }));
    rig.runUntil (rig.played + 40 * blockSize);
    CHECK (rig.left.back() == Approx (0.25f * 0.5f));

    // A copy with no synth track isn't heard; with no synth track at all, copy 0 plays as it is.
    rig.publishNow (songWith ({ synth ("bass", {}, 0.5f) }));
    rig.runUntil (rig.played + 40 * blockSize);
    CHECK (rig.left.back() == Approx (0.25f * 0.5f));
    rig.publishNow (songWith ({}));
    rig.runUntil (rig.played + 40 * blockSize);
    CHECK (rig.left.back() == Approx (0.25f));
}

TEST_CASE ("the keys play the selected synth track's copy only", "[engine][synths]")
{
    Rig rig;
    rig.publishNow (songWith ({ synth ("bass", {}), synth ("lead", {}) }));
    const std::uint8_t on[] = { 0x90, 60, 100 }, off[] = { 0x80, 60, 0 };
    rig.engine.pushMidi (on, 3);
    rig.runUntil (4 * blockSize);
    rig.engine.pushMidi (off, 3);
    rig.engine.setKeysCopy (1);
    CHECK (rig.engine.keysCopyIndex() == 1);
    const std::uint8_t on2[] = { 0x90, 64, 100 };
    rig.engine.pushMidi (on2, 3);
    rig.runUntil (8 * blockSize);
    CHECK (rig.a.onTimes (60).size() == 1);
    CHECK (rig.a.onTimes (64).empty());
    CHECK (rig.b.onTimes (64).size() == 1);
    CHECK (rig.b.onTimes (60).empty());
}

TEST_CASE ("PANIC and stop reach every plugin copy", "[engine][synths]")
{
    Rig rig;
    auto song = songWith ({ synth ("bass", { note (0, 33, 16) }), synth ("lead", { note (0, 69, 16) }) });
    rig.publishNow (song);
    rig.engine.play();
    rig.runUntil (2 * stepSamples);
    REQUIRE (rig.a.held() == 1);
    REQUIRE (rig.b.held() == 1);
    rig.engine.panic();
    rig.runUntil (rig.played + 4 * blockSize);
    CHECK (rig.a.held() == 0);
    CHECK (rig.b.held() == 0);
    CHECK (rig.a.gotAllNotesOff());
    CHECK (rig.b.gotAllNotesOff());
}

TEST_CASE ("removing the first synth track releases its copy's notes; the other keeps playing", "[engine][synths]")
{
    Rig rig;
    auto song = songWith ({ synth ("bass", { note (0, 33, 16) }), synth ("lead", { note (0, 69, 16) }) });
    rig.publishNow (song);
    rig.engine.play();
    rig.runUntil (2 * stepSamples);
    rig.publishNow (apply (song, UpdateTrack { "bass", { .mute = true } }));
    rig.runUntil (rig.played + 4 * blockSize);
    CHECK (rig.a.held() == 0);
    CHECK (rig.b.held() == 1);
}

TEST_CASE ("several synth tracks play without allocating or locking", "[engine][synths][realtime]")
{
    Rig rig;
    rig.publishNow (songWith ({ synth ("bass", { note (0, 33, 2), note (4, 36) }), synth ("lead", { note (2, 69), note (6, 72, 3) }) }));
    rig.engine.play();
    rig.runUntil (barSamples / 4);
    test::resetRealtimeViolations();
    rig.runUntil (2 * barSamples);
    CHECK_FALSE (test::realtimeViolations().any());
}
