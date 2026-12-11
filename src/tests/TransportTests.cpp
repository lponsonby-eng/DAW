// Sample-level tests: queued edits land exactly on the downbeat.

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "RealtimeGuard.h"
#include "commands/Song.h"
#include "engine/Engine.h"

#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

using namespace livedaw;
using commands::Song;

namespace
{
constexpr double rate = 48000.0;

struct Rig : Engine
{
    Rig() { prepare (rate, 1024); }

    void publishNow (Song s) { conform (s); songs().publishNow (std::make_shared<const Song> (std::move (s))); }
    void publishAtBar (Song s) { conform (s); songs().publishAtBar (std::make_shared<const Song> (std::move (s))); }

    /** Renders `total` samples in blocks of `blockSize`; `before` runs ahead of each block with the
        index of the block's first sample, like the message thread doing things between callbacks. */
    std::vector<float> render (int total, int blockSize, const std::function<void (int)>& before = {})
    {
        std::vector<float> out;
        out.reserve (static_cast<std::size_t> (total));
        std::vector<float> l (static_cast<std::size_t> (blockSize)), r (l);
        for (int start = 0; start < total; start += blockSize)
        {
            if (before)
                before (start);
            const int n = std::min (blockSize, total - start);
            std::array<float*, 2> ch { l.data(), r.data() };
            process (ch.data(), 2, n);
            out.insert (out.end(), l.begin(), l.begin() + n);
        }
        return out;
    }
};

Song metronomeSong (double bpm, bool on)
{
    Song s;
    s.bpm = bpm;
    s.metronome = on;
    s.masterVolume = 1.0f;
    return s;
}

/** Samples where a click starts: sound after exact silence. */
std::vector<int> onsets (const std::vector<float>& x)
{
    std::vector<int> found;
    for (std::size_t i = 0; i < x.size(); ++i)
        if (x[i] != 0.0f && (i == 0 || x[i - 1] == 0.0f))
            found.push_back (static_cast<int> (i));
    return found;
}

/** The first sample at or after `beats`, at a steady tempo: the exact definition of the beat grid. */
int sampleOfBeat (double bpm, long beats)
{
    const long long perSample = std::llround (bpm * 100.0);
    const long long target = beats * 6000LL * static_cast<long long> (rate);
    return static_cast<int> ((target + perSample - 1) / perSample);
}
}

TEST_CASE ("the metronome clicks on every beat", "[transport]")
{
    const int blockSize = GENERATE (64, 100, 128, 113, 1024);
    Rig rig;
    rig.publishNow (metronomeSong (120, true));
    rig.play();
    const auto clicks = onsets (rig.render (24000 * 9, blockSize));
    REQUIRE (clicks.size() == 9);
    for (int b = 0; b < 9; ++b)
        CHECK (clicks[static_cast<std::size_t> (b)] == b * 24000);
}

TEST_CASE ("a queued 'metronome on' lands exactly on the next downbeat", "[transport]")
{
    const int blockSize = GENERATE (64, 100, 113, 128, 480, 1024);
    CAPTURE (blockSize);
    Rig rig;
    rig.publishNow (metronomeSong (120, false));
    rig.play();
    const auto out = rig.render (96000 + 30000, blockSize, [&] (int start) {
        if (start <= 10000 && start + blockSize > 10000)  // queued during bar 1
            rig.publishAtBar (metronomeSong (120, true));
    });
    const auto clicks = onsets (out);
    REQUIRE_FALSE (clicks.empty());
    CHECK (clicks.front() == 96000);  // bar 2, first sample
    CHECK (clicks.size() == 2);       // 96000 and 120000
    CHECK (rig.songs().appliedBarSeq() > 0);
}

TEST_CASE ("a queued tempo change starts on the downbeat", "[transport]")
{
    const int blockSize = GENERATE (100, 128);
    Rig rig;
    rig.publishNow (metronomeSong (120, true));
    rig.play();
    const auto out = rig.render (96000 + 4 * 32000 + 10, blockSize, [&] (int start) {
        if (start == blockSize)  // queued once bar 1 has started, so it waits for bar 2
            rig.publishAtBar (metronomeSong (90, true));
    });
    const std::vector<int> expected { 0, 24000, 48000, 72000,                         // bar 1 at 120
                                      96000, 128000, 160000, 192000, 224000 };        // bar 2 at 90
    CHECK (onsets (out) == expected);
}

TEST_CASE ("a queued edit made on the very first block still waits for a bar line", "[transport]")
{
    Rig rig;
    rig.publishNow (metronomeSong (120, false));
    rig.play();
    rig.render (128, 128);  // bar 1 has started
    rig.publishAtBar (metronomeSong (120, true));
    const auto clicks = onsets (rig.render (96000, 128));
    REQUIRE_FALSE (clicks.empty());
    CHECK (clicks.front() == 96000 - 128);
}

TEST_CASE ("odd tempos stay on the exact beat grid with no drift", "[transport]")
{
    const double bpm = GENERATE (123.45, 97.3, 174.99);
    CAPTURE (bpm);
    Rig rig;
    rig.publishNow (metronomeSong (bpm, true));
    rig.play();
    const int beats = 80;  // 20 bars
    const auto clicks = onsets (rig.render (sampleOfBeat (bpm, beats) + 10, 128));
    REQUIRE (clicks.size() == static_cast<std::size_t> (beats + 1));
    for (int b = 0; b <= beats; ++b)
        CHECK (clicks[static_cast<std::size_t> (b)] == sampleOfBeat (bpm, b));
    // And that grid matches real time: beat 80 is within a sample of 80 beats' worth of seconds.
    CHECK (std::abs (clicks.back() - beats * 60.0 / bpm * rate) < 1.0);
}

TEST_CASE ("an edit published now applies at the next block, without waiting for a bar", "[transport]")
{
    Rig rig;
    rig.publishNow (metronomeSong (120, false));
    rig.play();
    const auto out = rig.render (48000, 128, [&] (int start) {
        if (start == 12800)
            rig.publishNow (metronomeSong (120, true));
    });
    CHECK (onsets (out) == std::vector<int> { 24000 });  // the next beat, not the next bar
}

TEST_CASE ("pressing play is a bar line: an edit queued while stopped lands on the first sample", "[transport]")
{
    Rig rig;
    rig.publishNow (metronomeSong (120, false));
    rig.publishAtBar (metronomeSong (120, true));
    rig.play();
    CHECK (onsets (rig.render (1000, 128)) == std::vector<int> { 0 });
}

TEST_CASE ("PANIC stops the transport and the click", "[transport]")
{
    Rig rig;
    rig.publishNow (metronomeSong (120, true));
    rig.play();
    rig.render (1000, 128);
    CHECK (rig.isPlaying());
    rig.panic();
    const auto out = rig.render (48000, 128);
    CHECK_FALSE (rig.isPlaying());
    for (std::size_t i = 128; i < out.size(); ++i)
        REQUIRE (out[i] == 0.0f);
}

TEST_CASE ("transport and song changes are real-time safe", "[transport][realtime]")
{
    Rig rig;
    rig.publishNow (metronomeSong (120, true));
    rig.play();
    test::resetRealtimeViolations();
    rig.render (48000 * 20, 128, [&] (int start) {
        if (start % 9600 == 0)
            rig.publishAtBar (metronomeSong (100.0 + (start / 9600) % 40, true));
        if (start % 20000 == 0)
            rig.publishNow (metronomeSong (120, start % 40000 == 0));
        rig.songs().collect();
    });
    CHECK_FALSE (test::realtimeViolations().any());
    CHECK (rig.barCount() >= 9);  // about 20 s at 100-140 BPM
}

TEST_CASE ("the current bar counts from 1 at play, as clip bars do, and is 0 when stopped", "[transport]")
{
    Rig rig;
    rig.publishNow (metronomeSong (120.0, false));  // 2 s a bar at 120 BPM
    CHECK (rig.currentBar() == 0);
    rig.play();
    rig.render (1024, 1024);
    CHECK (rig.currentBar() == 1);
    rig.render (96000, 1024);
    CHECK (rig.currentBar() == 2);
    rig.stop();
    rig.render (1024, 1024);
    CHECK (rig.currentBar() == 0);
    rig.play();
    rig.render (1024, 1024);
    CHECK (rig.currentBar() == 1);
}
