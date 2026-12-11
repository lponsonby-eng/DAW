#pragma once

#include "commands/Song.h"

#include <array>
#include <cstdint>
#include <vector>

namespace livedaw::commands
{
/** A key going down or up, stamped with where it was played in the song (docs/phase10-note-recording.md). */
struct KeyStamp
{
    /** In 16ths from the start of the section's first bar, as heard (the engine has already taken
        off the output latency). It keeps counting while the section loops. Negative during the
        count-in. */
    double position = 0.0;
    int key = 60;
    int velocity = 100;  // 1-127; ignored for key-up
    bool down = true;
    std::uint64_t section = 0;  // the playing section's key (engine/SectionClock.h)
};

/** Turns one take of key presses into synth notes, overdubbed on the pattern there was when the
    take began. Pure: no threads, no JUCE. Steps round to the nearest 16th (exactly halfway rounds
    later), lengths to whole 16ths (at least one), and a note held past the pattern's end is cut there. */
class NoteRecorder
{
public:
    NoteRecorder (std::vector<Note> pattern, int bars);

    /** Takes the next key event, in the order they were played. Returns true if the pattern
        changed: a note is added when its key goes up. */
    bool add (const KeyStamp&);
    /** Ends the take at this position: keys still held become notes ending there. Returns true if
        the pattern changed. */
    bool finish (double position);
    /** Ends the take without the keys still held (PANIC). */
    void dropHeld() noexcept;

    /** The pattern was changed by another edit during the take (the editor, Claude, an undo):
        record on top of that from now on. */
    void setPattern (std::vector<Note> pattern, int bars);
    /** The length of the section recorded into: positions wrap at its end (the pattern restarts
        with each pass of the section). 0: no section, positions wrap only at the pattern's end. */
    void setSectionBars (int bars) noexcept { sectionBars = bars > 0 ? bars : 0; }

    const std::vector<Note>& notes() const noexcept { return pattern; }
    int bars() const noexcept { return patternBars; }
    int recorded() const noexcept { return recordedCount; }  // notes this take added
    int dropped() const noexcept { return droppedCount; }    // notes that didn't fit (256 at most)

private:
    bool release (int key, double position);

    struct Held
    {
        bool down = false;
        double position = 0.0;
        int velocity = 0;
    };
    std::vector<Note> pattern;
    int patternBars = 1;
    int sectionBars = 0;
    std::array<Held, 128> held {};
    int recordedCount = 0, droppedCount = 0;
};
}
