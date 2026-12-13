#pragma once

#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace livedaw::samples
{
/** One sample in the index the analysis sidecar writes (analysis/sample_index, docs/phase13-samples.md). */
struct Sample
{
    std::string path;      // absolute, with '/' separators
    std::string name;      // the file name without extension
    std::string folder;    // relative to the scanned folder it was found in
    std::string role;      // kick, snare, clap, hat, cymbal, perc, drums, bass, chord, lead, vocal, fx, other
    bool roleFromName = true;
    bool loop = false;     // a loop, or else a one-shot
    double seconds = 0.0;
    double peakDb = 0.0;
    std::optional<double> bpm;  // loops
    std::string key;            // "A minor", or empty
    std::string note;           // a pitched one-shot's note ("A2"), or empty
};

struct Index
{
    std::vector<std::string> folders;
    std::vector<Sample> samples;
    int skipped = 0;
    std::string scanned;  // when, as the sidecar wrote it
};

/** Reads an index file's text. Entries without a path are dropped rather than failing the
    whole index; a file that isn't an index at all is an error (the reason in error). */
std::optional<Index> parseIndex (std::string_view text, std::string& error);

struct Query
{
    std::string text;                  // words, all of which must match ("909 open hat")
    std::string role;                  // only this role, if set
    std::optional<bool> loop;          // only loops (true) or one-shots (false), if set
    std::optional<double> bpm;         // prefer loops near this tempo (and its double/half)
    std::string key;                   // prefer this key ("A minor")
    std::size_t limit = 20;
};

/** The samples matching the query, best first. Pure; fast enough to run on every key press for
    tens of thousands of samples. */
std::vector<const Sample*> search (const Index&, const Query&);

/** Search results as Claude sees them: a JSON array of the useful fields, with the path to give
    set_drum_sample. */
nlohmann::json resultsForClaude (const std::vector<const Sample*>&);

/** One line for the browser: "BD 01  ·  kick  ·  0.4 s" (loops: "·  loop 124 BPM  ·  A minor"). */
std::string describe (const Sample&);
}
