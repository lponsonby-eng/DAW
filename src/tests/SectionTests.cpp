// Phase 12: song sections, the model and the file format. See docs/phase12-song-sections.md.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "commands/Command.h"
#include "commands/SongFile.h"

#include <array>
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
    const auto file = fs::path (LIVEDAW_SONGS_DIR) / "one-loop.json";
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
    s.tracks.back().parts[0].clips.push_back ({ "b.wav", 6, 0 });  // played once, from bar 6
    CHECK (legacySectionBars (s) == 6);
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

// --- Step 2: section commands, undo and Claude's tools -------------------------------------------

#include "commands/CommandStore.h"
#include "commands/Tools.h"

using nlohmann::json;

TEST_CASE ("sections can be added, renamed, resized, duplicated, moved and removed", "[sections][commands]")
{
    auto s = threeSections();

    const auto added = apply (s, AddSection { { "break", "Break", 2 }, "intro" });
    REQUIRE (added.sections.size() == 4);
    CHECK (added.sections[1].id == "break");
    CHECK (added.tracks[0].parts.size() == 4);
    CHECK (added.tracks[0].parts[2] == s.tracks[0].parts[1]);  // the verse's part moved along
    CHECK (apply (s, AddSection { { "verse", "Again", 1 }, "" }) == s);  // id taken

    const auto renamed = apply (s, UpdateSection { "verse", "Verse 1", std::nullopt });
    CHECK (renamed.sections[1].name == "Verse 1");
    CHECK (renamed.sections[1].bars == 4);

    // Made 1 bar, the verse's 2-bar kick is cut to its first bar.
    const auto shorter = apply (s, UpdateSection { "verse", std::nullopt, 1 });
    CHECK (shorter.sections[1].bars == 1);
    CHECK (shorter.tracks[0].parts[1].bars == 1);
    CHECK_FALSE (shorter.tracks[0].parts[1].steps[16]);
    // Made 3 bars, the chorus' 2-bar synth part stays (it fits).
    CHECK (apply (s, UpdateSection { "chorus", std::nullopt, 3 }).tracks[1].parts[2] == s.tracks[1].parts[2]);

    const auto copy = apply (s, DuplicateSection { "chorus", "chorus-2", "Chorus 2" });
    REQUIRE (copy.sections.size() == 4);
    CHECK (copy.sections[3].id == "chorus-2");
    CHECK (copy.sections[3].bars == 2);
    CHECK (copy.tracks[1].parts[3] == copy.tracks[1].parts[2]);

    const auto moved = apply (s, MoveSection { "chorus", 0 });
    CHECK (moved.sections[0].id == "chorus");
    CHECK (moved.tracks[1].parts[0] == s.tracks[1].parts[2]);
    CHECK (moved.order == s.order);  // the order names ids, so it doesn't change

    const auto removed = apply (s, RemoveSection { "verse" });
    CHECK (removed.sections.size() == 2);
    CHECK (removed.tracks[0].parts.size() == 2);
    CHECK (removed.order == std::vector<std::string> { "intro", "chorus" });
    auto one = s;
    one = apply (one, RemoveSection { "intro" });
    one = apply (one, RemoveSection { "verse" });
    CHECK (apply (one, RemoveSection { "chorus" }) == one);  // the last one stays

    const auto ordered = apply (s, SetOrder { { "chorus", "nope", "intro" }, false });
    CHECK (ordered.order == std::vector<std::string> { "chorus", "intro" });
    CHECK_FALSE (ordered.orderLoops);
}

TEST_CASE ("shortening a section trims its clips", "[sections][commands]")
{
    Song s;
    Track audio;
    audio.id = "stem";
    audio.type = TrackType::audio;
    audio.parts[0].clips = { { "a.wav", 1, 8 }, { "b.wav", 6, 0 } };
    s.tracks.push_back (audio);
    conform (s);
    REQUIRE (s.sections[0].bars == 8);
    const auto shorter = apply (s, UpdateSection { "a", std::nullopt, 4 });
    CHECK (shorter.sections[0].bars == 4);
    CHECK (shorter.tracks[0].parts[0].clips == std::vector<Clip> { { "a.wav", 1, 4 } });
}

TEST_CASE ("each section edit is one undo step", "[sections][commands]")
{
    CommandStore store (threeSections());
    const auto before = store.present();
    store.dispatch (DuplicateSection { "verse", "verse-2", "Verse 2" }, "Duplicate");
    store.dispatch (ToggleStep { "kick", 2, "verse-2" }, "Kick step 3");
    REQUIRE (store.present().sections.size() == 4);
    store.undo();
    store.undo();
    CHECK (store.present() == before);
}

TEST_CASE ("Claude's section tools", "[sections][tools]")
{
    const auto s = threeSections();
    const auto run = [&s] (const std::string& tool, const json& input, std::string_view section = {}) {
        return planToolCall (tool, input, s, section);
    };

    auto o = run ("add_section", { { "name", "Big Chorus" }, { "bars", 8 }, { "after", "chorus" } });
    REQUIRE (o.kind == ToolOutcome::Kind::edit);
    auto after = applyAll (s, o.commands);
    CHECK (after.sections.back().id == "big-chorus");
    CHECK (after.sections.back().bars == 8);
    CHECK (o.label == "Add section Big Chorus (id big-chorus), 8 bars");
    CHECK_THAT (run ("add_section", { { "name", "X" }, { "after", "outro" } }).message, ContainsSubstring ("No section with id \"outro\""));

    o = run ("duplicate_section", { { "section", "verse" } });
    REQUIRE (o.kind == ToolOutcome::Kind::edit);
    after = applyAll (s, o.commands);
    CHECK (after.sections[2].name == "Verse 2");
    CHECK (after.tracks[0].parts[2] == s.tracks[0].parts[1]);

    o = run ("update_section", { { "section", "intro" }, { "name", "Opening" }, { "bars", 2 } });
    REQUIRE (o.kind == ToolOutcome::Kind::edit);
    CHECK (applyAll (s, o.commands).sections[0].name == "Opening");
    CHECK (run ("update_section", { { "section", "intro" } }).kind == ToolOutcome::Kind::error);

    o = run ("move_section", { { "section", "chorus" }, { "position", 1 } });
    CHECK (applyAll (s, o.commands).sections[0].id == "chorus");

    o = run ("set_song_order", { { "sections", { "intro", "chorus", "chorus" } }, { "loop", true } });
    REQUIRE (o.kind == ToolOutcome::Kind::edit);
    after = applyAll (s, o.commands);
    CHECK (after.order == std::vector<std::string> { "intro", "chorus", "chorus" });
    CHECK (after.orderLoops);
    CHECK (o.label == "Song order: Intro, Chorus, Chorus, then loop");
    CHECK_THAT (run ("set_song_order", { { "sections", { "bridge" } } }).message, ContainsSubstring ("No section with id \"bridge\""));

    o = run ("remove_section", { { "section", "verse" } });
    CHECK (applyAll (s, o.commands).sections.size() == 2);
}

TEST_CASE ("content tools work on the edited section, or the one named", "[sections][tools]")
{
    const auto s = threeSections();
    // The musician is editing the chorus: Claude's edit goes there.
    auto o = planToolCall ("set_pattern", { { "track_id", "kick" }, { "steps", { 1, 9 } }, { "mode", "replace" } }, s, "chorus");
    REQUIRE (o.kind == ToolOutcome::Kind::edit);
    auto after = applyAll (s, o.commands);
    CHECK (after.tracks[0].parts[2].steps[0]);
    CHECK (after.tracks[0].parts[1] == s.tracks[0].parts[1]);
    CHECK_THAT (o.label, ContainsSubstring ("in Chorus"));

    // Named explicitly, with a longer pattern.
    o = planToolCall ("set_pattern", { { "track_id", "kick" }, { "steps", { 1, 33 } }, { "mode", "add" }, { "bars", 4 }, { "section", "verse" } }, s, "chorus");
    REQUIRE (o.kind == ToolOutcome::Kind::edit);
    after = applyAll (s, o.commands);
    CHECK (after.tracks[0].parts[1].bars == 4);
    CHECK (after.tracks[0].parts[1].steps[32]);
    CHECK (after.tracks[0].parts[1].steps[48]);  // the old 2 bars repeated to fill

    CHECK_THAT (planToolCall ("set_pattern", { { "track_id", "kick" }, { "steps", { 17 } }, { "mode", "replace" }, { "section", "intro" } }, s).message,
                ContainsSubstring ("past the end of a 1 bar pattern"));
    CHECK_THAT (planToolCall ("set_notes", { { "track_id", "lead" }, { "notes", json::array() }, { "mode", "replace" }, { "section", "coda" } }, s).message,
                ContainsSubstring ("No section with id \"coda\". Section ids: intro, verse, chorus."));
    // An edited section that's gone falls back to the first.
    o = planToolCall ("set_pattern", { { "track_id", "kick" }, { "steps", { 3 } }, { "mode", "add" } }, s, "gone");
    REQUIRE (o.kind == ToolOutcome::Kind::edit);
    CHECK (applyAll (s, o.commands).tracks[0].parts[0].steps[2]);
}

// --- Step 3: the section clock, and recording in a section ------------------------------------------

#include "commands/NoteRecorder.h"
#include "engine/SectionClock.h"

using livedaw::PendingLaunch;
using livedaw::SectionPosition;

TEST_CASE ("the section clock: loops, launches, and the song order", "[sections][clock]")
{
    const auto s = threeSections();  // intro 1 bar, verse 4, chorus 2
    PendingLaunch none;

    SectionPosition p = livedaw::startPosition (s, none, false);
    CHECK (p.section == 0);
    p = livedaw::nextBar (s, p, none, false);  // intro loops
    CHECK (p == SectionPosition { 0, 1, 1, -1, false });

    PendingLaunch toChorus { 2, false };
    p = livedaw::nextBar (s, p, toChorus, false);
    CHECK (p.section == 2);
    CHECK (p.runBar == 0);
    CHECK (toChorus.section == -1);  // used up

    // Mid-section, a launch waits for the end, unless it's for the next bar.
    PendingLaunch toVerse { 1, false };
    p = livedaw::nextBar (s, { 2, 1, 0, -1, false }, toVerse, false);
    CHECK (p.section == 2);
    CHECK (p.bar == 2);
    CHECK (toVerse.section == 1);
    PendingLaunch now { 1, true };
    CHECK (livedaw::nextBar (s, { 2, 1, 0, -1, false }, now, false).section == 1);

    // Following the order: intro, verse, verse, chorus, then loop (the song loops).
    PendingLaunch start;
    p = livedaw::startPosition (s, start, true);
    CHECK (p.orderPos == 0);
    std::vector<int> sections;
    for (int bar = 0; bar < 12; ++bar)
    {
        sections.push_back (p.section);
        p = livedaw::nextBar (s, p, none, true);
    }
    CHECK (sections == std::vector<int> { 0, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 0 });

    // The verse playing twice in a row is one run: its bars keep counting.
    p = { 1, 4, 3, 1, false };
    p = livedaw::nextBar (s, p, none, true);
    CHECK (p.section == 1);
    CHECK (p.runBar == 4);
    CHECK (p.orderPos == 2);

    auto stops = s;
    stops.orderLoops = false;
    p = livedaw::nextBar (stops, { 2, 2, 1, 3, false }, none, true);
    CHECK (p.stop);
}

TEST_CASE ("a take in a section wraps where the section does", "[sections][recording]")
{
    // A 3-bar section with a 2-bar pattern: each pass of the section starts the pattern again.
    NoteRecorder r ({}, 2);
    r.setSectionBars (3);
    const auto press = [&r] (double at, int key) {
        r.add ({ at, key, 100, true });
        r.add ({ at + 1, key, 0, false });
    };
    press (2 * 16 + 4, 40);  // the section's bar 3 is the pattern's bar 1: step 5
    press (3 * 16 + 8, 41);  // the second pass, bar 1: step 9
    press (4 * 16 + 2, 42);  // the second pass, bar 2: step 19
    REQUIRE (r.notes().size() == 3);
    CHECK (r.notes()[0].step == 4);
    CHECK (r.notes()[1].step == 8);
    CHECK (r.notes()[2].step == 18);
}

TEST_CASE ("cells: a track plays another section's part, from its first bar, looping at that section's length", "[sections][cells]")
{
    using livedaw::CellLaunch;
    using livedaw::TrackCell;
    const auto s = threeSections();  // intro 1 bar, verse 4, chorus 2
    const auto chorus = livedaw::sectionKey ("chorus");
    std::array<TrackCell, 2> cells {};
    std::array<CellLaunch, 2> launches {};

    // Playing the verse, bar 2; launch the chorus part on track 1 at the next bar.
    livedaw::SectionPosition verse { 1, 2, 1, -1, false };
    launches[1] = { true, chorus, false, true };
    livedaw::cellsAtBarLine (s, cells.data(), launches.data(), 2, verse, false, false);
    CHECK (cells[1] == TrackCell { chorus, 1, 0, false });
    CHECK_FALSE (launches[1].pending);
    CHECK (cells[0] == TrackCell {});  // the other track still follows
    auto play = livedaw::cellPlay (s, cells[1], verse);
    CHECK (play.section == 2);
    CHECK (play.bar == 1);
    CHECK (livedaw::cellPlay (s, cells[0], verse).section == 1);

    // It moves on and loops at the chorus' 2 bars while the verse goes on.
    verse.bar = 3;
    livedaw::cellsAtBarLine (s, cells.data(), launches.data(), 2, verse, false, false);
    CHECK (cells[1].bar == 2);
    verse.bar = 4;
    livedaw::cellsAtBarLine (s, cells.data(), launches.data(), 2, verse, false, false);
    CHECK (cells[1].bar == 1);
    CHECK (cells[1].runBar == 2);

    // It stays while the song moves to another section by itself...
    livedaw::SectionPosition intro { 0, 1, 0, -1, false };
    livedaw::cellsAtBarLine (s, cells.data(), launches.data(), 2, intro, false, false);
    CHECK (cells[1].key == chorus);
    // ...until a section is launched: every track follows again.
    livedaw::cellsAtBarLine (s, cells.data(), launches.data(), 2, intro, true, false);
    CHECK (cells[1] == TrackCell {});
}

TEST_CASE ("cells: launches wait for the section to start over unless asked for the next bar", "[sections][cells]")
{
    using livedaw::CellLaunch;
    using livedaw::TrackCell;
    const auto s = threeSections();
    std::array<TrackCell, 1> cells {};
    std::array<CellLaunch, 1> launches {};
    launches[0] = { true, livedaw::sectionKey ("intro"), false, false };
    livedaw::cellsAtBarLine (s, cells.data(), launches.data(), 1, { 1, 3, 2, -1, false }, false, false);
    CHECK (launches[0].pending);  // the verse is at bar 3: not yet
    CHECK (cells[0] == TrackCell {});
    livedaw::cellsAtBarLine (s, cells.data(), launches.data(), 1, { 1, 1, 4, -1, false }, false, false);  // it starts over
    CHECK (cells[0].key == livedaw::sectionKey ("intro"));

    // Stop, then back to the song.
    launches[0] = { true, 0, true, true };
    livedaw::cellsAtBarLine (s, cells.data(), launches.data(), 1, { 1, 2, 5, -1, false }, false, false);
    CHECK (cells[0].stopped);
    CHECK (livedaw::cellPlay (s, cells[0], { 1, 2, 5, -1, false }).stopped);
    launches[0] = { true, 0, false, true };
    livedaw::cellsAtBarLine (s, cells.data(), launches.data(), 1, { 1, 3, 6, -1, false }, false, false);
    CHECK (cells[0] == TrackCell {});

    // A launch waiting when play starts is due at once; a section that's gone means following.
    launches[0] = { true, livedaw::sectionKey ("gone"), false, false };
    livedaw::cellsAtBarLine (s, cells.data(), launches.data(), 1, { 0, 1, 0, -1, false }, false, true);
    CHECK (cells[0] == TrackCell {});
    cells[0] = { livedaw::sectionKey ("gone"), 1, 0, false };
    livedaw::cellsAtBarLine (s, cells.data(), launches.data(), 1, { 0, 1, 1, -1, false }, false, false);
    CHECK (cells[0] == TrackCell {});
}
