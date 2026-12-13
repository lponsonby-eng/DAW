// Controller events -> commands on the message thread, with knob pickup.

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "controllers/ControlActions.h"

using namespace livedaw;
using namespace livedaw::controllers;
using namespace livedaw::commands;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;
using Kind = ActionResult::Kind;

namespace
{
ControlEvent knob (Action action, int track, int value, int binding = 0, bool relative = false)
{
    ControlEvent e;
    e.kind = relative ? ControlEvent::Kind::delta : ControlEvent::Kind::absolute;
    e.action = action;
    e.track = track;
    e.value = value;
    e.binding = binding;
    return e;
}

ControlEvent press (Action action, int track = 0)
{
    ControlEvent e;
    e.kind = ControlEvent::Kind::press;
    e.action = action;
    e.track = track;
    e.binding = 50;
    return e;
}

float volumeAfter (const ActionResult& r, const Song& song, const std::string& id)
{
    REQUIRE (r.kind == Kind::edit);
    return commands::apply (song, *r.command).findTrack (id)->volume;
}
}

TEST_CASE ("absolute knobs pick up: nothing happens until the knob reaches the level", "[actions]")
{
    ControlActions actions;
    auto song = defaultSong();  // kick at 0.9
    auto r = actions.apply (knob (Action::trackVolume, 1, 20), song);
    CHECK (r.kind == Kind::none);
    CHECK_THAT (r.note, ContainsSubstring ("pickup, turn up to 0.90"));

    r = actions.apply (knob (Action::trackVolume, 1, 120), song);  // passed through 0.9
    CHECK (volumeAfter (r, song, "kick") == Approx (120 / 127.0));
    song = commands::apply (song, *r.command);
    CHECK (r.coalesceKey == std::optional<std::string> ("vol:kick"));
    CHECK (r.label == "Kick volume 0.94");

    r = actions.apply (knob (Action::trackVolume, 1, 100), song);  // engaged: follows
    CHECK (volumeAfter (r, song, "kick") == Approx (100 / 127.0));
    song = commands::apply (song, *r.command);

    // Changed elsewhere (a slider, undo): the knob has to pick it up again.
    song = commands::apply (song, UpdateTrack { "kick", { .volume = 0.2f } });
    r = actions.apply (knob (Action::trackVolume, 1, 101), song);
    CHECK (r.kind == Kind::none);
    CHECK_THAT (r.note, ContainsSubstring ("turn down to 0.20"));
}

TEST_CASE ("a knob already at the level takes over at once", "[actions]")
{
    ControlActions actions;
    const auto song = defaultSong();
    const auto r = actions.apply (knob (Action::trackVolume, 1, 114), song);  // 0.898, kick is 0.9
    CHECK (volumeAfter (r, song, "kick") == Approx (114 / 127.0));
}

TEST_CASE ("relative knobs step from the current value, clamped", "[actions]")
{
    ControlActions actions;
    const auto song = defaultSong();
    CHECK (volumeAfter (actions.apply (knob (Action::trackVolume, 1, 3, 0, true), song), song, "kick") == Approx (0.93));
    CHECK (volumeAfter (actions.apply (knob (Action::trackVolume, 1, 50, 0, true), song), song, "kick") == 1.0f);
    const auto tempo = actions.apply (knob (Action::tempo, 0, -2, 1, true), song);
    REQUIRE (tempo.kind == Kind::edit);
    CHECK (commands::apply (song, *tempo.command).bpm == 108.0);
}

TEST_CASE ("pan and tempo knob ranges", "[actions]")
{
    ControlActions actions;
    auto song = defaultSong();
    song = commands::apply (song, UpdateTrack { "kick", { .pan = 0.0f } });
    auto r = actions.apply (knob (Action::trackPan, 1, 64), song);  // centre
    REQUIRE (r.kind == Kind::edit);
    CHECK (commands::apply (song, *r.command).tracks[0].pan == 0.0f);

    song = commands::apply (song, SetTempo { 124 });
    r = actions.apply (knob (Action::tempo, 0, 64, 2), song);  // 60 + 64
    REQUIRE (r.kind == Kind::edit);
    CHECK (commands::apply (song, *r.command).bpm == 124.0);
    CHECK (r.coalesceKey == std::optional<std::string> ("tempo"));
}

TEST_CASE ("buttons: mute and solo toggle, the rest pass through", "[actions]")
{
    ControlActions actions;
    const auto song = defaultSong();
    auto r = actions.apply (press (Action::trackMute, 2), song);
    REQUIRE (r.kind == Kind::edit);
    CHECK (r.label == "Snare mute");
    CHECK (commands::apply (song, *r.command).tracks[1].mute);
    r = actions.apply (press (Action::trackSolo, 3), song);
    CHECK (r.label == "Hi-hat solo");
    CHECK_FALSE (r.coalesceKey.has_value());

    CHECK (actions.apply (press (Action::trackMute, 9), song).note == "no track 9 in this song");
    CHECK (actions.apply (press (Action::undo), song).kind == Kind::undo);
    CHECK (actions.apply (press (Action::redo), song).kind == Kind::redo);
    CHECK (actions.apply (press (Action::cancelQueued), song).kind == Kind::cancelQueued);
    CHECK (actions.apply (press (Action::metronome), song).label == "Metronome on");
    CHECK (actions.apply (press (Action::record), song).kind == Kind::record);
    const auto panic = actions.apply (press (Action::panic), song);
    CHECK ((panic.kind == Kind::none && panic.note == "PANIC"));  // done already, on the MIDI thread
}

TEST_CASE ("section buttons launch a section by number, or the next one", "[actions][sections]")
{
    Song song = defaultSong();
    song = commands::apply (song, AddSection { { "chorus", "Chorus", 4 }, {} });
    ControlActions actions;

    auto r = actions.apply (press (Action::launchSection, 2), song);
    CHECK (r.kind == Kind::launchSection);
    CHECK (r.section == 1);
    CHECK_THAT (r.note, ContainsSubstring ("Chorus"));

    r = actions.apply (press (Action::launchSection, 3), song);  // no third section
    CHECK (r.kind == Kind::none);
    CHECK_THAT (r.note, ContainsSubstring ("no section 3"));

    r = actions.apply (press (Action::nextSection), song);
    CHECK (r.kind == Kind::launchSection);
    CHECK (r.section == -1);
}

TEST_CASE ("next-song asks the app for the setlist's next song", "[actions][setlist]")
{
    ControlActions actions;
    const auto r = actions.apply (press (Action::nextSong), defaultSong());
    CHECK (r.kind == Kind::nextSong);
    CHECK (r.note == "next song");
}

TEST_CASE ("the filter knob sets the master filter, open in the middle, without touching the song", "[actions]")
{
    ControlActions actions;
    const auto song = defaultSong();
    auto r = actions.apply (knob (Action::filter, 0, 0), song);
    CHECK (r.kind == Kind::filter);
    CHECK (r.filter == Approx (-1.0f).margin (0.02));
    CHECK_FALSE (r.command.has_value());
    CHECK_THAT (r.note, ContainsSubstring ("low-pass"));

    r = actions.apply (knob (Action::filter, 0, 64), song);
    CHECK (r.filter == 0.0f);
    CHECK (r.note == "filter open");
    r = actions.apply (knob (Action::filter, 0, 65), song);  // just off the middle still opens it
    CHECK (r.filter == 0.0f);
    r = actions.apply (knob (Action::filter, 0, 127), song);
    CHECK (r.filter == Approx (1.0f));
    CHECK_THAT (r.note, ContainsSubstring ("high-pass 100%"));

    // A relative knob moves on from where the filter is.
    r = actions.apply (knob (Action::filter, 0, 5, 1, true), song, 0.5f);
    CHECK (r.filter == Approx (0.6f));
    r = actions.apply (knob (Action::filter, 0, -100, 1, true), song, 0.5f);
    CHECK (r.filter == Approx (-1.0f));
}
