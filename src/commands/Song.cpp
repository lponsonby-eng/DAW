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

const Track* Song::synthTrack() const noexcept
{
    const auto it = std::find_if (tracks.begin(), tracks.end(), [] (const Track& t) { return t.type == TrackType::synth; });
    return it == tracks.end() ? nullptr : &*it;
}

bool isPatternBars (int bars) noexcept { return bars == 1 || bars == 2 || bars == 4; }

namespace
{
    constexpr const char* sharpNames[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
}

std::string noteName (int key)
{
    key = std::clamp (key, 0, 127);
    return sharpNames[key % 12] + std::to_string (key / 12 - 1);
}

std::optional<int> keyFromName (std::string_view name) noexcept
{
    if (name.size() < 2)
        return std::nullopt;
    static constexpr int letterSemitones[] = { 9, 11, 0, 2, 4, 5, 7 };  // A B C D E F G
    const char letter = static_cast<char> (std::toupper (static_cast<unsigned char> (name[0])));
    if (letter < 'A' || letter > 'G')
        return std::nullopt;
    int semitone = letterSemitones[letter - 'A'];
    std::size_t i = 1;
    if (name[i] == '#')
    {
        ++semitone;
        ++i;
    }
    else if (name[i] == 'b')
    {
        --semitone;
        ++i;
    }
    const auto octaveText = name.substr (i);
    if (octaveText.empty() || octaveText.size() > 2 || (octaveText.size() == 2 && octaveText[0] != '-'))
        return std::nullopt;
    int octave = 0;
    if (octaveText[0] == '-')
    {
        if (octaveText.size() != 2 || octaveText[1] != '1')
            return std::nullopt;
        octave = -1;
    }
    else if (octaveText[0] >= '0' && octaveText[0] <= '9')
        octave = octaveText[0] - '0';
    else
        return std::nullopt;
    const int key = (octave + 1) * 12 + semitone;
    if (key < 0 || key > 127)
        return std::nullopt;
    return key;
}

std::string checkNotes (const std::vector<Note>& notes, int bars)
{
    if (! isPatternBars (bars))
        return "bars must be 1, 2 or 4";
    if (notes.size() > static_cast<std::size_t> (maxSynthNotes))
        return "a pattern holds at most " + std::to_string (maxSynthNotes) + " notes";
    const int steps = bars * stepsPerBar;
    for (std::size_t i = 0; i < notes.size(); ++i)
    {
        const auto& n = notes[i];
        const auto where = "note " + std::to_string (i + 1) + ": ";
        if (n.step < 0 || n.step >= steps)
            return where + "step must be 1 to " + std::to_string (steps);  // as people count steps
        if (n.key < 0 || n.key > 127)
            return where + "key must be C-1 to G9";
        if (n.length < 1 || n.length > steps)
            return where + "length must be 1 to " + std::to_string (steps) + " sixteenths";
        if (n.velocity < 1 || n.velocity > 127)
            return where + "velocity must be 1 to 127";
    }
    return {};
}

std::vector<Note> tidyNotes (std::vector<Note> notes, int bars)
{
    const int steps = bars * stepsPerBar;
    std::vector<Note> out;
    for (auto& n : notes)
    {
        n.length = std::min (n.length, steps - n.step);
        std::erase_if (out, [&n] (const Note& o) { return o.step == n.step && o.key == n.key; });
        out.push_back (n);
    }
    std::stable_sort (out.begin(), out.end(), [] (const Note& a, const Note& b) { return a.step != b.step ? a.step < b.step : a.key < b.key; });
    return out;
}

std::vector<Note> clickNote (const std::vector<Note>& notes, int bars, int step, int key, int length, int velocity)
{
    auto out = notes;
    const auto sounding = std::find_if (out.begin(), out.end(), [step, key] (const Note& n) {
        return n.key == key && n.step <= step && step < n.step + n.length;
    });
    if (sounding != out.end())
        out.erase (sounding);
    else if (step >= 0 && step < bars * stepsPerBar && key >= 0 && key <= 127 && static_cast<int> (out.size()) < maxSynthNotes)
        out.push_back ({ step, key, std::max (1, length), std::clamp (velocity, 1, 127) });
    return tidyNotes (std::move (out), bars);
}

std::vector<Note> resizePattern (const std::vector<Note>& notes, int fromBars, int toBars)
{
    std::vector<Note> out;
    const int fromSteps = fromBars * stepsPerBar;
    for (int start = 0; start < toBars * stepsPerBar; start += fromSteps)
        for (auto n : notes)
            if (n.step + start < toBars * stepsPerBar && static_cast<int> (out.size()) < maxSynthNotes)
            {
                n.step += start;
                out.push_back (n);
            }
    return tidyNotes (std::move (out), toBars);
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
                if (t.type == TrackType::synth)
                {
                    if (song.synthTrack() != nullptr || ! checkNotes (t.notes, t.bars).empty())
                        return;
                    t.steps = {};
                    t.clips.clear();
                    t.notes = tidyNotes (std::move (t.notes), t.bars);
                }
                else if (t.type == TrackType::audio)
                {
                    t.steps = {};
                    t.clips = tidyClips (std::move (t.clips));
                    t.notes.clear();
                    t.bars = 1;
                }
                else
                {
                    t.clips.clear();
                    t.notes.clear();
                    t.bars = 1;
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
        [&] (const SetNotes& c) {
            if (! checkNotes (c.notes, c.bars).empty())
                return;
            withTrack (song, c.id, [&] (Track& t) {
                if (t.type == TrackType::synth)
                {
                    t.bars = c.bars;
                    t.notes = tidyNotes (c.notes, c.bars);
                }
            });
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
