// The whole path: CommandStore -> SongSync -> engine, checked at sample level.

#include <catch2/catch_test_macros.hpp>

#include "commands/SongSync.h"
#include "engine/Engine.h"

#include <array>
#include <vector>

using namespace livedaw;
using namespace livedaw::commands;

namespace
{
constexpr int blockSize = 128;

Song startSong()
{
    Song s;  // 120 BPM: a beat is 24000 samples, a bar 96000
    s.bpm = 120;
    s.masterVolume = 1.0f;
    return s;
}

struct Rig
{
    double t = 0.0;
    CommandStore store { startSong(), [this] { return t; } };
    Engine engine;
    SongSync sync { store, engine.songs() };
    std::vector<float> out;
    int position = 0;

    Rig()
    {
        engine.prepare (48000.0, blockSize);
        sync.update (false);
    }

    /** One block on the audio thread, with no message-thread sync after it. */
    void audioBlock()
    {
        std::vector<float> l (blockSize), r (blockSize);
        std::array<float*, 2> ch { l.data(), r.data() };
        engine.process (ch.data(), 2, blockSize);
        out.insert (out.end(), l.begin(), l.end());
        position += blockSize;
    }

    /** Runs blocks until `until` samples have played; the message thread syncs between blocks. */
    void runTo (int until)
    {
        while (position < until)
        {
            audioBlock();
            sync.update (engine.isPlaying());
        }
    }

    std::vector<int> clicks() const
    {
        std::vector<int> found;
        for (std::size_t i = 0; i < out.size(); ++i)
            if (out[i] != 0.0f && (i == 0 || out[i - 1] == 0.0f))
                found.push_back (static_cast<int> (i));
        return found;
    }

    /** The song the audio thread is playing right now. */
    const Song& audioSong() { return *engine.songs().get(); }
};
}

TEST_CASE ("a queued edit lands on the next bar, then becomes one undo step", "[sync]")
{
    Rig rig;
    rig.engine.play();
    rig.runTo (10000);
    rig.store.enqueue ({ SetMetronome { true } }, "Metronome on");
    rig.sync.update (true);
    CHECK_FALSE (rig.store.present().metronome);  // still waiting

    rig.runTo (96000 + 2 * blockSize);
    CHECK (rig.clicks().front() == 96000);
    CHECK (rig.store.present().metronome);
    CHECK (rig.store.pendingLabels().empty());
    CHECK (rig.store.undoLabel() == "Metronome on");

    // One undo, and the click stops from the next block.
    rig.store.undo();
    rig.sync.update (true);
    const auto before = rig.clicks().size();
    rig.runTo (96000 * 2);
    CHECK (rig.clicks().size() == before);
}

TEST_CASE ("several queued edits land together on the same downbeat", "[sync]")
{
    Rig rig;
    rig.engine.play();
    rig.runTo (5000);
    rig.store.enqueue ({ SetMetronome { true } }, "Metronome on");
    rig.sync.update (true);
    rig.runTo (20000);
    rig.store.enqueue ({ SetTempo { 90 } }, "Tempo 90");  // queued later in the same bar
    rig.sync.update (true);

    rig.runTo (96000 + 2 * 32000 + blockSize);
    CHECK (rig.clicks() == std::vector<int> { 96000, 128000, 160000 });  // both on bar 2: click at 90 BPM
    CHECK (rig.store.undoLabel() == "Metronome on, Tempo 90");
}

TEST_CASE ("an edit made now plays at once while another waits for the bar", "[sync]")
{
    Rig rig;
    rig.engine.play();
    rig.runTo (1000);
    rig.store.enqueue ({ SetTempo { 60 } }, "Tempo 60");
    rig.store.dispatch (SetMetronome { true }, "Metronome on");  // a click on the UI: now
    rig.sync.update (true);
    rig.runTo (96000 + 4 * blockSize);
    const auto c = rig.clicks();
    REQUIRE (c.size() >= 4);
    CHECK (c[0] == 24000);   // the metronome came in at the next beat
    CHECK (c[3] == 96000);   // and the tempo change waited for the bar
    CHECK (rig.audioSong() == rig.store.present());
    CHECK (rig.store.present().bpm == 60);
    CHECK (rig.store.present().metronome);
}

TEST_CASE ("cancelling a queued edit just as the bar passes still ends in agreement", "[sync]")
{
    Rig rig;
    rig.engine.play();
    rig.runTo (90000);
    rig.store.enqueue ({ SetMetronome { true } }, "Metronome on");
    rig.sync.update (true);

    // The bar passes (the audio thread applies it) before the message thread hears about it...
    rig.runTo (96000 - blockSize);
    rig.audioBlock();
    rig.audioBlock();
    REQUIRE (rig.audioSong().metronome);
    // ...and the musician cancels it in the same moment.
    CHECK (rig.store.cancelLastPending() == "Metronome on");
    rig.sync.update (true);
    rig.runTo (96000 + 3 * blockSize);
    CHECK_FALSE (rig.store.present().metronome);
    CHECK (rig.audioSong() == rig.store.present());
}

TEST_CASE ("while stopped, queued edits apply at once", "[sync]")
{
    Rig rig;
    rig.store.enqueue ({ SetTempo { 140 } }, "Tempo 140");
    CHECK (rig.sync.update (false));
    CHECK (rig.store.present().bpm == 140);
    CHECK (rig.store.undoLabel() == "Tempo 140");
    rig.runTo (blockSize);
    CHECK (rig.audioSong().bpm == 140);
}
