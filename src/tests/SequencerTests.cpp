// Offline renders of songs, compared sample by sample.

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "RealtimeGuard.h"
#include "commands/Command.h"
#include "engine/Engine.h"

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
constexpr int stepSamples = 6000;  // a 16th note at 120 BPM
constexpr int barSamples = 16 * stepSamples;

struct Stereo
{
    std::vector<float> left, right;
};

struct Rig : Engine
{
    Rig() { prepare (rate, 1024); }

    void publishNow (Song s) { conform (s); songs().publishNow (std::make_shared<const Song> (std::move (s))); }
    void publishAtBar (Song s) { conform (s); songs().publishAtBar (std::make_shared<const Song> (std::move (s))); }

    Stereo render (int total, int blockSize, const std::function<void (int)>& before = {})
    {
        Stereo out;
        std::vector<float> l (static_cast<std::size_t> (blockSize)), r (l);
        for (int start = 0; start < total; start += blockSize)
        {
            if (before)
                before (start);
            const int n = std::min (blockSize, total - start);
            std::array<float*, 2> ch { l.data(), r.data() };
            process (ch.data(), 2, n);
            out.left.insert (out.left.end(), l.begin(), l.begin() + n);
            out.right.insert (out.right.end(), r.begin(), r.begin() + n);
            songs().collect();
        }
        return out;
    }
};

Track drum (std::string id, Instrument instrument, std::vector<int> steps, float volume = 1.0f, float pan = 0.0f)
{
    Track t;
    t.id = id;
    t.name = id;
    t.instrument = instrument;
    t.volume = volume;
    t.pan = pan;
    t.parts[0].steps = patternFromSteps (steps);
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

Stereo play (const Song& song, int total, int blockSize = 128)
{
    Rig rig;
    rig.publishNow (song);
    rig.play();
    return rig.render (total, blockSize);
}

/** Samples where a hit starts: sound after at least 16 samples of exact silence. */
std::vector<int> onsets (const std::vector<float>& x)
{
    std::vector<int> found;
    int silent = 16;
    for (std::size_t i = 0; i < x.size(); ++i)
    {
        if (x[i] == 0.0f)
            ++silent;
        else
        {
            if (silent >= 16)
                found.push_back (static_cast<int> (i));
            silent = 0;
        }
    }
    return found;
}

float peak (const std::vector<float>& x)
{
    float p = 0.0f;
    for (auto s : x)
        p = std::max (p, std::abs (s));
    return p;
}
}

TEST_CASE ("drum hits start on the exact step sample", "[sequencer]")
{
    const int blockSize = GENERATE (64, 113, 128, 1024);
    CAPTURE (blockSize);
    const auto kick = play (songWith ({ drum ("kick", Instrument::kick, { 0, 4, 8, 12 }) }), 2 * barSamples, blockSize);
    CHECK (onsets (kick.left) == std::vector<int> { 0, 24000, 48000, 72000, 96000, 120000, 144000, 168000 });

    const auto hat = play (songWith ({ drum ("hat", Instrument::hat, { 1, 3, 14 }) }), barSamples, blockSize);
    CHECK (onsets (hat.left) == std::vector<int> { 6000, 18000, 84000 });
}

TEST_CASE ("a render is bit-identical at every block size", "[sequencer]")
{
    auto song = defaultSong();
    song.bpm = 123.45;
    const auto reference = play (song, 2 * barSamples, 128);
    REQUIRE (peak (reference.left) > 0.1f);
    const int blockSize = GENERATE (32, 64, 100, 113, 480, 1024);
    CAPTURE (blockSize);
    const auto other = play (song, 2 * barSamples, blockSize);
    CHECK (other.left == reference.left);
    CHECK (other.right == reference.right);
}

TEST_CASE ("pan: hard left leaves the right channel exactly silent, centre is equal power", "[mixer]")
{
    // At half volume, so the master limiter (-1 dBFS) stays out of it: this checks the pan law.
    const auto left = play (songWith ({ drum ("kick", Instrument::kick, { 0 }, 0.5f, -1.0f) }), stepSamples);
    CHECK (peak (left.left) > 0.25f);
    CHECK (peak (left.right) == 0.0f);

    const auto centre = play (songWith ({ drum ("kick", Instrument::kick, { 0 }, 0.5f, 0.0f) }), stepSamples);
    CHECK (centre.left == centre.right);
    CHECK (std::abs (peak (centre.left) / peak (left.left) - std::sqrt (0.5f)) < 1e-5f);
}

TEST_CASE ("volume scales the output exactly", "[mixer]")
{
    const auto full = play (songWith ({ drum ("snare", Instrument::snare, { 0, 4 }, 1.0f) }), barSamples);
    const auto half = play (songWith ({ drum ("snare", Instrument::snare, { 0, 4 }, 0.5f) }), barSamples);
    for (std::size_t i = 0; i < full.left.size(); ++i)
        REQUIRE (half.left[i] == 0.5f * full.left[i]);

    auto quieter = songWith ({ drum ("snare", Instrument::snare, { 0, 4 }, 1.0f) });
    quieter.masterVolume = 0.5f;
    CHECK (play (quieter, barSamples).left == half.left);
}

TEST_CASE ("solo plays only soloed tracks; mute silences; solo of a muted track stays silent", "[mixer]")
{
    auto song = songWith ({ drum ("kick", Instrument::kick, { 0, 8 }), drum ("snare", Instrument::snare, { 4, 12 }),
                            drum ("hat", Instrument::hat, { 2, 6, 10, 14 }) });
    auto soloSnare = song;
    soloSnare.tracks[1].solo = true;
    auto muteOthers = song;
    muteOthers.tracks[0].mute = true;
    muteOthers.tracks[2].mute = true;
    CHECK (play (soloSnare, barSamples).left == play (muteOthers, barSamples).left);

    auto allMuted = song;
    for (auto& t : allMuted.tracks)
        t.mute = true;
    CHECK (peak (play (allMuted, barSamples).left) == 0.0f);

    auto soloMuted = song;
    soloMuted.tracks[1].solo = true;
    soloMuted.tracks[1].mute = true;
    CHECK (peak (play (soloMuted, barSamples).left) == 0.0f);
}

TEST_CASE ("a pattern edit queued for the next bar lands on its downbeat", "[sequencer]")
{
    Rig rig;
    auto song = songWith ({ drum ("kick", Instrument::kick, { 0, 4, 8, 12 }) });
    rig.publishNow (song);
    rig.play();
    auto edited = apply (song, SetSteps { "kick", patternFromSteps ({ 2 }) });
    const auto out = rig.render (2 * barSamples, 113, [&] (int start) {
        if (start == 113 * 100)
            rig.publishAtBar (edited);
    });
    CHECK (onsets (out.left) == std::vector<int> { 0, 24000, 48000, 72000, barSamples + 2 * stepSamples });
}

TEST_CASE ("reordering tracks while playing doesn't cut sounds off", "[sequencer]")
{
    auto song = songWith ({ drum ("kick", Instrument::kick, { 0 }, 1.0f, -1.0f), drum ("snare", Instrument::snare, { 0 }, 1.0f, 1.0f) });
    auto reordered = song;
    std::swap (reordered.tracks[0], reordered.tracks[1]);

    const auto steady = play (song, stepSamples);
    Rig rig;
    rig.publishNow (song);
    rig.play();
    const auto moved = rig.render (stepSamples, 128, [&] (int start) {
        if (start == 1280)
            rig.publishNow (reordered);  // mid-hit
    });
    // Each track keeps its own channel, so the result is bit-identical despite the new order.
    CHECK (moved.left == steady.left);
    CHECK (moved.right == steady.right);
}

TEST_CASE ("a fader move ramps instead of jumping", "[mixer]")
{
    Rig rig;
    auto song = songWith ({ drum ("kick", Instrument::kick, { 0 }) });
    rig.publishNow (song);
    rig.play();
    auto silent = song;
    silent.tracks[0].volume = 0.0f;
    const auto out = rig.render (4096, 128, [&] (int start) {
        if (start == 1024)
            rig.publishNow (silent);
    });
    CHECK (peak ({ out.left.begin() + 1024 + 96, out.left.end() }) == 0.0f);    // gone within 2 ms
    CHECK (peak ({ out.left.begin() + 1024, out.left.begin() + 1030 }) > 0.0f);  // not cut at once
}

TEST_CASE ("tracks added and removed while playing: real-time safe", "[sequencer][realtime]")
{
    Rig rig;
    auto song = defaultSong();
    rig.publishNow (song);
    rig.play();
    test::resetRealtimeViolations();
    int n = 0;
    rig.render (48000 * 10, 128, [&] (int start) {
        if (start % 12800 == 0)
        {
            Track t = drum ("t" + std::to_string (n++), static_cast<Instrument> (n % 3), { n % 16 });
            song = apply (song, AddTrack { t });
            if (song.tracks.size() > 10)
                song = apply (song, RemoveTrack { song.tracks[1].id });
            if (n % 2 == 0)
                rig.publishAtBar (song);
            else
                rig.publishNow (song);
        }
    });
    CHECK_FALSE (test::realtimeViolations().any());
}
