#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace livedaw::setlist
{
/**
 * A setlist (docs/phase17a-setlist.md): the songs of a show, in order. One JSON file:
 *
 *   { "format": "livedaw-setlist", "version": 1, "title": "Friday",
 *     "songs": [ { "file": "songs/opener.json" }, { "file": "../covers/second.json" } ] }
 *
 * Song files are stored relative to the setlist's folder (with "/" separators), so a folder of
 * songs and its setlist can be moved or copied together. Pure: no JUCE, no audio.
 */
inline constexpr std::string_view setlistFormat = "livedaw-setlist";
inline constexpr int setlistFormatVersion = 1;
inline constexpr std::size_t maxSongs = 100;

struct Setlist
{
    std::string title = "Setlist";
    std::vector<std::string> songs;  // song files, relative to the setlist's folder

    bool operator== (const Setlist&) const = default;
};

std::string setlistToJson (const Setlist&);

struct SetlistLoad
{
    std::optional<Setlist> setlist;
    std::string error;  // names the place: "songs[2].file must be ..."
};
SetlistLoad setlistFromJson (std::string_view text);

SetlistLoad loadSetlistFile (const std::filesystem::path&);
/** Returns "" or what went wrong. */
std::string saveSetlistFile (const std::filesystem::path&, const Setlist&);

/** A song file as the setlist stores it: relative to the setlist's folder, "/" separators. */
std::string relativeEntry (const std::filesystem::path& setlistFolder, const std::filesystem::path& songFile);
/** A stored entry as a full path. */
std::filesystem::path resolveEntry (const std::filesystem::path& setlistFolder, std::string_view entry);
/** A song's name for lists: its file name without ".json". */
std::string displayName (std::string_view entry);

/** Edits, each returning the changed setlist (unchanged if the index is out of range). */
Setlist moved (Setlist, std::size_t from, std::size_t to);
Setlist removed (Setlist, std::size_t index);
Setlist added (Setlist, std::string entry, std::optional<std::size_t> at = std::nullopt);
}
