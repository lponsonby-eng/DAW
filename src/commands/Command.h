#pragma once

#include "commands/Song.h"

#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace livedaw::commands
{
/** Every change to a song is one of these. The UI, controllers and Claude all use the same
    vocabulary, so anything you can click, Claude can do, and all of it can be undone. */
struct SetTempo { double bpm = 120.0; };
struct SetMetronome { bool on = false; };
struct SetMasterVolume { float volume = 0.8f; };

struct TrackChanges
{
    std::optional<std::string> name;
    std::optional<float> volume, pan;
    std::optional<bool> mute, solo;
};
struct UpdateTrack { std::string id; TrackChanges changes; };
struct ToggleStep { std::string id; int step = 0; };  // 0-based
struct SetSteps { std::string id; Pattern steps {}; };
struct AddTrack { Track track; };
struct RemoveTrack { std::string id; };

using Command = std::variant<SetTempo, SetMetronome, SetMasterVolume, UpdateTrack, ToggleStep, SetSteps, AddTrack, RemoveTrack>;

/** The song after one command. Pure. Values are clamped to their ranges; tempo is rounded to
    0.01 BPM; commands naming a missing track, or adding a duplicate id, change nothing. */
Song apply (Song song, const Command& command);
Song applyAll (Song song, const std::vector<Command>& commands);

/** A track id derived from a name that isn't already used, e.g. "kick-2". */
std::string uniqueTrackId (const Song& song, std::string_view name);
}
