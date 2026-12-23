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
    std::optional<float> reverb, delay, duck;  // 0 to 1 (phase 16)
};
struct UpdateTrack { std::string id; TrackChanges changes; };
/* Content edits name a section by id; "" means the first. */
struct ToggleStep { std::string id; int step = 0; std::string section; };  // 0-based, within the part's bars
struct SetSteps { std::string id; Pattern steps {}; int bars = 1; std::string section; std::optional<Levels> levels = {}; };  // drum tracks; steps past bars are cleared; steps already on keep their levels unless given
/** How hard one step hits (1-127); turns it on. Level 0 turns it off. */
struct SetStepLevel { std::string id; int step = 0; int level = normalLevel; std::string section; };
struct SetDrumSample { std::string id; std::string sample; };  // drum tracks; "" for the built-in sound
struct SetClips { std::string id; std::vector<Clip> clips; std::string section; };  // audio tracks
struct AddTrack { Track track; };
struct RemoveTrack { std::string id; };
struct SetSynthPreset { std::string preset; std::string track; };  // preset "" for none; track "" for the first synth track (or the keys' sound)
/** A sound file saved from the plugin's window (""  for none); replaces the preset. */
struct SetSynthSound { std::string sound; std::string track; };
struct SetTranspose { int semitones = 0; };
struct SetSwing { float swing = 0.0f; };  // 0 to 1
struct SetWords { std::string section; std::string words; };
struct SetNotes { std::string id; int bars = 1; std::vector<Note> notes; std::string section; };  // synth tracks

/* Sections (phase 12). */
/** Adds a section with empty parts, after the section named (or at the end). A clashing or empty
    id, or a 17th section, changes nothing. */
struct AddSection { Section section; std::string after; };
/** Renames or resizes a section. Made shorter, its longer patterns are cut to fit (to 1 or 2
    bars), and clips starting past its end are removed. */
struct UpdateSection { std::string id; std::optional<std::string> name; std::optional<int> bars; };
/** A copy of a section, with all its parts, placed right after it. */
struct DuplicateSection { std::string id; std::string newId; std::string name; };
/** Moves a section to a position (0-based; clamped). */
struct MoveSection { std::string id; int position = 0; };
/** Removes a section and its parts, and takes it out of the song order. The last one stays. */
struct RemoveSection { std::string id; };
/** The song order: section ids in turn (unknown ids are dropped), and what happens at its end. */
struct SetOrder { std::vector<std::string> order; bool loops = false; };
/** The song's shared effect settings; fields left out keep their values. */
struct SetEffects
{
    std::optional<float> reverbSize, delayFeedback;
    std::optional<int> delaySteps, duckSteps;
};
/** Notes where a sound came from (phase 15). A credit for the same file replaces the old one. */
struct AddCredit { Credit credit; };
/** The whole song at once: a song rebuilt from an analysis (docs/phase14-recreate.md), as one undo. */
struct ReplaceSong { Song song; };

using Command = std::variant<SetTempo, SetMetronome, SetMasterVolume, UpdateTrack, ToggleStep, SetSteps, SetClips, AddTrack, RemoveTrack,
                             SetSynthPreset, SetNotes, AddSection, UpdateSection, DuplicateSection, MoveSection, RemoveSection, SetOrder, SetDrumSample, ReplaceSong, SetEffects, AddCredit,
                             SetStepLevel, SetSynthSound, SetTranspose, SetSwing, SetWords>;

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
