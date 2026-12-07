#pragma once

#include "controllers/Mapping.h"

namespace livedaw::controllers
{
struct LearnResult
{
    std::optional<Mapping> mapping;  // the mapping with the new binding
    std::string problem;             // why not
    std::string description;         // what was learned, for the monitor
};

/**
 * MIDI learn: binds the control that was just moved to an action. The binding uses the
 * control's own channel (so pads on channel 10 stay apart from keys on channel 1), and
 * replaces whatever that control did before. Knob actions need a CC (as absolute; edit the file
 * for relative knobs). A control that triggers PANIC can only be relearned as PANIC, so PANIC is
 * never lost by accident.
 */
LearnResult learn (const Mapping& mapping, ControlKind kind, int channel, int number, Action action, int track);

/** A new, empty mapping for a device that has none yet. */
Mapping mappingForDevice (const std::string& deviceName);
}
