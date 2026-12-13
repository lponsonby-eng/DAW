// Audio clips on the bar clock, rendered offline and compared sample by sample.

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "RealtimeGuard.h"
#include "commands/Command.h"
#include "engine/Engine.h"

#include <array>
#include <functional>
#include <memory>
#include <vector>

using namespace livedaw;
using namespace livedaw::commands;

namespace
{
constexpr double rate = 48000.0;
constexpr int barSamples = 96000;  // 4 beats at 120 BPM
constexpr int fade = 96;           // Engine::fadeSeconds at 48 kHz

struct Stereo
{
    std::vector<float> left, right;
};

struct Rig : Engine
{
    Rig() { prepare (rate, 1024); }

    void publish (Song s) { conform (s); songs().publishNow (std::make_shared<const Song> (std::move (s))); }
    void publishAtBar (Song s) { conform (s); songs().publishAtBar (std::make_shared<const Song> (std::move (s))); }
    void publish (ClipBank b) { clipBanks().publishNow (std::make_shared<const ClipBank> (std::move (b))); }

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
            clipBanks().collect();
        }
        return out;
    }
};

/** Audio whose every sample is distinct and non-zero, so positions can be read back. */
std::shared_ptr<const DecodedAudio> ramp (int length, bool stereo = false)
{
    auto a = std::make_shared<DecodedAudio>();
    for (int i = 0; i < length; ++i)
    {
        a->left.push_back (0.1f + 0.5f * static_cast<float> (i) / static_cast<float> (length));
        if (stereo)
            a->right.push_back (-a->left.back());
    }
    return a;
}

ClipBank bankWith (std::vector<std::pair<std::string, std::shared_ptr<const DecodedAudio>>> files, double sampleRate = rate)
{
    ClipBank b;
    b.sampleRate = sampleRate;
    for (auto& [file, audio] : files)
        b.entries.emplace_back (clipFileHash (file), audio);
    return b;
}

Song audioSong (std::vector<Clip> clips, float pan = 0.0f)
{
    Song s;
    s.bpm = 120;
    s.masterVolume = 1.0f;
    Track t;
    t.id = "stem";
    t.type = TrackType::audio;
    t.volume = 1.0f;
    t.pan = pan;
    t.parts[0].clips = tidyClips (std::move (clips));
    s.tracks.push_back (t);
    return s;
}

int firstSound (const std::vector<float>& x)
{
    for (std::size_t i = 0; i < x.size(); ++i)
        if (x[i] != 0.0f)
            return static_cast<int> (i);
    return -1;
}
}

TEST_CASE ("a clip starts on the exact sample of its bar line, at any block size", "[clips]")
{
    const int blockSize = GENERATE (32, 113, 128, 1024);
    CAPTURE (blockSize);
    const auto audio = ramp (5000);
    Rig rig;
    rig.publish (bankWith ({ { "a.wav", audio } }));
    rig.publish (audioSong ({ { "a.wav", 2, 0 } }));
    rig.play();
    const auto out = rig.render (2 * barSamples, blockSize);
    REQUIRE (firstSound (out.left) == barSamples);
    for (int k = 0; k < audio->length(); ++k)
        if (out.left[static_cast<std::size_t> (barSamples + k)] != audio->left[static_cast<std::size_t> (k)])
            FAIL ("sample " << k << " differs");
    CHECK (out.right == out.left);  // mono plays in both channels, unity at centre
    CHECK (out.left[static_cast<std::size_t> (barSamples + audio->length())] == 0.0f);  // then it ends
}

TEST_CASE ("a looping clip restarts every N bars, cutting itself off with a short fade", "[clips]")
{
    const auto audio = ramp (barSamples + barSamples / 2);  // 1.5 bars long
    Rig rig;
    rig.publish (bankWith ({ { "loop.wav", audio } }));
    rig.publish (audioSong ({ { "loop.wav", 1, 1 } }));
    rig.play();
    const auto out = rig.render (3 * barSamples);
    for (int bar = 0; bar < 3; ++bar)
    {
        CAPTURE (bar);
        const auto at = [&] (int k) { return out.left[static_cast<std::size_t> (bar * barSamples + k)]; };
        // After the fade-out of the previous pass, only the new pass sounds, from its start.
        CHECK (at (fade + 2) == audio->left[static_cast<std::size_t> (fade + 2)]);
        CHECK (at (5000) == audio->left[5000]);
        if (bar > 0)
            CHECK (at (0) > audio->left[0]);  // the old pass is still fading out on top
    }
}

TEST_CASE ("a looping clip shorter than its loop leaves silence until the next start", "[clips]")
{
    const auto audio = ramp (1000);
    Rig rig;
    rig.publish (bankWith ({ { "hit.wav", audio } }));
    rig.publish (audioSong ({ { "hit.wav", 1, 2 } }));
    rig.play();
    const auto out = rig.render (5 * barSamples);
    std::vector<int> starts;
    for (int i = 0; i < static_cast<int> (out.left.size()); ++i)
        if (out.left[static_cast<std::size_t> (i)] != 0.0f && (i == 0 || out.left[static_cast<std::size_t> (i - 1)] == 0.0f))
            starts.push_back (i);
    CHECK (starts == std::vector<int> { 0, 2 * barSamples, 4 * barSamples });
}

TEST_CASE ("a new clip on the track cuts off the one before", "[clips]")
{
    const auto first = ramp (4 * barSamples);
    const auto second = ramp (1000);
    Rig rig;
    rig.publish (bankWith ({ { "long.wav", first }, { "fill.wav", second } }));
    rig.publish (audioSong ({ { "long.wav", 1, 0 }, { "fill.wav", 2, 0 } }));
    rig.play();
    const auto out = rig.render (3 * barSamples);
    CHECK (out.left[barSamples - 1] == first->left[barSamples - 1]);
    CHECK (out.left[static_cast<std::size_t> (barSamples + fade + 10)] == second->left[static_cast<std::size_t> (fade + 10)]);
    CHECK (out.left[static_cast<std::size_t> (barSamples + 1000 + fade + 2)] == 0.0f);  // fill over, long clip not resumed
}

TEST_CASE ("audio that arrives late joins at the right place, fading in", "[clips]")
{
    const auto audio = ramp (barSamples);
    Rig rig;
    rig.publish (audioSong ({ { "late.wav", 1, 0 } }));
    rig.play();
    const auto before = rig.render (10240);
    CHECK (firstSound (before.left) == -1);  // not loaded yet: silent, but its playhead runs
    rig.publish (bankWith ({ { "late.wav", audio } }));
    const auto after = rig.render (2048);
    CHECK (after.left[0] < 0.02f * audio->left[10240]);                    // fading in from silence
    CHECK (after.left[fade + 2] == audio->left[10240 + fade + 2]);                   // then exactly in place
    CHECK (after.left[1000] == audio->left[10240 + 1000]);
}

TEST_CASE ("a bank for another sample rate is ignored", "[clips]")
{
    Rig rig;
    rig.publish (bankWith ({ { "a.wav", ramp (1000) } }, 44100.0));
    rig.publish (audioSong ({ { "a.wav", 1, 0 } }));
    rig.play();
    CHECK (firstSound (rig.render (4096).left) == -1);
}

TEST_CASE ("removing the playing clip, stopping and PANIC all silence it quickly", "[clips]")
{
    const auto audio = ramp (4 * barSamples);
    const auto bank = bankWith ({ { "a.wav", audio } });

    SECTION ("edited away")
    {
        Rig rig;
        rig.publish (bank);
        rig.publish (audioSong ({ { "a.wav", 1, 0 } }));
        rig.play();
        rig.render (10000);
        rig.publish (audioSong ({}));
        const auto out = rig.render (1024);
        CHECK (out.left[fade + 2] == 0.0f);
        CHECK (out.left[0] != 0.0f);  // faded, not cut
    }
    SECTION ("stop")
    {
        Rig rig;
        rig.publish (bank);
        rig.publish (audioSong ({ { "a.wav", 1, 0 } }));
        rig.play();
        rig.render (10000);
        rig.stop();
        const auto out = rig.render (1024);
        CHECK (out.left[0] != 0.0f);
        CHECK (out.left[fade + 2] == 0.0f);
    }
    SECTION ("PANIC")
    {
        Rig rig;
        rig.publish (bank);
        rig.publish (audioSong ({ { "a.wav", 1, 0 } }));
        rig.play();
        rig.render (10000);
        rig.panic();
        const auto out = rig.render (256);
        CHECK (out.left[127] == 0.0f);  // silent by the end of the block
        rig.unmute();
        CHECK (firstSound (rig.render (barSamples).left) == -1);  // and it doesn't come back
    }
}

TEST_CASE ("stereo clips: pan works as balance", "[clips][mixer]")
{
    const auto audio = ramp (2000, true);
    Rig rig;
    rig.publish (bankWith ({ { "st.wav", audio } }));
    rig.publish (audioSong ({ { "st.wav", 1, 0 } }, -1.0f));
    rig.play();
    const auto out = rig.render (2048);
    CHECK (out.left[100] == audio->left[100]);
    CHECK (out.right[100] == 0.0f);
    CHECK (firstSound (out.right) == -1);
}

TEST_CASE ("clips edited and banks swapped while playing: real-time safe", "[clips][realtime]")
{
    std::vector<std::shared_ptr<const DecodedAudio>> audio;
    for (int i = 0; i < 4; ++i)
        audio.push_back (ramp (20000 + 7000 * i, i % 2 == 0));
    Rig rig;
    rig.publish (audioSong ({ { "f0.wav", 1, 1 } }));
    rig.play();
    test::resetRealtimeViolations();
    int n = 0;
    rig.render (48000 * 10, 128, [&] (int start) {
        if (start % 6400 != 0)
            return;
        ++n;
        if (n % 3 == 0)
        {
            std::vector<std::pair<std::string, std::shared_ptr<const DecodedAudio>>> files;
            for (int i = 0; i <= n % 4; ++i)
                files.emplace_back ("f" + std::to_string (i) + ".wav", audio[static_cast<std::size_t> (i)]);
            rig.publish (bankWith (files));
        }
        auto song = audioSong ({ { "f" + std::to_string (n % 4) + ".wav", 1 + n % 3, n % 2 }, { "f1.wav", 4, 2 } });
        if (n % 2 == 0)
            rig.publishAtBar (song);
        else
            rig.publish (song);
    });
    CHECK_FALSE (test::realtimeViolations().any());
}

// --- Sections (phase 12) ---------------------------------------------------------------------------

TEST_CASE ("a clip played once plays through as its section loops, once per launch", "[clips][sections]")
{
    const auto stem = ramp (3 * barSamples);
    Rig rig;
    rig.publish (bankWith ({ { "stem.wav", stem } }));
    rig.publish (audioSong ({ { "stem.wav", 1, 0 } }));  // a 1-bar section
    rig.play();
    const auto out = rig.render (4 * barSamples);
    CHECK (out.left[static_cast<std::size_t> (2 * barSamples + 10)] == stem->left[static_cast<std::size_t> (2 * barSamples + 10)]);  // not restarted
    CHECK (out.left[static_cast<std::size_t> (3 * barSamples + 10)] == 0.0f);  // over, and not again
}

TEST_CASE ("launching another section fades out a clip it doesn't have, and starts its own on the bar", "[clips][sections]")
{
    const auto a = ramp (8 * barSamples);
    const auto b = ramp (8 * barSamples, true);
    Rig rig;
    rig.publish (bankWith ({ { "a.wav", a }, { "b.wav", b } }));
    auto song = audioSong ({ { "a.wav", 1, 0 } });
    song.sections.push_back ({ "quiet", "Quiet", 1 });
    song.sections.push_back ({ "other", "Other", 2 });
    conform (song);
    song.tracks[0].parts[2].clips = { { "b.wav", 1, 2 } };
    rig.publish (song);
    rig.play();
    auto out = rig.render (barSamples / 2);
    rig.launch ("quiet", false);
    out = rig.render (barSamples);  // through the switch, at sample barSamples / 2 of this render
    CHECK (out.left[static_cast<std::size_t> (barSamples / 2 + fade + 2)] == 0.0f);  // faded out within the fade
    rig.launch ("other", true);
    out = rig.render (barSamples);  // the switch is at barSamples / 2 again
    CHECK (out.right[static_cast<std::size_t> (barSamples / 2 + 10)] == b->right[10]);  // b from its start, on the bar
}

// --- Drum samples (phase 13) ---------------------------------------------------------------------

namespace
{
Song sampleSong (std::vector<int> steps, std::string sample)
{
    Song s;
    s.bpm = 120;
    s.masterVolume = 1.0f;
    Track t;
    t.id = "kick";
    t.instrument = Instrument::kick;
    t.volume = 1.0f;
    t.sample = std::move (sample);
    t.parts[0].steps = patternFromSteps (steps);
    s.tracks.push_back (t);
    return s;
}
constexpr int stepSamples = barSamples / 16;
}

TEST_CASE ("a drum sample plays from its step's exact sample, at any block size", "[clips][samples]")
{
    const int blockSize = GENERATE (32, 113, 128);
    CAPTURE (blockSize);
    const auto audio = ramp (3000);
    Rig rig;
    rig.publish (bankWith ({ { "samples/kick.wav", audio } }));
    rig.publish (sampleSong ({ 4 }, "samples/kick.wav"));  // the 5th 16th
    rig.play();
    const auto out = rig.render (barSamples, blockSize);
    REQUIRE (firstSound (out.left) == 4 * stepSamples);
    // The level is constant: the track's centre pan gain times the sample.
    const float gain = out.left[static_cast<std::size_t> (4 * stepSamples)] / audio->left[0];
    CHECK (gain > 0.5f);
    for (int k = 0; k < audio->length(); ++k)
        if (std::abs (out.left[static_cast<std::size_t> (4 * stepSamples + k)] - gain * audio->left[static_cast<std::size_t> (k)]) > 1e-5f)
            FAIL ("sample " << k << " differs");
    CHECK (out.left[static_cast<std::size_t> (4 * stepSamples + audio->length())] == 0.0f);
}

TEST_CASE ("retriggering a sample fades the old hit out over 64 samples", "[clips][samples]")
{
    const auto audio = ramp (20000);  // longer than a step: the second hit cuts it off
    Rig rig;
    rig.publish (bankWith ({ { "s.wav", audio } }));
    rig.publish (sampleSong ({ 0, 1 }, "s.wav"));
    rig.play();
    const auto out = rig.render (3 * stepSamples);
    const float gain = out.left[0] / audio->left[0];
    const auto at = [&] (int k) { return out.left[static_cast<std::size_t> (k)]; };
    const auto a = [&] (int k) { return gain * audio->left[static_cast<std::size_t> (k)]; };
    // Halfway through the fade: the new hit plus about half of the old one.
    const int mid = stepSamples + SampleVoice::fadeSamples / 2;
    CHECK (std::abs (at (mid) - (a (mid - stepSamples) + 0.5f * a (mid))) < 0.01f);
    // After the fade only the new hit sounds.
    const int after = stepSamples + SampleVoice::fadeSamples + 10;
    CHECK (std::abs (at (after) - a (after - stepSamples)) < 1e-5f);
}

TEST_CASE ("a drum track whose sample isn't loaded plays its built-in sound", "[clips][samples]")
{
    Rig withSample, builtIn;
    withSample.publish (sampleSong ({ 0, 8 }, "samples/missing.wav"));
    builtIn.publish (sampleSong ({ 0, 8 }, ""));
    withSample.play();
    builtIn.play();
    const auto a = withSample.render (barSamples);
    const auto b = builtIn.render (barSamples);
    CHECK (firstSound (a.left) == 0);
    CHECK (a.left == b.left);
}

TEST_CASE ("drum samples swapped and retriggered while playing: real-time safe", "[clips][samples][realtime]")
{
    const auto a = ramp (9000, true), b = ramp (500);
    Rig rig;
    rig.publish (sampleSong ({ 0, 1, 2, 3, 5, 7, 8, 9, 10, 11, 13, 15 }, "a.wav"));
    rig.play();
    test::resetRealtimeViolations();
    int n = 0;
    rig.render (48000 * 6, 128, [&] (int start) {
        if (start % 6400 != 0)
            return;
        ++n;
        if (n % 3 == 0)
            rig.publish (bankWith ({ { "a.wav", a }, { "b.wav", b } }));
        rig.publish (sampleSong ({ 0, 2, 4, 6, 8, 10, 12, 14 }, n % 4 == 0 ? "" : n % 2 == 0 ? "a.wav" : "b.wav"));
    });
    CHECK_FALSE (test::realtimeViolations().any());
}

TEST_CASE ("auditioning a sample plays it at half level, outside the song; PANIC stops it", "[clips][samples]")
{
    const auto audio = ramp (4000, true);
    Rig rig;  // stopped, no song: the audition plays anyway
    rig.previews().publishNow (audio);
    auto out = rig.render (6000);
    REQUIRE (firstSound (out.left) == 0);
    for (int k = 0; k < audio->length(); k += 97)
    {
        CHECK (out.left[static_cast<std::size_t> (k)] == Catch::Approx (Engine::previewLevel * audio->left[static_cast<std::size_t> (k)]));
        CHECK (out.right[static_cast<std::size_t> (k)] == Catch::Approx (Engine::previewLevel * audio->right[static_cast<std::size_t> (k)]));
    }
    CHECK (out.left[4500] == 0.0f);

    // Publishing again restarts it; PANIC cuts it off and it doesn't come back on unmute.
    rig.previews().publishNow (audio);
    rig.render (1000);
    rig.panic();
    rig.render (1000);
    rig.unmute();
    out = rig.render (2000);
    CHECK (firstSound (out.left) == -1);
}
