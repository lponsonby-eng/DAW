#pragma once

#include "commands/Tools.h"

#include <optional>
#include <string>

namespace livedaw::samples
{
/** A sound already in the song's folder, and what's known about it. */
struct Sound
{
    std::string file;  // relative to the song
    std::string name;  // for a new track
    std::string role;  // kick, snare, hat...; "" if unknown
    bool loop = false;
    double seconds = 0.0;
    double bpm = 0.0;   // 0: unknown
    std::string key;    // "": unknown, or it has none (drums)
    std::optional<commands::Credit> credit;
};

/** How many bars a loop lasts at its own tempo, at least 1; 0 if that isn't known. */
int loopLength (double seconds, double bpm);

/** Dragging a sound onto a track, or "" for a new one, as one edit: a drum track plays it as its
    sample; an audio track gets it as a clip after the ones it has, a loop repeating in the song's
    tempo. A new track is audio for a loop or anything long, else drums. */
commands::ToolOutcome planSound (const Sound&, const std::string& trackId, const commands::Song&, const std::string& editedSection);
}
