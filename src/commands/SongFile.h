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
/** Version 2 adds synth tracks (phase 9); version 3 adds sections (phase 12). A song is written
    in the oldest version that holds it, so older builds can open it: a song with one plain section
    is written as version 1 or 2. */
inline constexpr int songFormatVersion = 8;  // 4: drum samples, 5: effects, 6: several synth tracks, 7: credits, 8: phase 21 (stretched clips, transpose, swing, step levels, words, saved sounds); each written only when a song uses it

/** Whether the song can be written as version 1 or 2: one section, the one a migrated song gets
    ("a", named "A", legacySectionBars long), no song order, and only 1-bar drum parts. */
bool fitsLegacyFormat (const Song&);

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
