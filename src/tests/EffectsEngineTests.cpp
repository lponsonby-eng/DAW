// The engine's effects (docs/phase16-effects.md): offline renders of songs, sample by sample.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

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

    Stereo render (int total, int blockSize = 128, const std::function<void (int)>& before = {})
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

Track drum (std::string id, Instrument instrument, std::vector<int> steps, float pan = 0.0f)
{
    Track t;
    t.id = id;
    t.name = id;
    t.instrument = instrument;
    t.volume = 0.5f;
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

Stereo play (const Song& song, int total, float filter = 0.0f)
{
    Rig rig;
    rig.setFilter (filter);
    rig.publishNow (song);
    rig.play();
    return rig.render (total);
}

float peak (const std::vector<float>& x, int from, int to)
{
    float p = 0.0f;
    for (int i = from; i < to; ++i)
        p = std::max (p, std::abs (x[static_cast<std::size_t> (i)]));
    return p;
}

double energy (const std::vector<float>& x, int from, int to)
{
    double e = 0.0;
    for (int i = from; i < to; ++i)
        e += static_cast<double> (x[static_cast<std::size_t> (i)]) * x[static_cast<std::size_t> (i)];
    return e;
}

std::vector<float> minus (const std::vector<float>& a, const std::vector<float>& b)
{
    std::vector<float> d (a.size());
    for (std::size_t i = 0; i < a.size(); ++i)
        d[i] = a[i] - b[i];
    return d;
}

int firstSound (const std::vector<float>& x, int from = 0)
{
    for (std::size_t i = static_cast<std::size_t> (from); i < x.size(); ++i)
        if (x[i] != 0.0f)
            return static_cast<int> (i);
    return -1;
}
} // namespace

TEST_CASE ("a song without sends sounds the same whatever its effect settings", "[effects]")
{
    auto plain = songWith ({ drum ("kick", Instrument::kick, { 0, 4, 8, 12 }), drum ("hat", Instrument::hat, { 2, 6, 10, 14 }) });
    auto tweaked = plain;
    tweaked.effects.reverbSize = 1.0f;
    tweaked.effects.delaySteps = 7;
    tweaked.effects.delayFeedback = 0.8f;

    Rig rig;
    rig.publishNow (tweaked);
    rig.play();
    const auto b = rig.render (barSamples * 2);
    CHECK_FALSE (rig.effectsRunning());
    CHECK (play (plain, barSamples * 2).left == b.left);
}

TEST_CASE ("the delay repeats a hit after exactly its time, each repeat quieter by the feedback", "[effects]")
{
    auto dry = songWith ({ drum ("kick", Instrument::kick, { 0 }) });
    auto wet = dry;
    wet.tracks[0].delay = 1.0f;
    wet.effects.delaySteps = 3;
    wet.effects.delayFeedback = 0.5f;

    const auto a = play (dry, barSamples);
    const auto b = play (wet, barSamples);
    const auto echo = minus (b.left, a.left);
    const int delayed = 3 * stepSamples;
    CHECK (firstSound (echo) == firstSound (a.left) + delayed);

    const float first = peak (echo, delayed, 2 * delayed);
    const float second = peak (echo, 2 * delayed, 3 * delayed);
    CHECK (first > 0.05f);
    CHECK (second / first == Catch::Approx (0.5).margin (0.03));
}

TEST_CASE ("the delay follows the tempo", "[effects]")
{
    auto dry = songWith ({ drum ("kick", Instrument::kick, { 0 }) });
    dry.bpm = 100;  // a 16th: 7200 samples
    auto wet = dry;
    wet.tracks[0].delay = 1.0f;
    wet.effects.delaySteps = 2;

    const auto a = play (dry, 48000);
    const auto echo = minus (play (wet, 48000).left, a.left);
    CHECK (firstSound (echo) == firstSound (a.left) + 2 * 7200);
}

TEST_CASE ("the reverb leaves a tail that dies away", "[effects]")
{
    auto dry = songWith ({ drum ("snare", Instrument::snare, { 0 }) });
    auto wet = dry;
    wet.tracks[0].reverb = 1.0f;

    const auto a = play (dry, barSamples);
    const auto tail = minus (play (wet, barSamples).left, a.left);
    const double early = energy (tail, 4800, 14400);
    const double late = energy (tail, 48000, 57600);
    CHECK (early > 1.0e-3);
    CHECK (late > 0.0);
    CHECK (late < early * 0.1);
}

TEST_CASE ("a bigger reverb rings longer", "[effects]")
{
    auto dry = songWith ({ drum ("snare", Instrument::snare, { 0 }) });
    const auto a = play (dry, barSamples);
    const auto tailFor = [&] (float size) {
        auto wet = dry;
        wet.tracks[0].reverb = 1.0f;
        wet.effects.reverbSize = size;
        const auto t = minus (play (wet, barSamples).left, a.left);
        return energy (t, 48000, 72000) / energy (t, 2400, 12000);
    };
    CHECK (tailFor (1.0f) > tailFor (0.0f) * 2.0);
}

TEST_CASE ("each kick ducks a ducked track, which swells back over the duck time", "[effects]")
{
    // The kick hard left, a pad of hats hard right: the right channel is the ducked track alone.
    std::vector<int> every (16);
    for (int i = 0; i < 16; ++i)
        every[static_cast<std::size_t> (i)] = i;
    auto plain = songWith ({ drum ("kick", Instrument::kick, { 0 }, -1.0f), drum ("hat", Instrument::hat, every, 1.0f) });
    auto ducked = plain;
    ducked.tracks[1].duck = 1.0f;
    ducked.effects.duckSteps = 2;

    const auto a = play (plain, barSamples * 2);
    const auto b = play (ducked, barSamples * 2);
    CHECK (a.left == b.left);  // the kick itself is never ducked

    // In the second bar (the duck amount has settled): gone at the bottom of the dip, recovering
    // a step later, back to full once the duck time is over.
    const auto gainAt = [&] (int from, int to) {
        return peak (b.right, barSamples + from, barSamples + to) / peak (a.right, barSamples + from, barSamples + to);
    };
    CHECK (gainAt (100, 200) < 0.05f);  // after the 2 ms attack
    const float recovering = gainAt (stepSamples, stepSamples + 1000);
    CHECK (recovering > 0.4f);
    CHECK (recovering < 0.9f);
    CHECK (gainAt (2 * stepSamples + 200, 3 * stepSamples) == Catch::Approx (1.0f).margin (1.0e-4));
}

TEST_CASE ("a muted kick doesn't duck anything", "[effects]")
{
    std::vector<int> every { 0, 1, 2, 3 };
    auto plain = songWith ({ drum ("kick", Instrument::kick, { 0 }), drum ("hat", Instrument::hat, every, 1.0f) });
    plain.tracks[0].mute = true;
    auto ducked = plain;
    ducked.tracks[1].duck = 1.0f;
    CHECK (play (plain, barSamples * 2).right == play (ducked, barSamples * 2).right);
}

TEST_CASE ("the master filter cuts highs one way and lows the other, and does nothing in the middle", "[effects]")
{
    const auto hats = songWith ({ drum ("hat", Instrument::hat, { 0, 4, 8, 12 }) });
    const auto kicks = songWith ({ drum ("kick", Instrument::kick, { 0, 4, 8, 12 }) });

    const auto open = play (hats, barSamples * 2);
    CHECK (play (hats, barSamples * 2, 0.0f).left == open.left);
    CHECK (energy (play (hats, barSamples * 2, -1.0f).left, barSamples, 2 * barSamples) < 0.01 * energy (open.left, barSamples, 2 * barSamples));

    const auto kickOpen = play (kicks, barSamples * 2);
    CHECK (energy (play (kicks, barSamples * 2, 1.0f).left, barSamples, 2 * barSamples) < 0.05 * energy (kickOpen.left, barSamples, 2 * barSamples));
}

TEST_CASE ("PANIC stops the effect tails", "[effects]")
{
    auto song = songWith ({ drum ("kick", Instrument::kick, { 0 }) });
    song.tracks[0].delay = 1.0f;
    song.tracks[0].reverb = 1.0f;

    Rig rig;
    rig.publishNow (song);
    rig.play();
    const auto out = rig.render (barSamples / 2, 128, [&] (int start) {
        if (start == 128 * 40)
            rig.panic();
        if (start == 128 * 80)
            rig.unmute();
    });
    CHECK (firstSound (out.left, 128 * 80) == -1);
}

TEST_CASE ("the effects stop running once nothing sends to them and their tails are over", "[effects]")
{
    auto song = songWith ({ drum ("kick", Instrument::kick, { 0 }) });
    song.tracks[0].reverb = 0.5f;
    Rig rig;
    rig.publishNow (song);
    rig.play();
    rig.render (barSamples);
    CHECK (rig.effectsRunning());

    song.tracks[0].reverb = 0.0f;
    rig.publishNow (song);
    rig.render (barSamples);
    CHECK (rig.effectsRunning());  // the tail rings on
    rig.render (static_cast<int> (rate) * 9);
    CHECK_FALSE (rig.effectsRunning());
}

TEST_CASE ("the effects run without allocating or locking", "[effects][realtime]")
{
    auto song = songWith ({ drum ("kick", Instrument::kick, { 0, 4, 8, 12 }), drum ("hat", Instrument::hat, { 2, 6, 10, 14 }) });
    song.tracks[0].reverb = 0.4f;
    song.tracks[0].delay = 0.3f;
    song.tracks[1].duck = 1.0f;
    song.tracks[1].delay = 0.6f;
    Rig rig;
    rig.publishNow (song);
    rig.play();
    rig.render (1024);
    test::resetRealtimeViolations();
    int n = 0;
    rig.render (48000 * 4, 128, [&] (int start) {
        if (start % 12800 == 0)
            rig.setFilter (static_cast<float> ((n++ % 5) - 2) * 0.4f);
    });
    CHECK_FALSE (test::realtimeViolations().any());
}
