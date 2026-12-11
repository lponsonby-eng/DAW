#include "engine/SectionClock.h"

#include <algorithm>

namespace livedaw
{
namespace
{
    int sectionsIn (const commands::Song& song) noexcept { return static_cast<int> (song.sections.size()); }

    /** The order entry for section index s: the first at or after from, wrapping; or -1. */
    int findInOrder (const commands::Song& song, int s, int from) noexcept
    {
        const int n = static_cast<int> (song.order.size());
        if (n == 0 || s < 0 || s >= sectionsIn (song))
            return -1;
        const auto& id = song.sections[static_cast<std::size_t> (s)].id;
        for (int k = 0; k < n; ++k)
        {
            const int i = ((from < 0 ? 0 : from) + k) % n;
            if (song.order[static_cast<std::size_t> (i)] == id)
                return i;
        }
        return -1;
    }

    int indexOf (const commands::Song& song, const std::string& id) noexcept
    {
        for (int i = 0; i < sectionsIn (song); ++i)
            if (song.sections[static_cast<std::size_t> (i)].id == id)
                return i;
        return -1;
    }
}

int findSection (const commands::Song& song, std::uint64_t key) noexcept
{
    for (int i = 0; i < sectionsIn (song); ++i)
        if (sectionKey (song.sections[static_cast<std::size_t> (i)].id) == key)
            return i;
    return -1;
}

SectionPosition startPosition (const commands::Song& song, PendingLaunch& launch, bool followOrder) noexcept
{
    SectionPosition p;
    if (launch.section >= 0 && launch.section < sectionsIn (song))
    {
        p.section = launch.section;
        p.orderPos = followOrder ? findInOrder (song, p.section, 0) : -1;
    }
    else if (followOrder && ! song.order.empty())
    {
        p.orderPos = 0;
        p.section = std::max (0, indexOf (song, song.order.front()));
    }
    launch = {};
    return p;
}

SectionPosition nextBar (const commands::Song& song, const SectionPosition& now, PendingLaunch& launch, bool followOrder) noexcept
{
    const int count = sectionsIn (song);
    SectionPosition p = now;
    p.stop = false;
    p.section = std::clamp (p.section, 0, std::max (0, count - 1));
    const int bars = count > 0 ? song.sections[static_cast<std::size_t> (p.section)].bars : 1;
    const bool atEnd = p.bar >= bars;

    const auto moveTo = [&p] (int section) {
        p.runBar = section == p.section ? p.runBar + 1 : 0;
        p.section = section;
        p.bar = 1;
    };

    if (launch.section >= 0 && launch.section < count && (launch.atNextBar || atEnd))
    {
        moveTo (launch.section);
        p.orderPos = followOrder ? findInOrder (song, p.section, now.orderPos + 1) : -1;
        launch = {};
        return p;
    }
    if (launch.section >= count)
        launch = {};  // the section went away
    if (! atEnd)
    {
        ++p.bar;
        ++p.runBar;
        return p;
    }
    if (followOrder && ! song.order.empty())
    {
        int at = p.orderPos;
        if (at < 0 || at >= static_cast<int> (song.order.size()) || indexOf (song, song.order[static_cast<std::size_t> (at)]) != p.section)
            at = findInOrder (song, p.section, 0);
        if (at >= 0)
        {
            int next = at + 1;
            if (next >= static_cast<int> (song.order.size()))
            {
                if (! song.orderLoops)
                {
                    p.stop = true;
                    return p;
                }
                next = 0;
            }
            moveTo (std::max (0, indexOf (song, song.order[static_cast<std::size_t> (next)])));
            p.orderPos = next;
            return p;
        }
    }
    moveTo (p.section);  // loops
    return p;
}
}
