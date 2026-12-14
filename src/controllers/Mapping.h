#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace livedaw::controllers
{
/** What a binding listens to. */
enum class ControlKind { note, cc, program, mmc, realtime };

/** MIDI Machine Control commands, by name; values are the MMC command bytes. */
enum class Mmc { stop = 0x01, play = 0x02, forward = 0x04, rewind = 0x05, record = 0x06, pause = 0x09 };

/** MIDI realtime transport messages; values are the status bytes. */
enum class Realtime { start = 0xFA, cont = 0xFB, stop = 0xFC };

/** What a binding does. See docs/phase5-controllers.md. */
enum class Action
{
    panic, play, stop, playStop, undo, redo, cancelQueued, metronome, record,  // buttons
    trackMute, trackSolo,                                               // buttons on a track
    trackVolume, trackPan, masterVolume, tempo,                         // knobs
    launchSection, nextSection,                                         // buttons: song sections (phase 12)
    filter,                                                             // knob: the master filter (phase 16)
    nextSong,                                                           // button: the setlist's next song (phase 17a)
    beatRepeat, echoThrow,                                              // held buttons: performance macros (phase 17c)
    none                                                                // a button that only does its doubleTap (phase 20)
};

/** How a knob's CC value is read. */
enum class KnobMode { absolute, relative, relativeOffset };

inline constexpr int maxTrackNumber = 64;
inline constexpr int maxSectionNumber = 16;

struct Binding
{
    ControlKind kind = ControlKind::cc;
    int number = 0;   // note, CC or program number 0-127; for mmc and realtime, the enum value
    int channel = 0;  // 1-16, or 0 for any channel
    Action action = Action::panic;
    int track = 0;    // 1-based position in the song, for track actions; the section number for launch-section; 0 otherwise
    KnobMode knob = KnobMode::absolute;    // knob actions only
    std::optional<Action> doubleTap;       // button actions only: a second press within 400 ms

    bool operator== (const Binding&) const = default;
};

struct Mapping
{
    std::string name;
    std::vector<std::string> match;  // parts of device names this mapping is for
    std::vector<Binding> bindings;

    bool operator== (const Mapping&) const = default;
};

bool isKnob (Action) noexcept;
/** Held buttons: on while the control is down, off when it comes up (beat-repeat, echo-throw). */
bool isHeld (Action) noexcept;
/** Whether some control of the mapping triggers PANIC (directly or on a double-tap). Every
    controller on stage must have one (CLAUDE.md). */
bool hasPanic (const Mapping&) noexcept;
bool isTrackAction (Action) noexcept;
/** launch-section: needs a section number (1 is the leftmost section). */
bool isSectionAction (Action) noexcept;
std::string_view toString (Action) noexcept;
std::optional<Action> actionFromString (std::string_view) noexcept;

/** True if the two bindings can be triggered by the same MIDI message. */
bool sameControl (const Binding&, const Binding&) noexcept;

inline constexpr std::string_view mappingFormat = "livedaw-controller";
inline constexpr int mappingFormatVersion = 1;

std::string mappingToJson (const Mapping&);

struct MappingLoad
{
    std::optional<Mapping> mapping;
    std::string error;  // names the place: "bindings[3].track must be ..."
};
MappingLoad mappingFromJson (std::string_view text);
MappingLoad loadMappingFile (const std::filesystem::path&);
/** Atomic, like song files. Returns "" or what went wrong. */
std::string saveMappingFile (const std::filesystem::path&, const Mapping&);

/** The first mapping one of whose match strings is part of the device name (case-insensitive). */
const Mapping* findMapping (const std::vector<Mapping>& mappings, std::string_view deviceName);
}
