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
}
