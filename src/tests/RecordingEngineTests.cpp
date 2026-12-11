// The engine's side of recording (docs/phase10-note-recording.md): key stamps and the count-in.

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "RealtimeGuard.h"
#include "commands/Command.h"
#include "engine/Engine.h"

#include <array>
#include <cmath>
#include <memory>
#include <vector>

using namespace livedaw;
using namespace livedaw::commands;

namespace
{
constexpr double rate = 48000.0;
constexpr int stepSamples = 6000;  // a 16th at 120 BPM
constexpr int barSamples = 16 * stepSamples;

struct Rig : Engine
{
    int blockSize;
    std::int64_t played = 0;
    std::vector<float> out;  // left channel, everything rendered

    explicit Rig (int bs = 100) : blockSize (bs) { prepare (rate, bs); }

    void publish (Song s) { conform (s); songs().publishNow (std::make_shared<const Song> (std::move (s))); }
    void block()
    {
        std::vector<float> l (static_cast<std::size_t> (blockSize)), r (l);
        std::array<float*, 2> ch { l.data(), r.data() };
        process (ch.data(), 2, blockSize);
        out.insert (out.end(), l.begin(), l.end());
        played += blockSize;
        songs().collect();
    }
    void runUntil (std::int64_t sample)
    {
        while (played < sample)
            block();
    }
    void key (bool down, int note = 45, int velocity = 90)
    {
        const std::uint8_t m[] = { static_cast<std::uint8_t> (down ? 0x90 : 0x80), static_cast<std::uint8_t> (note), static_cast<std::uint8_t> (down ? velocity : 0) };
        pushMidi (m, 3);
    }
    std::vector<KeyStamp> stamps()
    {
        std::vector<KeyStamp> all;
        KeyStamp k;
        while (popKeyStamp (k))
            all.push_back (k);
        return all;
    }
};

Song songWith (std::vector<Track> tracks, bool metronome = false)
{
    Song s;
    s.bpm = 120;
    s.masterVolume = 1.0f;
    s.metronome = metronome;
    s.tracks = std::move (tracks);
    return s;
}

Track kick()
{
    Track t;
    t.id = "kick";
    t.name = "Kick";
    t.instrument = Instrument::kick;
    t.volume = 1.0f;
    t.parts[0].steps = patternFromSteps ({ 1 });
    return t;
}

std::int64_t firstSound (const std::vector<float>& v, std::int64_t from = 0)
{
    for (auto i = static_cast<std::size_t> (from); i < v.size(); ++i)
        if (std::abs (v[i]) > 1e-6f)
            return static_cast<std::int64_t> (i);
    return -1;
}
}

TEST_CASE ("keys are stamped with the song position at the start of their block", "[engine][recording]")
{
    Rig rig;
    rig.publish (songWith ({}));
    rig.setRecording (true);
    rig.play();
    rig.runUntil (3 * stepSamples);  // 180 blocks of 100
    rig.key (true, 45, 90);
    rig.block();
    rig.runUntil (5 * stepSamples + 3000);
    rig.key (false, 45);
    rig.block();
    rig.runUntil (barSamples + 2 * stepSamples);  // the second pass of a 1-bar pattern
    rig.key (true, 47, 64);
    rig.block();
    const auto s = rig.stamps();
    REQUIRE (s.size() == 3);
    CHECK (s[0].position == 3.0);
    CHECK (s[0].down);
    CHECK (s[0].key == 45);
    CHECK (s[0].velocity == 90);
    CHECK (s[1].position == 5.5);
    CHECK_FALSE (s[1].down);
    CHECK (s[2].position == 18.0);  // 16ths from bar 1: the recorder folds it into the pattern
}

TEST_CASE ("the record latency is taken off every stamp", "[engine][recording]")
{
    Rig rig;
    rig.publish (songWith ({}));
    rig.setRecording (true);
    rig.setRecordLatency (1500);  // a quarter of a 16th at 120 BPM
    rig.play();
    rig.runUntil (4 * stepSamples);
    rig.key (true);
    rig.block();
    const auto s = rig.stamps();
    REQUIRE (s.size() == 1);
    CHECK (s[0].position == 3.75);
    CHECK (std::abs (rig.recordPosition() - (4.0 + 100.0 / stepSamples - 0.25)) < 1e-9);
}

TEST_CASE ("no stamps unless recording, playing and not muted", "[engine][recording]")
{
    Rig rig;
    rig.publish (songWith ({}));
    rig.key (true);  // stopped, not recording
    rig.block();
    rig.setRecording (true);
    rig.key (true);  // recording, but stopped
    rig.block();
    rig.play();
    rig.setRecording (false);
    rig.runUntil (1000);
    rig.key (true);  // playing, not recording
    rig.block();
    rig.setRecording (true);
    rig.panic();
    rig.block();
    rig.key (true);  // muted after PANIC
    rig.block();
    CHECK (rig.stamps().empty());
    const std::uint8_t cc[] = { 0xb0, 1, 64 };  // and a CC is never a key
    rig.unmute();
    rig.play();
    rig.runUntil (rig.played + 1000);
    rig.pushMidi (cc, 3);
    rig.block();
    CHECK (rig.stamps().empty());
}

TEST_CASE ("count-in: one bar of clicks only, then bar 1 exactly where play would start it", "[engine][recording]")
{
    const int blockSize = GENERATE (100, 113, 128);
    CAPTURE (blockSize);

    Rig plain (blockSize);
    plain.publish (songWith ({ kick() }));
    plain.play();
    plain.runUntil (barSamples);

    Rig counted (blockSize);
    counted.publish (songWith ({ kick() }));
    counted.playWithCountIn();
    counted.block();
    CHECK (counted.isCountingIn());
    CHECK (counted.currentBar() == 0);
    counted.runUntil (barSamples + barSamples / 2);
    CHECK_FALSE (counted.isCountingIn());
    CHECK (counted.currentBar() == 1);

    // Bar 0: clicks on the beats, even with the metronome off; no kick.
    CHECK (firstSound (counted.out) == 0);
    const std::vector<float> beat0 (counted.out.begin(), counted.out.begin() + 2000);
    const std::vector<float> plainBeat0 (plain.out.begin(), plain.out.begin() + 2000);
    CHECK (beat0 != plainBeat0);  // a click, not the kick
    CHECK (firstSound (counted.out, 2000) == 4 * stepSamples);  // the next beat's click
    // Bar 1 sounds exactly like a plain play's bar 1, a bar later.
    for (int i = 970; i < barSamples / 2; i += 97)  // after the plain render's song-volume ramp
        REQUIRE (counted.out[static_cast<std::size_t> (barSamples + i)] == plain.out[static_cast<std::size_t> (i)]);
}

TEST_CASE ("keys in the count-in are stamped before bar 1", "[engine][recording]")
{
    Rig rig;
    rig.publish (songWith ({}));
    rig.setRecording (true);
    rig.playWithCountIn();
    rig.runUntil (15 * stepSamples);
    rig.key (true);
    rig.block();
    rig.runUntil (barSamples + stepSamples);
    rig.key (false);
    rig.block();
    const auto s = rig.stamps();
    REQUIRE (s.size() == 2);
    CHECK (s[0].position == -1.0);
    CHECK (s[1].position == 1.0);
}

TEST_CASE ("stamping keys is real-time safe", "[engine][recording][realtime]")
{
    Rig rig;
    rig.publish (songWith ({ kick() }));
    rig.setRecording (true);
    rig.playWithCountIn();
    rig.runUntil (1000);
    test::resetRealtimeViolations();
    for (int i = 0; i < 2000; ++i)  // more than the stamp queue holds: the rest are dropped, counted
    {
        rig.key (i % 2 == 0, 40 + i % 30);
        if (i % 50 == 0)
            rig.block();
    }
    rig.runUntil (2 * barSamples);
    const auto v = test::realtimeViolations();
    CHECK (v.allocations == 0);
    CHECK (v.deallocations == 0);
    CHECK (v.locks == 0);
    CHECK (rig.stamps().size() + rig.droppedKeyStamps() > 0);
}
