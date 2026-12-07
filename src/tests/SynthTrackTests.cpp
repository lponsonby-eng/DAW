// Synth tracks (docs/phase9-synth-tracks.md): note names, note patterns, commands and song files.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "commands/Command.h"
#include "commands/SongFile.h"

using namespace livedaw::commands;
using Catch::Matchers::ContainsSubstring;

namespace
{
Track synthTrack (std::vector<Note> notes = {}, int bars = 1)
{
    Track t;
    t.id = "bass";
    t.name = "Bass";
    t.type = TrackType::synth;
    t.bars = bars;
    t.notes = std::move (notes);
    return t;
}

Note note (int step, int key, int length = 1, int velocity = 100) { return { step, key, length, velocity }; }

std::string songText (const std::string& track)
{
    return R"({"format": "livedaw-song", "version": 2, "bpm": 120, "tracks": [)" + track + "]}";
}

std::string loadError (const std::string& text)
{
    const auto r = songFromJson (text);
    CHECK_FALSE (r.song.has_value());
    return r.error;
}
}

TEST_CASE ("note names and MIDI keys", "[synth]")
{
    CHECK (noteName (60) == "C4");
    CHECK (noteName (0) == "C-1");
    CHECK (noteName (127) == "G9");
    CHECK (noteName (33) == "A1");
    CHECK (noteName (66) == "F#4");

    CHECK (keyFromName ("C4") == 60);
    CHECK (keyFromName ("A1") == 33);
    CHECK (keyFromName ("a1") == 33);
    CHECK (keyFromName ("F#4") == 66);
    CHECK (keyFromName ("Gb4") == 66);
    CHECK (keyFromName ("Bb1") == 34);
    CHECK (keyFromName ("C-1") == 0);
    CHECK (keyFromName ("G9") == 127);
    for (int key = 0; key < 128; ++key)
        CHECK (keyFromName (noteName (key)) == key);

    for (const char* bad : { "", "C", "H2", "C10", "G#9", "Cb-1", "C-2", "C 4", "C#", "4C", "Cx4" })
        CHECK_FALSE (keyFromName (bad).has_value());
}

TEST_CASE ("note patterns are checked and tidied", "[synth]")
{
    CHECK (checkNotes ({ note (0, 33), note (31, 45, 1) }, 2).empty());
    CHECK (checkNotes ({}, 3) == "bars must be 1, 2 or 4");
    CHECK (checkNotes ({ note (0, 33), note (16, 33) }, 1) == "note 2: step must be 0 to 15");
    CHECK (checkNotes ({ note (0, 128) }, 1) == "note 1: key must be C-1 to G9");
    CHECK (checkNotes ({ note (0, 40, 0) }, 1) == "note 1: length must be 1 to 16 sixteenths");
    CHECK (checkNotes ({ note (0, 40, 1, 0) }, 1) == "note 1: velocity must be 1 to 127");
    CHECK (checkNotes (std::vector<Note> (257, note (0, 40)), 4) == "a pattern holds at most 256 notes");

    const auto tidy = tidyNotes ({ note (8, 40), note (0, 45, 16), note (0, 33), note (8, 40, 4, 50) }, 1);
    REQUIRE (tidy.size() == 3);
    CHECK (tidy[0] == note (0, 33));
    CHECK (tidy[1] == note (0, 45, 16));
    CHECK (tidy[2] == note (8, 40, 4, 50));  // the later note on the same step and key wins
    CHECK (tidyNotes ({ note (12, 40, 16) }, 1)[0].length == 4);  // cut at the pattern's end
}

TEST_CASE ("synth track commands", "[synth]")
{
    auto song = defaultSong();
    CHECK (song.synthTrack() == nullptr);

    song = apply (song, AddTrack { synthTrack ({ note (0, 33, 2) }, 2) });
    REQUIRE (song.synthTrack() != nullptr);
    CHECK (song.synthTrack()->bars == 2);
    CHECK (song.synthTrack()->notes == std::vector<Note> { note (0, 33, 2) });

    // At most one synth track.
    auto second = synthTrack();
    second.id = "lead";
    CHECK (apply (song, AddTrack { second }) == song);

    // Replacing the pattern.
    const auto set = apply (song, SetNotes { "bass", 1, { note (4, 45), note (0, 33, 16) } });
    CHECK (set.synthTrack()->bars == 1);
    CHECK (set.synthTrack()->notes == std::vector<Note> { note (0, 33, 16), note (4, 45) });

    // Bad notes change nothing.
    CHECK (apply (song, SetNotes { "bass", 1, { note (16, 33) } }) == song);
    CHECK (apply (song, SetNotes { "bass", 3, {} }) == song);
    // Notes only go to synth tracks; steps don't.
    CHECK (apply (song, SetNotes { "kick", 1, { note (0, 33) } }) == song);
    CHECK (apply (song, ToggleStep { "bass", 0 }) == song);
    CHECK (apply (song, SetSteps { "bass", patternFromSteps ({ 0 }) }) == song);

    // A synth track with bad notes isn't added.
    CHECK (apply (defaultSong(), AddTrack { synthTrack ({ note (0, 200) }) }) == defaultSong());

    // Mix changes work as for any track; removal frees the synth slot.
    CHECK (apply (song, UpdateTrack { "bass", { .volume = 0.3f } }).synthTrack()->volume == 0.3f);
    const auto removed = apply (song, RemoveTrack { "bass" });
    CHECK (removed.synthTrack() == nullptr);
    CHECK (apply (removed, AddTrack { second }).synthTrack()->id == "lead");
}

TEST_CASE ("synth tracks round-trip through song files", "[synth][songfile]")
{
    auto song = defaultSong();
    song = apply (song, AddTrack { synthTrack ({ note (0, 33, 2), note (3, 45, 1, 80), note (16, 34, 4, 127) }, 2) });
    const auto text = songToJson (song);
    CHECK_THAT (text, ContainsSubstring (R"("version": 2)"));
    CHECK_THAT (text, ContainsSubstring (R"("type": "synth")"));
    CHECK_THAT (text, ContainsSubstring (R"("key": "A1")"));
    CHECK_THAT (text, ContainsSubstring (R"("key": "A#1")"));
    const auto loaded = songFromJson (text);
    INFO (loaded.error);
    REQUIRE (loaded.song.has_value());
    CHECK (*loaded.song == song);
    CHECK (songToJson (*loaded.song) == text);

    // Without a synth track a song is still version 1, which older builds can open.
    CHECK_THAT (songToJson (defaultSong()), ContainsSubstring (R"("version": 1)"));
}

TEST_CASE ("synth tracks in song files: steps from 1, note names, defaults", "[synth][songfile]")
{
    const auto loaded = songFromJson (songText (
        R"({"id": "bass", "type": "synth", "bars": 2, "notes": [{"step": 1, "key": "A1"}, {"step": 32, "key": "Bb2", "length": 4, "velocity": 64}]})"));
    INFO (loaded.error);
    REQUIRE (loaded.song.has_value());
    const auto& t = loaded.song->tracks.at (0);
    CHECK (t.type == TrackType::synth);
    CHECK (t.name == "bass");
    CHECK (t.notes == std::vector<Note> { note (0, 33), note (31, 46, 1, 64) });  // length cut at the pattern's end
}

TEST_CASE ("bad synth tracks in song files say where", "[synth][songfile]")
{
    CHECK_THAT (loadError (songText (R"({"id": "b", "type": "synth", "bars": 3})")), ContainsSubstring ("tracks[0].bars must be 1, 2 or 4"));
    CHECK_THAT (loadError (songText (R"({"id": "b", "type": "synth", "notes": [{"step": 17, "key": "A1"}]})")),
                ContainsSubstring ("tracks[0].notes[0].step must be a whole number from 1 to 16"));
    CHECK_THAT (loadError (songText (R"({"id": "b", "type": "synth", "notes": [{"step": 1, "key": "H1"}]})")),
                ContainsSubstring ("tracks[0].notes[0].key must be a note name"));
    CHECK_THAT (loadError (songText (R"({"id": "b", "type": "synth", "notes": [{"step": 1, "key": 33}]})")),
                ContainsSubstring ("tracks[0].notes[0].key must be non-empty text"));
    CHECK_THAT (loadError (songText (R"({"id": "b", "type": "synth", "notes": [{"step": 1, "key": "A1", "pitch": 3}]})")),
                ContainsSubstring ("unknown key \"pitch\""));
    CHECK_THAT (loadError (songText (R"({"id": "b", "type": "synth", "steps": [1]})")), ContainsSubstring ("unknown key \"steps\""));
    CHECK_THAT (loadError (songText (R"({"id": "a", "type": "synth"}, {"id": "b", "type": "synth"})")),
                ContainsSubstring ("tracks[1] is a second synth track"));
    CHECK_THAT (loadError (songText (R"({"id": "b", "type": "piano"})")), ContainsSubstring ("must be \"drum\", \"audio\" or \"synth\""));
}
