#include "controllers/Mapping.h"

#include "common/JsonFile.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <utility>

namespace livedaw::controllers
{
using json::Json;

namespace
{
    constexpr std::array<std::pair<Action, std::string_view>, 22> actionNames { {
        { Action::panic, "panic" },
        { Action::play, "play" },
        { Action::stop, "stop" },
        { Action::playStop, "play-stop" },
        { Action::undo, "undo" },
        { Action::redo, "redo" },
        { Action::cancelQueued, "cancel-queued" },
        { Action::metronome, "metronome" },
        { Action::record, "record" },
        { Action::trackMute, "track-mute" },
        { Action::trackSolo, "track-solo" },
        { Action::trackVolume, "track-volume" },
        { Action::trackPan, "track-pan" },
        { Action::masterVolume, "master-volume" },
        { Action::tempo, "tempo" },
        { Action::launchSection, "launch-section" },
        { Action::nextSection, "next-section" },
        { Action::filter, "filter" },
        { Action::nextSong, "next-song" },
        { Action::beatRepeat, "beat-repeat" },
        { Action::echoThrow, "echo-throw" },
        { Action::none, "none" },
    } };

    constexpr std::array<std::pair<Mmc, std::string_view>, 6> mmcNames { {
        { Mmc::stop, "stop" }, { Mmc::play, "play" }, { Mmc::forward, "forward" },
        { Mmc::rewind, "rewind" }, { Mmc::record, "record" }, { Mmc::pause, "pause" },
    } };

    constexpr std::array<std::pair<Realtime, std::string_view>, 3> realtimeNames { {
        { Realtime::start, "start" }, { Realtime::cont, "continue" }, { Realtime::stop, "stop" },
    } };

    constexpr std::array<std::pair<KnobMode, std::string_view>, 3> knobNames { {
        { KnobMode::absolute, "absolute" }, { KnobMode::relative, "relative" }, { KnobMode::relativeOffset, "relative-offset" },
    } };

    constexpr std::array<std::pair<ControlKind, std::string_view>, 5> kindKeys { {
        { ControlKind::note, "note" }, { ControlKind::cc, "cc" }, { ControlKind::program, "program" },
        { ControlKind::mmc, "mmc" }, { ControlKind::realtime, "realtime" },
    } };

    template <typename E, std::size_t N>
    std::string_view nameOf (const std::array<std::pair<E, std::string_view>, N>& names, E value)
    {
        for (const auto& [v, n] : names)
            if (v == value)
                return n;
        return {};
    }

    template <typename E, std::size_t N>
    std::optional<E> valueOf (const std::array<std::pair<E, std::string_view>, N>& names, std::string_view name)
    {
        for (const auto& [v, n] : names)
            if (n == name)
                return v;
        return std::nullopt;
    }

    template <typename E, std::size_t N>
    std::string choices (const std::array<std::pair<E, std::string_view>, N>& names)
    {
        std::string out;
        for (const auto& [v, n] : names)
            out += (out.empty() ? "" : ", ") + std::string (n);
        return out;
    }

    struct Invalid
    {
        std::string message;
    };

    [[noreturn]] void fail (const std::string& where, const std::string& what) { throw Invalid { where + " " + what }; }

    std::string path (const std::string& where, const std::string& key) { return where.empty() ? key : where + "." + key; }

    int readInt (const Json& j, const std::string& where, const char* key, int lo, int hi)
    {
        const auto& v = j[key];
        if (! v.is_number_integer() || v.get<std::int64_t>() < lo || v.get<std::int64_t>() > hi)
            fail (path (where, key), "must be a whole number from " + std::to_string (lo) + " to " + std::to_string (hi));
        return v.get<int>();
    }

    std::string readName (const Json& j, const std::string& where, const char* key)
    {
        const auto& v = j[key];
        if (! v.is_string() || v.get<std::string>().empty())
            fail (path (where, key), "must be non-empty text");
        return v.get<std::string>();
    }

    Binding readBinding (const Json& j, const std::string& where)
    {
        if (! j.is_object())
            fail (where, "must be an object");
        for (const auto& [key, value] : j.items())
            if (! valueOf (kindKeys, key) && key != "channel" && key != "action" && key != "track" && key != "section" && key != "knob" && key != "doubleTap")
                fail (where, "has an unknown key \"" + key + "\" (known keys: note, cc, program, mmc, realtime, channel, action, track, section, knob, doubleTap)");

        Binding b;
        int kinds = 0;
        for (const auto& [kind, key] : kindKeys)
        {
            const std::string k (key);
            if (! j.contains (k))
                continue;
            ++kinds;
            b.kind = kind;
            if (kind == ControlKind::mmc)
            {
                const auto m = valueOf (mmcNames, j[k].is_string() ? j[k].get<std::string>() : std::string());
                if (! m)
                    fail (path (where, k), "must be one of: " + choices (mmcNames));
                b.number = static_cast<int> (*m);
            }
            else if (kind == ControlKind::realtime)
            {
                const auto r = valueOf (realtimeNames, j[k].is_string() ? j[k].get<std::string>() : std::string());
                if (! r)
                    fail (path (where, k), "must be one of: " + choices (realtimeNames));
                b.number = static_cast<int> (*r);
            }
            else
            {
                b.number = readInt (j, where, k.c_str(), 0, 127);
            }
        }
        if (kinds != 1)
            fail (where, "must have exactly one control: note, cc, program, mmc or realtime");

        if (j.contains ("channel"))
        {
            if (b.kind == ControlKind::mmc || b.kind == ControlKind::realtime)
                fail (path (where, "channel"), "doesn't apply to " + std::string (nameOf (kindKeys, b.kind)) + " messages");
            b.channel = readInt (j, where, "channel", 1, 16);
        }

        if (! j.contains ("action"))
            fail (path (where, "action"), "is missing");
        const auto action = actionFromString (j["action"].is_string() ? j["action"].get<std::string>() : std::string());
        if (! action)
            fail (path (where, "action"), "must be one of: " + choices (actionNames));
        b.action = *action;

        if (isTrackAction (b.action))
        {
            if (! j.contains ("track"))
                fail (path (where, "track"), "is missing: " + std::string (toString (b.action)) + " needs a track number (1 is the top track)");
            b.track = readInt (j, where, "track", 1, maxTrackNumber);
        }
        else if (j.contains ("track"))
        {
            fail (path (where, "track"), "doesn't apply to " + std::string (toString (b.action)));
        }
        if (isSectionAction (b.action))
        {
            if (! j.contains ("section"))
                fail (path (where, "section"), "is missing: launch-section needs a section number (1 is the leftmost section)");
            b.track = readInt (j, where, "section", 1, maxSectionNumber);
        }
        else if (j.contains ("section"))
        {
            fail (path (where, "section"), "doesn't apply to " + std::string (toString (b.action)));
        }

        if (isKnob (b.action))
        {
            if (b.kind != ControlKind::cc)
                fail (path (where, "action"), std::string (toString (b.action)) + " needs a knob: bind it to a cc");
            if (j.contains ("knob"))
            {
                const auto mode = valueOf (knobNames, j["knob"].is_string() ? j["knob"].get<std::string>() : std::string());
                if (! mode)
                    fail (path (where, "knob"), "must be one of: " + choices (knobNames));
                b.knob = *mode;
            }
            if (j.contains ("doubleTap"))
                fail (path (where, "doubleTap"), "only applies to buttons");
        }
        else
        {
            if (j.contains ("knob"))
                fail (path (where, "knob"), "only applies to knob actions (track-volume, track-pan, master-volume, tempo)");
            if (j.contains ("doubleTap") && isHeld (b.action))
                fail (path (where, "doubleTap"), "doesn't apply to held actions (beat-repeat, echo-throw)");
            if (j.contains ("doubleTap"))
            {
                const auto tap = actionFromString (j["doubleTap"].is_string() ? j["doubleTap"].get<std::string>() : std::string());
                if (! tap || isKnob (*tap) || isTrackAction (*tap) || isSectionAction (*tap))
                    fail (path (where, "doubleTap"), "must be a button action that needs no track: panic, play, stop, play-stop, undo, redo, cancel-queued or metronome");
                b.doubleTap = *tap;
            }
        }
        return b;
    }

    Mapping readMapping (const Json& j)
    {
        if (! j.is_object())
            fail ("the mapping", "must be a JSON object");
        for (const auto& [key, value] : j.items())
            if (key != "format" && key != "version" && key != "name" && key != "match" && key != "bindings")
                fail ("the mapping", "has an unknown key \"" + key + "\" (known keys: format, version, name, match, bindings)");
        if (! j.contains ("format") || ! j["format"].is_string() || j["format"].get<std::string>() != mappingFormat)
            fail ("format", "must be \"" + std::string (mappingFormat) + "\": this isn't a Live DAW controller mapping");
        if (! j.contains ("version") || ! j["version"].is_number_integer() || j["version"].get<int>() < 1)
            fail ("version", "must be a whole number from 1");
        if (const auto v = j["version"].get<int>(); v > mappingFormatVersion)
            fail ("version", "is " + std::to_string (v) + ": the mapping was saved by a newer Live DAW");

        Mapping m;
        if (! j.contains ("name"))
            fail ("name", "is missing");
        m.name = readName (j, "", "name");
        if (! j.contains ("match") || ! j["match"].is_array() || j["match"].empty())
            fail ("match", "must be a list of parts of device names, such as [\"MPK mini Plus\"]");
        for (std::size_t i = 0; i < j["match"].size(); ++i)
        {
            const auto& s = j["match"][i];
            if (! s.is_string() || s.get<std::string>().empty())
                fail ("match[" + std::to_string (i) + "]", "must be non-empty text");
            m.match.push_back (s.get<std::string>());
        }
        if (! j.contains ("bindings") || ! j["bindings"].is_array())
            fail ("bindings", "must be a list");
        for (std::size_t i = 0; i < j["bindings"].size(); ++i)
        {
            const auto where = "bindings[" + std::to_string (i) + "]";
            auto b = readBinding (j["bindings"][i], where);
            for (std::size_t k = 0; k < m.bindings.size(); ++k)
                if (sameControl (m.bindings[k], b))
                    fail (where, "uses the same control as bindings[" + std::to_string (k) + "]");
            m.bindings.push_back (b);
        }
        return m;
    }

    std::string lower (std::string_view s)
    {
        std::string out (s);
        for (auto& c : out)
            c = static_cast<char> (std::tolower (static_cast<unsigned char> (c)));
        return out;
    }
}

bool hasPanic (const Mapping& m) noexcept
{
    return std::any_of (m.bindings.begin(), m.bindings.end(), [] (const Binding& b) {
        return b.action == Action::panic || b.doubleTap == Action::panic;
    });
}

bool isHeld (Action a) noexcept { return a == Action::beatRepeat || a == Action::echoThrow; }

bool isKnob (Action a) noexcept
{
    return a == Action::trackVolume || a == Action::trackPan || a == Action::masterVolume || a == Action::tempo || a == Action::filter;
}

bool isTrackAction (Action a) noexcept
{
    return a == Action::trackMute || a == Action::trackSolo || a == Action::trackVolume || a == Action::trackPan;
}

bool isSectionAction (Action a) noexcept { return a == Action::launchSection; }

std::string_view toString (Action a) noexcept { return nameOf (actionNames, a); }

std::optional<Action> actionFromString (std::string_view s) noexcept { return valueOf (actionNames, s); }

bool sameControl (const Binding& a, const Binding& b) noexcept
{
    return a.kind == b.kind && a.number == b.number && (a.channel == 0 || b.channel == 0 || a.channel == b.channel);
}

std::string mappingToJson (const Mapping& m)
{
    Json j;
    j["format"] = mappingFormat;
    j["version"] = mappingFormatVersion;
    j["name"] = m.name;
    j["match"] = m.match;
    j["bindings"] = Json::array();
    for (const auto& b : m.bindings)
    {
        Json o;
        const std::string key (nameOf (kindKeys, b.kind));
        if (b.kind == ControlKind::mmc)
            o[key] = nameOf (mmcNames, static_cast<Mmc> (b.number));
        else if (b.kind == ControlKind::realtime)
            o[key] = nameOf (realtimeNames, static_cast<Realtime> (b.number));
        else
            o[key] = b.number;
        if (b.channel != 0)
            o["channel"] = b.channel;
        o["action"] = toString (b.action);
        if (isTrackAction (b.action))
            o["track"] = b.track;
        if (isSectionAction (b.action))
            o["section"] = b.track;
        if (isKnob (b.action))
            o["knob"] = nameOf (knobNames, b.knob);
        if (b.doubleTap)
            o["doubleTap"] = toString (*b.doubleTap);
        j["bindings"].push_back (o);
    }
    return json::print (j);
}

MappingLoad mappingFromJson (std::string_view text)
{
    MappingLoad result;
    Json j;
    try
    {
        j = Json::parse (text);
    }
    catch (const Json::parse_error& e)
    {
        result.error = std::string ("not valid JSON: ") + e.what();
        return result;
    }
    try
    {
        result.mapping = readMapping (j);
    }
    catch (const Invalid& e)
    {
        result.error = e.message;
    }
    return result;
}

MappingLoad loadMappingFile (const std::filesystem::path& file)
{
    const auto text = json::readTextFile (file);
    if (! text)
        return { std::nullopt, "couldn't open " + file.string() };
    auto result = mappingFromJson (*text);
    if (! result.mapping)
        result.error = file.filename().string() + ": " + result.error;
    return result;
}

std::string saveMappingFile (const std::filesystem::path& file, const Mapping& mapping)
{
    return json::writeTextFileAtomically (file, mappingToJson (mapping));
}

const Mapping* findMapping (const std::vector<Mapping>& mappings, std::string_view deviceName)
{
    const auto device = lower (deviceName);
    for (const auto& m : mappings)
        for (const auto& part : m.match)
            if (device.find (lower (part)) != std::string::npos)
                return &m;
    return nullptr;
}
}
