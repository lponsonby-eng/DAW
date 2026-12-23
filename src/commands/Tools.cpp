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
    const char* stepsDescription = "Step numbers, 16 per bar (16th notes; beats start on steps 1, 5, 9, 13; bar 2 is steps 17-32)";

    Field stepsField (bool required)
    {
        return { "steps", Type::stepList, required, 1, stepsPerBar * maxPatternBars, {}, stepsDescription };
    }

    Field sectionField()
    {
        return { "section", Type::string, false, 1, 64, {}, "Section id (default: the section the musician is editing)" };
    }

    Field drumBarsField()
    {
        return { "bars", Type::integer, false, 1, maxPatternBars, {},
                 "Pattern length in bars: 1, 2 or 4 (default: unchanged, or 1 for a new track). A longer pattern repeats the old one to fill" };
    }

    Field fileField()
    {
        return { "file", Type::string, true, 1, static_cast<double> (maxClipPathLength), {},
                 "Audio file (WAV, AIFF, FLAC, Ogg or MP3) relative to the song's folder, with / separators, e.g. audio/bass.wav" };
    }

    Field barField (bool required)
    {
        return { "bar", Type::integer, required, 1, maxSectionBars, {}, "Bar the clip starts on, counted from its section's start (1 is the first bar)" + std::string (required ? "" : " (default 1)") };
    }

    constexpr int maxPatternSteps = 4 * stepsPerBar;

    Field notesField (bool required)
    {
        return { "notes", Type::noteList, required, 1, maxPatternSteps, {},
                 "Notes: step 1-16 per bar (counted across the whole pattern, so a 2-bar pattern has steps 1-32), key as a note name "
                 "(middle C is C4; e.g. A1, F#2, Bb3), length in 16ths (default 1), velocity 1-127 (default 100)" };
    }

    Field barsField (bool required)
    {
        return { "bars", Type::integer, required, 1, 4, {}, "Pattern length in bars: 1, 2 or 4" + std::string (required ? "" : " (default: unchanged, or 1 for a new track)") };
    }

    Field loopField()
    {
        return { "loop_bars", Type::integer, false, 0, maxLoopBars, {}, "Restart the clip every this many bars; 0 or left out plays it once" };
    }

    Field sourceBpmField()
    {
        return { "source_bpm", Type::number, false, 0, 400, {},
                 "The recording's own tempo, if known: the clip is then stretched to follow the song's tempo. 0 plays it at its own speed" };
    }

    Field transposeField()
    {
        return { "transpose", Type::integer, false, -maxTranspose, maxTranspose, {}, "Semitones to move the clip's pitch by, keeping its length" };
    }

    Field followKeyField()
    {
        return { "follow_key", Type::boolean, false, 0, 0, {}, "Whether the clip also moves with set_song_feel's transpose (default true; false suits drum loops)" };
    }

    Field levelStepsField (const char* name, const char* what)
    {
        return { name, Type::stepList, false, 1, stepsPerBar * maxPatternBars, {}, what };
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
          "Edit a drum track's step pattern in one section (1, 2 or 4 bars of 16 steps; it repeats to fill the section). Use mode 'replace' to write a whole new pattern, or 'add'/'remove' to change only some steps.",
          { { "track_id", Type::string, true, 1, 64, {}, "" },
            stepsField (true),
            { "mode", Type::choice, true, 0, 0, { "replace", "add", "remove" },
              "replace: exactly these steps sound; add: also turn these on; remove: turn these off" },
            drumBarsField(),
            levelStepsField ("accents", "Which of these steps hit harder"),
            levelStepsField ("soft", "Which of these steps hit softer (ghost notes)"),
            sectionField() } },
        { "set_song_feel", "Change the song's swing, or move the whole song to another key.",
          { { "swing", Type::number, false, 0, 1, {}, "How late the offbeat 16ths play: 0 straight, 0.3-0.6 a house shuffle, 1 full triplets" },
            { "transpose", Type::integer, false, -maxTranspose, maxTranspose, {},
              "Semitones from the key the song was written in: moves the synth parts, the keys and clips with follow_key. 0 is the original key" } } },
        { "set_section_words", "Set what the Play screen shows large while a section plays: lyrics, chords or a reminder. Replaces what was there; empty text clears it.",
          { { "section", Type::string, true, 1, 64, {}, "Section id" },
            { "words", Type::string, true, 0, static_cast<double> (maxWordsLength), {}, "With line breaks as they should show" } } },
        { "set_track_mix", "Change a track's volume, pan, mute, solo, effect sends or duck. Leave out what should stay the same.",
          { { "track_id", Type::string, true, 1, 64, {}, "" },
            { "volume", Type::number, false, 0, 1, {}, "Linear gain 0-1" },
            { "pan", Type::number, false, -1, 1, {}, "-1 hard left, 0 centre, 1 hard right" },
            { "mute", Type::boolean, false, 0, 0, {}, "" },
            { "solo", Type::boolean, false, 0, 0, {}, "" },
            { "reverb", Type::number, false, 0, 1, {}, "Send to the song's reverb, 0 (none) to 1; 0.2-0.4 is a typical amount" },
            { "delay", Type::number, false, 0, 1, {}, "Send to the song's tempo-synced delay, 0 to 1" },
            { "duck", Type::number, false, 0, 1, {}, "How far each kick pushes this track down (sidechain pump), 0 to 1; 0.5-0.8 for a pumping bass or pad" } } },
        { "set_effects", "Change the song's shared effects: the reverb's size, the delay's time and feedback, and how long a duck takes to recover.",
          { { "reverb_size", Type::number, false, 0, 1, {}, "0 a small room, 1 a hall" },
            { "delay_steps", Type::integer, false, 1, maxDelaySteps, {}, "Delay time in 16ths: 2 an 8th, 3 a dotted 8th, 4 a quarter" },
            { "delay_feedback", Type::number, false, 0, maxDelayFeedback, {}, "How much of each repeat comes back, 0 to 0.9" },
            { "duck_steps", Type::integer, false, 1, maxDuckSteps, {}, "How long a duck takes to recover, in 16ths" } } },
        { "add_track", "Add a new drum track using one of the built-in instruments, optionally with a pattern in one section.",
          { { "name", Type::string, true, 1, 40, {}, "" },
            { "instrument", Type::choice, true, 0, 0, { "kick", "snare", "hat" }, "" },
            stepsField (false),
            drumBarsField(),
            sectionField() } },
        { "search_samples",
          "Search the musician's sample library (their indexed sample folders) by words, role, kind, tempo and key. Changes nothing. "
          "Returns up to limit samples, best first, each with a path to give set_drum_sample. Words all have to match the sample's name, "
          "folder, role or key: use short words (\"909 kick\", \"open hat\", \"clap\").",
          { { "query", Type::string, false, 0, 200, {}, "Words to match, e.g. 909 kick" },
            { "role", Type::choice, false, 0, 0, { "kick", "snare", "clap", "hat", "cymbal", "perc", "drums", "bass", "chord", "lead", "vocal", "fx", "other" }, "" },
            { "kind", Type::choice, false, 0, 0, { "one-shot", "loop" }, "Drum tracks play one-shots" },
            { "bpm", Type::number, false, 40, 250, {}, "Prefer loops near this tempo" },
            { "key", Type::string, false, 0, 20, {}, "Prefer this key, e.g. A minor" },
            { "limit", Type::integer, false, 1, 20, {}, "How many results (default 8)" } } },
        { "search_online_sounds",
          "Search Freesound for sounds to use (only CC0 and CC BY licences, so they're fine on stage). Takes a few seconds: each result's "
          "preview is checked. Returns id, name, author, licence, length, loop or one-shot, and for loops the tempo and how it fits the "
          "song's, for tonal sounds the key. Use short descriptive words (\"vinyl crackle loop\", \"909 open hat\", \"rain ambience\"). "
          "Needs the musician's Freesound key; if it's missing, tell them to add it: + Add a sound, then Freesound... > Add my key.",
          { { "query", Type::string, true, 1, 200, {}, "What to look for" },
            { "count", Type::integer, false, 1, 15, {}, "How many results (default 8)" },
            { "key", Type::string, false, 0, 20, {}, "The song's key, if known, e.g. A minor, to check tonal sounds against" },
            { "non_commercial", Type::boolean, false, 0, 0, {}, "Also allow CC BY-NC sounds (not for paid gigs); only if the musician asks" } } },
        { "use_online_sound",
          "Download a sound found by search_online_sounds into the song's folder and use it: a drum track plays it as its sample (in "
          "every section); an audio track gets it as a clip, a loop following the song's tempo. The sound's credit and licence are saved in the song. The song must be saved first.",
          { { "sound_id", Type::integer, true, 1, 2000000000, {}, "The id from search_online_sounds" },
            { "track_id", Type::string, true, 1, 64, {}, "A drum or audio track" },
            { "bar", Type::integer, false, 1, maxSectionBars, {}, "Audio tracks: the bar the clip starts on (default 1)" },
            { "loop_bars", Type::integer, false, 0, maxLoopBars, {}, "Audio tracks: restart every this many bars, 0 to play once (default: a loop repeats at its own length)" },
            sectionField() } },
        { "get_song_analysis",
          "Read what Recreate found when the musician took a song apart: its tempo, key, sections in order with their chords, and per "
          "section the drum pattern, bass line and riff it heard, with how sure it is. Changes nothing.",
          {} },
        { "build_from_analysis",
          "Replace the song with one built from the song analysis (see get_song_analysis): a section per part, the original's order and "
          "tempo, drum patterns on kick, snare and hat tracks, and the bass line or riff on the synth track. One undo takes it back. "
          "Afterwards, refine it with the other tools (samples, synth preset, patterns).",
          { { "drums", Type::boolean, false, 0, 0, {}, "Include the drum patterns (default true)" },
            { "synth", Type::choice, false, 0, 0, { "automatic", "bass", "riff", "none" }, "What the synth track plays; automatic: the bass line, else the riff" },
            { "audio", Type::choice, false, 0, 0, { "none", "original", "stems" }, "Audio tracks of the recording per section (needs a saved song); default none" } } },
        { "set_drum_sample",
          "Make a drum track play a sample file instead of its built-in sound, or go back to the built-in sound. Use a path from search_samples; "
          "the file is copied into the song's folder. Leave out file for the built-in sound.",
          { { "track_id", Type::string, true, 1, 64, {}, "" },
            { "file", Type::string, false, 1, 1024, {}, "The sample's path as search_samples gave it" } } },
        { "add_audio_track",
          "Add an audio track that plays a file (a stem, loop or one-shot) in time with the bars. Give source_bpm for it to follow the song's tempo.",
          { { "name", Type::string, true, 1, 40, {}, "" }, fileField(), barField (false), loopField(), sourceBpmField(), transposeField(), followKeyField(), sectionField() } },
        { "add_clip",
          "Place an audio file on an audio track. A track plays one clip at a time: a clip starting cuts off the one before. A clip already starting on that bar is replaced.",
          { { "track_id", Type::string, true, 1, 64, {}, "" }, fileField(), barField (true), loopField(), sourceBpmField(), transposeField(), followKeyField(), sectionField() } },
        { "update_clip", "Change how a clip already on an audio track plays: its loop, tempo, pitch or key-following. Leave out what should stay the same.",
          { { "track_id", Type::string, true, 1, 64, {}, "" }, barField (true), loopField(), sourceBpmField(), transposeField(), followKeyField(), sectionField() } },
        { "remove_clip", "Remove the clip that starts on a given bar of an audio track.",
          { { "track_id", Type::string, true, 1, 64, {}, "" }, barField (true), sectionField() } },
        { "add_synth_track",
          "Add a synth track: a looping note pattern that plays its own copy of the synth plugin (the musician picks each track's sound). "
          "A song has at most 4 synth tracks, e.g. a bass, a lead and chords.",
          { { "name", Type::string, true, 1, 40, {}, "" }, barsField (false), notesField (false), sectionField() } },
        { "set_notes",
          "Edit a synth track's note pattern. Use mode 'replace' to write a whole new part, 'add' to add notes, or 'remove' to take out notes (matched by step and key).",
          { { "track_id", Type::string, true, 1, 64, {}, "" },
            notesField (true),
            { "mode", Type::choice, true, 0, 0, { "replace", "add", "remove" }, "" },
            barsField (false),
            sectionField() } },
        { "add_section",
          "Add a song section (intro, verse, chorus, break...). Each section has its own drum steps, synth notes and clips, and loops until the musician launches another. "
          "A new section starts empty; to make a variation of one, use duplicate_section instead.",
          { { "name", Type::string, true, 1, static_cast<double> (maxSectionNameLength), {}, "" },
            { "bars", Type::integer, false, 1, maxSectionBars, {}, "Length in bars, 1-16 (default 4). Shorter patterns repeat to fill it" },
            { "after", Type::string, false, 1, 64, {}, "Put it after this section id (default: at the end)" } } },
        { "duplicate_section", "Copy a section with all its parts, placed right after it: the quick way to make a variation.",
          { { "section", Type::string, true, 1, 64, {}, "Section id to copy" },
            { "name", Type::string, false, 1, static_cast<double> (maxSectionNameLength), {}, "The copy's name (default: the name plus 2)" } } },
        { "update_section", "Rename a section or change its length. Made shorter, longer patterns in it are cut to fit and clips past its end are removed.",
          { { "section", Type::string, true, 1, 64, {}, "Section id" },
            { "name", Type::string, false, 1, static_cast<double> (maxSectionNameLength), {}, "" },
            { "bars", Type::integer, false, 1, maxSectionBars, {}, "Length in bars, 1-16" } } },
        { "move_section", "Move a section to another place in the section list.",
          { { "section", Type::string, true, 1, 64, {}, "Section id" },
            { "position", Type::integer, true, 1, maxSections, {}, "1 is first" } } },
        { "remove_section", "Delete a section and everything in it. Only do this when the musician clearly asks for it. A song keeps at least one section.",
          { { "section", Type::string, true, 1, 64, {}, "Section id" } } },
        { "set_song_order",
          "Set the song order: the sections to play in turn when the musician follows it (they can still launch sections by hand). Ids may repeat. An empty list clears it.",
          { { "sections", Type::stringList, true, 0, maxOrderLength, {}, "Section ids in playing order" },
            { "loop", Type::boolean, false, 0, 0, {}, "At the end, go back to the start (true) or stop (false, the default)" } } },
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
            case Type::stringList:
                p = { { "type", "array" }, { "maxItems", static_cast<int> (f.max) }, { "items", { { "type", "string" } } } };
                break;
            case Type::stepList:
                p = { { "type", "array" },
                      { "items", { { "type", "integer" }, { "minimum", f.min }, { "maximum", f.max } } } };
                break;
            case Type::noteList:
                p = { { "type", "array" },
                      { "maxItems", maxSynthNotes },
                      { "items", { { "type", "object" },
                                   { "properties", { { "step", { { "type", "integer" }, { "minimum", f.min }, { "maximum", f.max } } },
                                                     { "key", { { "type", "string" }, { "description", "Note name, e.g. A1, F#2, Bb3; middle C is C4" } } },
                                                     { "length", { { "type", "integer" }, { "minimum", 1 }, { "maximum", f.max } } },
                                                     { "velocity", { { "type", "integer" }, { "minimum", 1 }, { "maximum", 127 } } } } },
                                   { "required", json::array ({ "step", "key" }) },
                                   { "additionalProperties", false } } } };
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
                case Type::stringList:
                    if (! v.is_array() || v.size() > static_cast<std::size_t> (f.max))
                        return f.name + " must be a list of at most " + number (f.max, 0) + " ids";
                    for (const auto& item : v)
                        if (! item.is_string())
                            return f.name + " must be a list of ids (text)";
                    break;
                case Type::stepList:
                    if (! v.is_array())
                        return f.name + " must be a list of step numbers from " + rangeText (f);
                    for (const auto& item : v)
                        if (! item.is_number_integer() || item.get<int>() < f.min || item.get<int>() > f.max)
                            return f.name + " must be a list of step numbers from " + rangeText (f);
                    break;
                case Type::noteList:
                    if (! v.is_array())
                        return f.name + " must be a list of notes";
                    if (v.size() > static_cast<std::size_t> (maxSynthNotes))
                        return f.name + " can hold at most " + std::to_string (maxSynthNotes) + " notes";
                    for (std::size_t i = 0; i < v.size(); ++i)
                    {
                        const auto& n = v[i];
                        const auto where = f.name + "[" + std::to_string (i) + "]";
                        if (! n.is_object())
                            return where + " must be an object with step and key";
                        for (const auto& [key, value] : n.items())
                            if (key != "step" && key != "key" && key != "length" && key != "velocity")
                                return where + " has an unknown field \"" + key + "\" (fields: step, key, length, velocity)";
                        if (! n.contains ("step") || ! n["step"].is_number_integer() || n["step"].get<int>() < f.min || n["step"].get<int>() > f.max)
                            return where + ".step must be a whole number from " + rangeText (f);
                        if (! n.contains ("key") || ! n["key"].is_string() || ! keyFromName (n["key"].get<std::string>()))
                            return where + ".key must be a note name like A1, F#2 or Bb3 (middle C is C4), from C-1 to G9";
                        if (n.contains ("length") && (! n["length"].is_number_integer() || n["length"].get<int>() < 1 || n["length"].get<int>() > f.max))
                            return where + ".length must be a whole number of 16ths from 1 to " + number (f.max, 0);
                        if (n.contains ("velocity") && (! n["velocity"].is_number_integer() || n["velocity"].get<int>() < 1 || n["velocity"].get<int>() > 127))
                            return where + ".velocity must be a whole number from 1 to 127";
                    }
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
             + (c.loopBars > 0 ? ", looping every " + std::to_string (c.loopBars) + (c.loopBars == 1 ? " bar" : " bars") : "")
             + (c.sourceBpm > 0.0 ? ", following the tempo from " + bpmText (c.sourceBpm) + " BPM" : "")
             + (c.transpose != 0 ? ", pitch " + std::string (c.transpose > 0 ? "+" : "") + std::to_string (c.transpose) : "");
    }

    void readClipFit (const json& input, Clip& c)
    {
        if (input.contains ("loop_bars")) c.loopBars = input["loop_bars"].get<int>();
        if (input.contains ("source_bpm")) c.sourceBpm = input["source_bpm"].get<double>();
        if (input.contains ("transpose")) c.transpose = input["transpose"].get<int>();
        if (input.contains ("follow_key")) c.followKey = input["follow_key"].get<bool>();
    }

    std::optional<Clip> clipFromInput (const json& input, std::string& problem)
    {
        Clip c;
        c.file = input["file"].get<std::string>();
        c.bar = input.contains ("bar") ? input["bar"].get<int>() : 1;
        readClipFit (input, c);
        if (! isSafeClipPath (c.file))
        {
            problem = "file must be a path inside the song's folder, like audio/bass.wav (no .., no drive letter or leading /, no backslashes)";
            return std::nullopt;
        }
        return c;
    }

    std::vector<Note> notesFromInput (const json& v)  // validated; steps 1-based in, 0-based out
    {
        std::vector<Note> notes;
        for (const auto& n : v)
            notes.push_back ({ n["step"].get<int>() - 1, *keyFromName (n["key"].get<std::string>()),
                               n.contains ("length") ? n["length"].get<int>() : 1, n.contains ("velocity") ? n["velocity"].get<int>() : 100 });
        return notes;
    }

    std::string notesText (const std::vector<Note>& notes)
    {
        std::string out;
        for (std::size_t i = 0; i < notes.size() && i < 4; ++i)
            out += (out.empty() ? "" : " ") + noteName (notes[i].key) + "@" + std::to_string (notes[i].step + 1);
        if (notes.size() > 4)
            out += " +" + std::to_string (notes.size() - 4) + " more";
        return out.empty() ? "none" : out;
    }

    std::string barsText (int bars) { return std::to_string (bars) + (bars == 1 ? " bar" : " bars"); }

    /** Which section a content tool works on, or -1 with problem set. */
    int sectionFor (const json& input, const Song& song, std::string_view fallback, std::string& problem)
    {
        if (! input.contains ("section"))
            return std::max (0, song.sectionIndex (fallback));  // the edited section, or the first
        const auto id = input["section"].get<std::string>();
        if (const int s = song.sectionIndex (id); s >= 0)
            return s;
        std::string ids;
        for (const auto& sec : song.sections)
            ids += (ids.empty() ? "" : ", ") + sec.id;
        problem = "No section with id \"" + id + "\". Section ids: " + ids + ".";
        return -1;
    }

    ToolOutcome unknownTrack (const Song& song, const std::string& id)
    {
        std::string ids;
        for (const auto& t : song.tracks)
            ids += (ids.empty() ? "" : ", ") + t.id;
        return error ("No track with id \"" + id + "\". Track ids: " + (ids.empty() ? "none" : ids) + ".");
    }
}

ToolOutcome planToolCall (std::string_view name, const json& input, const Song& song, std::string_view defaultSection)
{
    const auto& tools = toolDefinitions();
    const auto tool = std::find_if (tools.begin(), tools.end(), [name] (const ToolDefinition& t) { return t.name == name; });
    if (tool == tools.end())
        return error ("Unknown tool \"" + std::string (name) + "\".");
    if (const auto problem = validate (*tool, input); ! problem.empty())
        return error ("Invalid input for " + tool->name + ": " + problem + ".");

    // Content tools work on one section.
    std::string sectionProblem;
    const int sec = sectionFor (input, song, defaultSection, sectionProblem);
    if (sec < 0)
        return error (sectionProblem);
    const auto secIndex = static_cast<std::size_t> (sec);
    const std::string secId = song.sections[secIndex].id;
    const std::string inSection = song.sections.size() > 1 ? " in " + song.sections[secIndex].name : "";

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
        if (track->type == TrackType::audio)
            return error ("\"" + id + "\" is an audio track: it has clips, not steps. Use add_clip or remove_clip.");
        if (track->type == TrackType::synth)
            return error ("\"" + id + "\" is a synth track: it has notes, not drum steps. Use set_notes.");
        const auto& part = track->parts[secIndex];
        const int bars = input.contains ("bars") ? input["bars"].get<int>() : part.bars;
        if (! isPatternBars (bars))
            return error ("Invalid input for set_pattern: bars must be 1, 2 or 4.");
        const auto steps = stepNumbers (input["steps"]);
        if (! steps.empty() && steps.back() >= bars * stepsPerBar)
            return error ("Step " + std::to_string (steps.back() + 1) + " is past the end of a " + barsText (bars) + " pattern (steps 1 to "
                          + std::to_string (bars * stepsPerBar) + "). Give bars to make it longer.");
        const auto wanted = patternFromSteps (steps);
        const auto mode = input["mode"].get<std::string>();
        Pattern pattern = wanted;
        if (mode != "replace")
        {
            const auto current = resizeSteps (part.steps, part.bars, bars);
            for (std::size_t i = 0; i < pattern.size(); ++i)
                pattern[i] = mode == "add" ? (current[i] || wanted[i]) : (current[i] && ! wanted[i]);
        }
        const std::string verb = mode == "replace" ? "pattern" : mode == "add" ? "add steps" : "remove steps";
        auto levels = mode == "replace" ? normalLevels() : resizeLevels (part.levels, part.bars, bars);
        for (const auto& [field, level] : { std::pair { "accents", accentLevel }, std::pair { "soft", softLevel } })
            if (input.contains (field))
                for (const int s : stepNumbers (input[field]))
                {
                    if (! pattern[static_cast<std::size_t> (s)])
                        return error ("Invalid input for set_pattern: " + std::string (field) + " has step " + std::to_string (s + 1) + ", which isn't on.");
                    levels[static_cast<std::size_t> (s)] = static_cast<unsigned char> (level);
                }
        return edit (SetSteps { id, pattern, bars, secId, levels },
                     track->name + " " + verb + " " + stepsText (steps) + (bars != part.bars ? " (" + barsText (bars) + ")" : "") + inSection);
    }
    if (name == "set_song_feel")
    {
        ToolOutcome o;
        o.kind = ToolOutcome::Kind::edit;
        if (input.contains ("swing"))
        {
            o.commands.push_back (SetSwing { input["swing"].get<float>() });
            o.label = "Swing " + number (input["swing"].get<double>() * 100.0, 0) + "%";
        }
        if (input.contains ("transpose"))
        {
            const int n = input["transpose"].get<int>();
            o.commands.push_back (SetTranspose { n });
            o.label += (o.label.empty() ? "Key " : ", key ") + (n == 0 ? std::string ("as written") : (n > 0 ? "+" : "") + std::to_string (n));
        }
        if (o.commands.empty())
            return error ("Nothing to change: give swing or transpose.");
        return o;
    }
    if (name == "set_section_words")
    {
        const auto words = input["words"].get<std::string>();
        return edit (SetWords { secId, words }, (words.empty() ? "Clear the words for " : "Words for ") + song.sections[secIndex].name);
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
        if (input.contains ("reverb")) { changes.reverb = input["reverb"].get<float>(); add ("reverb " + number (*changes.reverb, 2)); }
        if (input.contains ("delay"))  { changes.delay = input["delay"].get<float>();   add ("delay " + number (*changes.delay, 2)); }
        if (input.contains ("duck"))   { changes.duck = input["duck"].get<float>();     add ("duck " + number (*changes.duck, 2)); }
        if (parts.empty())
            return error ("Nothing to change: give volume, pan, mute, solo, reverb, delay or duck.");
        return edit (UpdateTrack { id, changes }, track->name + " " + parts);
    }
    if (name == "set_effects")
    {
        SetEffects fx;
        std::string parts;
        const auto add = [&parts] (const std::string& p) { parts += (parts.empty() ? "" : ", ") + p; };
        if (input.contains ("reverb_size"))    { fx.reverbSize = input["reverb_size"].get<float>(); add ("reverb size " + number (*fx.reverbSize, 2)); }
        if (input.contains ("delay_steps"))    { fx.delaySteps = input["delay_steps"].get<int>(); add ("delay " + std::to_string (*fx.delaySteps) + "/16"); }
        if (input.contains ("delay_feedback")) { fx.delayFeedback = input["delay_feedback"].get<float>(); add ("feedback " + number (*fx.delayFeedback, 2)); }
        if (input.contains ("duck_steps"))     { fx.duckSteps = input["duck_steps"].get<int>(); add ("duck release " + std::to_string (*fx.duckSteps) + "/16"); }
        if (parts.empty())
            return error ("Nothing to change: give reverb_size, delay_steps, delay_feedback or duck_steps.");
        return edit (fx, "Effects: " + parts);
    }
    if (name == "search_samples")
    {
        ToolOutcome o;
        o.kind = ToolOutcome::Kind::query;
        const auto q = input.contains ("query") ? input["query"].get<std::string>() : std::string();
        const auto role = input.contains ("role") ? input["role"].get<std::string>() : std::string();
        o.message = "Search samples" + (q.empty() ? std::string() : ": " + q) + (role.empty() ? std::string() : " (" + role + ")");
        return o;
    }
    if (name == "search_online_sounds")
    {
        ToolOutcome o;
        o.kind = ToolOutcome::Kind::later;
        o.message = "Search Freesound: " + input["query"].get<std::string>();
        return o;
    }
    if (name == "use_online_sound")
    {
        const auto id = input["track_id"].get<std::string>();
        const auto* track = song.findTrack (id);
        if (track == nullptr)
            return unknownTrack (song, id);
        if (track->type == TrackType::synth)
            return error ("\"" + id + "\" is a synth track: it plays notes, not sounds. Use a drum track (as its sample) or an audio track.");
        ToolOutcome o;
        o.kind = ToolOutcome::Kind::later;
        o.message = "Use Freesound sound " + std::to_string (input["sound_id"].get<std::int64_t>()) + " on " + track->name;
        return o;
    }
    if (name == "get_song_analysis")
    {
        ToolOutcome o;
        o.kind = ToolOutcome::Kind::query;
        o.message = "Read the song analysis";
        return o;
    }
    if (name == "build_from_analysis")
    {
        ToolOutcome o;
        o.kind = ToolOutcome::Kind::host;
        o.message = "Build from the song analysis";
        return o;
    }
    if (name == "set_drum_sample")
    {
        const auto id = input["track_id"].get<std::string>();
        const auto* track = song.findTrack (id);
        if (track == nullptr)
            return unknownTrack (song, id);
        if (track->type != TrackType::drum)
            return error ("Track " + id + " isn't a drum track: only drum tracks play samples.");
        const auto file = input.contains ("file") ? input["file"].get<std::string>() : std::string();
        if (! file.empty() && ! isSafeClipPath (file))
            return error ("Invalid input for set_drum_sample: file must be a path from search_samples.");
        if (file.empty())
            return edit (SetDrumSample { id, {} }, track->name + ": built-in " + std::string (toString (track->instrument)));
        const auto slash = file.find_last_of ('/');
        return edit (SetDrumSample { id, file }, track->name + ": sample " + (slash == std::string::npos ? file : file.substr (slash + 1)));
    }
    if (name == "add_track")
    {
        Track t;
        t.name = input["name"].get<std::string>();
        t.id = uniqueTrackId (song, t.name);
        t.instrument = instrumentFromString (input["instrument"].get<std::string>()).value_or (Instrument::kick);
        t.parts.assign (song.sections.size(), Part {});
        auto& part = t.parts[secIndex];
        part.bars = input.contains ("bars") ? input["bars"].get<int>() : 1;
        if (! isPatternBars (part.bars))
            return error ("Invalid input for add_track: bars must be 1, 2 or 4.");
        if (input.contains ("steps"))
        {
            const auto steps = stepNumbers (input["steps"]);
            if (! steps.empty() && steps.back() >= part.bars * stepsPerBar)
                return error ("Step " + std::to_string (steps.back() + 1) + " is past the end of a " + barsText (part.bars) + " pattern. Give bars to make it longer.");
            part.steps = patternFromSteps (steps);
        }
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
        t.parts.assign (song.sections.size(), Part {});
        t.parts[secIndex].clips = { *clip };
        return edit (AddTrack { t }, "Add audio track " + t.name + " (id " + t.id + "): " + clipText (*clip) + inSection);
    }
    if (name == "add_clip" || name == "remove_clip" || name == "update_clip")
    {
        const auto id = input["track_id"].get<std::string>();
        const auto* track = song.findTrack (id);
        if (track == nullptr)
            return unknownTrack (song, id);
        if (track->type == TrackType::drum)
            return error ("\"" + id + "\" is a drum track: it has steps, not clips. Use add_audio_track for audio.");
        if (track->type == TrackType::synth)
            return error ("\"" + id + "\" is a synth track: it has notes, not clips. Use add_audio_track for audio.");
        auto clips = track->parts[secIndex].clips;
        if (name == "add_clip")
        {
            std::string problem;
            const auto clip = clipFromInput (input, problem);
            if (! clip)
                return error ("Invalid input for add_clip: " + problem + ".");
            clips.push_back (*clip);
            return edit (SetClips { id, clips, secId }, track->name + " clip " + clipText (*clip) + inSection);
        }
        const auto bar = input["bar"].get<int>();
        if (name == "update_clip")
            for (auto& c : clips)
                if (c.bar == bar)
                {
                    const auto before = c;
                    readClipFit (input, c);
                    if (c == before)
                        return error ("Nothing to change: the clip is already like that.");
                    return edit (SetClips { id, clips, secId }, track->name + " clip " + clipText (c) + inSection);
                }
        if (name == "update_clip" || std::erase_if (clips, [bar] (const Clip& c) { return c.bar == bar; }) == 0)
        {
            std::string bars;
            for (const auto& c : track->parts[secIndex].clips)
                bars += (bars.empty() ? "" : ", ") + std::to_string (c.bar);
            return error ("No clip on " + track->name + " starts at bar " + std::to_string (bar) + ". Clips start at bars: "
                          + (bars.empty() ? "none" : bars) + ".");
        }
        return edit (SetClips { id, clips, secId }, track->name + " remove clip at bar " + std::to_string (bar) + inSection);
    }
    if (name == "add_synth_track")
    {
        if (const auto synths = song.synthTracks(); static_cast<int> (synths.size()) >= maxSynthTracks)
        {
            std::string ids;
            for (const auto* s : synths)
                ids += (ids.empty() ? "\"" : ", \"") + s->id + "\"";
            return error ("The song already has " + std::to_string (maxSynthTracks) + " synth tracks (" + ids + "), the most it can have. Use set_notes on one of them.");
        }
        Track t;
        t.type = TrackType::synth;
        t.name = input["name"].get<std::string>();
        t.id = uniqueTrackId (song, t.name);
        t.parts.assign (song.sections.size(), Part {});
        auto& part = t.parts[secIndex];
        part.bars = input.contains ("bars") ? input["bars"].get<int>() : 1;
        if (input.contains ("notes"))
            part.notes = notesFromInput (input["notes"]);
        if (const auto problem = checkNotes (part.notes, part.bars); ! problem.empty())
            return error ("Invalid input for add_synth_track: " + problem + ".");
        part.notes = tidyNotes (std::move (part.notes), part.bars);
        return edit (AddTrack { t }, "Add synth track " + t.name + " (id " + t.id + "), " + barsText (part.bars) + ": " + notesText (part.notes) + inSection);
    }
    if (name == "set_notes")
    {
        const auto id = input["track_id"].get<std::string>();
        const auto* track = song.findTrack (id);
        if (track == nullptr)
            return unknownTrack (song, id);
        if (track->type != TrackType::synth)
        {
            std::string ids;
            for (const auto* s : song.synthTracks())
                ids += (ids.empty() ? "\"" : ", \"") + s->id + "\"";
            return error ("\"" + id + "\" isn't a synth track; only synth tracks have notes."
                          + (! ids.empty() ? " The synth tracks: " + ids + "." : " Add one with add_synth_track."));
        }
        const auto& part = track->parts[secIndex];
        const int bars = input.contains ("bars") ? input["bars"].get<int>() : part.bars;
        const auto given = notesFromInput (input["notes"]);
        if (const auto problem = checkNotes (given, bars); ! problem.empty())
            return error ("Invalid input for set_notes: " + problem + ".");
        const auto mode = input["mode"].get<std::string>();
        std::vector<Note> notes;
        if (mode == "replace")
            notes = given;
        else
        {
            for (const auto& n : part.notes)  // a shorter pattern drops what no longer fits
                if (n.step < bars * stepsPerBar)
                    notes.push_back ({ n.step, n.key, std::min (n.length, bars * stepsPerBar - n.step), n.velocity });
            if (mode == "add")
                notes.insert (notes.end(), given.begin(), given.end());
            else
            {
                const auto before = notes.size();
                std::erase_if (notes, [&given] (const Note& n) {
                    return std::any_of (given.begin(), given.end(), [&n] (const Note& g) { return g.step == n.step && g.key == n.key; });
                });
                if (notes.size() == before)
                    return error ("None of those notes are in " + track->name + inSection + ". Its notes: " + notesText (part.notes) + ".");
            }
            if (const auto problem = checkNotes (notes, bars); ! problem.empty())
                return error ("Invalid input for set_notes: " + problem + ".");
        }
        notes = tidyNotes (std::move (notes), bars);
        const std::string verb = mode == "replace" ? "notes" : mode == "add" ? "add" : "remove";
        return edit (SetNotes { id, bars, notes, secId },
                     track->name + " " + verb + " " + notesText (mode == "replace" ? notes : given)
                         + (bars != part.bars || mode == "replace" ? " (" + barsText (bars) + ")" : "") + inSection);
    }
    if (name == "add_section")
    {
        Section sec;
        sec.name = input["name"].get<std::string>();
        sec.id = uniqueSectionId (song, sec.name);
        sec.bars = input.contains ("bars") ? input["bars"].get<int>() : 4;
        std::string after;
        if (input.contains ("after"))
        {
            after = input["after"].get<std::string>();
            if (song.sectionIndex (after) < 0)
            {
                std::string problem;
                sectionFor (json { { "section", after } }, song, {}, problem);
                return error (problem);
            }
        }
        if (song.sections.size() >= static_cast<std::size_t> (maxSections))
            return error ("The song already has " + std::to_string (maxSections) + " sections, the most it can hold.");
        return edit (AddSection { sec, after }, "Add section " + sec.name + " (id " + sec.id + "), " + barsText (sec.bars));
    }
    if (name == "duplicate_section")
    {
        if (song.sections.size() >= static_cast<std::size_t> (maxSections))
            return error ("The song already has " + std::to_string (maxSections) + " sections, the most it can hold.");
        const auto& from = song.sections[secIndex];
        const auto copyName = input.contains ("name") ? input["name"].get<std::string>() : from.name + " 2";
        const auto newId = uniqueSectionId (song, copyName);
        return edit (DuplicateSection { from.id, newId, copyName }, "Duplicate section " + from.name + " as " + copyName + " (id " + newId + ")");
    }
    if (name == "update_section")
    {
        const auto& sec = song.sections[secIndex];
        UpdateSection u { sec.id, std::nullopt, std::nullopt };
        std::string parts;
        if (input.contains ("name")) { u.name = input["name"].get<std::string>(); parts += "renamed " + *u.name; }
        if (input.contains ("bars")) { u.bars = input["bars"].get<int>(); parts += (parts.empty() ? "" : ", ") + barsText (*u.bars); }
        if (parts.empty())
            return error ("Nothing to change: give name or bars.");
        return edit (u, "Section " + sec.name + " " + parts);
    }
    if (name == "move_section")
    {
        const auto& sec = song.sections[secIndex];
        const int position = input["position"].get<int>();
        return edit (MoveSection { sec.id, position - 1 }, "Move section " + sec.name + " to position " + std::to_string (position));
    }
    if (name == "remove_section")
    {
        if (song.sections.size() <= 1)
            return error ("A song keeps at least one section; this is the only one.");
        return edit (RemoveSection { song.sections[secIndex].id }, "Remove section " + song.sections[secIndex].name);
    }
    if (name == "set_song_order")
    {
        SetOrder o;
        o.loops = input.contains ("loop") && input["loop"].get<bool>();
        std::string names;
        for (const auto& item : input["sections"])
        {
            const auto id = item.get<std::string>();
            if (song.sectionIndex (id) < 0)
            {
                std::string problem;
                sectionFor (json { { "section", id } }, song, {}, problem);
                return error (problem);
            }
            o.order.push_back (id);
            names += (names.empty() ? "" : ", ") + song.sections[static_cast<std::size_t> (song.sectionIndex (id))].name;
        }
        return edit (o, o.order.empty() ? std::string ("Clear the song order")
                                        : "Song order: " + names + (o.loops ? ", then loop" : ", then stop"));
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
