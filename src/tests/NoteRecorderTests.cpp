// Recording a take from the keys into the synth pattern (docs/phase10-note-recording.md).

#include <catch2/catch_test_macros.hpp>

#include "commands/NoteRecorder.h"

#include <tuple>

using namespace livedaw::commands;

namespace
{
Note note (int step, int key, int length = 1, int velocity = 100) { return { step, key, length, velocity }; }
KeyStamp down (double at, int key, int velocity = 100) { return { at, key, velocity, true }; }
KeyStamp up (double at, int key) { return { at, key, 0, false }; }

/** Plays (key, from, to) presses one after another. */
std::vector<Note> play (NoteRecorder& r, std::initializer_list<std::tuple<int, double, double>> presses)
{
    for (const auto& [key, from, to] : presses)
    {
        r.add (down (from, key));
        r.add (up (to, key));
    }
    return r.notes();
}
}

TEST_CASE ("a note lands on the nearest 16th, with its length in 16ths", "[recording]")
{
    NoteRecorder r ({}, 1);
    CHECK (play (r, { { 45, 4.3, 6.2 } }) == std::vector<Note> { note (4, 45, 2) });
    NoteRecorder late ({}, 1);
    CHECK (play (late, { { 45, 4.5, 5.0 } }) == std::vector<Note> { note (5, 45, 1) });  // halfway rounds later
    NoteRecorder early ({}, 1);
    CHECK (play (early, { { 45, 3.6, 3.7 } }) == std::vector<Note> { note (4, 45, 1) });  // a tap is still one 16th
}

TEST_CASE ("notes appear when their key goes up, with their velocity", "[recording]")
{
    NoteRecorder r ({}, 1);
    CHECK_FALSE (r.add (down (0.0, 40, 64)));
    CHECK (r.notes().empty());
    CHECK (r.add (up (3.9, 40)));
    CHECK (r.notes() == std::vector<Note> { note (0, 40, 4, 64) });
    CHECK (r.recorded() == 1);
    CHECK_FALSE (r.add (up (5.0, 40)));  // a key-up with nothing held changes nothing
}

TEST_CASE ("a key-down with velocity 0 is a key-up", "[recording]")
{
    NoteRecorder r ({}, 1);
    r.add (down (2.0, 50));
    CHECK (r.add (down (4.0, 50, 0)));
    CHECK (r.notes() == std::vector<Note> { note (2, 50, 2) });
}

TEST_CASE ("later passes of the loop land on the same pattern steps", "[recording]")
{
    NoteRecorder r ({}, 2);
    CHECK (play (r, { { 45, 32.0 + 3.0, 32.0 + 4.0 }, { 47, 64.0 + 20.0, 64.0 + 21.0 } }) == std::vector<Note> { note (3, 45), note (20, 47) });
    // The last 16th of a pass, played early, is step 1 of the next.
    NoteRecorder wrap ({}, 1);
    CHECK (play (wrap, { { 45, 15.7, 16.4 } }) == std::vector<Note> { note (0, 45, 1) });
}

TEST_CASE ("a note held over the pattern's end is cut there", "[recording]")
{
    NoteRecorder r ({}, 1);
    CHECK (play (r, { { 45, 12.0, 20.0 } }) == std::vector<Note> { note (12, 45, 4) });
    NoteRecorder huge ({}, 1);
    CHECK (play (huge, { { 45, 0.0, 100.0 } }) == std::vector<Note> { note (0, 45, 16) });
}

TEST_CASE ("overdub keeps what was there, and replaces a note on the same step and key", "[recording]")
{
    NoteRecorder r ({ note (0, 45, 2), note (8, 48) }, 1);
    CHECK (play (r, { { 52, 4.0, 5.0 }, { 48, 8.1, 10.0 } }) == std::vector<Note> { note (0, 45, 2), note (4, 52), note (8, 48, 2) });
    CHECK (r.recorded() == 2);
}

TEST_CASE ("chords and overlapping keys are recorded each on their own", "[recording]")
{
    NoteRecorder r ({}, 1);
    r.add (down (0.0, 45));
    r.add (down (0.1, 48));
    r.add (down (0.2, 52));
    r.add (up (1.0, 48));
    r.add (up (2.0, 45));
    r.add (up (4.0, 52));
    CHECK (r.notes() == std::vector<Note> { note (0, 45, 2), note (0, 48), note (0, 52, 4) });
}

TEST_CASE ("the same key pressed twice without a key-up ends the first note", "[recording]")
{
    NoteRecorder r ({}, 1);
    r.add (down (0.0, 45));
    CHECK (r.add (down (4.0, 45)));
    r.add (up (6.0, 45));
    CHECK (r.notes() == std::vector<Note> { note (0, 45, 4), note (4, 45, 2) });
}

TEST_CASE ("the count-in: a hit just before bar 1 counts, earlier ones don't", "[recording]")
{
    NoteRecorder r ({}, 1);
    CHECK (play (r, { { 40, -4.0, -3.0 }, { 45, -0.3, 1.0 } }) == std::vector<Note> { note (0, 45, 1) });
}

TEST_CASE ("ending a take: held keys become notes ending there; PANIC drops them", "[recording]")
{
    NoteRecorder r ({}, 1);
    r.add (down (2.0, 45));
    r.add (down (3.0, 47));
    CHECK (r.finish (6.0));
    CHECK (r.notes() == std::vector<Note> { note (2, 45, 4), note (3, 47, 3) });
    CHECK_FALSE (r.finish (8.0));

    NoteRecorder p ({}, 1);
    p.add (down (2.0, 45));
    p.dropHeld();
    CHECK_FALSE (p.finish (6.0));
    CHECK (p.notes().empty());
}

TEST_CASE ("a full pattern drops new notes and counts them", "[recording]")
{
    std::vector<Note> full;
    for (int i = 0; i < maxSynthNotes; ++i)
        full.push_back (note (i % 64, 20 + i / 64));
    NoteRecorder r (full, 4);
    CHECK_FALSE (r.add (down (1.0, 100)));
    CHECK_FALSE (r.add (up (2.0, 100)));
    CHECK (r.dropped() == 1);
    CHECK (r.notes().size() == static_cast<std::size_t> (maxSynthNotes));
    CHECK_FALSE (r.add (down (1.0, 20)));
    CHECK (r.add (up (3.0, 20)));  // replacing a note on the same step and key still fits
    CHECK (r.notes().size() == static_cast<std::size_t> (maxSynthNotes));
}

TEST_CASE ("an edit during the take is recorded on top of", "[recording]")
{
    NoteRecorder r ({ note (0, 45) }, 1);
    r.add (down (4.0, 47));
    r.setPattern ({ note (8, 50) }, 2);
    r.add (up (5.0, 47));
    CHECK (r.notes() == std::vector<Note> { note (4, 47), note (8, 50) });
    CHECK (r.bars() == 2);
}
