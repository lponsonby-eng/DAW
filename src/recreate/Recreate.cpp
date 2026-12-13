#include "recreate/Recreate.h"

#include "commands/Command.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace livedaw::recreate
{
using nlohmann::json;

const Group* Analysis::findGroup (std::string_view id) const noexcept
{
    for (const auto& g : groups)
        if (g.id == id)
            return &g;
    return nullptr;
}

namespace
{
    struct Bad
    {
        std::string what;
    };

    const json& field (const json& j, const char* name)
    {
        if (! j.is_object() || ! j.contains (name))
            throw Bad { std::string ("missing \"") + name + "\"" };
        return j[name];
    }

    double number (const json& j, const char* name, double lo, double hi)
    {
        const auto& v = field (j, name);
        if (! v.is_number() || ! std::isfinite (v.get<double>()) || v.get<double>() < lo || v.get<double>() > hi)
            throw Bad { std::string ("\"") + name + "\" is out of range" };
        return v.get<double>();
    }

    int integer (const json& j, const char* name, int lo, int hi)
    {
        const auto& v = field (j, name);
        if (! v.is_number_integer() || v.get<long long>() < lo || v.get<long long>() > hi)
            throw Bad { std::string ("\"") + name + "\" is out of range" };
        return v.get<int>();
    }

    std::string text (const json& j, const char* name, bool optional = false)
    {
        if (optional && (! j.contains (name) || j[name].is_null()))
            return {};
        const auto& v = field (j, name);
        if (! v.is_string())
            throw Bad { std::string ("\"") + name + "\" isn't text" };
        return v.get<std::string>();
    }

    int patternBars (const json& j)
    {
        const int bars = integer (j, "bars", 1, 4);
        if (! commands::isPatternBars (bars))
            throw Bad { "a pattern's bars must be 1, 2 or 4" };
        return bars;
    }

    std::vector<int> steps (const json& j, const char* name, int bars)
    {
        std::vector<int> out;
        for (const auto& v : field (j, name))
            if (v.is_number_integer() && v.get<int>() >= 0 && v.get<int>() < bars * commands::stepsPerBar)
                out.push_back (v.get<int>());
        return out;
    }

    std::optional<NotePart> notePart (const json& j, const char* name)
    {
        if (! j.contains (name) || j[name].is_null())
            return std::nullopt;
        const auto& p = j[name];
        NotePart part;
        part.bars = patternBars (p);
        part.confidence = number (p, "confidence", 0.0, 1.0);
        for (const auto& n : field (p, "notes"))
        {
            commands::Note note;
            note.step = integer (n, "step", 0, part.bars * commands::stepsPerBar - 1);
            note.key = integer (n, "key", 0, 127);
            note.length = integer (n, "length", 1, part.bars * commands::stepsPerBar);
            note.velocity = n.contains ("velocity") ? integer (n, "velocity", 1, 127) : 100;
            part.notes.push_back (note);
        }
        if (part.notes.size() > static_cast<std::size_t> (commands::maxSynthNotes))
            part.notes.resize (static_cast<std::size_t> (commands::maxSynthNotes));
        part.notes = commands::tidyNotes (std::move (part.notes), part.bars);
        return part;
    }
}

Parsed parseAnalysis (const json& j)
{
    try
    {
        if (text (j, "format") != "livedaw-song-analysis")
            throw Bad { "it isn't a song analysis" };
        if (integer (j, "version", 0, 1000) != 1)
            throw Bad { "it was made by a newer Live DAW" };
        Analysis a;
        a.source = text (j, "source");
        a.duration = number (j, "duration", 0.0, 24 * 3600.0);
        a.tempo = number (j, "tempo", commands::minBpm, commands::maxBpm);
        a.firstDownbeat = number (j, "firstDownbeat", 0.0, a.duration);
        a.bars = integer (j, "bars", 1, 100000);
        a.key = text (j, "key", true);
        for (const auto& c : field (j, "chords"))
            a.chords.push_back (c.is_string() ? c.get<std::string>() : "N");
        a.stems = j.value ("stems", false);
        if (j.contains ("notes") && j["notes"].is_array())
            for (const auto& n : j["notes"])
                if (n.is_string())
                    a.notes.push_back (n.get<std::string>());

        for (const auto& g : field (j, "groups"))
        {
            Group group;
            group.id = text (g, "id");
            group.name = text (g, "name");
            group.bars = integer (g, "bars", 1, commands::maxSectionBars);
            if (group.id.empty() || a.findGroup (group.id) != nullptr)
                throw Bad { "a part's id is empty or repeated" };
            if (g.contains ("drums") && ! g["drums"].is_null())
            {
                const auto& d = g["drums"];
                DrumPart drums;
                drums.bars = patternBars (d);
                drums.kick = steps (d, "kick", drums.bars);
                drums.snare = steps (d, "snare", drums.bars);
                drums.hat = steps (d, "hat", drums.bars);
                drums.confidence = number (d, "confidence", 0.0, 1.0);
                group.drums = drums;
            }
            group.bass = notePart (g, "bass");
            group.riff = notePart (g, "riff");
            if (g.contains ("audio") && g["audio"].is_object())
                for (const auto& [name, path] : g["audio"].items())
                    if (path.is_string() && commands::isSafeClipPath (path.get<std::string>()))
                        group.audio[name] = path.get<std::string>();
            a.groups.push_back (std::move (group));
        }
        if (a.groups.empty() || a.groups.size() > static_cast<std::size_t> (commands::maxSections))
            throw Bad { "it has no parts, or too many" };
        for (const auto& s : field (j, "sections"))
        {
            Placement p;
            p.group = text (s, "group");
            p.start = integer (s, "start", 0, a.bars);
            p.bars = integer (s, "bars", 1, commands::maxSectionBars);
            if (a.findGroup (p.group) == nullptr)
                throw Bad { "a section names a part that isn't there" };
            a.sections.push_back (p);
        }
        if (a.sections.empty())
            throw Bad { "it has no sections" };
        return { std::move (a), {} };
    }
    catch (const Bad& bad)
    {
        return { std::nullopt, "This song analysis can't be used: " + bad.what + "." };
    }
    catch (const json::exception&)
    {
        return { std::nullopt, "This song analysis can't be used: it's malformed." };
    }
}

SynthPart synthPart (const Analysis& a, const BuildOptions& o)
{
    const auto any = [&a] (auto member) {
        return std::any_of (a.groups.begin(), a.groups.end(), [member] (const Group& g) { return (g.*member).has_value() && ! (g.*member)->notes.empty(); });
    };
    switch (o.synth)
    {
        case SynthPart::none: return SynthPart::none;
        case SynthPart::bass: return any (&Group::bass) ? SynthPart::bass : SynthPart::none;
        case SynthPart::riff: return any (&Group::riff) ? SynthPart::riff : SynthPart::none;
        case SynthPart::automatic: break;
    }
    if (any (&Group::bass))
        return SynthPart::bass;
    return any (&Group::riff) ? SynthPart::riff : SynthPart::none;
}

std::string slicePath (const std::string& folder, const std::string& slice)
{
    const auto slash = slice.find_last_of ('/');
    const auto name = slash == std::string::npos ? slice : slice.substr (slash + 1);
    return folder.empty() ? name : folder + "/" + name;
}

namespace
{
    const char* const stemNames[] = { "drums", "bass", "vocals", "other" };

    std::vector<std::string> audioKinds (const Analysis& a, const BuildOptions& o)
    {
        if (o.audio == AudioParts::original)
            return { "original" };
        if (o.audio == AudioParts::stems)
        {
            if (! a.stems)
                return { "original" };
            return { std::begin (stemNames), std::end (stemNames) };
        }
        return {};
    }

    std::string trackName (const std::string& kind)
    {
        if (kind == "original")
            return "Original";
        auto name = kind;
        name[0] = static_cast<char> (std::toupper (static_cast<unsigned char> (name[0])));
        return name + " (stem)";
    }
}

std::vector<std::string> slicesUsed (const Analysis& a, const BuildOptions& o)
{
    std::vector<std::string> out;
    for (const auto& kind : audioKinds (a, o))
        for (const auto& g : a.groups)
            if (const auto it = g.audio.find (kind); it != g.audio.end())
                out.push_back (it->second);
    return out;
}

commands::Song buildSong (const Analysis& a, const BuildOptions& o, const commands::Song& current)
{
    using namespace commands;
    Song song;
    auto title = a.source;
    if (const auto dot = title.find_last_of ('.'); dot != std::string::npos && dot > 0)
        title = title.substr (0, dot);
    song.title = title + " (recreated)";
    song.bpm = std::clamp (std::round (a.tempo * 10.0) / 10.0, minBpm, maxBpm);
    song.masterVolume = current.masterVolume;
    song.synthPreset = current.synthPreset;

    // Sections in the order each part first comes.
    std::vector<const Group*> order;
    for (const auto& p : a.sections)
        if (const auto* g = a.findGroup (p.group); g != nullptr && std::find (order.begin(), order.end(), g) == order.end())
            order.push_back (g);
    song.sections.clear();
    for (const auto* g : order)
        song.sections.push_back (Section { g->id, g->name, std::clamp (g->bars, 1, maxSectionBars) });
    const auto partsFor = [&] (auto&& make) {
        std::vector<Part> parts;
        for (const auto* g : order)
            parts.push_back (make (*g));
        return parts;
    };

    song.tracks.clear();
    if (o.drums)
    {
        const auto drumTrack = [&] (std::string id, std::string name, Instrument instrument, float volume, float pan, std::vector<int> DrumPart::*hits) {
            Track t;
            t.id = std::move (id);
            t.name = std::move (name);
            t.instrument = instrument;
            t.volume = volume;
            t.pan = pan;
            t.parts = partsFor ([hits] (const Group& g) {
                Part part;
                if (g.drums)
                {
                    part.bars = g.drums->bars;
                    part.steps = patternFromSteps ((*g.drums).*hits);
                }
                return part;
            });
            return t;
        };
        song.tracks.push_back (drumTrack ("kick", "Kick", Instrument::kick, 0.9f, 0.0f, &DrumPart::kick));
        song.tracks.push_back (drumTrack ("snare", "Snare", Instrument::snare, 0.7f, 0.1f, &DrumPart::snare));
        song.tracks.push_back (drumTrack ("hat", "Hi-hat", Instrument::hat, 0.5f, -0.3f, &DrumPart::hat));
    }

    if (const auto which = synthPart (a, o); which != SynthPart::none)
    {
        Track t;
        t.type = TrackType::synth;
        t.id = "synth";
        t.name = which == SynthPart::bass ? "Bass" : "Riff";
        t.volume = 0.7f;
        t.parts = partsFor ([which] (const Group& g) {
            Part part;
            const auto& source = which == SynthPart::bass ? g.bass : g.riff;
            if (source)
            {
                part.bars = source->bars;
                part.notes = source->notes;
            }
            return part;
        });
        song.tracks.push_back (std::move (t));
    }

    for (const auto& kind : audioKinds (a, o))
    {
        Track t;
        t.type = TrackType::audio;
        t.id = uniqueTrackId (song, kind == "original" ? "original" : kind + "-stem");
        t.name = trackName (kind);
        t.volume = 0.7f;
        t.parts = partsFor ([&] (const Group& g) {
            Part part;
            if (const auto it = g.audio.find (kind); it != g.audio.end())
                part.clips = { Clip { slicePath (o.audioFolder, it->second), 1, g.bars } };
            return part;
        });
        song.tracks.push_back (std::move (t));
    }

    for (const auto& p : a.sections)
        if (song.order.size() < static_cast<std::size_t> (maxOrderLength))
            song.order.push_back (p.group);
    if (song.order.size() <= 1)
        song.order.clear();
    conform (song);
    return song;
}

std::string describe (const Analysis& a)
{
    std::ostringstream out;
    out << a.source << ": " << a.tempo << " BPM, " << (a.key.empty() ? std::string ("no clear key") : a.key) << ", " << a.bars << " bars";
    if (a.stems)
        out << ", split into stems";
    out << ".\nSong order:";
    for (const auto& p : a.sections)
        out << ' ' << a.findGroup (p.group)->name;
    out << '\n';
    const auto percent = [] (double c) { return std::to_string (static_cast<int> (std::lround (c * 100))) + "%"; };
    for (const auto& g : a.groups)
    {
        out << "- " << g.name << " (id " << g.id << ", " << g.bars << " bars)";
        // The chords of its first occurrence, one per bar.
        for (const auto& p : a.sections)
            if (p.group == g.id)
            {
                out << ": chords";
                for (int b = p.start; b < p.start + p.bars && b < static_cast<int> (a.chords.size()); ++b)
                    out << ' ' << a.chords[static_cast<std::size_t> (b)];
                break;
            }
        out << '\n';
        if (g.drums)
            out << "  drums (" << g.drums->bars << " bar, sure " << percent (g.drums->confidence) << "): kick " << g.drums->kick.size()
                << " hits, snare " << g.drums->snare.size() << ", hat " << g.drums->hat.size() << '\n';
        for (const auto& [label, part] : { std::pair { "bass", &g.bass }, std::pair { "riff", &g.riff } })
            if (*part)
            {
                out << "  " << label << " (" << (*part)->bars << " bar, sure " << percent ((*part)->confidence) << "):";
                for (const auto& n : (*part)->notes)
                    out << ' ' << commands::noteName (n.key) << '@' << (n.step + 1) << 'x' << n.length;
                out << '\n';
            }
    }
    for (const auto& n : a.notes)
        out << n << '\n';
    return out.str();
}
}
