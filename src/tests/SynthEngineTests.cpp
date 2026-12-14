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

// --- Sections (phase 12) ---------------------------------------------------------------------------

namespace
{
/** A synth track playing one key on step 1 of every bar, a different key in each section:
    "a" (key 40), "b" (50), "c" (60); each section is barsEach long. */
Song sectionSong (int barsEach = 1)
{
    Song s = songWith ({ synth ({}) });
    s.sections = { { "a", "A", barsEach }, { "b", "B", barsEach }, { "c", "C", barsEach } };
    conform (s);
    int key = 40;
    for (auto& p : s.tracks[0].parts)
    {
        p.notes = { note (0, key, 1) };
        key += 10;
    }
    return s;
}

std::vector<int> keysAtBars (const Recorder& plugin, int bars)
{
    // The key sounding at each bar line (the very first one is a block late after Play).
    std::vector<int> keys;
    for (int b = 0; b < bars; ++b)
    {
        int found = 0;
        for (const auto& e : plugin.notes (0x90))
            if (e.at >= static_cast<std::int64_t> (b) * barSamples && e.at < static_cast<std::int64_t> (b) * barSamples + 1024)
                found = e.key;
        keys.push_back (found);
    }
    return keys;
}
}

TEST_CASE ("a launched section starts exactly when the playing one ends", "[engine][sections]")
{
    const int blockSize = GENERATE (64, 113, 128);
    CAPTURE (blockSize);
    SynthRig rig (blockSize);
    rig.publishNow (sectionSong (2));
    rig.engine.play();
    rig.runUntil (barSamples / 2);
    rig.engine.launch ("b", false);  // mid bar 1 of a 2-bar section: waits for its end
    rig.runUntil (5 * barSamples - 2000);
    CHECK (keysAtBars (rig.plugin, 5) == std::vector<int> { 40, 40, 50, 50, 50 });
    CHECK (rig.plugin.times (0x90, 50).front() == 2 * barSamples);  // on the exact sample
    CHECK (rig.engine.sectionBar() == 1);  // B's bar 1 again: it loops
    CHECK (rig.engine.playingSectionKey() == sectionKey ("b"));
    CHECK (rig.engine.launchedSectionKey() == 0);
}

TEST_CASE ("launching at the next bar switches on the next bar line", "[engine][sections]")
{
    SynthRig rig;
    rig.publishNow (sectionSong (4));
    rig.engine.play();
    rig.runUntil (barSamples + 1000);
    rig.engine.launch ("c", true);
    CHECK (rig.engine.playingSectionKey() == sectionKey ("a"));
    rig.runUntil (barSamples + 2000);
    CHECK (rig.engine.launchedSectionKey() == sectionKey ("c"));  // waiting, shown on screen
    rig.runUntil (4 * barSamples - 2000);
    CHECK (keysAtBars (rig.plugin, 4) == std::vector<int> { 40, 40, 60, 60 });
    CHECK (rig.engine.sectionBar() == 2);  // C started from its own bar 1
}

TEST_CASE ("a launch in the last block before the bar line still lands on it", "[engine][sections]")
{
    SynthRig rig (128);
    rig.publishNow (sectionSong (1));
    rig.engine.play();
    rig.runUntil (barSamples - 128);  // the next block ends exactly on the bar line
    rig.engine.launch ("b", true);
    rig.runUntil (2 * barSamples - 2000);
    CHECK (rig.plugin.times (0x90, 50) == std::vector<std::int64_t> { barSamples });
    CHECK (rig.plugin.times (0x90, 40).size() == 1);  // only the first bar
}

TEST_CASE ("following the song order plays it through, then stops or loops", "[engine][sections]")
{
    for (const bool loops : { false, true })
    {
        CAPTURE (loops);
        SynthRig rig;
        auto song = sectionSong (1);
        song.order = { "a", "b", "b", "c" };
        song.orderLoops = loops;
        rig.publishNow (song);
        rig.engine.setFollowOrder (true);
        rig.engine.play();
        rig.runUntil (6 * barSamples - 2000);
        if (loops)
        {
            CHECK (keysAtBars (rig.plugin, 6) == std::vector<int> { 40, 50, 50, 60, 40, 50 });
            CHECK (rig.engine.isPlaying());
        }
        else
        {
            CHECK (keysAtBars (rig.plugin, 6) == std::vector<int> { 40, 50, 50, 60, 0, 0 });
            CHECK_FALSE (rig.engine.isPlaying());
            // Nothing hangs once it stopped.
            int held = 0;
            for (const auto& e : rig.plugin.events)
                held += (e.status & 0xf0) == 0x90 ? 1 : (e.status & 0xf0) == 0x80 ? -1 : 0;
            CHECK (held == 0);
        }
    }
}

TEST_CASE ("a section launched by hand carries the order on from there", "[engine][sections]")
{
    SynthRig rig;
    auto song = sectionSong (1);
    song.order = { "a", "b", "c" };
    rig.publishNow (song);
    rig.engine.setFollowOrder (true);
    rig.engine.play();
    rig.runUntil (barSamples / 2);
    rig.engine.launch ("c", false);  // skip b
    rig.runUntil (3 * barSamples - 2000);
    // a, then c (launched), then the order is over: stop.
    CHECK (keysAtBars (rig.plugin, 3) == std::vector<int> { 40, 60, 0 });
    CHECK_FALSE (rig.engine.isPlaying());
}

TEST_CASE ("a section that isn't following the order loops until launched", "[engine][sections]")
{
    SynthRig rig;
    rig.publishNow (sectionSong (1));
    rig.engine.play();
    rig.runUntil (4 * barSamples - 2000);
    CHECK (keysAtBars (rig.plugin, 4) == std::vector<int> { 40, 40, 40, 40 });
}

TEST_CASE ("launched while stopped, play starts there", "[engine][sections]")
{
    SynthRig rig;
    rig.publishNow (sectionSong (1));
    rig.engine.launch ("c", false);
    rig.runUntil (2 * rig.blockSize);
    CHECK (rig.engine.playingSectionKey() == sectionKey ("c"));  // where Play will start
    rig.engine.play();
    rig.runUntil (2 * barSamples - 2000);
    CHECK (rig.plugin.times (0x90, 40).empty());
    CHECK (rig.plugin.times (0x90, 60).size() == 2);
}

TEST_CASE ("the playing section is found again after it's renamed, moved or removed", "[engine][sections]")
{
    SynthRig rig;
    auto song = sectionSong (1);
    rig.publishNow (song);
    rig.engine.launch ("b", false);
    rig.engine.play();
    rig.runUntil (barSamples / 2);
    song = apply (song, MoveSection { "b", 2 });  // B moves to the end: it keeps playing
    rig.publishNow (song);
    rig.runUntil (2 * barSamples - 2000);
    CHECK (rig.plugin.times (0x90, 50).size() == 2);
    song = apply (song, RemoveSection { "b" });   // B goes: the first section plays
    rig.publishNow (song);
    rig.runUntil (3 * barSamples - 2000);
    CHECK (keysAtBars (rig.plugin, 3).back() == 40);
}

TEST_CASE ("no synth note hangs across a section switch", "[engine][sections]")
{
    SynthRig rig;
    auto song = sectionSong (1);
    song.tracks[0].parts[0].notes = { note (8, 40, 16) };  // held over A's end
    rig.publishNow (song);
    rig.engine.play();
    rig.runUntil (barSamples / 4);
    rig.engine.launch ("b", false);
    rig.runUntil (3 * barSamples);
    rig.engine.stop();
    rig.runUntil (3 * barSamples + 4 * rig.blockSize);
    int held = 0;
    for (const auto& e : rig.plugin.events)
        held += (e.status & 0xf0) == 0x90 ? 1 : (e.status & 0xf0) == 0x80 ? -1 : 0;
    CHECK (held == 0);
}

TEST_CASE ("launching and following sections is real-time safe", "[engine][sections][realtime]")
{
    SynthRig rig;
    auto song = sectionSong (1);
    song.order = { "a", "b", "c" };
    song.orderLoops = true;
    rig.publishNow (song);
    rig.engine.setFollowOrder (true);
    rig.engine.play();
    rig.runUntil (barSamples);
    test::resetRealtimeViolations();
    rig.runUntil (2 * barSamples + 500);
    rig.engine.launch ("c", true);
    rig.runUntil (4 * barSamples);
    const auto v = test::realtimeViolations();
    CHECK (v.allocations == 0);
    CHECK (v.deallocations == 0);
    CHECK (v.locks == 0);
}

TEST_CASE ("asked to stop at the section's end, the transport stops on its last bar line", "[engine][sections][setlist]")
{
    SynthRig rig;
    rig.publishNow (sectionSong (2));
    rig.engine.play();
    rig.runUntil (barSamples / 2);
    rig.engine.stopAtSectionEnd (true);
    CHECK (rig.engine.stoppingAtSectionEnd());
    rig.runUntil (2 * barSamples - 1000);
    CHECK (rig.engine.isPlaying());  // still in A's second bar
    rig.runUntil (4 * barSamples);
    CHECK_FALSE (rig.engine.isPlaying());
    CHECK_FALSE (rig.engine.stoppingAtSectionEnd());  // used up
    CHECK (rig.engine.sectionEndStops() == 1);
    CHECK (keysAtBars (rig.plugin, 4) == std::vector<int> { 40, 40, 0, 0 });  // A's two bars (its 1-bar pattern repeats), nothing after
    CHECK (rig.plugin.times (0x90, 40).size() == 2);  // the loop's next note was never sent
    int held = 0;
    for (const auto& e : rig.plugin.events)
        held += (e.status & 0xf0) == 0x90 ? 1 : (e.status & 0xf0) == 0x80 ? -1 : 0;
    CHECK (held == 0);

    // Played again, it loops as usual: the request was used up.
    rig.engine.play();
    rig.runUntil (rig.played + 3 * barSamples);
    CHECK (rig.engine.isPlaying());
}

TEST_CASE ("stopping at the section's end can be called off, and Stop clears it", "[engine][sections][setlist]")
{
    SynthRig rig;
    rig.publishNow (sectionSong (1));
    rig.engine.play();
    rig.runUntil (barSamples / 2);
    rig.engine.stopAtSectionEnd (true);
    rig.engine.stopAtSectionEnd (false);
    rig.runUntil (3 * barSamples);
    CHECK (rig.engine.isPlaying());

    rig.engine.stopAtSectionEnd (true);
    rig.engine.stop();
    rig.runUntil (rig.played + 256);
    CHECK_FALSE (rig.engine.stoppingAtSectionEnd());
    CHECK (rig.engine.sectionEndStops() == 0);  // a plain Stop doesn't count
}

// --- The session grid (phase 18) -------------------------------------------------------------------

TEST_CASE ("a track launched into another section's part plays it in time, then stops and follows again", "[engine][cells]")
{
    const int blockSize = GENERATE (64, 113, 128);
    CAPTURE (blockSize);
    SynthRig rig (blockSize);
    rig.publishNow (sectionSong (1));
    rig.engine.play();
    rig.runUntil (barSamples / 2);
    rig.engine.launchCell ("bass", "c", false);  // waits for a's next start: bar 2
    rig.runUntil (barSamples / 2 + 1024);
    CHECK (rig.engine.cellView (0).waiting);
    CHECK (rig.engine.cellView (0).waitingKey == sectionKey ("c"));
    rig.runUntil (3 * barSamples - 2000);
    CHECK (keysAtBars (rig.plugin, 3) == std::vector<int> { 40, 60, 60 });
    CHECK (rig.plugin.times (0x90, 60).front() == barSamples);  // on the exact sample
    CHECK (rig.engine.playingSectionKey() == sectionKey ("a"));  // the song didn't move
    const auto pinned = rig.engine.cellView (0);
    CHECK (pinned.pinned);
    CHECK_FALSE (pinned.waiting);
    CHECK (pinned.playing == sectionKey ("c"));

    rig.engine.stopCell ("bass", true);
    rig.runUntil (4 * barSamples - 2000);
    CHECK (keysAtBars (rig.plugin, 4)[3] == 0);  // stopped: silent
    CHECK (rig.engine.cellView (0).stopped);
    CHECK (rig.engine.cellView (0).playing == 0);

    rig.engine.launch ("b", true);  // a section launch puts every track back on the song
    rig.runUntil (5 * barSamples - 2000);
    CHECK (keysAtBars (rig.plugin, 5)[4] == 50);
    CHECK_FALSE (rig.engine.cellView (0).pinned);
    CHECK_FALSE (rig.engine.cellView (0).stopped);
}

TEST_CASE ("back to the song from the grid, and Stop forgets the grid", "[engine][cells]")
{
    SynthRig rig;
    rig.publishNow (sectionSong (1));
    rig.engine.play();
    rig.runUntil (barSamples / 2);
    rig.engine.launchCell ("bass", "b", true);
    rig.runUntil (2 * barSamples - 2000);
    rig.engine.launchCell ("bass", "", true);  // follow the song again
    rig.runUntil (3 * barSamples - 2000);
    CHECK (keysAtBars (rig.plugin, 3) == std::vector<int> { 40, 50, 40 });

    rig.engine.launchCell ("bass", "c", true);
    rig.runUntil (4 * barSamples - 2000);
    rig.engine.stop();
    rig.runUntil (4 * barSamples + 1024);
    rig.plugin.events.clear();
    const auto restart = rig.played;
    rig.engine.play();
    rig.runUntil (restart + barSamples / 2);
    bool heard40 = false;
    for (const auto& e : rig.plugin.notes (0x90))
        heard40 = heard40 || e.key == 40;
    CHECK (heard40);
    CHECK_FALSE (rig.engine.cellView (0).pinned);
}

TEST_CASE ("launching cells allocates nothing on the audio thread", "[engine][cells][realtime]")
{
    SynthRig rig;
    rig.publishNow (sectionSong (1));
    rig.engine.play();
    rig.runUntil (barSamples / 2);
    test::resetRealtimeViolations();
    rig.engine.launchCell ("bass", "c", true);
    rig.runUntil (2 * barSamples);
    rig.engine.stopCell ("bass", false);
    rig.runUntil (4 * barSamples);
    rig.engine.launchCell ("bass", "", true);
    rig.runUntil (5 * barSamples);
    CHECK_FALSE (test::realtimeViolations().any());
}

TEST_CASE ("a drum track launched into another section plays that section's steps", "[engine][cells]")
{
    for (const bool launched : { false, true })
    {
        CAPTURE (launched);
        SynthRig rig;
        Song s = songWith ({});
        Track kick;
        kick.id = "kick";
        kick.name = "Kick";
        kick.instrument = Instrument::kick;
        kick.volume = 0.8f;
        s.tracks = { kick };
        s.sections = { { "a", "A", 1 }, { "b", "B", 1 } };
        conform (s);
        s.tracks[0].parts[0].steps = {};
        s.tracks[0].parts[1].steps = patternFromSteps ({ 0 });  // only B has a kick
        rig.publishNow (s);
        if (launched)
            rig.engine.launchCell ("kick", "b", false);  // while stopped: from bar 1
        rig.engine.play();
        // The test plugin outputs a steady level; a kick shows as movement around it.
        float low = 1.0e9f, high = -1.0e9f;
        rig.runUntil (2048);
        while (rig.played < barSamples / 4)
        {
            rig.block();
            for (const float v : rig.left)
            {
                low = std::min (low, v);
                high = std::max (high, v);
            }
        }
        CHECK ((high - low > 0.05f) == launched);
    }
}
