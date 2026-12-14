// Show mode: what Claude may change while the song is performed (docs/phase19-show-mode.md).

#include <catch2/catch_test_macros.hpp>

#include "commands/ShowMode.h"

using namespace livedaw::commands;

namespace
{
ShowState show() { return { { "mine" }, "verse", "chorus" }; }
}

TEST_CASE ("show mode refuses anything the audience can hear", "[show-mode]")
{
    const auto s = show();
    Track t;
    t.id = "t";
    for (const Command& c : std::vector<Command> { SetTempo { 140 }, SetMetronome { true }, SetMasterVolume { 0.5f }, UpdateTrack { "kick", {} },
                                                   AddTrack { t }, RemoveTrack { "kick" }, SetSynthPreset { "x", "" }, SetDrumSample { "kick", "a.wav" },
                                                   SetOrder { { "mine" }, false }, ReplaceSong { defaultSong() }, SetEffects {} })
    {
        CAPTURE (c.index());
        CHECK_FALSE (showModeVeto ({ c }, s).empty());
    }
}

TEST_CASE ("show mode allows new sections and edits to Claude's own", "[show-mode]")
{
    const auto s = show();
    CHECK (showModeVeto ({ AddSection { { "break", "Break", 8 }, "" } }, s).empty());
    CHECK (showModeVeto ({ DuplicateSection { "chorus", "chorus-2", "Chorus 2" } }, s).empty());
    CHECK (showModeVeto ({ ToggleStep { "kick", 0, "mine" } }, s).empty());
    CHECK (showModeVeto ({ SetSteps { "kick", {}, 1, "mine" } }, s).empty());
    CHECK (showModeVeto ({ SetNotes { "bass", 1, {}, "mine" } }, s).empty());
    CHECK (showModeVeto ({ SetClips { "loop", {}, "mine" } }, s).empty());
    CHECK (showModeVeto ({ UpdateSection { "mine", std::string ("Mine"), 4 } }, s).empty());
    CHECK (showModeVeto ({ MoveSection { "mine", 0 } }, s).empty());
    CHECK (showModeVeto ({ RemoveSection { "mine" } }, s).empty());
    // A section made in the same call can be filled in by it.
    CHECK (showModeVeto ({ DuplicateSection { "chorus", "drop", "Drop" }, SetSteps { "kick", {}, 1, "drop" } }, s).empty());
}

TEST_CASE ("show mode refuses edits to sections Claude didn't make, or that are playing", "[show-mode]")
{
    auto s = show();
    CHECK_FALSE (showModeVeto ({ ToggleStep { "kick", 0, "intro" } }, s).empty());
    CHECK_FALSE (showModeVeto ({ UpdateSection { "intro", std::string ("x"), std::nullopt } }, s).empty());
    CHECK_FALSE (showModeVeto ({ RemoveSection { "intro" } }, s).empty());
    s.claudeSections = { "verse", "chorus" };  // even its own, once playing or launched
    CHECK_FALSE (showModeVeto ({ ToggleStep { "kick", 0, "verse" } }, s).empty());
    CHECK_FALSE (showModeVeto ({ ToggleStep { "kick", 0, "chorus" } }, s).empty());
    // One refused command refuses the whole call.
    CHECK_FALSE (showModeVeto ({ AddSection { { "b", "B", 1 }, "" }, SetTempo { 100 } }, s).empty());
}

TEST_CASE ("the show guard keeps Claude's sections until launched, and forgets them when switched off", "[show-mode]")
{
    ShowGuard g;
    const ToolOutcome undo { ToolOutcome::Kind::undo, {}, {}, {} };
    const ToolOutcome tempo { ToolOutcome::Kind::edit, { SetTempo { 99 } }, "Tempo", {} };
    CHECK (g.veto (tempo, "a", "").empty());  // off: anything goes
    CHECK (g.veto (undo, "a", "").empty());
    g.applied ({ AddSection { { "x", "X", 1 }, "" } });
    CHECK (g.sections().empty());  // made in rehearsal: not tracked

    g.setOn (true);
    CHECK_FALSE (g.veto (tempo, "a", "").empty());
    CHECK_FALSE (g.veto (undo, "a", "").empty());
    g.applied ({ DuplicateSection { "a", "a-2", "A 2" } });
    CHECK (g.sections() == std::set<std::string> { "a-2" });
    const ToolOutcome edit { ToolOutcome::Kind::edit, { ToggleStep { "kick", 3, "a-2" } }, "Kick", {} };
    CHECK (g.veto (edit, "a", "").empty());
    CHECK_FALSE (g.veto (edit, "a", "a-2").empty());  // launched: waiting to play

    g.release ("a-2");
    CHECK (g.sections().empty());
    CHECK_FALSE (g.veto (edit, "a", "").empty());

    g.applied ({ AddSection { { "y", "Y", 1 }, "" } });
    Song song = defaultSong();
    g.keepOnly (song);  // the song has no "y" (undone)
    CHECK (g.sections().empty());

    g.applied ({ AddSection { { "z", "Z", 1 }, "" } });
    g.setOn (false);
    CHECK (g.sections().empty());
}
