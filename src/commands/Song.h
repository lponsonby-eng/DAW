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

/** Built-in drum voices, as in the prototype. Synth tracks (phase 9) play the plugin instead. */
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

/** One note of a synth track's pattern (docs/phase9-synth-tracks.md). */
struct Note
{
    int step = 0;        // 16th within the pattern, 0-based
    int key = 60;        // MIDI key, 0-127 (60 = C4, middle C)
    int length = 1;      // in 16ths, at least 1; cut at the pattern's end
    int velocity = 100;  // 1-127

    bool operator== (const Note&) const = default;
};

inline constexpr int maxSynthNotes = 256;
/** Synth patterns are 1, 2 or 4 bars long. */
bool isPatternBars (int bars) noexcept;

/** "C4" for 60 (middle C), "F#2", "C-1" for 0, "G9" for 127. */
std::string noteName (int key);
/** A note name to its MIDI key: letter A-G, optional # or b, octave -1 to 9 ("C4" = 60, "Bb1",
    "c#3"). Nothing if it isn't one, or is outside 0-127. */
std::optional<int> keyFromName (std::string_view name) noexcept;

/** What's wrong with a synth pattern, naming the first bad note ("note 3: step must be 1 to 32",
    counting steps from 1 as people do), or "" if it's fine. */
std::string checkNotes (const std::vector<Note>& notes, int bars);

/** Notes sorted by step, then key; a later note on the same step and key replaces an earlier one;
    lengths cut at the pattern's end. Assumes checkNotes passed. */
std::vector<Note> tidyNotes (std::vector<Note> notes, int bars);

/** The note editor's click on a cell (0-based step, key): removes the note sounding there (one that
    starts on or before the step and is still held on it), or else adds a note of the given length
    and velocity there, cut at the pattern's end. Returns the notes tidied. */
std::vector<Note> clickNote (const std::vector<Note>& notes, int bars, int step, int key, int length, int velocity = 100);

/** A pattern given a new length (1, 2 or 4 bars): made longer, it repeats to fill; made shorter,
    it keeps its first bars and cuts notes held past the new end. */
std::vector<Note> resizePattern (const std::vector<Note>& notes, int fromBars, int toBars);

enum class TrackType { drum, audio, synth };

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
    int bars = 1;             // synth tracks: pattern length, 1, 2 or 4
    std::vector<Note> notes;  // synth tracks, as tidyNotes leaves them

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
    /** The song's synth track (there is at most one: it plays the plugin), or nullptr. */
    const Track* synthTrack() const noexcept;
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
