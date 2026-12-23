#pragma once

#include "commands/Song.h"
#include "commands/Tools.h"

#include <nlohmann/json.hpp>

#include <string>

namespace livedaw::samples
{
/** Freesound (docs/phase15-find-sounds-online.md): what the app does with the analysis sidecar's
    replies to "freesound-search" and "freesound-use". Pure, so it's tested without a network. */

/** A search reply's results as Claude gets them: the sidecar's fields, minus local file paths. */
nlohmann::json resultsForClaude (const nlohmann::json& reply);

/** One line for the panel: "5 found.", "Nothing found." */
std::string resultsLine (const nlohmann::json& reply);

/** use_online_sound, once the sound is in the song's folder: the input is the tool's (track_id,
    bar, loop_bars, section), the reply the sidecar's {file, credit}. A drum track gets it as its
    sample, an audio track as a clip; the credit goes in with it, as one undo. */
commands::ToolOutcome planUse (const nlohmann::json& input, const nlohmann::json& reply, const commands::Song&, const std::string& editedSection);

/** The credit in a "freesound-use" reply, if it has one. */
std::optional<commands::Credit> creditFrom (const nlohmann::json& reply);

/** What the musician (and Claude) is told for a sidecar error of kind "freesound-<kind>". */
std::string errorText (const std::string& kind, const std::string& message);
}
