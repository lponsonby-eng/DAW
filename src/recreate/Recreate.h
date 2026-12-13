#pragma once

#include "commands/Song.h"

#include <nlohmann/json.hpp>

#include <map>
#include <optional>
#include <string>
#include <vector>

/** A song taken apart by the analysis sidecar (analysis/recreate), and rebuilt as a playable song
    (docs/phase14-recreate.md). Pure: no JUCE, no files. */
namespace livedaw::recreate
{
struct DrumPart
{
    int bars = 1;  // 1, 2 or 4
    std::vector<int> kick, snare, hat;  // 0-based steps within the pattern
    double confidence = 0.0;
};

struct NotePart
{
    int bars = 1;
    std::vector<commands::Note> notes;
    double confidence = 0.0;
};

/** One distinct part of the song: the verse, wherever it comes. */
struct Group
{
    std::string id;    // "verse", "break-2"
    std::string name;  // "Verse", "Break 2"
    int bars = 1;      // 1 to maxSectionBars
    std::optional<DrumPart> drums;
    std::optional<NotePart> bass, riff;
    /** Slices of the recording for this part, relative to the analysis folder: "original", and with
        stems "drums", "bass", "vocals", "other". */
    std::map<std::string, std::string> audio;
};

/** Where a group comes in the original. */
struct Placement
{
    std::string group;
    int start = 0;  // bar, 0-based from the first downbeat
    int bars = 1;
};

struct Analysis
{
    std::string source;  // the song's file name
    double duration = 0.0;
    double tempo = 120.0;
    double firstDownbeat = 0.0;
    int bars = 0;
    std::string key;  // "A minor", or "" if unclear
    std::vector<std::string> chords;  // per bar: "Am", "F#", "N"
    bool stems = false;
    std::vector<Placement> sections;
    std::vector<Group> groups;
    std::vector<std::string> notes;  // things the musician should know ("No stems: ...")

    const Group* findGroup (std::string_view id) const noexcept;
};

/** Reads analysis.json. On failure, the error says what's wrong. */
struct Parsed
{
    std::optional<Analysis> analysis;
    std::string error;
};
Parsed parseAnalysis (const nlohmann::json&);

enum class SynthPart { automatic, bass, riff, none };  // automatic: the bass, else the riff
enum class AudioParts { none, original, stems };

struct BuildOptions
{
    bool drums = true;
    SynthPart synth = SynthPart::automatic;
    AudioParts audio = AudioParts::none;
    /** Where the slices will be in the song's folder ("recreate/my-song"); slice paths
        ("slices/verse.wav") are joined to it, keeping the file name only. */
    std::string audioFolder;
};

/** Which part the synth track would play, given the options and what the analysis found. */
SynthPart synthPart (const Analysis&, const BuildOptions&);

/** The slices a build with these options uses, as relative paths in the analysis folder. */
std::vector<std::string> slicesUsed (const Analysis&, const BuildOptions&);

/** A playable song from the analysis: a section per group (in order of first appearance), the
    song order the original follows, its tempo, drum and synth patterns and audio clips as chosen.
    The synth sound and master volume are kept from `current`. */
commands::Song buildSong (const Analysis&, const BuildOptions&, const commands::Song& current);

/** A few lines for Claude and the Recreate window: tempo, key, sections with their chords and
    what was found in each, with confidences. */
std::string describe (const Analysis&);

/** "slices/verse.wav" -> "<folder>/verse.wav". */
std::string slicePath (const std::string& folder, const std::string& slice);
}
