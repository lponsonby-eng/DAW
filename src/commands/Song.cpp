#include "commands/Command.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace livedaw::commands
{
std::string_view toString (Instrument i) noexcept
{
    switch (i)
    {
        case Instrument::kick:  return "kick";
        case Instrument::snare: return "snare";
        case Instrument::hat:   return "hat";
    }
    return "kick";
}

std::optional<Instrument> instrumentFromString (std::string_view s) noexcept
{
    for (auto i : { Instrument::kick, Instrument::snare, Instrument::hat })
        if (toString (i) == s)
            return i;
    return std::nullopt;
}

bool isSafeClipPath (std::string_view path) noexcept
{
    if (path.empty() || path.size() > maxClipPathLength || path.front() == '/')
        return false;
    std::size_t start = 0;
    while (start <= path.size())
    {
        const auto end = std::min (path.find ('/', start), path.size());
        const auto part = path.substr (start, end - start);
        if (part.empty() || part == "." || part == "..")
            return false;
        for (char ch : part)
        {
            const auto c = static_cast<unsigned char> (ch);
            if (c < 0x20 || c == 0x7f || ch == '\\' || ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|')
                return false;
        }
        start = end + 1;
    }
    return true;
}

std::vector<Clip> tidyClips (std::vector<Clip> clips)
{
    std::vector<Clip> out;
    for (auto& c : clips)
    {
        if (! isSafeClipPath (c.file) || c.bar < 1 || c.bar > maxBar)
            continue;
        c.loopBars = std::clamp (c.loopBars, 0, maxLoopBars);
        std::erase_if (out, [&c] (const Clip& o) { return o.bar == c.bar; });
        out.push_back (std::move (c));
    }
    std::stable_sort (out.begin(), out.end(), [] (const Clip& a, const Clip& b) { return a.bar < b.bar; });
    return out;
}

const Track* Song::findTrack (std::string_view id) const noexcept
{
    const auto it = std::find_if (tracks.begin(), tracks.end(), [id] (const Track& t) { return t.id == id; });
    return it == tracks.end() ? nullptr : &*it;
}

bool isPresetId (std::string_view id) noexcept
{
    constexpr std::string_view ext = ".fxp";
    if (id.empty() || id.size() > 200 || id.size() <= ext.size() || id.substr (id.size() - ext.size()) != ext)
        return false;
    if (id.front() == '/' || id.find ('\\') != std::string_view::npos || id.find (':') != std::string_view::npos)
        return false;
    for (const unsigned char c : id)
        if (c < 0x20 || c == 0x7f)
            return false;
    std::size_t start = 0;
    while (start <= id.size())
    {
        const auto end = std::min (id.find ('/', start), id.size());
        const auto part = id.substr (start, end - start);
        if (part.empty() || part == "." || part == "..")
            return false;
        start = end + 1;
    }
    return true;
}

std::string presetName (std::string_view id)
{
    if (const auto slash = id.rfind ('/'); slash != std::string_view::npos)
        id.remove_prefix (slash + 1);
    if (id.size() > 4 && id.substr (id.size() - 4) == ".fxp")
        id.remove_suffix (4);
    return std::string (id);
}

Pattern patternFromSteps (const std::vector<int>& steps)
{
    Pattern p {};
    for (auto s : steps)
        if (s >= 0 && s < stepsPerBar)
            p[static_cast<std::size_t> (s)] = true;
    return p;
}

Song defaultSong()
{
    Song s;
    s.title = "New song";
    const auto track = [] (std::string id, std::string name, Instrument instrument, float volume, float pan, std::vector<int> hits) {
        Track t;
        t.id = std::move (id);
        t.name = std::move (name);
        t.instrument = instrument;
        t.volume = volume;
        t.pan = pan;
        t.steps = patternFromSteps (hits);
        return t;
    };
    s.tracks.push_back (track ("kick", "Kick", Instrument::kick, 0.9f, 0.0f, { 0, 4, 8, 12 }));
    s.tracks.push_back (track ("snare", "Snare", Instrument::snare, 0.7f, 0.1f, { 4, 12 }));
    s.tracks.push_back (track ("hat", "Hi-hat", Instrument::hat, 0.5f, -0.3f, { 0, 2, 4, 6, 8, 10, 12, 14 }));
    return s;
}

namespace
{
    template <typename... Fns> struct Overloaded : Fns... { using Fns::operator()...; };
    template <typename... Fns> Overloaded (Fns...) -> Overloaded<Fns...>;

    float clampUnit (float v, float lo, float hi) { return std::isfinite (v) ? std::clamp (v, lo, hi) : lo; }

    template <typename Fn>
    void withTrack (Song& song, const std::string& id, Fn&& fn)
    {
        for (auto& t : song.tracks)
            if (t.id == id)
                fn (t);
    }
}

Song apply (Song song, const Command& command)
{
    std::visit (Overloaded {
        [&] (const SetTempo& c) {
            if (std::isfinite (c.bpm))
                song.bpm = std::round (std::clamp (c.bpm, minBpm, maxBpm) * 100.0) / 100.0;
        },
        [&] (const SetMetronome& c) { song.metronome = c.on; },
        [&] (const SetMasterVolume& c) {
            if (std::isfinite (c.volume))
                song.masterVolume = std::clamp (c.volume, 0.0f, 1.0f);
        },
        [&] (const UpdateTrack& c) {
            withTrack (song, c.id, [&] (Track& t) {
                if (c.changes.name && ! c.changes.name->empty()) t.name = *c.changes.name;
                if (c.changes.volume && std::isfinite (*c.changes.volume)) t.volume = clampUnit (*c.changes.volume, 0.0f, 1.0f);
                if (c.changes.pan && std::isfinite (*c.changes.pan)) t.pan = std::clamp (*c.changes.pan, -1.0f, 1.0f);
                if (c.changes.mute) t.mute = *c.changes.mute;
                if (c.changes.solo) t.solo = *c.changes.solo;
            });
        },
        [&] (const ToggleStep& c) {
            if (c.step >= 0 && c.step < stepsPerBar)
                withTrack (song, c.id, [&] (Track& t) {
                    if (t.type == TrackType::drum)
                        t.steps[static_cast<std::size_t> (c.step)] = ! t.steps[static_cast<std::size_t> (c.step)];
                });
        },
        [&] (const SetSteps& c) {
            withTrack (song, c.id, [&] (Track& t) { if (t.type == TrackType::drum) t.steps = c.steps; });
        },
        [&] (const SetClips& c) {
            withTrack (song, c.id, [&] (Track& t) { if (t.type == TrackType::audio) t.clips = tidyClips (c.clips); });
        },
        [&] (const AddTrack& c) {
            if (! c.track.id.empty() && song.findTrack (c.track.id) == nullptr)
            {
                auto t = c.track;
                t.volume = clampUnit (t.volume, 0.0f, 1.0f);
                t.pan = std::isfinite (t.pan) ? std::clamp (t.pan, -1.0f, 1.0f) : 0.0f;
                if (t.type == TrackType::audio)
                {
                    t.steps = {};
                    t.clips = tidyClips (std::move (t.clips));
                }
                else
                {
                    t.clips.clear();
                }
                song.tracks.push_back (std::move (t));
            }
        },
        [&] (const RemoveTrack& c) {
            std::erase_if (song.tracks, [&] (const Track& t) { return t.id == c.id; });
        },
        [&] (const SetSynthPreset& c) {
            if (c.preset.empty() || isPresetId (c.preset))
                song.synthPreset = c.preset;
        },
    }, command);
    return song;
}

Song applyAll (Song song, const std::vector<Command>& commands)
{
    for (const auto& c : commands)
        song = apply (std::move (song), c);
    return song;
}

std::string uniqueTrackId (const Song& song, std::string_view name)
{
    std::string base;
    for (char ch : name)
    {
        const auto c = static_cast<unsigned char> (ch);
        if (std::isalnum (c))
            base += static_cast<char> (std::tolower (c));
        else if (! base.empty() && base.back() != '-')
            base += '-';
    }
    while (! base.empty() && base.back() == '-')
        base.pop_back();
    if (base.empty())
        base = "track";

    auto id = base;
    for (int n = 2; song.findTrack (id) != nullptr; ++n)
        id = base + "-" + std::to_string (n);
    return id;
}
}
