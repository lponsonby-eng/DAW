// The cue output and the show recording's feed (docs/phase17b-cue-and-recording.md).

#include <catch2/catch_test_macros.hpp>

#include "RealtimeGuard.h"
#include "commands/Command.h"
#include "engine/Engine.h"
#include "record/RecordRing.h"

#include <array>
#include <cmath>
#include <memory>
#include <vector>

using namespace livedaw;
using namespace livedaw::commands;

namespace
{
constexpr double rate = 48000.0;
constexpr int beatSamples = 24000;  // 120 BPM
constexpr int barSamples = 4 * beatSamples;

struct Four
{
    std::array<std::vector<float>, 4> ch;
};

struct Rig : Engine
{
    Rig() { prepare (rate, 1024); }

    void publishNow (Song s) { conform (s); songs().publishNow (std::make_shared<const Song> (std::move (s))); }

    Four render (int total, int channels = 4, int blockSize = 128)
    {
        Four out;
        std::array<std::vector<float>, 4> buf;
        for (auto& b : buf)
            b.assign (static_cast<std::size_t> (blockSize), 0.0f);
        for (int start = 0; start < total; start += blockSize)
        {
            const int n = std::min (blockSize, total - start);
            std::array<float*, 4> ptrs { buf[0].data(), buf[1].data(), buf[2].data(), buf[3].data() };
            process (ptrs.data(), channels, n);
            for (int c = 0; c < channels; ++c)
                out.ch[static_cast<std::size_t> (c)].insert (out.ch[static_cast<std::size_t> (c)].end(), buf[static_cast<std::size_t> (c)].begin(),
                                                             buf[static_cast<std::size_t> (c)].begin() + n);
            songs().collect();
        }
        return out;
    }
};

Track kick()
{
    Track t;
    t.id = "kick";
    t.name = "Kick";
    t.instrument = Instrument::kick;
    t.volume = 0.5f;
    t.parts[0].steps = patternFromSteps ({ 2, 6, 10, 14 });  // off the beat, so clicks and kicks don't overlap
    return t;
}

Song song (bool metronome)
{
    Song s;
    s.bpm = 120;
    s.masterVolume = 1.0f;
    s.metronome = metronome;
    s.tracks = { kick() };
    return s;
}

float peak (const std::vector<float>& x, int from, int to)
{
    float p = 0.0f;
    for (int i = from; i < to && i < static_cast<int> (x.size()); ++i)
        p = std::max (p, std::abs (x[static_cast<std::size_t> (i)]));
    return p;
}
} // namespace

TEST_CASE ("without a cue the outputs are as before, the click on every pair", "[cue]")
{
    Rig plain, offCue;
    offCue.setCue (-1, 0.5f, 1.0f);
    for (auto* r : { &plain, &offCue })
    {
        r->publishNow (song (true));
        r->play();
    }
    const auto a = plain.render (barSamples), b = offCue.render (barSamples);
    CHECK (a.ch == b.ch);
    CHECK (a.ch[0] == a.ch[2]);
    CHECK (peak (a.ch[0], 0, 1000) > 0.1f);  // the click on beat 1, on the main outputs
    CHECK_FALSE (offCue.cueActive());
}

TEST_CASE ("with a cue the click plays only in the in-ears", "[cue]")
{
    Rig rig;
    rig.setCue (2, 0.5f, 1.0f);
    rig.publishNow (song (true));
    rig.play();
    const auto out = rig.render (barSamples);
    CHECK (rig.cueActive());
    // Beat 1 (no kick there): silence on the main outputs, the click on the cue.
    CHECK (peak (out.ch[0], 0, 1400) == 0.0f);
    CHECK (peak (out.ch[1], 0, 1400) == 0.0f);
    CHECK (peak (out.ch[2], 0, 1400) > 0.1f);
    CHECK (peak (out.ch[3], 0, 1400) > 0.1f);
    // The kick (step 2) on both, the cue at half level.
    const int kickAt = 2 * 6000;
    const float main = peak (out.ch[0], kickAt, kickAt + 2000);
    REQUIRE (main > 0.05f);
    for (int i = kickAt; i < kickAt + 2000; ++i)
        REQUIRE (std::abs (out.ch[2][static_cast<std::size_t> (i)] - 0.5f * out.ch[0][static_cast<std::size_t> (i)]) < 1e-6f);
}

TEST_CASE ("the cue's levels: no song, a loud click, and never past -1 dBFS", "[cue]")
{
    Rig quiet, loud;
    quiet.setCue (2, 0.0f, 1.0f);
    loud.setCue (2, 1.0f, 2.0f);
    for (auto* r : { &quiet, &loud })
    {
        r->publishNow (song (true));
        r->play();
    }
    const auto q = quiet.render (barSamples), l = loud.render (barSamples);
    CHECK (peak (q.ch[2], 2 * 6000, 2 * 6000 + 2000) == 0.0f);  // no kick in the cue
    CHECK (peak (l.ch[2], 0, 1400) > 1.5f * peak (q.ch[2], 0, 1400));
    for (const auto* out : { &q, &l })
        for (int c = 0; c < 4; ++c)
            CHECK (peak (out->ch[static_cast<std::size_t> (c)], 0, barSamples) <= 0.8912510f);
}

TEST_CASE ("the count-in clicks go to the cue only", "[cue]")
{
    Rig rig;
    rig.setCue (2, 0.5f, 1.0f);
    rig.publishNow (song (false));
    rig.playWithCountIn();
    const auto out = rig.render (barSamples + barSamples / 2);
    CHECK (peak (out.ch[0], 0, barSamples) == 0.0f);  // the count-in bar: nothing on the PA
    CHECK (peak (out.ch[2], 0, 1400) > 0.1f);
    CHECK (peak (out.ch[2], beatSamples, beatSamples + 1400) > 0.1f);
    CHECK (peak (out.ch[0], barSamples, barSamples + barSamples / 2) > 0.05f);  // then the song
}

TEST_CASE ("a cue pair the device doesn't have keeps the click on the main outputs", "[cue]")
{
    Rig rig;
    rig.setCue (2, 0.5f, 1.0f);
    rig.publishNow (song (true));
    rig.play();
    const auto out = rig.render (beatSamples, 2);  // a two-output device
    CHECK_FALSE (rig.cueActive());
    CHECK (peak (out.ch[0], 0, 1400) > 0.1f);
}

TEST_CASE ("PANIC silences the cue too", "[cue]")
{
    Rig rig;
    rig.setCue (2, 1.0f, 1.0f);
    rig.publishNow (song (true));
    rig.play();
    rig.render (beatSamples - 256);
    rig.panic();
    const auto out = rig.render (beatSamples + 2000);
    for (int c = 0; c < 4; ++c)
        CHECK (peak (out.ch[static_cast<std::size_t> (c)], 256, beatSamples + 2000) == 0.0f);
}

TEST_CASE ("the show recording gets exactly the main outputs", "[cue]")
{
    record::RecordRing ring (barSamples * 2);
    Rig rig;
    rig.setRecordRing (&ring);
    rig.setCue (2, 0.5f, 1.0f);
    rig.publishNow (song (true));
    rig.play();
    rig.render (1000);  // not armed: nothing taken
    CHECK (ring.waiting() == 0);
    ring.arm (true);
    const auto out = rig.render (barSamples);
    REQUIRE (ring.waiting() == barSamples);
    std::vector<float> got (2 * barSamples);
    REQUIRE (ring.pop (got.data(), barSamples) == barSamples);
    bool same = true;
    for (int i = 0; i < barSamples; ++i)
        same = same && got[2 * static_cast<std::size_t> (i)] == out.ch[0][static_cast<std::size_t> (i)]
               && got[2 * static_cast<std::size_t> (i) + 1] == out.ch[1][static_cast<std::size_t> (i)];
    CHECK (same);  // the PA's mix, without the cue's click
    rig.setRecordRing (nullptr);
}

TEST_CASE ("the cue and the recording feed are real-time safe", "[cue][realtime]")
{
    record::RecordRing ring (barSamples);
    ring.arm (true);
    Rig rig;
    rig.setRecordRing (&ring);
    rig.setCue (2, 0.5f, 1.0f);
    rig.publishNow (song (true));
    rig.play();
    rig.render (512);
    test::resetRealtimeViolations();
    rig.render (barSamples * 3);  // the ring fills up and drops: still nothing unsafe
    CHECK_FALSE (test::realtimeViolations().any());
    CHECK (ring.dropped() > 0);
    rig.setRecordRing (nullptr);
}
