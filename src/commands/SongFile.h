#pragma once

#include "commands/Song.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace livedaw::commands
{
/** Song files: one JSON file per song in /songs. See docs/phase4-sequencer-songs.md for the format.
    Never call these on the audio thread. */
inline constexpr std::string_view songFormat = "livedaw-song";
/** Version 2 adds synth tracks (phase 9). Songs without one are still written as version 1, so
    older builds can open them. */
inline constexpr int songFormatVersion = 2;

struct SongLoad
{
    std::optional<Song> song;
    std::string error;  // set when song is empty: what's wrong, and where
};

/** The song as file text: fixed key order and layout, shortest exact numbers, so the same song
    always gives the same bytes. */
std::string songToJson (const Song&);
SongLoad songFromJson (std::string_view text);

SongLoad loadSongFile (const std::filesystem::path&);
/** Writes a temporary file next to the target, then renames it over the target, so a crash
    mid-save never leaves half a song. Returns an error message, or "" on success. */
std::string saveSongFile (const std::filesystem::path&, const Song&);
}
