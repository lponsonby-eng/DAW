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

    struct Reply
    {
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
    juce::String setupProblem;
};
}
