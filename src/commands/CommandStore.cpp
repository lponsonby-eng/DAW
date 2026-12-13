#include "commands/CommandStore.h"

#include <chrono>

namespace livedaw::commands
{
CommandStore::CommandStore (Song initial, Clock clock)
    : current (std::make_shared<const Song> (std::move (initial))), now (std::move (clock))
{
    if (! now)
        now = [] { return std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now().time_since_epoch()).count(); };
}

void CommandStore::reset (Song song)
{
    past.clear();
    future.clear();
    queue.clear();
    coalesceKey.reset();
    endTake();
    setPresent (std::move (song));
}

Song CommandStore::projected() const
{
    Song s = *current;
    for (const auto& b : queue)
        s = applyAll (std::move (s), b.commands);
    return s;
}

void CommandStore::pushHistory (const std::string& label)
{
    past.push_back ({ current, label, nextEntryId++ });
    if (past.size() > historyLimit)
        past.pop_front();
    future.clear();
}

void CommandStore::setPresent (Song song)
{
    current = std::make_shared<const Song> (std::move (song));
    ++changeCount;
}

bool CommandStore::dispatch (const Command& command, const std::string& label, const std::optional<std::string>& key)
{
    auto next = apply (*current, command);
    if (next == *current)
        return false;
    const auto t = now();
    const bool merge = key && coalesceKey == key && t - coalesceAt < coalesceMs && ! past.empty();
    if (! merge)
        pushHistory (label);
    else
        past.back().label = label;  // a drag is named by where it ended
    coalesceKey = key;
    coalesceAt = t;
    setPresent (std::move (next));
    return true;
}

void CommandStore::beginTake()
{
    endTake();
    takeActive = true;
}

bool CommandStore::dispatchInTake (const Command& command, const std::string& label)
{
    if (! takeActive)
        return dispatch (command, label);
    auto next = apply (*current, command);
    if (next == *current)
        return false;
    if (takeEntry != 0 && ! past.empty() && past.back().id == takeEntry)
    {
        past.back().label = label;
        future.clear();
    }
    else
    {
        pushHistory (label);
        takeEntry = past.back().id;
    }
    coalesceKey.reset();
    setPresent (std::move (next));
    return true;
}

bool CommandStore::commit (const std::vector<Command>& commands, const std::string& label)
{
    auto next = applyAll (*current, commands);
    if (next == *current)
        return false;
    pushHistory (label);
    coalesceKey.reset();
    setPresent (std::move (next));
    return true;
}

void CommandStore::enqueue (std::vector<Command> commands, std::string label)
{
    if (commands.empty())
        return;
    queue.push_back ({ std::move (commands), std::move (label), 0 });
    ++changeCount;
}

std::optional<std::string> CommandStore::cancelLastPending()
{
    if (queue.empty())
        return std::nullopt;
    auto label = std::move (queue.back().label);
    queue.pop_back();
    ++changeCount;
    return label;
}

bool CommandStore::commitBatches (std::vector<Batch> batches)
{
    if (batches.empty())
        return false;
    std::vector<Command> all;
    std::string label;
    for (auto& b : batches)
    {
        all.insert (all.end(), b.commands.begin(), b.commands.end());
        label += (label.empty() ? "" : ", ") + b.label;
    }
    const bool changed = commit (all, label);
    ++changeCount;  // the queue changed even if the song didn't
    return changed;
}

bool CommandStore::flushPending()
{
    auto batches = std::move (queue);
    queue.clear();
    return commitBatches (std::move (batches));
}

void CommandStore::markPendingPublished (std::uint64_t seq)
{
    for (auto& b : queue)
        if (b.publishedSeq == 0)
            b.publishedSeq = seq;
}

bool CommandStore::flushPublishedUpTo (std::uint64_t seq)
{
    std::vector<Batch> landed, waiting;
    for (auto& b : queue)
        (b.publishedSeq != 0 && b.publishedSeq <= seq ? landed : waiting).push_back (std::move (b));
    queue = std::move (waiting);
    return commitBatches (std::move (landed));
}

std::optional<std::string> CommandStore::undo()
{
    if (past.empty())
        return std::nullopt;
    auto entry = std::move (past.back());
    past.pop_back();
    future.push_back ({ current, entry.label, entry.id });
    coalesceKey.reset();
    takeEntry = 0;
    current = entry.before;
    ++changeCount;
    return entry.label;
}

std::optional<std::string> CommandStore::redo()
{
    if (future.empty())
        return std::nullopt;
    auto entry = std::move (future.back());
    future.pop_back();
    past.push_back ({ current, entry.label, entry.id });
    coalesceKey.reset();
    takeEntry = 0;
    current = entry.before;
    ++changeCount;
    return entry.label;
}

std::optional<std::string> CommandStore::undoLatest()
{
    if (auto cancelled = cancelLastPending())
        return cancelled;
    return undo();
}

std::optional<std::string> CommandStore::undoLabel() const
{
    return past.empty() ? std::nullopt : std::optional<std::string> (past.back().label);
}

std::optional<std::string> CommandStore::redoLabel() const
{
    return future.empty() ? std::nullopt : std::optional<std::string> (future.back().label);
}

std::vector<std::string> CommandStore::pendingLabels() const
{
    std::vector<std::string> labels;
    for (const auto& b : queue)
        labels.push_back (b.label);
    return labels;
}
}
