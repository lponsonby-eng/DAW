#pragma once

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace livedaw::commands
{
inline constexpr int stepsPerBeat = 4;
inline constexpr int beatsPerBar = 4;
inline constexpr int stepsPerBar = stepsPerBeat * beatsPerBar;
inline constexpr double minBpm = 40.0;
inline constexpr double maxBpm = 240.0;

/** Built-in drum voices, as in the prototype. Phase 4 adds plugin instruments. */
enum class Instrument { kick, snare, hat };
std::string_view toString (Instrument) noexcept;
std::optional<Instrument> instrumentFromString (std::string_view) noexcept;

using Pattern = std::array<bool, stepsPerBar>;  // one entry per 16th-note step in the bar

struct Track
{
    std::string id;
    std::string name;
    Instrument instrument = Instrument::kick;
    float volume = 0.7f;  // linear gain 0..1
    float pan = 0.0f;     // -1 left .. 1 right
    bool mute = false;
    bool solo = false;
    Pattern steps {};

    bool operator== (const Track&) const = default;
};

/** A song as plain values. The message thread edits copies; the audio thread reads immutable snapshots. */
struct Song
{
    std::string title = "Untitled";
    double bpm = 110.0;
    bool metronome = false;
    float masterVolume = 0.8f;  // linear gain 0..1
    std::vector<Track> tracks;

    bool operator== (const Song&) const = default;
    const Track* findTrack (std::string_view id) const noexcept;
};

/** The prototype's starting song: kick, snare and hi-hat at 110 BPM, titled "New song". */
Song defaultSong();

/** Step numbers (0-based) to a pattern. Out-of-range numbers are ignored. */
Pattern patternFromSteps (const std::vector<int>& steps);
}
