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
/* Content edits name a section by id; "" means the first. */
struct ToggleStep { std::string id; int step = 0; std::string section; };  // 0-based, within the part's bars
struct SetSteps { std::string id; Pattern steps {}; int bars = 1; std::string section; };  // drum tracks; steps past bars are cleared
struct SetClips { std::string id; std::vector<Clip> clips; std::string section; };  // audio tracks
struct AddTrack { Track track; };
struct RemoveTrack { std::string id; };
struct SetSynthPreset { std::string preset; };  // "" for none
struct SetNotes { std::string id; int bars = 1; std::vector<Note> notes; std::string section; };  // synth tracks

using Command = std::variant<SetTempo, SetMetronome, SetMasterVolume, UpdateTrack, ToggleStep, SetSteps, SetClips, AddTrack, RemoveTrack,
                             SetSynthPreset, SetNotes>;

/** The song after one command. Pure. Values are clamped to their ranges; tempo is rounded to
    0.01 BPM; clips are tidied (see tidyClips); commands naming a missing track, or adding a
    duplicate id, change nothing. Step edits apply only to drum tracks, clip edits only to audio tracks, note
    edits only to synth tracks. A preset that isn't isPresetId (and isn't "") changes nothing. Notes that fail
    checkNotes change nothing; good ones are tidied (see tidyNotes). A second synth track isn't added.
    Content edits naming a section that doesn't exist change nothing. The result is conformed. */
Song apply (Song song, const Command& command);
Song applyAll (Song song, const std::vector<Command>& commands);

/** A track id derived from a name that isn't already used, e.g. "kick-2". */
std::string uniqueTrackId (const Song& song, std::string_view name);
}
