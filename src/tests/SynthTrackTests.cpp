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
    t.parts[0].bars = bars;
    t.parts[0].notes = std::move (notes);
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
    CHECK (checkNotes ({ note (0, 33), note (16, 33) }, 1) == "note 2: step must be 1 to 16");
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
    CHECK (song.synthTrack()->parts[0].bars == 2);
    CHECK (song.synthTrack()->parts[0].notes == std::vector<Note> { note (0, 33, 2) });

    // At most four synth tracks (docs/phase16b-synths.md).
    auto more = song;
    for (const char* id : { "lead", "pad", "arp" })
    {
        auto t = synthTrack();
        t.id = id;
        more = apply (more, AddTrack { t });
    }
    CHECK (more.synthTracks().size() == 4);
    auto fifth = synthTrack();
    fifth.id = "fifth";
    CHECK (apply (more, AddTrack { fifth }) == more);

    // Replacing the pattern.
    const auto set = apply (song, SetNotes { "bass", 1, { note (4, 45), note (0, 33, 16) } });
    CHECK (set.synthTrack()->parts[0].bars == 1);
    CHECK (set.synthTrack()->parts[0].notes == std::vector<Note> { note (0, 33, 16), note (4, 45) });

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
    CHECK (apply (removed, AddTrack { fifth }).synthTrack()->id == "fifth");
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
    CHECK (t.parts[0].notes == std::vector<Note> { note (0, 33), note (31, 46, 1, 64) });  // length cut at the pattern's end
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
    CHECK_THAT (loadError (songText (R"({"id": "a", "type": "synth"}, {"id": "b", "type": "synth"}, {"id": "c", "type": "synth"}, {"id": "d", "type": "synth"}, {"id": "e", "type": "synth"})")),
                ContainsSubstring ("tracks[4] is a synth track too many; a song has at most 4"));
    CHECK_THAT (loadError (songText (R"({"id": "b", "type": "piano"})")), ContainsSubstring ("must be \"drum\", \"audio\" or \"synth\""));
}

// --- Claude's tools for synth tracks.

#include "commands/Tools.h"
#include "claude/Prompt.h"

using nlohmann::json;

namespace
{
json noteJson (int step, const char* key, int length = 1) { return { { "step", step }, { "key", key }, { "length", length } }; }

Song withBass()
{
    return apply (defaultSong(), AddTrack { synthTrack ({ note (0, 33, 2), note (8, 45) }, 1) });
}

Song applyTool (const Song& song, const char* name, const json& input)
{
    const auto o = planToolCall (name, input, song);
    INFO (o.message);
    REQUIRE (o.kind == ToolOutcome::Kind::edit);
    return applyAll (song, o.commands);
}

std::string toolError (const Song& song, const char* name, const json& input)
{
    const auto o = planToolCall (name, input, song);
    CHECK (o.kind == ToolOutcome::Kind::error);
    return o.message;
}
}

TEST_CASE ("the note-list schema Claude sees", "[synth][tools]")
{
    const auto tools = toolsForApi();
    const auto setNotes = std::find_if (tools.begin(), tools.end(), [] (const json& t) { return t["name"] == "set_notes"; });
    REQUIRE (setNotes != tools.end());
    const auto& notes = (*setNotes)["input_schema"]["properties"]["notes"];
    CHECK (notes["type"] == "array");
    CHECK (notes["maxItems"] == 256);
    CHECK (notes["items"]["required"] == json ({ "step", "key" }));
    CHECK (notes["items"]["properties"]["step"]["maximum"] == 64);
    CHECK (notes["items"]["additionalProperties"] == false);
}

TEST_CASE ("add_synth_track and set_notes", "[synth][tools]")
{
    auto song = applyTool (defaultSong(), "add_synth_track",
                           { { "name", "Bass" }, { "bars", 2 }, { "notes", { noteJson (1, "A1", 2), noteJson (17, "C2") } } });
    const auto* bass = song.synthTrack();
    REQUIRE (bass != nullptr);
    CHECK (bass->id == "bass");
    CHECK (bass->parts[0].bars == 2);
    CHECK (bass->parts[0].notes == std::vector<Note> { note (0, 33, 2), note (16, 36) });
    CHECK_THAT (planToolCall ("add_synth_track", { { "name", "Bass" } }, defaultSong()).label, ContainsSubstring ("Add synth track Bass (id bass), 1 bar"));

    auto full = song;
    for (const char* name : { "Lead", "Pad", "Arp" })
        full = applyTool (full, "add_synth_track", { { "name", name } });
    CHECK (full.synthTracks().size() == 4);
    CHECK_THAT (toolError (full, "add_synth_track", { { "name", "More" } }), ContainsSubstring ("already has 4 synth tracks (\"bass\", \"lead\", \"pad\", \"arp\")"));

    // replace, add, remove
    auto replaced = applyTool (song, "set_notes", { { "track_id", "bass" }, { "mode", "replace" }, { "bars", 1 }, { "notes", json::array ({ noteJson (5, "E2") }) } });
    CHECK (replaced.synthTrack()->parts[0].bars == 1);
    CHECK (replaced.synthTrack()->parts[0].notes == std::vector<Note> { note (4, 40) });
    auto added = applyTool (song, "set_notes", { { "track_id", "bass" }, { "mode", "add" }, { "notes", json::array ({ noteJson (9, "G1") }) } });
    CHECK (added.synthTrack()->parts[0].notes.size() == 3);
    auto removed = applyTool (song, "set_notes", { { "track_id", "bass" }, { "mode", "remove" }, { "notes", json::array ({ noteJson (1, "A1") }) } });
    CHECK (removed.synthTrack()->parts[0].notes == std::vector<Note> { note (16, 36) });
    // Shortening the pattern while adding drops what no longer fits.
    auto shorter = applyTool (song, "set_notes", { { "track_id", "bass" }, { "mode", "add" }, { "bars", 1 }, { "notes", json::array ({ noteJson (9, "G1") }) } });
    CHECK (shorter.synthTrack()->parts[0].notes == std::vector<Note> { note (0, 33, 2), note (8, 31) });
}

TEST_CASE ("bad note input is rejected with a reason Claude can act on", "[synth][tools]")
{
    const auto song = withBass();
    CHECK_THAT (toolError (song, "set_notes", { { "track_id", "bass" }, { "mode", "replace" }, { "notes", json::array ({ noteJson (17, "A1") }) } }),
                ContainsSubstring ("note 1: step must be 1 to 16"));
    CHECK_THAT (toolError (song, "set_notes", { { "track_id", "bass" }, { "mode", "replace" }, { "notes", json::array ({ noteJson (1, "H1") }) } }),
                ContainsSubstring ("notes[0].key must be a note name"));
    CHECK_THAT (toolError (song, "set_notes", { { "track_id", "bass" }, { "mode", "replace" }, { "bars", 3 }, { "notes", json::array() } } ),
                ContainsSubstring ("bars must be 1, 2 or 4"));
    CHECK_THAT (toolError (song, "set_notes", { { "track_id", "bass" }, { "mode", "replace" }, { "notes", json::array ({ json { { "step", 1 }, { "key", "A1" }, { "pitch", 2 } } }) } }),
                ContainsSubstring ("unknown field \"pitch\""));
    CHECK_THAT (toolError (song, "set_notes", { { "track_id", "bass" }, { "mode", "remove" }, { "notes", json::array ({ noteJson (3, "A1") }) } }),
                ContainsSubstring ("None of those notes are in Bass. Its notes: A1@1 A2@9"));
    CHECK_THAT (toolError (song, "set_notes", { { "track_id", "kick" }, { "mode", "replace" }, { "notes", json::array() } }),
                ContainsSubstring ("The synth tracks: \"bass\"."));
    CHECK_THAT (toolError (song, "set_pattern", { { "track_id", "bass" }, { "steps", { 1 } }, { "mode", "replace" } }),
                ContainsSubstring ("is a synth track: it has notes"));
    CHECK_THAT (toolError (song, "add_clip", { { "track_id", "bass" }, { "file", "a.wav" }, { "bar", 1 } }), ContainsSubstring ("is a synth track"));
}

TEST_CASE ("Claude sees the synth track's notes compactly", "[synth][prompt]")
{
    auto song = withBass();
    song = apply (song, SetNotes { "bass", 2, { note (0, 33, 2), note (3, 36, 1, 80), note (16, 45, 4) } });
    const auto text = livedaw::claude::describeSong (song, {});
    CHECK_THAT (text, ContainsSubstring ("- bass: \"Bass\", synth (sound: the plugin's own, chosen by the musician), vol 0.70, pan 0.00, -, 2 bars, notes A1@1+2 C2@4+1v80 A2@17+4"));
    CHECK_THAT (livedaw::claude::systemPrompt(), ContainsSubstring ("key@step+length"));
}

TEST_CASE ("the note editor's click adds a note, or removes the one sounding there", "[synth][commands]")
{
    const std::vector<Note> notes { note (0, 45, 4), note (8, 48) };
    SECTION ("an empty cell gets a note of the chosen length")
    {
        CHECK (clickNote (notes, 1, 4, 45, 2) == std::vector<Note> { note (0, 45, 4), note (4, 45, 2), note (8, 48) });
    }
    SECTION ("any cell a note is held over removes that note")
    {
        CHECK (clickNote (notes, 1, 0, 45, 1) == std::vector<Note> { note (8, 48) });
        CHECK (clickNote (notes, 1, 3, 45, 1) == std::vector<Note> { note (8, 48) });
        CHECK (clickNote (notes, 1, 8, 48, 1) == std::vector<Note> { note (0, 45, 4) });
    }
    SECTION ("a long note near the end is cut at the pattern's end")
    {
        CHECK (clickNote ({}, 1, 14, 40, 8) == std::vector<Note> { note (14, 40, 2) });
        CHECK (clickNote ({}, 2, 14, 40, 8) == std::vector<Note> { note (14, 40, 8) });
    }
    SECTION ("outside the pattern, or a full pattern, changes nothing")
    {
        CHECK (clickNote (notes, 1, 16, 40, 1) == notes);
        std::vector<Note> full;
        for (int i = 0; i < maxSynthNotes; ++i)
            full.push_back (note (i % 64, 20 + i / 64));
        full = tidyNotes (full, 4);
        CHECK (clickNote (full, 4, 0, 100, 1) == full);
    }
    SECTION ("the result passes the same checks Claude's notes do")
    {
        CHECK (checkNotes (clickNote (notes, 1, 15, 60, 4, 127), 1).empty());
    }
}

TEST_CASE ("a pattern made longer repeats; made shorter, it keeps its first bars", "[synth][commands]")
{
    const std::vector<Note> oneBar { note (0, 45, 2), note (12, 48, 4) };
    CHECK (resizePattern (oneBar, 1, 2) == std::vector<Note> { note (0, 45, 2), note (12, 48, 4), note (16, 45, 2), note (28, 48, 4) });
    CHECK (resizePattern (oneBar, 1, 4).size() == 8);
    const std::vector<Note> twoBars { note (0, 45, 2), note (14, 48, 8), note (20, 50) };
    CHECK (resizePattern (twoBars, 2, 1) == std::vector<Note> { note (0, 45, 2), note (14, 48, 2) });
    CHECK (resizePattern (twoBars, 2, 4) == std::vector<Note> { note (0, 45, 2), note (14, 48, 8), note (20, 50),
                                                                 note (32, 45, 2), note (46, 48, 8), note (52, 50) });
    CHECK (resizePattern (twoBars, 2, 2) == twoBars);
}

TEST_CASE ("several synth tracks, each with its own sound", "[synth][synths]")
{
    auto song = apply (defaultSong(), AddTrack { synthTrack ({ note (0, 33, 2) }) });
    auto lead = synthTrack ({ note (0, 57) });
    lead.id = "lead";
    lead.name = "Lead";
    song = apply (song, AddTrack { lead });
    REQUIRE (song.synthTracks().size() == 2);
    CHECK (song.synthCopy ("bass") == 0);
    CHECK (song.synthCopy ("lead") == 1);
    CHECK (song.synthCopy ("kick") == -1);

    // The first synth track's sound is the song's synthPreset; the others keep their own.
    song = apply (song, SetSynthPreset { "Basses/Bass 1.fxp", "bass" });
    song = apply (song, SetSynthPreset { "Leads/Lead 2.fxp", "lead" });
    CHECK (song.synthPreset == "Basses/Bass 1.fxp");
    CHECK (song.findTrack ("bass")->preset.empty());
    CHECK (song.findTrack ("lead")->preset == "Leads/Lead 2.fxp");
    CHECK (song.presetOfCopy (0) == "Basses/Bass 1.fxp");
    CHECK (song.presetOfCopy (1) == "Leads/Lead 2.fxp");
    CHECK (song.presetOfCopy (2).empty());
    CHECK (apply (song, SetSynthPreset { "Leads/Lead 3.fxp", "" }).synthPreset == "Leads/Lead 3.fxp");  // "" names the first
    CHECK (apply (song, SetSynthPreset { "../../evil.fxp", "lead" }) == song);
    CHECK (apply (song, SetSynthPreset { "Leads/Lead 3.fxp", "kick" }) == song);

    // Removing the first synth track: the lead becomes first, its sound moving with it.
    const auto removed = apply (song, RemoveTrack { "bass" });
    CHECK (removed.synthCopy ("lead") == 0);
    CHECK (removed.synthPreset == "Leads/Lead 2.fxp");
    CHECK (removed.findTrack ("lead")->preset.empty());
    // Removing another keeps the first's sound.
    CHECK (apply (song, RemoveTrack { "lead" }).synthPreset == "Basses/Bass 1.fxp");

    // A preset on a non-synth track, or on the first synth track, doesn't stick.
    auto odd = song;
    odd.tracks[0].preset = "Leads/Lead 2.fxp";
    for (auto& t : odd.tracks)
        if (t.id == "bass")
            t.preset = "Leads/Lead 9.fxp";
    conform (odd);
    CHECK (odd == song);
}

TEST_CASE ("several synth tracks round-trip through song files as version 6", "[synth][synths][songfile]")
{
    auto song = apply (defaultSong(), AddTrack { synthTrack ({ note (0, 33, 2) }) });
    song = apply (song, SetSynthPreset { "Basses/Bass 1.fxp", "bass" });
    const auto one = songToJson (song);
    CHECK (one.find ("\"version\": 2") != std::string::npos);  // one synth track: as before

    auto lead = synthTrack ({ note (0, 57) });
    lead.id = "lead";
    song = apply (song, AddTrack { lead });
    song = apply (song, SetSynthPreset { "Leads/Lead 2.fxp", "lead" });
    const auto text = songToJson (song);
    CHECK (text.find ("\"version\": 6") != std::string::npos);
    CHECK (text.find ("\"preset\": \"Leads/Lead 2.fxp\"") != std::string::npos);
    CHECK (text.find ("\"synth\": {\n    \"preset\": \"Basses/Bass 1.fxp\"") != std::string::npos);
    const auto back = songFromJson (text);
    INFO (back.error);
    REQUIRE (back.song.has_value());
    CHECK (*back.song == song);

    const auto v6 = [] (const std::string& tracks) {
        return R"({"format": "livedaw-song", "version": 6, "bpm": 120, "sections": [{"id": "a", "name": "A", "bars": 1}], "tracks": [)" + tracks + "]}";
    };
    CHECK_THAT (loadError (v6 (R"({"id": "a", "type": "synth", "preset": "Leads/Lead 2.fxp"})")),
                ContainsSubstring ("tracks[0].preset doesn't apply to the first synth track"));
    CHECK_THAT (loadError (v6 (R"({"id": "a", "type": "synth"}, {"id": "b", "type": "synth", "preset": "../x.fxp"})")),
                ContainsSubstring ("tracks[1].preset must be a preset's path"));
    CHECK_THAT (loadError (v6 (R"({"id": "a", "type": "drum", "instrument": "kick", "preset": "Leads/Lead 2.fxp"})")),
                ContainsSubstring ("unknown key \"preset\""));
}
