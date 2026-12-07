#include "commands/Tools.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

namespace livedaw::commands
{
using nlohmann::json;
using Type = Field::Type;

namespace
{
    const char* stepsDescription = "Step numbers 1-16 (16th notes; beats start on steps 1, 5, 9, 13)";

    Field stepsField (bool required)
    {
        return { "steps", Type::stepList, required, 1, stepsPerBar, {}, stepsDescription };
    }

    Field fileField()
    {
        return { "file", Type::string, true, 1, static_cast<double> (maxClipPathLength), {},
                 "Audio file (WAV, AIFF, FLAC, Ogg or MP3) relative to the song's folder, with / separators, e.g. audio/bass.wav" };
    }

    Field barField (bool required)
    {
        return { "bar", Type::integer, required, 1, maxBar, {}, "Bar the clip starts on; 1 is the first bar after play" + std::string (required ? "" : " (default 1)") };
    }

    Field loopField()
    {
        return { "loop_bars", Type::integer, false, 0, maxLoopBars, {}, "Restart the clip every this many bars; 0 or left out plays it once" };
    }
}

const std::vector<ToolDefinition>& toolDefinitions()
{
    static const std::vector<ToolDefinition> tools {
        { "set_tempo", "Set the song tempo in BPM.",
          { { "bpm", Type::number, true, minBpm, maxBpm, {}, "Beats per minute" } } },
        { "set_metronome", "Turn the metronome click on or off.",
          { { "on", Type::boolean, true, 0, 0, {}, "" } } },
        { "set_master_volume", "Set the master output volume.",
          { { "volume", Type::number, true, 0, 1, {}, "Linear gain 0-1" } } },
        { "set_pattern",
          "Edit a drum track's one-bar, 16-step pattern. Use mode 'replace' to write a whole new pattern, or 'add'/'remove' to change only some steps.",
          { { "track_id", Type::string, true, 1, 64, {}, "" },
            stepsField (true),
            { "mode", Type::choice, true, 0, 0, { "replace", "add", "remove" },
              "replace: exactly these steps sound; add: also turn these on; remove: turn these off" } } },
        { "set_track_mix", "Change a track's volume, pan, mute or solo. Leave out what should stay the same.",
          { { "track_id", Type::string, true, 1, 64, {}, "" },
            { "volume", Type::number, false, 0, 1, {}, "Linear gain 0-1" },
            { "pan", Type::number, false, -1, 1, {}, "-1 hard left, 0 centre, 1 hard right" },
            { "mute", Type::boolean, false, 0, 0, {}, "" },
            { "solo", Type::boolean, false, 0, 0, {}, "" } } },
        { "add_track", "Add a new drum track using one of the built-in instruments, optionally with a pattern.",
          { { "name", Type::string, true, 1, 40, {}, "" },
            { "instrument", Type::choice, true, 0, 0, { "kick", "snare", "hat" }, "" },
            stepsField (false) } },
        { "add_audio_track",
          "Add an audio track that plays a file (a stem, loop or one-shot) in time with the bars. Audio plays at its own speed: tempo changes don't stretch it.",
          { { "name", Type::string, true, 1, 40, {}, "" }, fileField(), barField (false), loopField() } },
        { "add_clip",
          "Place an audio file on an audio track. A track plays one clip at a time: a clip starting cuts off the one before. A clip already starting on that bar is replaced.",
          { { "track_id", Type::string, true, 1, 64, {}, "" }, fileField(), barField (true), loopField() } },
        { "remove_clip", "Remove the clip that starts on a given bar of an audio track.",
          { { "track_id", Type::string, true, 1, 64, {}, "" }, barField (true) } },
        { "remove_track", "Delete a track. Only do this when the musician clearly asks for it.",
          { { "track_id", Type::string, true, 1, 64, {}, "" } } },
        { "undo", "Undo the most recent change (yours or the musician's), including one still waiting for the next bar.", {} },
    };
    return tools;
}

json inputSchema (const ToolDefinition& tool)
{
    json properties = json::object();
    json required = json::array();
    for (const auto& f : tool.fields)
    {
        json p;
        switch (f.type)
        {
            case Type::number:  p = { { "type", "number" }, { "minimum", f.min }, { "maximum", f.max } }; break;
            case Type::integer: p = { { "type", "integer" }, { "minimum", f.min }, { "maximum", f.max } }; break;
            case Type::boolean: p = { { "type", "boolean" } }; break;
            case Type::string:  p = { { "type", "string" }, { "minLength", static_cast<int> (f.min) }, { "maxLength", static_cast<int> (f.max) } }; break;
            case Type::choice:  p = { { "type", "string" }, { "enum", f.choices } }; break;
            case Type::stepList:
                p = { { "type", "array" },
                      { "items", { { "type", "integer" }, { "minimum", f.min }, { "maximum", f.max } } } };
                break;
        }
        if (! f.description.empty())
            p["description"] = f.description;
        properties[f.name] = p;
        if (f.required)
            required.push_back (f.name);
    }
    json schema = { { "type", "object" }, { "properties", properties }, { "additionalProperties", false } };
    if (! required.empty())
        schema["required"] = required;
    return schema;
}

json toolsForApi()
{
    json tools = json::array();
    for (const auto& t : toolDefinitions())
        tools.push_back ({ { "name", t.name }, { "description", t.description }, { "input_schema", inputSchema (t) },
                           { "eager_input_streaming", true } });
    return tools;
}

namespace
{
    std::string number (double v, int decimals)
    {
        char buf[32];
        std::snprintf (buf, sizeof buf, "%.*f", decimals, v);
        return buf;
    }

    std::string bpmText (double bpm)
    {
        return std::abs (bpm - std::round (bpm)) < 0.005 ? number (bpm, 0) : number (bpm, 2);
    }

    std::string rangeText (const Field& f)
    {
        return number (f.min, f.type == Type::integer || f.type == Type::stepList ? 0 : (std::floor (f.min) == f.min && std::floor (f.max) == f.max ? 0 : 2))
             + " to " + number (f.max, std::floor (f.max) == f.max ? 0 : 2);
    }

    /** Checks the input against the tool's fields. Returns "" if valid, else what's wrong. */
    std::string validate (const ToolDefinition& tool, const json& input)
    {
        if (! input.is_object())
            return "the input must be a JSON object";

        std::set<std::string> known;
        for (const auto& f : tool.fields)
            known.insert (f.name);
        for (const auto& [key, value] : input.items())
            if (known.count (key) == 0)
            {
                std::string names;
                for (const auto& f : tool.fields)
                    names += (names.empty() ? "" : ", ") + f.name;
                return "unknown field \"" + key + "\" (fields: " + (names.empty() ? "none" : names) + ")";
            }

        for (const auto& f : tool.fields)
        {
            if (! input.contains (f.name))
            {
                if (f.required)
                    return f.name + " is required";
                continue;
            }
            const auto& v = input[f.name];
            switch (f.type)
            {
                case Type::number:
                    if (! v.is_number() || ! std::isfinite (v.get<double>()) || v.get<double>() < f.min || v.get<double>() > f.max)
                        return f.name + " must be a number from " + rangeText (f);
                    break;
                case Type::integer:
                    if (! v.is_number_integer() || v.get<double>() < f.min || v.get<double>() > f.max)
                        return f.name + " must be a whole number from " + rangeText (f);
                    break;
                case Type::boolean:
                    if (! v.is_boolean())
                        return f.name + " must be true or false";
                    break;
                case Type::string:
                    if (! v.is_string() || v.get<std::string>().size() < static_cast<std::size_t> (f.min)
                        || v.get<std::string>().size() > static_cast<std::size_t> (f.max))
                        return f.name + " must be text of " + rangeText (f) + " characters";
                    break;
                case Type::choice:
                    if (! v.is_string() || std::find (f.choices.begin(), f.choices.end(), v.get<std::string>()) == f.choices.end())
                    {
                        std::string options;
                        for (const auto& c : f.choices)
                            options += (options.empty() ? "" : ", ") + c;
                        return f.name + " must be one of: " + options;
                    }
                    break;
                case Type::stepList:
                    if (! v.is_array())
                        return f.name + " must be a list of step numbers from " + rangeText (f);
                    for (const auto& item : v)
                        if (! item.is_number_integer() || item.get<int>() < f.min || item.get<int>() > f.max)
                            return f.name + " must be a list of step numbers from " + rangeText (f);
                    break;
            }
        }
        return {};
    }

    std::vector<int> stepNumbers (const json& v)  // 1-based in, 0-based out, sorted, unique
    {
        std::set<int> s;
        for (const auto& item : v)
            s.insert (item.get<int>() - 1);
        return { s.begin(), s.end() };
    }

    std::string stepsText (const std::vector<int>& zeroBased)
    {
        if (zeroBased.empty())
            return "none";
        std::string out;
        for (auto s : zeroBased)
            out += (out.empty() ? "" : " ") + std::to_string (s + 1);
        return out;
    }

    ToolOutcome error (std::string message)
    {
        ToolOutcome o;
        o.kind = ToolOutcome::Kind::error;
        o.message = std::move (message);
        return o;
    }

    ToolOutcome edit (Command c, std::string label)
    {
        ToolOutcome o;
        o.kind = ToolOutcome::Kind::edit;
        o.commands.push_back (std::move (c));
        o.label = std::move (label);
        return o;
    }

    std::string clipText (const Clip& c)
    {
        return c.file + " at bar " + std::to_string (c.bar)
             + (c.loopBars > 0 ? ", looping every " + std::to_string (c.loopBars) + (c.loopBars == 1 ? " bar" : " bars") : "");
    }

    std::optional<Clip> clipFromInput (const json& input, std::string& problem)
    {
        Clip c;
        c.file = input["file"].get<std::string>();
        c.bar = input.contains ("bar") ? input["bar"].get<int>() : 1;
        c.loopBars = input.contains ("loop_bars") ? input["loop_bars"].get<int>() : 0;
        if (! isSafeClipPath (c.file))
        {
            problem = "file must be a path inside the song's folder, like audio/bass.wav (no .., no drive letter or leading /, no backslashes)";
            return std::nullopt;
        }
        return c;
    }

    ToolOutcome unknownTrack (const Song& song, const std::string& id)
    {
        std::string ids;
        for (const auto& t : song.tracks)
            ids += (ids.empty() ? "" : ", ") + t.id;
        return error ("No track with id \"" + id + "\". Track ids: " + (ids.empty() ? "none" : ids) + ".");
    }
}

ToolOutcome planToolCall (std::string_view name, const json& input, const Song& song)
{
    const auto& tools = toolDefinitions();
    const auto tool = std::find_if (tools.begin(), tools.end(), [name] (const ToolDefinition& t) { return t.name == name; });
    if (tool == tools.end())
        return error ("Unknown tool \"" + std::string (name) + "\".");
    if (const auto problem = validate (*tool, input); ! problem.empty())
        return error ("Invalid input for " + tool->name + ": " + problem + ".");

    if (name == "set_tempo")
    {
        const auto bpm = input["bpm"].get<double>();
        return edit (SetTempo { bpm }, "Tempo " + bpmText (apply (song, SetTempo { bpm }).bpm));
    }
    if (name == "set_metronome")
    {
        const auto on = input["on"].get<bool>();
        return edit (SetMetronome { on }, std::string ("Metronome ") + (on ? "on" : "off"));
    }
    if (name == "set_master_volume")
    {
        const auto volume = input["volume"].get<float>();
        return edit (SetMasterVolume { volume }, "Master volume " + number (volume, 2));
    }
    if (name == "set_pattern")
    {
        const auto id = input["track_id"].get<std::string>();
        const auto* track = song.findTrack (id);
        if (track == nullptr)
            return unknownTrack (song, id);
        if (track->type != TrackType::drum)
            return error ("\"" + id + "\" is an audio track: it has clips, not steps. Use add_clip or remove_clip.");
        const auto steps = stepNumbers (input["steps"]);
        const auto wanted = patternFromSteps (steps);
        const auto mode = input["mode"].get<std::string>();
        Pattern pattern = wanted;
        if (mode != "replace")
            for (std::size_t i = 0; i < pattern.size(); ++i)
                pattern[i] = mode == "add" ? (track->steps[i] || wanted[i]) : (track->steps[i] && ! wanted[i]);
        const std::string verb = mode == "replace" ? "pattern" : mode == "add" ? "add steps" : "remove steps";
        return edit (SetSteps { id, pattern }, track->name + " " + verb + " " + stepsText (steps));
    }
    if (name == "set_track_mix")
    {
        const auto id = input["track_id"].get<std::string>();
        const auto* track = song.findTrack (id);
        if (track == nullptr)
            return unknownTrack (song, id);
        TrackChanges changes;
        std::string parts;
        const auto add = [&parts] (const std::string& p) { parts += (parts.empty() ? "" : ", ") + p; };
        if (input.contains ("volume")) { changes.volume = input["volume"].get<float>(); add ("volume " + number (*changes.volume, 2)); }
        if (input.contains ("pan"))    { changes.pan = input["pan"].get<float>();       add ("pan " + number (*changes.pan, 2)); }
        if (input.contains ("mute"))   { changes.mute = input["mute"].get<bool>();      add (std::string ("mute ") + (*changes.mute ? "on" : "off")); }
        if (input.contains ("solo"))   { changes.solo = input["solo"].get<bool>();      add (std::string ("solo ") + (*changes.solo ? "on" : "off")); }
        if (parts.empty())
            return error ("Nothing to change: give volume, pan, mute or solo.");
        return edit (UpdateTrack { id, changes }, track->name + " " + parts);
    }
    if (name == "add_track")
    {
        Track t;
        t.name = input["name"].get<std::string>();
        t.id = uniqueTrackId (song, t.name);
        t.instrument = instrumentFromString (input["instrument"].get<std::string>()).value_or (Instrument::kick);
        if (input.contains ("steps"))
            t.steps = patternFromSteps (stepNumbers (input["steps"]));
        const auto label = "Add track " + t.name + " (id " + t.id + ")";
        return edit (AddTrack { t }, label);
    }
    if (name == "add_audio_track")
    {
        std::string problem;
        const auto clip = clipFromInput (input, problem);
        if (! clip)
            return error ("Invalid input for add_audio_track: " + problem + ".");
        Track t;
        t.type = TrackType::audio;
        t.name = input["name"].get<std::string>();
        t.id = uniqueTrackId (song, t.name);
        t.volume = 0.8f;
        t.clips = { *clip };
        return edit (AddTrack { t }, "Add audio track " + t.name + " (id " + t.id + "): " + clipText (*clip));
    }
    if (name == "add_clip" || name == "remove_clip")
    {
        const auto id = input["track_id"].get<std::string>();
        const auto* track = song.findTrack (id);
        if (track == nullptr)
            return unknownTrack (song, id);
        if (track->type != TrackType::audio)
            return error ("\"" + id + "\" is a drum track: it has steps, not clips. Use add_audio_track for audio.");
        auto clips = track->clips;
        if (name == "add_clip")
        {
            std::string problem;
            const auto clip = clipFromInput (input, problem);
            if (! clip)
                return error ("Invalid input for add_clip: " + problem + ".");
            clips.push_back (*clip);
            return edit (SetClips { id, clips }, track->name + " clip " + clipText (*clip));
        }
        const auto bar = input["bar"].get<int>();
        if (std::erase_if (clips, [bar] (const Clip& c) { return c.bar == bar; }) == 0)
        {
            std::string bars;
            for (const auto& c : track->clips)
                bars += (bars.empty() ? "" : ", ") + std::to_string (c.bar);
            return error ("No clip on " + track->name + " starts at bar " + std::to_string (bar) + ". Clips start at bars: "
                          + (bars.empty() ? "none" : bars) + ".");
        }
        return edit (SetClips { id, clips }, track->name + " remove clip at bar " + std::to_string (bar));
    }
    if (name == "remove_track")
    {
        const auto id = input["track_id"].get<std::string>();
        const auto* track = song.findTrack (id);
        if (track == nullptr)
            return unknownTrack (song, id);
        return edit (RemoveTrack { id }, "Remove track " + track->name);
    }
    ToolOutcome undo;  // "undo"
    undo.kind = ToolOutcome::Kind::undo;
    return undo;
}
}
