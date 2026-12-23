#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "clips/ClipLoader.h"
#include "clips/TimeStretch.h"
#include "commands/Command.h"
#include "commands/SongFile.h"
#include "commands/Tools.h"
#include "claude/Prompt.h"
#include "engine/Engine.h"

#include <cmath>
#include <numbers>

using namespace livedaw;
using namespace livedaw::commands;

namespace
{
std::shared_ptr<DecodedAudio> tone (double hz, double seconds, double rate = 48000.0)
{
    auto a = std::make_shared<DecodedAudio>();
    a->left.resize (static_cast<std::size_t> (seconds * rate));
    for (std::size_t i = 0; i < a->left.size(); ++i)
        a->left[i] = 0.5f * static_cast<float> (std::sin (2.0 * std::numbers::pi * hz * static_cast<double> (i) / rate));
    a->right = a->left;
    return a;
}

/** Rising zero crossings per second in the middle half. */
double pitchOf (const DecodedAudio& a, double rate = 48000.0)
{
    const auto from = a.left.size() / 4, to = a.left.size() * 3 / 4;
    int crossings = 0;
    for (auto i = from + 1; i < to; ++i)
        crossings += a.left[i - 1] < 0.0f && a.left[i] >= 0.0f;
    return crossings * rate / static_cast<double> (to - from);
}

Song audioSong (Clip clip)
{
    Song s;
    s.bpm = 124.0;
    s.sections = { Section { "a", "A", 4, {} } };
    Track t;
    t.id = t.name = "loop";
    t.type = TrackType::audio;
    t.parts = { Part {} };
    t.parts[0].clips = { std::move (clip) };
    s.tracks = { t };
    conform (s);
    return s;
}
}

TEST_CASE ("stretching changes the length, not the pitch; transposing the pitch, not the length", "[stretch]")
{
    const auto a = tone (440.0, 2.0);
    const auto faster = stretchAudio (*a, 48000.0, 1.25, 0);
    REQUIRE (faster != nullptr);
    CHECK (faster->length() == 76800);
    CHECK (faster->isStereo());
    CHECK (pitchOf (*faster) == Catch::Approx (440.0).epsilon (0.01));
    const auto up = stretchAudio (*a, 48000.0, 1.0, 12);
    CHECK (up->length() == a->length());
    CHECK (pitchOf (*up) == Catch::Approx (880.0).epsilon (0.01));
    // Very short sounds work too.
    CHECK (stretchAudio (*tone (440.0, 0.01), 48000.0, 0.8, -2)->length() == 600);
}

TEST_CASE ("a stretched hit lands where it should", "[stretch]")
{
    // A click a second in, played 10% faster, comes at 1/1.1 s.
    auto a = std::make_shared<DecodedAudio>();
    a->left.resize (96000);
    for (int i = 0; i < 400; ++i)
        a->left[static_cast<std::size_t> (48000 + i)] = std::exp (-static_cast<float> (i) / 80.0f) * (i % 7 < 3 ? 1.0f : -1.0f);
    const auto out = stretchAudio (*a, 48000.0, 1.1, 0);
    double weight = 0.0, sum = 0.0;
    for (std::size_t i = 0; i < out->left.size(); ++i)
    {
        const double e = out->left[i] * out->left[i];
        weight += e;
        sum += e * static_cast<double> (i);
    }
    CHECK (std::abs (sum / weight - 48000.0 / 1.1) < 48000.0 * 0.012);  // within 12 ms
}

TEST_CASE ("how a clip fits the song: its tempo, half and double time, its key", "[stretch]")
{
    auto s = audioSong ({ .file = "a.wav", .sourceBpm = 120.0 });
    const auto& clip = s.tracks[0].parts[0].clips[0];
    CHECK (clipRender (clip, s).speed == Catch::Approx (124.0 / 120.0));
    CHECK (clipRender ({ .file = "a.wav", .sourceBpm = 62.0 }, s).plain());   // half time: as it is
    CHECK (clipRender ({ .file = "a.wav", .sourceBpm = 248.0 }, s).plain());
    CHECK (clipRender ({ .file = "a.wav" }, s).plain());                      // no tempo known
    s = apply (s, SetTranspose { 3 });
    CHECK (clipRender ({ .file = "a.wav", .transpose = -1 }, s).semitones == 2);
    CHECK (clipRender ({ .file = "a.wav", .followKey = false }, s).semitones == 0);
}

TEST_CASE ("the loader makes the version a song asks for, and keeps the old one until it's ready", "[stretch][cliploader]")
{
    const auto dir = std::filesystem::temp_directory_path() / "livedaw-stretch-test";
    std::filesystem::create_directories (dir);
    std::fclose (std::fopen ((dir / "a.wav").string().c_str(), "wb"));
    ClipLoader loader ([] (const std::filesystem::path&, double rate) { return DecodeResult { tone (440.0, 1.0, rate), {} }; });
    loader.setSampleRate (48000.0);
    const auto wait = [&loader] { REQUIRE (loader.waitUntilIdle (std::chrono::seconds (20))); loader.poll(); };
    loader.want (dir, { clipRenderKey ("a.wav", 1.25, 0) });
    wait();
    const auto file = clipFileHash ("a.wav");
    const auto* first = loader.bank()->find (clipRenderHash (file, 1.25, 0), file);
    REQUIRE (first != nullptr);
    CHECK (first->length() == 38400);
    CHECK (loader.status (clipRenderKey ("a.wav", 1.25, 0))->seconds == Catch::Approx (0.8));

    loader.want (dir, { clipRenderKey ("a.wav", 0.8, 0) });
    CHECK (loader.bank()->find (clipRenderHash (file, 0.8, 0), file) == first);  // stands in
    wait();
    CHECK (loader.bank()->find (clipRenderHash (file, 0.8, 0), file)->length() == 60000);
    CHECK (loader.bank()->byFile.size() == 1);  // the old one is let go

    // Prefetched for the setlist's next song, at that song's tempo.
    loader.prefetch (dir / "x" / "..", { clipRenderKey ("a.wav", 1.25, 2) });
    REQUIRE (loader.waitUntilIdle (std::chrono::seconds (20)));
    loader.poll();
    CHECK (loader.prefetchedReady() == 1);
    loader.want (dir, { clipRenderKey ("a.wav", 1.25, 2) });
    CHECK (loader.status (clipRenderKey ("a.wav", 1.25, 2))->state == ClipLoader::State::ready);
    std::filesystem::remove_all (dir);
}

TEST_CASE ("everything phase 21 adds to a song survives saving; other songs keep their format", "[songfile]")
{
    auto s = defaultSong();
    CHECK (songToJson (s).find ("\"version\": 1,") != std::string::npos);
    Track audio;
    audio.id = audio.name = "loop";
    audio.type = TrackType::audio;
    Track one, two;
    one.id = one.name = "bass";
    two.id = two.name = "lead";
    one.type = two.type = TrackType::synth;
    s = applyAll (s, { AddTrack { audio }, AddTrack { one }, AddTrack { two }, SetClips { "loop", { { .file = "a.wav", .loopBars = 1, .sourceBpm = 122.5, .transpose = -2, .followKey = false } }, "" },
                       SetTranspose { -3 }, SetSwing { 0.5f }, SetStepLevel { "kick", 0, accentLevel, "" }, SetStepLevel { "kick", 2, softLevel, "" },
                       SetWords { "a", "Am  F\nHello \"you\"" }, SetSynthSound { "sounds/bass.livedaw-sound", "bass" }, SetSynthSound { "sounds/lead.livedaw-sound", "lead" } });
    CHECK (s.synthSound == "sounds/bass.livedaw-sound");
    CHECK (s.soundOfCopy (1) == "sounds/lead.livedaw-sound");
    const auto json = songToJson (s);
    const auto back = songFromJson (json);
    INFO (json << back.error);
    REQUIRE (back.song);
    CHECK (*back.song == s);
    CHECK (json.find ("\"version\": 8") != std::string::npos);
    CHECK_FALSE (songFromJson (R"({"format":"livedaw-song","version":8,"bpm":120,"swing":2,"sections":[{"id":"a","bars":1}],"tracks":[]})").song);
}

TEST_CASE ("step levels follow their steps", "[commands]")
{
    auto s = apply (defaultSong(), SetStepLevel { "kick", 0, 127, "" });
    const auto part = [&s]() -> const Part& { return s.tracks[0].parts[0]; };
    CHECK (part().levels[0] == 127);
    s = apply (s, SetSteps { "kick", resizeSteps (part().steps, 1, 2), 2, "" });
    CHECK (part().levels[16] == 127);  // a longer pattern repeats its accents
    s = apply (s, ToggleStep { "kick", 0, "" });
    CHECK (part().levels[0] == normalLevel);
    s = apply (s, SetStepLevel { "kick", 16, 0, "" });
    CHECK_FALSE (part().steps[16]);
}

TEST_CASE ("a preset and a saved sound replace each other", "[commands]")
{
    auto s = apply (defaultSong(), SetSynthPreset { "Basses/Bass 1.fxp", "" });
    s = apply (s, SetSynthSound { "sounds/mine.livedaw-sound", "" });
    CHECK (s.synthPreset.empty());
    s = apply (s, SetSynthPreset { "Basses/Bass 1.fxp", "" });
    CHECK (s.synthSound.empty());
    CHECK (apply (s, SetSynthSound { "../elsewhere", "" }) == s);
}

namespace
{
/** Renders a song from Play and gives the output of the left channel. */
std::vector<float> render (const Song& song, int samples)
{
    Engine engine;
    engine.prepare (48000.0, 128);
    engine.songs().publishNow (std::make_shared<const Song> (song));
    engine.play();
    std::vector<float> l (static_cast<std::size_t> (samples)), r (l.size());
    for (int at = 0; at + 128 <= samples; at += 128)
    {
        float* out[] = { l.data() + at, r.data() + at };
        engine.process (out, 2, 128);
    }
    return l;
}
float peak (const std::vector<float>& v, int from, int length)
{
    float p = 0.0f;
    for (int i = from; i < from + length; ++i)
        p = std::max (p, std::abs (v[static_cast<std::size_t> (i)]));
    return p;
}
}

TEST_CASE ("accents are louder, soft hits quieter, and swing moves the offbeat 16ths later", "[engine]")
{
    Song s = defaultSong();
    s.bpm = 125.0;  // a 16th is 5760 samples
    s.tracks.resize (1);
    s.tracks[0].volume = 0.3f;
    s.tracks[0].parts[0].steps = patternFromSteps ({ 0, 4, 8, 13 });
    s = applyAll (s, { SetStepLevel { "kick", 4, accentLevel, "" }, SetStepLevel { "kick", 8, softLevel, "" }, SetSwing { 1.0f } });
    const auto out = render (s, 5760 * 16);
    const float normal = peak (out, 0, 3000), accent = peak (out, 5760 * 4, 3000), soft = peak (out, 5760 * 8, 3000);
    CHECK (accent / normal == Catch::Approx (1.27 * 1.27).epsilon (0.02));
    CHECK (soft / normal == Catch::Approx (0.55 * 0.55).epsilon (0.02));
    CHECK (peak (out, 5760 * 13, 1919) < 0.001f);           // the 14th 16th is an offbeat...
    CHECK (peak (out, 5760 * 13 + 1920, 200) > normal * 0.8f);  // ...a third of a step late: triplets
}

TEST_CASE ("Claude's tools for tempo, pitch, feel, accents and words", "[tools]")
{
    using nlohmann::json;
    auto s = audioSong ({ .file = "a.wav", .bar = 1, .loopBars = 2 });
    Track kick = defaultSong().tracks[0];
    s = apply (s, AddTrack { kick });
    const auto run = [&s] (const char* name, const json& input) {
        const auto plan = planToolCall (name, input, s, "");
        INFO (plan.message);
        REQUIRE (plan.kind == ToolOutcome::Kind::edit);
        s = applyAll (s, plan.commands);
        return plan.label;
    };
    run ("update_clip", { { "track_id", "loop" }, { "bar", 1 }, { "source_bpm", 120 }, { "transpose", -2 }, { "follow_key", false } });
    const auto& clip = s.tracks[0].parts[0].clips.at (0);
    CHECK (clip.sourceBpm == 120.0);
    CHECK (clip.transpose == -2);
    CHECK_FALSE (clip.followKey);
    CHECK (clip.loopBars == 2);  // left as it was
    CHECK (planToolCall ("update_clip", { { "track_id", "loop" }, { "bar", 3 }, { "transpose", 1 } }, s, "").kind == ToolOutcome::Kind::error);

    CHECK (run ("set_song_feel", { { "swing", 0.5 }, { "transpose", 2 } }) == "Swing 50%, key +2");
    CHECK (s.swing == 0.5f);
    CHECK (s.transpose == 2);
    CHECK (planToolCall ("set_song_feel", json::object(), s, "").kind == ToolOutcome::Kind::error);

    run ("set_pattern", { { "track_id", kick.id }, { "steps", { 1, 5, 7 } }, { "mode", "replace" }, { "accents", { 1 } }, { "soft", { 7 } } });
    CHECK (s.findTrack (kick.id)->parts[0].levels[0] == accentLevel);
    CHECK (s.findTrack (kick.id)->parts[0].levels[6] == softLevel);
    CHECK (planToolCall ("set_pattern", { { "track_id", kick.id }, { "steps", { 1 } }, { "mode", "replace" }, { "accents", { 2 } } }, s, "").kind == ToolOutcome::Kind::error);

    run ("set_section_words", { { "section", "a" }, { "words", "Am  F\nline two" } });
    CHECK (s.sections[0].words == "Am  F\nline two");
    const auto text = claude::describeSong (s, {});
    CHECK (text.find ("Swing: 0.50") != std::string::npos);
    CHECK (text.find ("recorded at 120 BPM") != std::string::npos);
    CHECK (text.find ("1v127 7v55") != std::string::npos);
    CHECK (text.find ("line two") != std::string::npos);
}
