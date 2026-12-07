#pragma once

#include "commands/Command.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace livedaw::commands
{
/** The song, its undo/redo history, and edits queued for the next bar line.
    Message thread only. Songs are held as immutable shared snapshots, so handing the present
    song to the audio thread costs nothing. Ported from the prototype's store.ts. */
class CommandStore
{
public:
    using SongPtr = std::shared_ptr<const Song>;
    /** Milliseconds from any fixed point; injectable so tests control time. */
    using Clock = std::function<double()>;

    static constexpr std::size_t historyLimit = 200;
    static constexpr double coalesceMs = 600.0;  // quick edits with the same key undo together

    explicit CommandStore (Song initial, Clock now = {});

    /** Replaces the song (e.g. opening a file): clears undo history and the queue. */
    void reset (Song);

    const Song& present() const noexcept { return *current; }
    SongPtr presentSnapshot() const noexcept { return current; }
    /** The song as it will be once every queued edit lands. */
    Song projected() const;

    /** Applies one edit now. Edits sharing a coalesceKey within coalesceMs become one undo step.
        Returns false, and records nothing, if the edit changes nothing. */
    bool dispatch (const Command&, const std::string& label, const std::optional<std::string>& coalesceKey = {});
    /** Applies several edits now as one undo step. */
    bool commit (const std::vector<Command>&, const std::string& label);

    // Takes (phase 10): every edit of one recording take, however long it runs, is one undo step.
    /** Starts a take; ends any take already running. */
    void beginTake();
    /** Applies one edit of the take now (never queued). The first one that changes the song adds
        the take's undo step; later ones join it while it is the newest step, and relabel it. If
        another edit came in between, the take carries on in a new step. */
    bool dispatchInTake (const Command&, const std::string& label);
    void endTake() noexcept { takeActive = false; takeEntry = 0; }
    bool inTake() const noexcept { return takeActive; }

    /** Holds edits for the next bar line. */
    void enqueue (std::vector<Command>, std::string label);
    /** Drops the most recently queued batch; returns its label. */
    std::optional<std::string> cancelLastPending();
    /** Applies every queued batch as one undo step. Returns true if the song changed. */
    bool flushPending();

    // Hand-off to the audio thread: the batches queued so far are part of publication `seq`.
    void markPendingPublished (std::uint64_t seq);
    /** The audio thread applied publication `seq` at a bar line: commit the batches it contained.
        Returns true if the song changed. */
    bool flushPublishedUpTo (std::uint64_t seq);
    bool hasPending() const noexcept { return ! queue.empty(); }

    std::optional<std::string> undo();
    std::optional<std::string> redo();
    /** Claude's "undo": cancels the newest queued edit if there is one, otherwise undoes. */
    std::optional<std::string> undoLatest();

    std::optional<std::string> undoLabel() const;
    std::optional<std::string> redoLabel() const;
    std::vector<std::string> pendingLabels() const;

    /** Goes up whenever anything observable changes (song, history, queue). */
    std::uint64_t version() const noexcept { return changeCount; }

private:
    struct HistoryEntry { SongPtr before; std::string label; std::uint64_t id = 0; };
    struct Batch { std::vector<Command> commands; std::string label; std::uint64_t publishedSeq = 0; };

    void pushHistory (const std::string& label);
    void setPresent (Song);
    bool commitBatches (std::vector<Batch>);

    SongPtr current;
    std::deque<HistoryEntry> past;
    std::vector<HistoryEntry> future;
    std::vector<Batch> queue;
    std::optional<std::string> coalesceKey;
    double coalesceAt = 0.0;
    Clock now;
    std::uint64_t changeCount = 0;
    std::uint64_t nextEntryId = 1;
    bool takeActive = false;
    std::uint64_t takeEntry = 0;  // the history entry the take is adding to, 0 for none yet
};
}
