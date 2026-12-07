#pragma once

#include "commands/CommandStore.h"
#include "engine/SnapshotExchange.h"

#include <cstdint>
#include <deque>
#include <limits>
#include <memory>
#include <utility>

namespace livedaw::commands
{
/** Keeps the audio thread's song in step with the CommandStore. Message thread only.

    Call update() after every store change and regularly (the UI timer does, at 30 Hz):
      - publishes the present song for immediate use when it changes;
      - publishes the projected song (present + queue) for the next bar line while edits are queued,
        and cancels it when the queue empties;
      - when the audio thread reports it applied a bar publication, commits the batches it carried
        as one undo step;
      - while stopped there's no bar line to wait for, so queued edits are committed at once;
      - if the audio thread ends up on a song the store doesn't have (a cancel racing a bar line),
        republishes the present song. */
class SongSync
{
public:
    SongSync (CommandStore& s, SnapshotExchange<Song>& e) : store (s), exchange (e) {}

    /** Returns true if the store changed (queued edits landed), so the UI should refresh. */
    bool update (bool transportPlaying);

private:
    CommandStore& store;
    SnapshotExchange<Song>& exchange;

    std::uint64_t seenVersion = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t handledBarSeq = 0;
    const Song* publishedNow = nullptr;
    std::shared_ptr<const Song> publishedBar;                       // waiting in the audio thread
    std::deque<std::pair<std::uint64_t, std::shared_ptr<const Song>>> recentBars;  // seq -> content
    bool mustPublish = false;
};
}
