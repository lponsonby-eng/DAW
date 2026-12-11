#include <catch2/catch_test_macros.hpp>

#include "commands/Command.h"

#include <cmath>
#include <limits>

using namespace livedaw::commands;

TEST_CASE ("tempo is clamped and rounded; an invalid tempo changes nothing", "[commands]")
{
    const auto song = defaultSong();
    CHECK (apply (song, SetTempo { 1000.0 }).bpm == maxBpm);
    CHECK (apply (song, SetTempo { 1.0 }).bpm == minBpm);
    CHECK (apply (song, SetTempo { 123.456 }).bpm == 123.46);
    CHECK (apply (song, SetTempo { std::numeric_limits<double>::quiet_NaN() }) == song);
}

TEST_CASE ("toggling a step changes one step on one track only", "[commands]")
{
    const auto song = defaultSong();
    const auto next = apply (song, ToggleStep { "kick", 1 });
    CHECK (next.tracks[0].parts[0].steps[1] == ! song.tracks[0].parts[0].steps[1]);
    int changed = 0;
    for (int i = 0; i < stepsPerBar; ++i)
        changed += next.tracks[0].parts[0].steps[static_cast<std::size_t> (i)] != song.tracks[0].parts[0].steps[static_cast<std::size_t> (i)];
    CHECK (changed == 1);
    CHECK (next.tracks[1] == song.tracks[1]);
    CHECK (apply (song, ToggleStep { "kick", 16 }) == song);
}

TEST_CASE ("track changes apply only what is given, clamped", "[commands]")
{
    const auto song = defaultSong();
    TrackChanges changes;
    changes.pan = -3.0f;
    changes.mute = true;
    const auto next = apply (song, UpdateTrack { "hat", changes });
    CHECK (next.tracks[2].pan == -1.0f);
    CHECK (next.tracks[2].mute);
    CHECK (next.tracks[2].volume == song.tracks[2].volume);
    CHECK (apply (song, UpdateTrack { "bass", changes }) == song);
}

TEST_CASE ("adding and removing tracks", "[commands]")
{
    const auto song = defaultSong();
    Track t;
    t.id = uniqueTrackId (song, "Kick!");
    t.name = "Kick!";
    CHECK (t.id == "kick-2");
    const auto added = apply (song, AddTrack { t });
    CHECK (added.tracks.size() == 4);
    CHECK (apply (added, AddTrack { t }) == added);  // duplicate id: no change
    CHECK (apply (added, RemoveTrack { "kick-2" }) == song);
    CHECK (uniqueTrackId (song, "  Sub Bass  ") == "sub-bass");
    CHECK (uniqueTrackId (song, "???") == "track");
}

TEST_CASE ("master volume is clamped", "[commands]")
{
    CHECK (apply (defaultSong(), SetMasterVolume { 2.0f }).masterVolume == 1.0f);
    CHECK (apply (defaultSong(), SetMasterVolume { -1.0f }).masterVolume == 0.0f);
}

TEST_CASE ("clip paths must stay inside the song's folder", "[commands]")
{
    CHECK (isSafeClipPath ("bass.wav"));
    CHECK (isSafeClipPath ("audio/bass loop (take 2).wav"));
    CHECK (isSafeClipPath ("stems/drums/kit.flac"));
    CHECK_FALSE (isSafeClipPath (""));
    CHECK_FALSE (isSafeClipPath ("/etc/passwd"));
    CHECK_FALSE (isSafeClipPath ("../other/song.wav"));
    CHECK_FALSE (isSafeClipPath ("audio/../../x.wav"));
    CHECK_FALSE (isSafeClipPath ("./bass.wav"));
    CHECK_FALSE (isSafeClipPath ("audio//bass.wav"));
    CHECK_FALSE (isSafeClipPath ("audio/"));
    CHECK_FALSE (isSafeClipPath ("C:/Users/x.wav"));
    CHECK_FALSE (isSafeClipPath ("audio\\bass.wav"));
    CHECK_FALSE (isSafeClipPath (std::string (201, 'a')));
}

TEST_CASE ("clips are tidied: sorted, deduplicated by bar, unsafe ones dropped", "[commands]")
{
    const auto clips = tidyClips ({ { "b.wav", 9, 0 }, { "a.wav", 1, 100 }, { "../x.wav", 2, 0 }, { "c.wav", 9, 1 }, { "d.wav", 0, 0 } });
    REQUIRE (clips.size() == 2);
    CHECK (clips[0] == Clip { "a.wav", 1, maxLoopBars });
    CHECK (clips[1] == Clip { "c.wav", 9, 1 });  // the later clip on bar 9 wins
}

TEST_CASE ("step edits apply to drum tracks, clip edits to audio tracks", "[commands]")
{
    auto song = defaultSong();
    Track audio;
    audio.id = "bass";
    audio.type = TrackType::audio;
    audio.parts[0].steps[0] = true;                      // ignored: audio tracks have no steps
    audio.parts[0].clips = { { "bass.wav", 1, 0 } };
    song = apply (song, AddTrack { audio });
    const auto* t = song.findTrack ("bass");
    REQUIRE (t != nullptr);
    CHECK (t->parts[0].steps == Pattern {});
    CHECK (t->parts[0].clips.size() == 1);

    CHECK (apply (song, ToggleStep { "bass", 3 }) == song);
    CHECK (apply (song, SetSteps { "bass", patternFromSteps ({ 1 }) }) == song);
    CHECK (apply (song, SetClips { "kick", { { "x.wav", 1, 0 } } }) == song);

    const auto changed = apply (song, SetClips { "bass", { { "fill.wav", 5, 0 }, { "loop.wav", 1, 4 } } });
    REQUIRE (changed.findTrack ("bass")->parts[0].clips.size() == 2);
    CHECK (changed.findTrack ("bass")->parts[0].clips[0].file == "loop.wav");
}

TEST_CASE ("the synth preset is a library id, or none", "[commands]")
{
    auto song = apply (defaultSong(), SetSynthPreset { "Basses/Bass 1.fxp" });
    CHECK (song.synthPreset == "Basses/Bass 1.fxp");
    for (const char* bad : { "Basses/Bass 1.wav", "/etc/x.fxp", "C:/x.fxp", "Basses/../../x.fxp", "Basses\\x.fxp", "./x.fxp", "a//b.fxp", ".fxp", "a/\n.fxp" })
    {
        INFO (bad);
        CHECK_FALSE (isPresetId (bad));
        CHECK (apply (song, SetSynthPreset { bad }).synthPreset == "Basses/Bass 1.fxp");
    }
    CHECK (isPresetId ("Leads/Über Lead 2.fxp"));
    CHECK_FALSE (isPresetId (std::string (197, 'a') + ".fxp"));
    CHECK (apply (song, SetSynthPreset { "" }).synthPreset.empty());
    CHECK (presetName ("Basses/Bass 1.fxp") == "Bass 1");
    CHECK (presetName ("Odd") == "Odd");
}
