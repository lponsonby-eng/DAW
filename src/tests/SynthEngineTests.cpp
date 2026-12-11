// The engine playing a synth track's notes on the plugin slot (docs/phase9-synth-tracks.md).
// The host side runs in this process, stepped by hand after each block, with a plugin that
// records every MIDI event and outputs a constant level, so timing and gains can be checked exactly.

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "RealtimeGuard.h"
#include "commands/Command.h"
#include "engine/Engine.h"
#include "plugins/HostConnection.h"
#include "plugins/PluginSlot.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

using namespace livedaw;
using namespace livedaw::commands;

namespace
{
constexpr double rate = 48000.0;
constexpr int stepSamples = 6000;  // a 16th at 120 BPM
constexpr int barSamples = 16 * stepSamples;
constexpr float pluginLevel = 0.25f;

struct Event
{
    std::int64_t at;  // the sample where it sounds in the engine's output
    std::uint8_t status, key, velocity;
};

/** A plugin that records MIDI and outputs a constant level. */
struct Recorder final : Renderer
{
    std::vector<Event> events;
    std::int64_t blockStart = 0;  // where the block being rendered will sound
    int blockSize = 0;

    void prepare (double, int) override {}
    void render (const ipc::MidiEvent* midi, int numMidi, float* const* output, int numChannels, int numSamples) override
    {
        for (int i = 0; i < numMidi; ++i)
            events.push_back ({ blockStart + midi[i].sampleOffset, midi[i].bytes[0], midi[i].bytes[1], midi[i].bytes[2] });
        for (int ch = 0; ch < numChannels; ++ch)
            std::fill (output[ch], output[ch] + numSamples, pluginLevel);
    }
    bool loadPreset (const std::string&, std::string&) override { return true; }

    std::vector<Event> notes (std::uint8_t statusHigh) const  // 0x90 note on, 0x80 note off
    {
        std::vector<Event> out;
        for (const auto& e : events)
            if ((e.status & 0xf0) == statusHigh && ! ((e.status & 0xf0) == 0x90 && e.velocity == 0))
                out.push_back (e);
        return out;
    }
    std::vector<std::int64_t> times (std::uint8_t statusHigh, int key = -1) const
    {
        std::vector<std::int64_t> out;
        for (const auto& e : notes (statusHigh))
            if (key < 0 || e.key == key)
                out.push_back (e.at);
        return out;
    }
};

struct SynthRig
{
    PluginSlot slot;
    HostConnection host { slot.name() };
    Recorder plugin;
    Engine engine;
    int blockSize;
    std::int64_t played = 0;
    std::vector<float> left, right;

    explicit SynthRig (int bs = 128) : blockSize (bs), left (static_cast<std::size_t> (bs)), right (static_cast<std::size_t> (bs))
    {
        engine.setPluginSlot (&slot);
        engine.prepare (rate, blockSize);
        host.markReady (plugin);
        slot.setOnline (true);
    }

    void publishNow (Song s) { conform (s); engine.songs().publishNow (std::make_shared<const Song> (std::move (s))); }
    void publishAtBar (Song s) { conform (s); engine.songs().publishAtBar (std::make_shared<const Song> (std::move (s))); }

    /** One block; the host renders this block's request at once, to be heard in the next block. */
    void block()
    {
        std::array<float*, 2> out { left.data(), right.data() };
        engine.process (out.data(), 2, blockSize);
        plugin.blockStart = played + blockSize;
        host.serviceOnce (plugin, 0);
        played += blockSize;
        engine.songs().collect();
    }
    void runUntil (std::int64_t sample)
    {
        while (played < sample)
            block();
    }
};

Track synth (std::vector<Note> notes, int bars = 1)
{
    Track t;
    t.id = "bass";
    t.name = "Bass";
    t.type = TrackType::synth;
    t.volume = 1.0f;
    t.parts[0].bars = bars;
    t.parts[0].notes = tidyNotes (std::move (notes), bars);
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

Note note (int step, int key, int length = 1, int velocity = 100) { return { step, key, length, velocity }; }
}

TEST_CASE ("synth notes sound on their exact step sample, on channel 2", "[engine][synth]")
{
    const int blockSize = GENERATE (64, 113, 128, 480);
    CAPTURE (blockSize);
    SynthRig rig (blockSize);
    rig.publishNow (songWith ({ synth ({ note (0, 33, 2), note (5, 45, 1, 80) }) }));
    rig.engine.play();
    rig.runUntil (2 * barSamples + 2 * blockSize);

    // The very first note can't be sent ahead (play was just pressed), so it's one block late.
    // Everything after lands exactly.
    CHECK (rig.plugin.times (0x90, 33) == std::vector<std::int64_t> { blockSize, barSamples, 2 * barSamples });
    CHECK (rig.plugin.times (0x80, 33) == std::vector<std::int64_t> { blockSize + 2 * stepSamples, barSamples + 2 * stepSamples });
    CHECK (rig.plugin.times (0x90, 45) == std::vector<std::int64_t> { 5 * stepSamples, barSamples + 5 * stepSamples });
    CHECK (rig.plugin.times (0x80, 45) == std::vector<std::int64_t> { 6 * stepSamples, barSamples + 6 * stepSamples });
    for (const auto& e : rig.plugin.events)
        CHECK ((e.status & 0x0f) == 1);  // channel 2
    CHECK (rig.plugin.notes (0x90)[1].velocity == 80);
}

TEST_CASE ("a 2-bar synth pattern plays its second bar, then loops", "[engine][synth]")
{
    SynthRig rig;
    rig.publishNow (songWith ({ synth ({ note (4, 40), note (20, 43) }, 2) }));
    rig.engine.play();
    rig.runUntil (4 * barSamples);
    CHECK (rig.plugin.times (0x90, 40) == std::vector<std::int64_t> { 4 * stepSamples, 2 * barSamples + 4 * stepSamples });
    CHECK (rig.plugin.times (0x90, 43) == std::vector<std::int64_t> { barSamples + 4 * stepSamples, 3 * barSamples + 4 * stepSamples });
}

TEST_CASE ("a note held to the loop end is released before the same key starts again", "[engine][synth]")
{
    SynthRig rig;
    rig.publishNow (songWith ({ synth ({ note (0, 40, 16) }) }));
    rig.engine.play();
    rig.runUntil (2 * barSamples + 1000);
    // At each bar line: off, then on, at the same sample, in that order.
    std::vector<std::pair<std::int64_t, int>> atBar;
    for (const auto& e : rig.plugin.events)
        if (e.at == barSamples)
            atBar.push_back ({ e.at, e.status & 0xf0 });
    CHECK (atBar == std::vector<std::pair<std::int64_t, int>> { { barSamples, 0x80 }, { barSamples, 0x90 } });
}

TEST_CASE ("stop, PANIC, mute and removal leave no synth note held", "[engine][synth]")
{
    const auto heldAfter = [] (const std::function<void (SynthRig&, Song&)>& action) {
        SynthRig rig;
        auto song = songWith ({ synth ({ note (0, 40, 16), note (0, 47, 16) }) });
        rig.publishNow (song);
        rig.engine.play();
        rig.runUntil (2 * stepSamples);
        REQUIRE (rig.plugin.times (0x90).size() == 2);
        action (rig, song);
        rig.runUntil (rig.played + 4 * rig.blockSize);
        int held = 0;
        for (const auto& e : rig.plugin.events)
            held += (e.status & 0xf0) == 0x90 ? 1 : (e.status & 0xf0) == 0x80 ? -1 : 0;
        return held;
    };
    CHECK (heldAfter ([] (SynthRig& r, Song&) { r.engine.stop(); }) == 0);
    CHECK (heldAfter ([] (SynthRig& r, Song&) { r.engine.panic(); }) == 0);
    CHECK (heldAfter ([] (SynthRig& r, Song& s) { r.publishNow (apply (s, UpdateTrack { "bass", { .mute = true } })); }) == 0);
    CHECK (heldAfter ([] (SynthRig& r, Song& s) { r.publishNow (apply (s, RemoveTrack { "bass" })); }) == 0);
    // Soloing another track silences the synth track too.
    CHECK (heldAfter ([] (SynthRig& r, Song& s) {
        Track kick;
        kick.id = "kick";
        kick.name = "Kick";
        kick.solo = true;
        r.publishNow (apply (s, AddTrack { kick }));
    }) == 0);
}

TEST_CASE ("a muted synth track sends no notes until unmuted", "[engine][synth]")
{
    SynthRig rig;
    auto song = songWith ({ synth ({ note (0, 40), note (8, 41) }) });
    rig.publishNow (apply (song, UpdateTrack { "bass", { .mute = true } }));
    rig.engine.play();
    rig.runUntil (barSamples - 1000);
    CHECK (rig.plugin.times (0x90).empty());
    rig.publishNow (song);
    rig.runUntil (2 * barSamples - 1000);
    CHECK (rig.plugin.times (0x90) == std::vector<std::int64_t> { barSamples, barSamples + 8 * stepSamples });
}

TEST_CASE ("an edit mid-note lets the note finish at its own length", "[engine][synth]")
{
    SynthRig rig;
    const auto song = songWith ({ synth ({ note (0, 40, 8) }) });
    rig.publishNow (song);
    rig.engine.play();
    rig.runUntil (barSamples + stepSamples);  // the bar-2 note is sounding
    rig.publishNow (apply (song, SetNotes { "bass", 1, { note (12, 50) } }));
    rig.runUntil (2 * barSamples - 1000);
    CHECK (rig.plugin.times (0x80, 40).back() == barSamples + 8 * stepSamples);
    CHECK (rig.plugin.times (0x90, 50) == std::vector<std::int64_t> { barSamples + 12 * stepSamples });
}

TEST_CASE ("synth edits queued for the next bar play from its downbeat", "[engine][synth]")
{
    const int blockSize = GENERATE (113, 128);
    CAPTURE (blockSize);
    SynthRig rig (blockSize);
    const auto song = songWith ({ synth ({ note (0, 40), note (8, 40) }) });
    rig.publishNow (song);
    rig.engine.play();
    rig.runUntil (barSamples / 2 + 500);
    rig.publishAtBar (apply (song, SetNotes { "bass", 1, { note (0, 52), note (4, 52) } }));
    rig.runUntil (2 * barSamples - 1000);
    CHECK (rig.plugin.times (0x90, 40) == std::vector<std::int64_t> { blockSize, 8 * stepSamples });
    CHECK (rig.plugin.times (0x90, 52) == std::vector<std::int64_t> { barSamples, barSamples + 4 * stepSamples });
}

TEST_CASE ("the plugin's audio goes through the synth track's mixer", "[engine][synth][mixer]")
{
    SECTION ("no synth track: as it is, outside the song's volume")
    {
        SynthRig rig;
        auto song = songWith ({});
        song.masterVolume = 0.5f;
        rig.publishNow (song);
        rig.runUntil (4 * rig.blockSize);
        CHECK (rig.left.back() == pluginLevel);
        CHECK (rig.right.back() == pluginLevel);
    }
    SECTION ("volume, balance pan and the song's master volume")
    {
        SynthRig rig;
        auto track = synth ({});
        track.volume = 0.5f;
        track.pan = 0.5f;
        auto song = songWith ({ track });
        song.masterVolume = 0.8f;
        rig.publishNow (song);
        rig.runUntil (4 * rig.blockSize);
        CHECK (std::abs (rig.left.back() - pluginLevel * 0.5f * 0.5f * 0.8f) < 1e-6f);
        CHECK (std::abs (rig.right.back() - pluginLevel * 0.5f * 0.8f) < 1e-6f);
    }
    SECTION ("muted, the live keys are silent too")
    {
        SynthRig rig;
        auto track = synth ({});
        track.mute = true;
        rig.publishNow (songWith ({ track }));
        rig.runUntil (4 * rig.blockSize);
        CHECK (rig.left.back() == 0.0f);
    }
}

TEST_CASE ("releaseAll stops, sends all-notes-off, and leaves the keys working", "[engine][synth]")
{
    // What the app does when the audio interface is lost: nothing may hang when it's back.
    SynthRig rig;
    rig.publishNow (songWith ({ synth ({ note (0, 40, 16) }) }));
    rig.engine.play();
    rig.runUntil (2 * rig.blockSize);
    const std::uint8_t held[] = { 0x90, 60, 100 };  // a live key, still down
    rig.engine.pushMidi (held, 3);
    rig.runUntil (4 * rig.blockSize);

    rig.engine.releaseAll();
    rig.runUntil (rig.played + 2 * rig.blockSize);
    CHECK_FALSE (rig.engine.isPlaying());
    CHECK_FALSE (rig.engine.isMuted());
    int allOff = 0;
    for (const auto& e : rig.plugin.events)
        allOff += (e.status & 0xf0) == 0xb0 && e.key == 123 ? 1 : 0;
    CHECK (allOff >= 1);

    // Not a PANIC: the keys still play.
    const auto onsBefore = rig.plugin.notes (0x90).size();
    rig.engine.pushMidi (held, 3);
    rig.runUntil (rig.played + 2 * rig.blockSize);
    CHECK (rig.plugin.notes (0x90).size() == onsBefore + 1);
}

TEST_CASE ("live keys still reach the plugin on their own channel", "[engine][synth]")
{
    SynthRig rig;
    rig.publishNow (songWith ({ synth ({ note (0, 40, 16) }) }));
    rig.engine.play();
    rig.runUntil (2 * rig.blockSize);
    const std::uint8_t key[] = { 0x90, 40, 100 };
    rig.engine.pushMidi (key, 3);
    rig.runUntil (4 * rig.blockSize);
    int liveOns = 0;
    for (const auto& e : rig.plugin.events)
        liveOns += e.status == 0x90 ? 1 : 0;
    CHECK (liveOns == 1);
}

TEST_CASE ("playing a synth pattern is real-time safe", "[engine][synth][realtime]")
{
    SynthRig rig;
    std::vector<Note> busy;
    for (int s = 0; s < 32; ++s)
        for (int k = 0; k < 8; ++k)
            busy.push_back (note (s, 30 + k * 5 + s % 3, 1 + s % 5));
    auto song = songWith ({ synth (busy, 2) });
    rig.publishNow (song);
    rig.engine.play();
    rig.runUntil (8 * rig.blockSize);
    test::resetRealtimeViolations();
    rig.runUntil (2 * barSamples);
    rig.publishNow (apply (song, UpdateTrack { "bass", { .mute = true } }));
    rig.runUntil (2 * barSamples + 8 * rig.blockSize);
    rig.engine.panic();
    rig.runUntil (2 * barSamples + 16 * rig.blockSize);
    const auto v = test::realtimeViolations();
    CHECK (v.allocations == 0);
    CHECK (v.deallocations == 0);
    CHECK (v.locks == 0);
}

TEST_CASE ("after a count-in, the synth's first note lands exactly on bar 1", "[engine][synth][recording]")
{
    const int blockSize = GENERATE (64, 113, 128);
    CAPTURE (blockSize);
    SynthRig rig (blockSize);
    rig.publishNow (songWith ({ synth ({ note (0, 33), note (12, 36) }) }));
    rig.engine.playWithCountIn();
    rig.runUntil (2 * barSamples + 2 * blockSize);
    CHECK (rig.plugin.times (0x90) == std::vector<std::int64_t> { barSamples, barSamples + 12 * stepSamples, 2 * barSamples });
}
