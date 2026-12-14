#pragma once

#include "commands/Song.h"

#include <cstdint>
#include <string_view>

namespace livedaw
{
/**
 * Which section plays, and where in it (phase 12, docs/phase12-song-sections.md). Pure and
 * real-time safe: no allocation, no locks. The engine moves it on at every bar line, and its
 * synth lookahead runs a copy ahead, so both agree exactly on where a launch lands.
 */
struct SectionPosition
{
    int section = 0;   // index into the song's sections
    int bar = 1;       // within the section, from 1
    int runBar = 0;    // bars since this section started playing (0: its first bar); it keeps
                       // counting while the section loops or follows itself in the order
    int orderPos = -1; // the entry of the song order playing, or -1
    bool stop = false; // the song order ended here: the transport stops at this bar line

    bool operator== (const SectionPosition&) const = default;
};

/** A launched section waiting for its moment. */
struct PendingLaunch
{
    int section = -1;        // -1: none
    bool atNextBar = false;  // at the next bar line, rather than at the end of the playing section
};

/** An id's key: FNV-1a, never 0. Reads the string, never allocates. */
inline std::uint64_t sectionKey (std::string_view id) noexcept
{
    std::uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : id)
        h = (h ^ c) * 1099511628211ULL;
    return h == 0 ? 1 : h;
}

/** The section with this key, or -1. */
int findSection (const commands::Song&, std::uint64_t key) noexcept;

/** Where play starts: the launched section if there is one (and it's then used up), else the
    start of the song order when following it, else the first section. */
SectionPosition startPosition (const commands::Song&, PendingLaunch& launch, bool followOrder) noexcept;

/** The position at the next bar line. A launch fires at the next bar line if it asks to, or when
    the playing section reaches its end; it's then used up. At a section's end with no launch, the
    section loops, or, when following the song order, the next entry plays (and at the order's end
    it loops or stops). A launched section that's in the order carries the order on from there. */
SectionPosition nextBar (const commands::Song&, const SectionPosition&, PendingLaunch& launch, bool followOrder) noexcept;

// --- Cells: each track's part, from any section (phase 18, docs/phase18-session-grid.md) -------

/** What a track plays: its part in the playing section (key 0), or in another section, or nothing. */
struct TrackCell
{
    std::uint64_t key = 0;  // 0: follows the playing section; else the section's key
    int bar = 1;            // within that section, from 1 (pinned cells only)
    int runBar = 0;         // bars since the cell started (pinned cells only)
    bool stopped = false;

    bool operator== (const TrackCell&) const = default;
};

/** A cell launch waiting for its moment. */
struct CellLaunch
{
    bool pending = false;
    std::uint64_t key = 0;   // the section to play (0: back to following the section)
    bool stop = false;       // stop the track instead
    bool atNextBar = false;  // at the next bar line, rather than when the playing section starts over

    bool operator== (const CellLaunch&) const = default;
};

/** At a bar line, after the section clock moved on to `now`: pinned cells move on (looping at
    their section's length; one whose section is gone follows again), a section launch that just
    fired (`sectionLaunched`) puts every track back to following, and cell launches that are due
    take effect (at the next bar, or when the playing section starts over). `starting`: play
    was pressed (every waiting launch is due). Real-time safe. */
void cellsAtBarLine (const commands::Song&, TrackCell* cells, CellLaunch* launches, int count, const SectionPosition& now,
                     bool sectionLaunched, bool starting) noexcept;

/** Where a track plays from, given its cell and the playing position. */
struct CellPlay
{
    int section = 0;
    int bar = 1;
    int runBar = 0;
    bool stopped = false;
};
CellPlay cellPlay (const commands::Song&, const TrackCell&, const SectionPosition&) noexcept;
}
