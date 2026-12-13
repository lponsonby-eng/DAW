#include <catch2/catch_test_macros.hpp>

#include "commands/CommandStore.h"

using namespace livedaw::commands;

namespace
{
/** A store with a clock the test moves by hand. */
struct Rig
{
    double t = 0.0;
    CommandStore store { defaultSong(), [this] { return t; } };
};

UpdateTrack kickVolume (float v)
{
    TrackChanges c;
    c.volume = v;
    return { "kick", c };
}
}

TEST_CASE ("an edit undoes and redoes", "[store]")
{
    Rig rig;
    auto& store = rig.store;
    REQUIRE (store.dispatch (SetTempo { 90 }, "Tempo 90"));
    CHECK (store.present().bpm == 90);
    CHECK (store.undoLabel() == "Tempo 90");
    CHECK (store.undo() == "Tempo 90");
    CHECK (store.present().bpm == 110);
    CHECK (store.redo() == "Tempo 90");
    CHECK (store.present().bpm == 90);
}

TEST_CASE ("a new edit clears redo", "[store]")
{
    Rig rig;
    rig.store.dispatch (SetTempo { 90 }, "a");
    rig.store.undo();
    rig.store.dispatch (SetTempo { 100 }, "b");
    CHECK_FALSE (rig.store.redo().has_value());
}

TEST_CASE ("a quick run of edits with the same key is one undo step", "[store]")
{
    Rig rig;
    for (float v : { 0.5f, 0.4f, 0.3f })
    {
        rig.store.dispatch (kickVolume (v), "Kick volume " + std::to_string (static_cast<int> (v * 10)), "vol:kick");
        rig.t += 100;
    }
    CHECK (rig.store.undoLabel() == std::optional<std::string> ("Kick volume 3"));  // named by where the drag ended
    rig.store.undo();
    CHECK (rig.store.present().tracks[0].volume == 0.9f);
}

TEST_CASE ("edits far apart stay separate undo steps", "[store]")
{
    Rig rig;
    rig.store.dispatch (kickVolume (0.5f), "Kick volume", "vol:kick");
    rig.t += 2000;
    rig.store.dispatch (kickVolume (0.3f), "Kick volume", "vol:kick");
    rig.store.undo();
    CHECK (rig.store.present().tracks[0].volume == 0.5f);
}

TEST_CASE ("an edit that changes nothing records nothing", "[store]")
{
    Rig rig;
    const auto before = rig.store.version();
    CHECK_FALSE (rig.store.dispatch (SetTempo { 110 }, "same"));
    CHECK_FALSE (rig.store.undoLabel().has_value());
    CHECK (rig.store.version() == before);
}

TEST_CASE ("queued edits wait until flushed, then undo as one step", "[store]")
{
    Rig rig;
    auto& store = rig.store;
    store.enqueue ({ SetTempo { 128 } }, "Tempo 128");
    store.enqueue ({ SetMetronome { true } }, "Metronome on");
    CHECK (store.present().bpm == 110);
    CHECK (store.projected().bpm == 128);
    CHECK (store.pendingLabels() == std::vector<std::string> { "Tempo 128", "Metronome on" });

    CHECK (store.flushPending());
    CHECK (store.present().bpm == 128);
    CHECK (store.present().metronome);
    CHECK (store.pendingLabels().empty());
    CHECK (store.undoLabel() == "Tempo 128, Metronome on");

    store.undo();
    CHECK (store.present().bpm == 110);
    CHECK_FALSE (store.present().metronome);
}

TEST_CASE ("the last queued batch can be cancelled", "[store]")
{
    Rig rig;
    rig.store.enqueue ({ SetTempo { 128 } }, "Tempo 128");
    CHECK (rig.store.cancelLastPending() == "Tempo 128");
    CHECK_FALSE (rig.store.flushPending());
    CHECK (rig.store.present().bpm == 110);
}

TEST_CASE ("only batches in the publication the audio thread applied are committed", "[store]")
{
    Rig rig;
    auto& store = rig.store;
    store.enqueue ({ SetTempo { 128 } }, "Tempo 128");
    store.markPendingPublished (1);
    store.enqueue ({ SetMetronome { true } }, "Metronome on");  // queued after publication 1
    store.markPendingPublished (2);

    CHECK (store.flushPublishedUpTo (1));
    CHECK (store.present().bpm == 128);
    CHECK_FALSE (store.present().metronome);
    CHECK (store.pendingLabels() == std::vector<std::string> { "Metronome on" });

    CHECK (store.flushPublishedUpTo (2));
    CHECK (store.present().metronome);
    CHECK (store.undoLabel() == "Metronome on");
}

TEST_CASE ("Claude's undo cancels a queued edit first, then undoes", "[store]")
{
    Rig rig;
    rig.store.dispatch (SetTempo { 90 }, "Tempo 90");
    rig.store.enqueue ({ SetMetronome { true } }, "Metronome on");
    CHECK (rig.store.undoLatest() == "Metronome on");
    CHECK (rig.store.present().bpm == 90);
    CHECK (rig.store.undoLatest() == "Tempo 90");
    CHECK (rig.store.present().bpm == 110);
}

TEST_CASE ("history keeps the last 200 steps", "[store]")
{
    Rig rig;
    for (int i = 0; i < 250; ++i)
        rig.store.dispatch (SetTempo { 60.0 + i % 2 }, "t" + std::to_string (i));
    int undos = 0;
    while (rig.store.undo())
        ++undos;
    CHECK (undos == static_cast<int> (CommandStore::historyLimit));
}

TEST_CASE ("snapshots are shared, not copied", "[store]")
{
    Rig rig;
    const auto a = rig.store.presentSnapshot();
    CHECK (rig.store.presentSnapshot() == a);
    rig.store.dispatch (SetTempo { 90 }, "x");
    CHECK (rig.store.presentSnapshot() != a);
    rig.store.undo();
    CHECK (rig.store.presentSnapshot() == a);  // undo hands back the very same snapshot
}

TEST_CASE ("reset replaces the song and clears history and queue", "[store]")
{
    Rig rig;
    rig.store.dispatch (SetTempo { 90 }, "Tempo 90");
    rig.store.enqueue ({ SetMetronome { true } }, "Metronome on");
    auto other = defaultSong();
    other.title = "Other";
    rig.store.reset (other);
    CHECK (rig.store.present().title == "Other");
    CHECK_FALSE (rig.store.undoLabel().has_value());
    CHECK_FALSE (rig.store.hasPending());
}

TEST_CASE ("a synth preset change undoes like any edit", "[store]")
{
    Rig rig;
    auto& store = rig.store;
    REQUIRE (store.dispatch (SetSynthPreset { "Basses/Bass 1.fxp" }, "Synth: Bass 1"));
    REQUIRE (store.dispatch (SetSynthPreset { "Pads/Pad 1.fxp" }, "Synth: Pad 1"));
    CHECK (store.undo() == "Synth: Pad 1");
    CHECK (store.present().synthPreset == "Basses/Bass 1.fxp");
    CHECK (store.undo() == "Synth: Bass 1");
    CHECK (store.present().synthPreset.empty());
    CHECK_FALSE (store.dispatch (SetSynthPreset { "../x.fxp" }, "Synth: x"));  // refused: no change, no undo step
    CHECK (store.redo() == "Synth: Bass 1");
}

namespace
{
Track synthTrackFor (const std::vector<Note>& notes = {})
{
    Track t;
    t.id = "synth";
    t.name = "Synth";
    t.type = TrackType::synth;
    t.parts[0].notes = notes;
    return t;
}
}

TEST_CASE ("a take of many edits, minutes apart, is one undo and one redo", "[store][take]")
{
    Rig rig;
    auto& store = rig.store;
    const auto before = store.present();
    store.beginTake();
    REQUIRE (store.dispatchInTake (AddTrack { synthTrackFor() }, "Record take (0 notes)"));
    std::vector<Note> notes;
    for (int i = 0; i < 5; ++i)
    {
        rig.t += 60'000.0;  // far beyond the coalescing window
        notes.push_back ({ i * 2, 45 + i, 1, 100 });
        REQUIRE (store.dispatchInTake (SetNotes { "synth", 1, notes }, "Record take (" + std::to_string (i + 1) + " notes)"));
    }
    store.endTake();
    CHECK (store.undoLabel() == "Record take (5 notes)");
    CHECK (store.undo() == "Record take (5 notes)");
    CHECK (store.present() == before);
    CHECK_FALSE (store.undoLabel().has_value());
    CHECK (store.redo() == "Record take (5 notes)");
    CHECK (store.present().synthTrack()->parts[0].notes.size() == 5);
}

TEST_CASE ("a take that changes nothing leaves no undo step", "[store][take]")
{
    Rig rig;
    rig.store.beginTake();
    rig.store.endTake();
    CHECK_FALSE (rig.store.undoLabel().has_value());
}

TEST_CASE ("an edit in the middle of a take is its own step; the take carries on in a new one", "[store][take]")
{
    Rig rig;
    auto& store = rig.store;
    store.dispatch (AddTrack { synthTrackFor() }, "Add synth");
    store.beginTake();
    store.dispatchInTake (SetNotes { "synth", 1, { { 0, 45, 1, 100 } } }, "Take (1 note)");
    store.dispatch (kickVolume (0.2f), "Kick volume");
    store.dispatchInTake (SetNotes { "synth", 1, { { 0, 45, 1, 100 }, { 4, 47, 1, 100 } } }, "Take (2 notes)");
    store.endTake();
    CHECK (store.undo() == "Take (2 notes)");
    CHECK (store.undo() == "Kick volume");
    CHECK (store.undo() == "Take (1 note)");
    CHECK (store.undo() == "Add synth");
}

TEST_CASE ("undo during a take: later notes start a new step", "[store][take]")
{
    Rig rig;
    auto& store = rig.store;
    store.dispatch (AddTrack { synthTrackFor() }, "Add synth");
    store.beginTake();
    store.dispatchInTake (SetNotes { "synth", 1, { { 0, 45, 1, 100 } } }, "Take (1 note)");
    CHECK (store.undo() == "Take (1 note)");
    store.dispatchInTake (SetNotes { "synth", 1, { { 8, 50, 1, 100 } } }, "Take (1 note)");
    CHECK (store.undo() == "Take (1 note)");
    CHECK (store.present().synthTrack()->parts[0].notes.empty());
    CHECK (store.undo() == "Add synth");
}

TEST_CASE ("outside a take, dispatchInTake is a plain edit", "[store][take]")
{
    Rig rig;
    rig.store.dispatchInTake (SetTempo { 90 }, "Tempo 90");
    rig.store.dispatchInTake (SetTempo { 95 }, "Tempo 95");
    CHECK (rig.store.undo() == "Tempo 95");
    CHECK (rig.store.undo() == "Tempo 90");
}
