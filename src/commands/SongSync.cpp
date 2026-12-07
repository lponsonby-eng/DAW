#include "commands/SongSync.h"

namespace livedaw::commands
{
bool SongSync::update (bool transportPlaying)
{
    exchange.collect();
    bool changed = false;
    bool republishNow = false;

    // 1. Did the audio thread land a queued song on a bar line?
    if (const auto applied = exchange.appliedBarSeq(); applied > handledBarSeq)
    {
        handledBarSeq = applied;
        changed |= store.flushPublishedUpTo (applied);

        std::shared_ptr<const Song> landed;
        for (const auto& [seq, song] : recentBars)
            if (seq == applied)
                landed = song;
        while (! recentBars.empty() && recentBars.front().first <= applied)
            recentBars.pop_front();
        if (publishedBar == landed)
            publishedBar.reset();

        // The audio thread now plays `landed`; it must equal the store's song, or we correct it.
        if (landed == nullptr || *landed != store.present())
            republishNow = true;
        else
            publishedNow = store.presentSnapshot().get();
    }

    // 2. Stopped: no bar line is coming, so queued edits land now.
    if (! transportPlaying && store.hasPending())
        changed |= store.flushPending() || true;

    // 3. Publish whatever changed.
    if (store.version() != seenVersion || republishNow || mustPublish)
    {
        mustPublish = false;
        const auto present = store.presentSnapshot();
        if (present.get() != publishedNow || republishNow)
        {
            if (exchange.publishNow (present) != 0)
                publishedNow = present.get();
            else
                mustPublish = true;  // queue full: try again next update
        }

        if (store.hasPending())
        {
            auto projected = std::make_shared<const Song> (store.projected());
            if (publishedBar == nullptr || *publishedBar != *projected)
            {
                if (const auto seq = exchange.publishAtBar (projected); seq != 0)
                {
                    store.markPendingPublished (seq);
                    publishedBar = projected;
                    recentBars.emplace_back (seq, std::move (projected));
                    while (recentBars.size() > 16)
                        recentBars.pop_front();
                }
                else
                {
                    mustPublish = true;
                }
            }
        }
        else if (publishedBar != nullptr)
        {
            if (exchange.cancelAtBar() != 0)
                publishedBar.reset();
            else
                mustPublish = true;
        }
        seenVersion = store.version();
    }
    return changed;
}
}
