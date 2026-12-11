#include "commands/NoteRecorder.h"

#include <algorithm>
#include <cmath>

namespace livedaw::commands
{
NoteRecorder::NoteRecorder (std::vector<Note> notes, int bars)
{
    setPattern (std::move (notes), bars);
}

void NoteRecorder::setPattern (std::vector<Note> notes, int bars)
{
    patternBars = isPatternBars (bars) ? bars : 1;
    pattern = tidyNotes (std::move (notes), patternBars);
}

bool NoteRecorder::add (const KeyStamp& k)
{
    if (k.key < 0 || k.key > 127)
        return false;
    if (k.down && k.velocity > 0)
    {
        // Pressed again while held (a second key-down with no key-up between): the first one ends here.
        const bool changed = release (k.key, k.position);
        held[static_cast<std::size_t> (k.key)] = { true, k.position, std::clamp (k.velocity, 1, 127) };
        return changed;
    }
    return release (k.key, k.position);  // key-up, or a key-down with velocity 0
}

bool NoteRecorder::finish (double position)
{
    bool changed = false;
    for (int key = 0; key < 128; ++key)
        changed = release (key, position) || changed;
    return changed;
}

void NoteRecorder::dropHeld() noexcept
{
    held.fill ({});
}

bool NoteRecorder::release (int key, double position)
{
    auto& h = held[static_cast<std::size_t> (key)];
    if (! h.down)
        return false;
    h.down = false;

    const auto start = static_cast<long long> (std::floor (h.position + 0.5));
    if (start < 0)
        return false;  // played in the count-in, more than half a 16th before bar 1
    const int steps = patternBars * stepsPerBar;
    const int length = std::clamp (static_cast<int> (std::floor (position - h.position + 0.5)), 1, steps);
    const auto inSection = sectionBars > 0 ? start % (sectionBars * stepsPerBar) : start;
    const Note n { static_cast<int> (inSection % steps), key, length, h.velocity };

    const bool replaces = std::any_of (pattern.begin(), pattern.end(), [&n] (const Note& o) { return o.step == n.step && o.key == n.key; });
    if (! replaces && static_cast<int> (pattern.size()) >= maxSynthNotes)
    {
        ++droppedCount;
        return false;
    }
    auto next = pattern;
    next.push_back (n);  // a later note on the same step and key replaces the earlier one
    pattern = tidyNotes (std::move (next), patternBars);
    ++recordedCount;
    return true;
}
}
