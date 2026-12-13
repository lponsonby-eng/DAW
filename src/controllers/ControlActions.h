#pragma once

#include "commands/Command.h"
#include "controllers/Router.h"

#include <map>
#include <optional>
#include <string>

namespace livedaw::controllers
{
/** What one controller event comes to on the message thread. */
struct ActionResult
{
    enum class Kind { none, edit, undo, redo, cancelQueued, record, launchSection, filter, nextSong };
    Kind kind = Kind::none;
    std::optional<commands::Command> command;  // edit
    std::string label;                         // edit: its name in the undo history
    std::optional<std::string> coalesceKey;    // edit: knob turns coalesce into one undo step
    std::string note;                          // for the MIDI monitor: what happened
    int section = -1;                          // launchSection: 0-based index, or -1 for the next section
    float filter = 0.0f;                       // filter: the master filter's new setting, -1 to 1
};

/**
 * Turns controller events into commands, on the message thread, against the song as it will
 * be once queued edits land (what the UI shows). Absolute knobs use pickup: a knob does nothing
 * until it reaches the current value, so turning it never makes a level jump.
 */
class ControlActions
{
public:
    /** filterNow: the master filter's setting (a performance control, not part of the song). */
    ActionResult apply (const ControlEvent&, const commands::Song& song, float filterNow = 0.0f);

    /** Forgets knob positions (after loading a song or changing the mapping). */
    void reset() { pickup.clear(); }

    static constexpr double tempoKnobLow = 60.0;  // absolute tempo knob: 60-187 BPM, 1 BPM a step

private:
    struct Pickup
    {
        bool engaged = false;
        std::optional<double> last;  // the knob's last position, in the target's units
    };
    std::map<int, Pickup> pickup;  // by binding index
};
}
