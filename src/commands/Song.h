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

/** Drum and synth parts are 1, 2 or 4 bars long. */
inline constexpr int maxPatternBars = 4;
/** One entry per 16th-note step, for up to maxPatternBars bars; a part uses its first bars * 16. */
using Pattern = std::array<bool, stepsPerBar * maxPatternBars>;
/** How hard each step hits (phase 21), as MIDI velocity: 100 is the sound as it is, 127 an accent.
    A step that's off is always 100. */
using Levels = std::array<unsigned char, stepsPerBar * maxPatternBars>;
inline constexpr int normalLevel = 100, softLevel = 55, accentLevel = 127;
inline constexpr Levels normalLevels()
{
    Levels l {};
    for (auto& v : l)
        v = normalLevel;
    return l;
}
inline constexpr int maxTranspose = 12;              // semitones either way: a clip's, and the song's
inline constexpr std::size_t maxWordsLength = 4000;  // a section's words

/** Sections (phase 12, docs/phase12-song-sections.md). */
inline constexpr int maxSectionBars = 16;
inline constexpr int maxSections = 16;
inline constexpr std::size_t maxSectionNameLength = 40;
inline constexpr int maxOrderLength = 64;  // entries in the song order

inline constexpr int maxBar = 9999;
inline constexpr int maxLoopBars = 64;
inline constexpr std::size_t maxClipPathLength = 200;

/** An audio file placed on an audio track. */
struct Clip
{
    std::string file;  // relative to the song's folder, '/'-separated; see isSafeClipPath
    int bar = 1;       // 1-based start bar
    int loopBars = 0;  // 0: play once; N: restart every N bars from the start bar
    // Phase 21: fitting the song.
    double sourceBpm = 0.0;  // the recording's own tempo: it's stretched to the song's. 0: plays at its own speed
    int transpose = 0;       // semitones, -maxTranspose to maxTranspose
    bool followKey = true;   // moves with the song's transpose too (off for drum loops)

    bool operator== (const Clip&) const = default;
};

/** What the loader makes of a clip's file: how far to stretch and shift it in this song. */
struct ClipRender
{
    double speed = 1.0;  // of the original: 1.1 plays 10% faster. Within 0.7 and 1.42, see clipRender
    int semitones = 0;
    bool plain() const noexcept { return speed == 1.0 && semitones == 0; }
    bool operator== (const ClipRender&) const = default;
};
struct Song;
/** A clip far from the song's tempo is taken as half or double time, so nothing is stretched past
    about 1.4 times: a 62 BPM loop in a 124 BPM song plays as it is. No allocation. */
ClipRender clipRender (const Clip&, const Song&) noexcept;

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
/** Drum and synth patterns are 1, 2 or 4 bars long. */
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

/** One track's content in one section. Which fields count depends on the track's type. */
struct Part
{
    int bars = 1;             // drum and synth: pattern length, 1, 2 or 4; repeats to fill the section
    Pattern steps {};         // drum: the first bars * 16 steps
    Levels levels = normalLevels();  // drum: how hard each step that's on hits
    std::vector<Note> notes;  // synth, as tidyNotes leaves them
    std::vector<Clip> clips;  // audio, as tidyClips leaves them; bars count from the section's start

    bool operator== (const Part&) const = default;
};

/** Where a sound in the song came from, and its licence (phase 15: Freesound). */
struct Credit
{
    std::string file;     // the sound's path in the song's folder, as clips and samples give it
    std::string title;    // the sound's name where it came from
    std::string author;
    std::string licence;  // "CC0", "CC BY", "CC BY-NC"
    std::string url;      // its page

    bool operator== (const Credit&) const = default;
};

/** A part of the song that loops until another is launched: intro, verse, chorus... */
struct Section
{
    std::string id;    // unique in the song; parts are filed under it
    std::string name;  // what the button shows
    int bars = 1;      // 1 to maxSectionBars
    std::string words = {}; // lyrics, chords or notes, shown on the Play screen while it plays

    bool operator== (const Section&) const = default;
};

struct Track
{
    std::string id;
    std::string name;
    TrackType type = TrackType::drum;
    Instrument instrument = Instrument::kick;  // drum tracks
    /** Drum tracks: a sample file relative to the song's folder ("samples/909-kick.wav"), played
        instead of the built-in instrument; empty for the built-in sound (docs/phase13-samples.md). */
    std::string sample;
    float volume = 0.7f;  // linear gain 0..1
    float pan = 0.0f;     // -1 left .. 1 right
    bool mute = false;
    bool solo = false;
    // Effects (docs/phase16-effects.md), each 0 to 1: sends to the song's reverb and delay, and how
    // far each kick ducks the track.
    float reverb = 0.0f;
    float delay = 0.0f;
    float duck = 0.0f;
    /** Synth tracks after the first (docs/phase16b-synths.md): the sound of this track's copy of
        the plugin, as Song::synthPreset. The first synth track's sound is Song::synthPreset, so
        this is always empty on it. */
    std::string preset;
    /** As Song::synthSound, for synth tracks after the first. */
    std::string sound;
    /** The track's content in each section: parts[i] is for the song's sections[i]. conform()
        keeps the two the same length. */
    std::vector<Part> parts { Part {} };

    bool operator== (const Track&) const = default;
};

/** The song's shared effects (docs/phase16-effects.md). */
struct Effects
{
    float reverbSize = 0.5f;     // 0 (small room) to 1 (hall)
    int delaySteps = 3;          // delay time in 16ths, 1 to maxDelaySteps (3: a dotted 8th)
    float delayFeedback = 0.35f; // 0 to maxDelayFeedback
    int duckSteps = 2;           // how long a duck takes to recover, in 16ths, 1 to maxDuckSteps

    bool operator== (const Effects&) const = default;
};
inline constexpr int maxDelaySteps = 16;
inline constexpr float maxDelayFeedback = 0.9f;
inline constexpr int maxDuckSteps = 8;
/** Synth tracks per song: each plays its own copy of the plugin (docs/phase16b-synths.md). */
inline constexpr int maxSynthTracks = 4;

/** A song as plain values. The message thread edits copies; the audio thread reads immutable snapshots. */
struct Song
{
    std::string title = "Untitled";
    double bpm = 110.0;
    bool metronome = false;
    float masterVolume = 0.8f;  // linear gain 0..1
    std::vector<Track> tracks;
    /** The first plugin copy's sound (the first synth track's, or the keys' with no synth
        track): a sound-library id, the preset's path inside Surge XT's factory patches
        ("Basses/Bass 1.fxp"), or "" for whatever the plugin has loaded. */
    std::string synthPreset;
    /** Or a sound edited in the plugin's own window and saved with the song: a file in its folder
        ("sounds/bass.livedaw-sound"). Never set together with synthPreset. */
    std::string synthSound;
    int transpose = 0;   // semitones the song is moved by: synth notes, the keys, and clips that follow the key
    float swing = 0.0f;  // 0 straight to 1 triplet: how late the offbeat 16ths play
    /** At least one; the first is where Play starts. */
    std::vector<Section> sections { Section { "a", "A", 1 } };
    /** The song order: section ids to follow in turn, if the performer chooses to. May repeat ids. */
    std::vector<std::string> order;
    bool orderLoops = false;  // at the order's end: back to its start (true) or stop
    Effects effects;
    std::vector<Credit> credits;  // sounds from elsewhere, in the order they were added

    bool operator== (const Song&) const = default;
    const Track* findTrack (std::string_view id) const noexcept;
    /** The index of a section, or -1. */
    int sectionIndex (std::string_view id) const noexcept;
    /** The song's first synth track, or nullptr. */
    const Track* synthTrack() const noexcept;
    /** The synth tracks, top to bottom (at most maxSynthTracks): the n-th plays plugin copy n. */
    std::vector<const Track*> synthTracks() const;
    /** Which plugin copy a track plays (0 for the first synth track), or -1 if it isn't a synth track. */
    int synthCopy (std::string_view trackId) const noexcept;
    /** The sound of a plugin copy: synthPreset for copy 0, else that synth track's preset ("" if none). */
    std::string presetOfCopy (int copy) const;
    std::string soundOfCopy (int copy) const;
};

/** Makes the song's shape consistent: at least one section (with unique, non-empty ids), section
    bars in range and long enough for the section's parts (its longest pattern, and each clip's
    start bar plus its loop), every track holding one part per section, part bars valid, and the order
    naming only existing sections. Every command and every loaded file goes through it. */
void conform (Song&);

/** The length to give the single section of a song made before sections: enough for its longest
    pattern and its clips' starts and loops, at most maxSectionBars. (A clip played once plays
    once each time its section starts, so it isn't cut off as the section loops.) */
int legacySectionBars (const Song&);

/** A new section id that isn't used yet, derived from a name ("chorus", "chorus-2"). */
std::string uniqueSectionId (const Song&, std::string_view name);

/** The prototype's starting song: kick, snare and hi-hat at 110 BPM, titled "New song". */
Song defaultSong();

/** A usable synthPreset: a relative ".fxp" path with "/" separators, no ".." or "." parts, no
    drive or leading slash, no control characters, at most 200 bytes. The host joins it to the
    patches folder, so it must not be able to point anywhere else. */
bool isPresetId (std::string_view id) noexcept;

/** "Basses/Bass 1.fxp" -> "Bass 1". */
std::string presetName (std::string_view id);

/** A drum pattern given a new length (1, 2 or 4 bars): made longer, it repeats to fill; made
    shorter, it keeps its first bars. */
Pattern resizeSteps (const Pattern& steps, int fromBars, int toBars);
Levels resizeLevels (const Levels& levels, int fromBars, int toBars);

/** Step numbers (0-based) to a pattern. Out-of-range numbers are ignored. */
Pattern patternFromSteps (const std::vector<int>& steps);
}
