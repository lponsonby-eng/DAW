// Phase 12: song sections, the model and the file format. See docs/phase12-song-sections.md.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "commands/Command.h"
#include "commands/SongFile.h"

#include <filesystem>

using namespace livedaw::commands;
using Catch::Matchers::ContainsSubstring;
namespace fs = std::filesystem;

namespace
{
Track drum (std::string id, std::vector<int> steps, int bars = 1)
{
    Track t;
    t.id = id;
    t.name = id;
    t.parts = { Part { .bars = bars, .steps = patternFromSteps (steps) } };
    return t;
}

/** Kick and a synth, in three sections: intro (1 bar), verse (4 bars, 2-bar kick), chorus. */
Song threeSections()
{
    Song s;
    s.title = "Sections";
    s.sections = { { "intro", "Intro", 1 }, { "verse", "Verse", 4 }, { "chorus", "Chorus", 2 } };
    s.tracks.push_back (drum ("kick", { 0, 8 }));
    Track synth;
    synth.id = "lead";
    synth.name = "Lead";
    synth.type = TrackType::synth;
    s.tracks.push_back (synth);
    conform (s);
    s.tracks[0].parts[1] = Part { .bars = 2, .steps = patternFromSteps ({ 0, 4, 8, 12, 16, 20, 24, 28, 30 }) };
    s.tracks[1].parts[2] = Part { .bars = 2, .notes = { { 0, 45, 4, 100 }, { 16, 48, 2, 90 } } };
    s.order = { "intro", "verse", "verse", "chorus" };
    s.orderLoops = true;
    conform (s);
    return s;
}

std::string errorFor (const std::string& text)
{
    const auto r = songFromJson (text);
    return r.song ? std::string() : r.error;
}
}

TEST_CASE ("songs saved before sections open as one section, and save back unchanged", "[sections][songfile]")
{
    const auto file = fs::path (LIVEDAW_SONGS_DIR) / "example.json";
    const auto loaded = loadSongFile (file);
    INFO (loaded.error);
    REQUIRE (loaded.song.has_value());
    const auto& song = *loaded.song;
    REQUIRE (song.sections.size() == 1);
    CHECK (song.sections[0].id == "a");
    CHECK (song.sections[0].name == "A");
    CHECK (song.sections[0].bars == legacySectionBars (song));
    for (const auto& t : song.tracks)
        CHECK (t.parts.size() == 1);
    CHECK (fitsLegacyFormat (song));
    CHECK_THAT (songToJson (song), ContainsSubstring (R"("version": 2)"));
}

TEST_CASE ("the length of a migrated section covers its patterns and clips", "[sections]")
{
    Song s;
    s.tracks.push_back (drum ("kick", { 0 }));
    CHECK (legacySectionBars (s) == 1);
    Track audio;
    audio.id = "loop";
    audio.type = TrackType::audio;
    audio.parts[0].clips = { { "a.wav", 1, 4 } };
    s.tracks.push_back (audio);
    CHECK (legacySectionBars (s) == 4);
    s.tracks.back().parts[0].clips.push_back ({ "b.wav", 3, 0 });  // played once: give it room
    CHECK (legacySectionBars (s) == maxSectionBars);
}

TEST_CASE ("songs with sections round-trip byte for byte, as version 3", "[sections][songfile]")
{
    const auto song = threeSections();
    const auto text = songToJson (song);
    CHECK_THAT (text, ContainsSubstring (R"("version": 3)"));
    CHECK_THAT (text, ContainsSubstring (R"({ "id": "verse", "name": "Verse", "bars": 4 })"));
    CHECK_THAT (text, ContainsSubstring (R"("order": ["intro", "verse", "verse", "chorus"])"));
    const auto back = songFromJson (text);
    INFO (back.error);
    REQUIRE (back.song.has_value());
    CHECK (*back.song == song);
    CHECK (songToJson (*back.song) == text);
    CHECK_FALSE (fitsLegacyFormat (song));
}

TEST_CASE ("one section with a longer drum pattern needs version 3", "[sections][songfile]")
{
    Song s;
    s.tracks.push_back (drum ("kick", { 0, 20 }, 2));
    conform (s);
    CHECK (s.sections[0].bars == 2);  // the section grew to hold the pattern
    CHECK_FALSE (fitsLegacyFormat (s));
    const auto back = songFromJson (songToJson (s));
    REQUIRE (back.song.has_value());
    CHECK (back.song->tracks[0].parts[0].steps[20]);
}

TEST_CASE ("bad section files are refused with the place and the problem", "[sections][songfile]")
{
    const std::string head = R"({"format": "livedaw-song", "version": 3, "bpm": 120, )";
    CHECK_THAT (errorFor (head + R"("tracks": []})"), ContainsSubstring ("sections is missing"));
    CHECK_THAT (errorFor (head + R"("sections": [], "tracks": []})"), ContainsSubstring ("sections must be a list of 1 to 16"));
    CHECK_THAT (errorFor (head + R"("sections": [{"id": "a", "bars": 1}, {"id": "a", "bars": 2}], "tracks": []})"),
                ContainsSubstring ("sections[1].id \"a\" is used by another section"));
    CHECK_THAT (errorFor (head + R"("sections": [{"id": "a", "bars": 17}], "tracks": []})"), ContainsSubstring ("sections[0].bars must be a whole number from 1 to 16"));
    CHECK_THAT (errorFor (head + R"("sections": [{"id": "a", "bars": 1}], "order": ["b"], "tracks": []})"), ContainsSubstring ("order[0] must be the id"));
    CHECK_THAT (errorFor (head + R"("sections": [{"id": "a", "bars": 1}], "tracks": [{"id": "k", "type": "drum", "instrument": "kick", "parts": {"b": {"steps": [1]}}}]})"),
                ContainsSubstring ("tracks[0].parts.b is for a section that isn't in the song's sections"));
    CHECK_THAT (errorFor (head + R"("sections": [{"id": "a", "bars": 1}], "tracks": [{"id": "k", "type": "drum", "instrument": "kick", "parts": {"a": {"steps": [17]}}}]})"),
                ContainsSubstring ("tracks[0].parts.a.steps must be a list of step numbers from 1 to 16"));
    CHECK_THAT (errorFor (head + R"("sections": [{"id": "a", "bars": 1}], "tracks": [{"id": "k", "type": "drum", "instrument": "kick", "steps": [1]}]})"),
                ContainsSubstring ("unknown key \"steps\""));
}

TEST_CASE ("conform keeps sections and parts in step", "[sections]")
{
    Song s;
    s.tracks.push_back (drum ("kick", { 0 }));
    s.sections.push_back ({ "a", "Again", 2 });  // a clashing id
    s.sections.push_back ({ "", "", 0 });        // no id, no name, no bars
    s.order = { "a", "gone" };
    conform (s);
    REQUIRE (s.sections.size() == 3);
    CHECK (s.sections[1].id == "again");
    CHECK (s.sections[2].id == "section");
    CHECK (s.sections[2].bars == 1);
    CHECK (s.tracks[0].parts.size() == 3);
    CHECK (s.order == std::vector<std::string> { "a" });

    // A part longer than its section makes the section grow; clips too.
    s.tracks[0].parts[2].bars = 4;
    conform (s);
    CHECK (s.sections[2].bars == 4);
}

TEST_CASE ("content edits go to the section they name", "[sections][commands]")
{
    auto s = threeSections();
    const auto toggled = apply (s, ToggleStep { "kick", 30, "verse" });
    CHECK_FALSE (toggled.tracks[0].parts[1].steps[30]);
    CHECK (toggled.tracks[0].parts[0] == s.tracks[0].parts[0]);

    CHECK (apply (s, ToggleStep { "kick", 20, "intro" }) == s);    // past a 1-bar part's end
    CHECK (apply (s, ToggleStep { "kick", 0, "missing" }) == s);   // no such section

    const auto first = apply (s, ToggleStep { "kick", 4 });        // "" is the first section
    CHECK (first.tracks[0].parts[0].steps[4]);

    Pattern p = patternFromSteps ({ 0, 16, 32, 63 });
    const auto longer = apply (s, SetSteps { "kick", p, 4, "chorus" });
    CHECK (longer.tracks[0].parts[2].bars == 4);
    CHECK (longer.tracks[0].parts[2].steps[63]);
    CHECK (longer.sections[2].bars == 4);  // grew to hold it
    const auto shorter = apply (longer, SetSteps { "kick", p, 1, "chorus" });
    CHECK_FALSE (shorter.tracks[0].parts[2].steps[16]);  // steps past the bars are cleared
    CHECK (apply (s, SetSteps { "kick", p, 3, "chorus" }) == s);  // 3 bars isn't a pattern length

    const auto notes = apply (s, SetNotes { "lead", 1, { { 2, 60, 1, 100 } }, "intro" });
    CHECK (notes.tracks[1].parts[0].notes.size() == 1);
    CHECK (notes.tracks[1].parts[2] == s.tracks[1].parts[2]);
}

TEST_CASE ("a track added to a sectioned song gets a part in every section", "[sections][commands]")
{
    auto s = threeSections();
    Track hat = drum ("hat", { 2 });  // one part only
    const auto added = apply (s, AddTrack { hat });
    REQUIRE (added.findTrack ("hat") != nullptr);
    CHECK (added.findTrack ("hat")->parts.size() == 3);
    CHECK (added.findTrack ("hat")->parts[0].steps[2]);
}

TEST_CASE ("a drum pattern made longer repeats to fill", "[sections]")
{
    const auto p = patternFromSteps ({ 0, 4 });
    const auto two = resizeSteps (p, 1, 2);
    CHECK (two[16]);
    CHECK (two[20]);
    const auto back = resizeSteps (two, 2, 1);
    CHECK (back == p);
}
