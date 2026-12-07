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

inline constexpr int maxBar = 9999;
inline constexpr int maxLoopBars = 64;
inline constexpr std::size_t maxClipPathLength = 200;

/** An audio file placed on an audio track. */
struct Clip
{
    std::string file;  // relative to the song's folder, '/'-separated; see isSafeClipPath
    int bar = 1;       // 1-based start bar
    int loopBars = 0;  // 0: play once; N: restart every N bars from the start bar

    bool operator== (const Clip&) const = default;
};

/** A path is usable if it is relative, uses '/', has no "." or ".." parts and no empty parts,
    and is at most maxClipPathLength bytes. Songs, and Claude, can only reach their own folder. */
bool isSafeClipPath (std::string_view path) noexcept;

/** Clips sorted by start bar, with unsafe paths, out-of-range bars and duplicate start bars
    dropped (the later duplicate wins) and loopBars clamped. */
std::vector<Clip> tidyClips (std::vector<Clip> clips);

enum class TrackType { drum, audio };

struct Track
{
    std::string id;
    std::string name;
    TrackType type = TrackType::drum;
    Instrument instrument = Instrument::kick;  // drum tracks
    float volume = 0.7f;  // linear gain 0..1
    float pan = 0.0f;     // -1 left .. 1 right
    bool mute = false;
    bool solo = false;
    Pattern steps {};         // drum tracks
    std::vector<Clip> clips;  // audio tracks, as tidyClips leaves them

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
    /** The synth's sound: a sound-library id, the preset's path inside Surge XT's factory
        patches ("Basses/Bass 1.fxp"), or "" for whatever the plugin has loaded. */
    std::string synthPreset;

    bool operator== (const Song&) const = default;
    const Track* findTrack (std::string_view id) const noexcept;
};

/** The prototype's starting song: kick, snare and hi-hat at 110 BPM, titled "New song". */
Song defaultSong();

/** A usable synthPreset: a relative ".fxp" path with "/" separators, no ".." or "." parts, no
    drive or leading slash, no control characters, at most 200 bytes. The host joins it to the
    patches folder, so it must not be able to point anywhere else. */
bool isPresetId (std::string_view id) noexcept;

/** "Basses/Bass 1.fxp" -> "Bass 1". */
std::string presetName (std::string_view id);

/** Step numbers (0-based) to a pattern. Out-of-range numbers are ignored. */
Pattern patternFromSteps (const std::vector<int>& steps);
}
