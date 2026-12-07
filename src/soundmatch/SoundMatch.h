#pragma once

#include <nlohmann/json.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace livedaw::soundmatch
{
/** One preset the analysis sidecar found (docs/phase7-sound-match.md). */
struct Match
{
    std::string id;        // a sound-library id: "Basses/Bass 1.fxp"
    std::string name;
    std::string category;
    double score = 0.0;    // 0-1
};

/** The analysis sidecar's answer to a match request. */
struct MatchResult
{
    double start = 0.0;    // where the analysed note starts in the clip, seconds
    double seconds = 0.0;  // how much of it was analysed
    std::optional<int> soundingNote;  // MIDI note; none if unpitched
    std::vector<Match> matches;
};

/** The request body for SidecarClient::send. */
nlohmann::json matchRequest (const std::filesystem::path& file, int count);

/** Reads a reply's "message". Strict: a malformed reply is an error, not a half-filled result.
    Matches whose id isn't a usable preset id (commands::isPresetId) are dropped. */
std::optional<MatchResult> parseMatchReply (const nlohmann::json& message, std::string& error);

/** "A2", "C#4". */
std::string noteName (int midiNote);

/** What was analysed: "1.8 s from 0:04.2, sounding A2" (or "..., no clear pitch"). */
std::string describeQuery (const MatchResult&);

/** A results-menu line: "Bass 1  ·  Basses  ·  82 %". */
std::string menuLabel (const Match&);

/** Where a preset's file is: the patches folder joined with its id (ids use "/"). */
std::filesystem::path presetFile (const std::filesystem::path& patchesFolder, const std::string& id);
}
