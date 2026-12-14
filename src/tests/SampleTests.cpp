// Phase 13: drum samples in the song model, file format and tools. See docs/phase13-samples.md.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "commands/SongFile.h"
#include "commands/Tools.h"

using namespace livedaw::commands;
using Catch::Matchers::ContainsSubstring;
using nlohmann::json;

TEST_CASE ("a drum track can play a sample, and back to its built-in sound", "[samples]")
{
    auto song = defaultSong();
    const auto kick = song.tracks[0].id;
    song = apply (song, SetDrumSample { kick, "samples/909 kick.wav" });
    CHECK (song.tracks[0].sample == "samples/909 kick.wav");
    song = apply (song, SetDrumSample { kick, "" });
    CHECK (song.tracks[0].sample.empty());

    // Unsafe paths and non-drum tracks are ignored.
    CHECK (apply (song, SetDrumSample { kick, "../outside.wav" }).tracks[0].sample.empty());
    CHECK (apply (song, SetDrumSample { kick, "C:/abs.wav" }).tracks[0].sample.empty());
    Track audio;
    audio.id = "bass";
    audio.type = TrackType::audio;
    song.tracks.push_back (audio);
    CHECK (apply (song, SetDrumSample { "bass", "samples/x.wav" }).findTrack ("bass")->sample.empty());
}

TEST_CASE ("samples need format version 4; songs without them save as before", "[samples][songfile]")
{
    auto song = defaultSong();
    const auto before = songToJson (song);
    CHECK_THAT (before, ! ContainsSubstring ("\"version\": 4"));
    CHECK_THAT (before, ! ContainsSubstring ("sample"));

    song = apply (song, SetDrumSample { song.tracks[0].id, "samples/kick.wav" });
    const auto text = songToJson (song);
    CHECK_THAT (text, ContainsSubstring ("\"version\": 4"));
    CHECK_THAT (text, ContainsSubstring ("\"sample\": \"samples/kick.wav\""));
    CHECK_FALSE (fitsLegacyFormat (song));
    const auto back = songFromJson (text);
    INFO (back.error);
    REQUIRE (back.song.has_value());
    CHECK (back.song->tracks[0].sample == "samples/kick.wav");
    CHECK (songToJson (*back.song) == text);

    // Taking the sample off goes back to the old format.
    song = apply (song, SetDrumSample { song.tracks[0].id, "" });
    CHECK (songToJson (song) == before);
}

TEST_CASE ("bad sample paths in a song file are refused", "[samples][songfile]")
{
    auto song = apply (defaultSong(), SetDrumSample { defaultSong().tracks[0].id, "samples/kick.wav" });
    auto text = songToJson (song);
    const auto at = text.find ("samples/kick.wav");
    text.replace (at, 16, "../../kick.wav");
    CHECK_THAT (songFromJson (text).error, ContainsSubstring ("sample must be a path inside the song's folder"));
    CHECK_THAT (songFromJson (R"({"format": "livedaw-song", "version": 8, "bpm": 120, "tracks": []})").error, ContainsSubstring ("newer Live DAW"));
}

TEST_CASE ("the set_drum_sample tool", "[samples][tools]")
{
    const auto song = defaultSong();
    const auto kick = song.tracks[0].id;
    auto o = planToolCall ("set_drum_sample", { { "track_id", kick }, { "file", "samples/909 kick.wav" } }, song);
    INFO (o.message);
    REQUIRE (o.kind == ToolOutcome::Kind::edit);
    CHECK_THAT (o.label, ContainsSubstring ("sample 909 kick.wav"));
    CHECK (applyAll (song, o.commands).tracks[0].sample == "samples/909 kick.wav");

    o = planToolCall ("set_drum_sample", { { "track_id", kick } }, song);
    REQUIRE (o.kind == ToolOutcome::Kind::edit);
    CHECK_THAT (o.label, ContainsSubstring ("built-in"));

    CHECK_THAT (planToolCall ("set_drum_sample", { { "track_id", kick }, { "file", "/etc/passwd" } }, song).message, ContainsSubstring ("path from search_samples"));
    CHECK_THAT (planToolCall ("set_drum_sample", { { "track_id", "nope" } }, song).message, ContainsSubstring ("nope"));
}
