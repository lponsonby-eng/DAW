#pragma once

#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>

#include "claude/SidecarClient.h"
#include "soundmatch/SoundMatch.h"

#include <map>
#include <memory>
#include <optional>

namespace livedaw
{
/** The app's link to the analysis sidecar (docs/phase7-sound-match.md): asks it which library
    presets sound like an audio file, without ever waiting. Message thread only. */
class SoundMatcher
{
public:
    /** Settings: analysisPython, a Python with the analysis requirements. Otherwise the analysis
        venv next to the app, then Python on the PATH. */
    explicit SoundMatcher (juce::PropertiesFile& settings);

    /** Starts a match; the result comes from poll(). Returns false (with problem() set) if the
        sidecar can't be started. */
    bool match (const juce::File& audio, int count = 8);

    /** Starts indexing sample folders into an index file (docs/phase13-samples.md); the summary
        comes from poll() with scan set. Returns false (with problem() set) if it can't start. */
    bool scan (const juce::StringArray& folders, const juce::File& index);

    /** Starts taking a song apart into a folder (docs/phase14-recreate.md); the analysis comes
        from poll() with recreate set. Returns false (with problem() set) if it can't start. */
    bool recreate (const juce::File& song, const juce::File& folder, bool stems);

    /** Starts a Freesound op ("freesound-search" or "freesound-use", docs/phase15-find-sounds-online.md);
        the reply comes from poll() with freesound set and this id. 0 if the sidecar can't start. */
    int freesound (const nlohmann::json& body);

    struct Reply
    {
        int id = 0;
        bool freesound = false;                          // a Freesound reply (summary) or error (errorKind)
        std::string errorKind;
        bool scan = false;                               // a scan's reply (summary or error)
        bool recreate = false;                           // a song analysis (in summary) or error
        nlohmann::json summary;                          // scan: samples, skipped, missingFolders; recreate: the analysis
        juce::File file;
        std::optional<soundmatch::MatchResult> result;  // set on success
        juce::String error;                              // otherwise, why
    };
    /** Call regularly (the app's timer); true when a reply arrived. */
    bool poll (Reply&);

    bool busy() const noexcept { return ! pending.empty(); }
    /** Why matching can't work right now ("" if it can): no Python, no sidecar files. */
    const juce::String& problem() const noexcept { return setupProblem; }
    /** One line for the status panel. */
    juce::String statusText() const;

private:
    std::unique_ptr<claude::SidecarClient> client;
    std::map<int, juce::File> pending;
    enum class Op { scan, recreate, freesound };
    std::map<int, Op> ops;  // pending ids that aren't matches
    juce::String setupProblem;
};
}
