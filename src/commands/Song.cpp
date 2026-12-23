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
        c.sourceBpm = std::isfinite (c.sourceBpm) && c.sourceBpm >= 20.0 && c.sourceBpm <= 400.0 ? std::round (c.sourceBpm * 100.0) / 100.0 : 0.0;
        c.transpose = std::clamp (c.transpose, -maxTranspose, maxTranspose);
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

std::vector<const Track*> Song::synthTracks() const
{
    std::vector<const Track*> out;
    for (const auto& t : tracks)
        if (t.type == TrackType::synth)
            out.push_back (&t);
    return out;
}

int Song::synthCopy (std::string_view trackId) const noexcept
{
    int n = 0;
    for (const auto& t : tracks)
    {
        if (t.type != TrackType::synth)
            continue;
        if (t.id == trackId)
            return n;
        ++n;
    }
    return -1;
}

std::string Song::presetOfCopy (int copy) const
{
    if (copy == 0)
        return synthPreset;
    const auto synths = synthTracks();
    return copy > 0 && copy < static_cast<int> (synths.size()) ? synths[static_cast<std::size_t> (copy)]->preset : std::string();
}

std::string Song::soundOfCopy (int copy) const
{
    if (copy == 0)
        return synthSound;
    const auto synths = synthTracks();
    return copy > 0 && copy < static_cast<int> (synths.size()) ? synths[static_cast<std::size_t> (copy)]->sound : std::string();
}

ClipRender clipRender (const Clip& clip, const Song& song) noexcept
{
    ClipRender r;
    if (clip.sourceBpm > 0.0)
    {
        double speed = song.bpm / clip.sourceBpm;
        while (speed > 1.42)
            speed *= 0.5;
        while (speed < 0.71)
            speed *= 2.0;
        r.speed = std::abs (speed - 1.0) < 0.0002 ? 1.0 : speed;
    }
    r.semitones = clip.transpose + (clip.followKey ? song.transpose : 0);
    return r;
}

int Song::sectionIndex (std::string_view id) const noexcept
{
    for (std::size_t i = 0; i < sections.size(); ++i)
        if (sections[i].id == id)
            return static_cast<int> (i);
    return -1;
}

namespace
{
    std::string slug (std::string_view name, std::string_view fallback, std::size_t maxLength = 0)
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
        if (maxLength > 0 && base.size() > maxLength)
            base.resize (maxLength);
        return base.empty() ? std::string (fallback) : base;
    }

    void tidyPart (Part& p, TrackType type)
    {
        if (! isPatternBars (p.bars))
            p.bars = 1;
        if (type == TrackType::drum)
        {
            for (std::size_t i = static_cast<std::size_t> (p.bars * stepsPerBar); i < p.steps.size(); ++i)
                p.steps[i] = false;
            for (std::size_t i = 0; i < p.steps.size(); ++i)
                p.levels[i] = p.steps[i] ? static_cast<unsigned char> (std::clamp<int> (p.levels[i], 1, 127)) : static_cast<unsigned char> (normalLevel);
            p.notes.clear();
            p.clips.clear();
        }
        else if (type == TrackType::synth)
        {
            p.steps = {};
            p.levels = normalLevels();
            p.clips.clear();
            if (! checkNotes (p.notes, p.bars).empty())
                p.notes.clear();
            p.notes = tidyNotes (std::move (p.notes), p.bars);
        }
        else
        {
            p.bars = 1;
            p.steps = {};
            p.levels = normalLevels();
            p.notes.clear();
            p.clips = tidyClips (std::move (p.clips));
        }
    }
}

void conform (Song& song)
{
    auto& fx = song.effects;
    const auto unit = [] (float v, float hi, float fallback) { return std::isfinite (v) ? std::clamp (v, 0.0f, hi) : fallback; };
    fx.reverbSize = unit (fx.reverbSize, 1.0f, 0.5f);
    fx.delayFeedback = unit (fx.delayFeedback, maxDelayFeedback, 0.35f);
    fx.delaySteps = std::clamp (fx.delaySteps, 1, maxDelaySteps);
    fx.duckSteps = std::clamp (fx.duckSteps, 1, maxDuckSteps);
    // At most maxSynthTracks synth tracks; only those after the first keep a preset of their own.
    {
        int synths = 0;
        std::erase_if (song.tracks, [&synths] (const Track& t) { return t.type == TrackType::synth && ++synths > maxSynthTracks; });
        bool first = true;
        for (auto& t : song.tracks)
        {
            if (t.type != TrackType::synth || first || ! isPresetId (t.preset))
                t.preset.clear();
            if (t.type != TrackType::synth || first || ! isSafeClipPath (t.sound))
                t.sound.clear();
            if (! t.sound.empty())
                t.preset.clear();
            if (t.type == TrackType::synth)
                first = false;
        }
    }
    for (auto& t : song.tracks)
    {
        t.reverb = unit (t.reverb, 1.0f, 0.0f);
        t.delay = unit (t.delay, 1.0f, 0.0f);
        t.duck = unit (t.duck, 1.0f, 0.0f);
    }
    if (! isSafeClipPath (song.synthSound))
        song.synthSound.clear();
    if (! song.synthSound.empty())
        song.synthPreset.clear();
    song.transpose = std::clamp (song.transpose, -maxTranspose, maxTranspose);
    song.swing = unit (song.swing, 1.0f, 0.0f);
    if (song.sections.empty())
        song.sections.push_back ({ "a", "A", 1, {} });
    if (song.sections.size() > static_cast<std::size_t> (maxSections))
        song.sections.resize (static_cast<std::size_t> (maxSections));
    for (std::size_t i = 0; i < song.sections.size(); ++i)
    {
        auto& sec = song.sections[i];
        sec.bars = std::clamp (sec.bars, 1, maxSectionBars);
        if (sec.name.empty())
            sec.name = sec.id.empty() ? "Section" : sec.id;
        if (sec.name.size() > maxSectionNameLength)
            sec.name.resize (maxSectionNameLength);
        if (sec.words.size() > maxWordsLength)
            sec.words.resize (maxWordsLength);
        // Ids must be unique and non-empty: a clash gets a fresh one.
        bool clash = sec.id.empty();
        for (std::size_t k = 0; k < i && ! clash; ++k)
            clash = song.sections[k].id == sec.id;
        if (clash)
        {
            Song before;
            before.sections.assign (song.sections.begin(), song.sections.begin() + static_cast<std::ptrdiff_t> (i));
            sec.id = uniqueSectionId (before, sec.name);
        }
    }
    for (auto& t : song.tracks)
    {
        if (t.type != TrackType::drum || ! isSafeClipPath (t.sample))
            t.sample.clear();
        t.parts.resize (song.sections.size());
        for (auto& p : t.parts)
            tidyPart (p, t.type);
    }
    // A section holds its parts: it grows to fit its longest pattern and its clips' starts (and
    // loops), up to maxSectionBars.
    for (std::size_t i = 0; i < song.sections.size(); ++i)
    {
        int need = 1;
        for (const auto& t : song.tracks)
        {
            const auto& p = t.parts[i];
            if (t.type != TrackType::audio)
                need = std::max (need, p.bars);
            for (const auto& c : p.clips)
                need = std::max (need, c.bar - 1 + std::max (1, c.loopBars));
        }
        song.sections[i].bars = std::clamp (std::max (song.sections[i].bars, need), 1, maxSectionBars);
    }
    std::erase_if (song.order, [&song] (const std::string& id) { return song.sectionIndex (id) < 0; });
    if (song.order.size() > static_cast<std::size_t> (maxOrderLength))
        song.order.resize (static_cast<std::size_t> (maxOrderLength));
}

int legacySectionBars (const Song& song)
{
    int bars = 1;
    for (const auto& t : song.tracks)
        for (const auto& p : t.parts)
        {
            if (t.type != TrackType::audio)
                bars = std::max (bars, p.bars);
            for (const auto& c : p.clips)
                bars = std::max (bars, c.bar - 1 + std::max (1, c.loopBars));
        }
    return std::min (bars, maxSectionBars);
}

std::string uniqueSectionId (const Song& song, std::string_view name)
{
    const auto base = slug (name, "section", 32);
    auto id = base;
    for (int n = 2; song.sectionIndex (id) >= 0; ++n)
        id = base + "-" + std::to_string (n);
    return id;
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

Pattern resizeSteps (const Pattern& steps, int fromBars, int toBars)
{
    Pattern out {};
    const int from = std::clamp (fromBars, 1, maxPatternBars) * stepsPerBar;
    const int to = std::clamp (toBars, 1, maxPatternBars) * stepsPerBar;
    for (int i = 0; i < to; ++i)
        out[static_cast<std::size_t> (i)] = steps[static_cast<std::size_t> (i % from)];
    return out;
}

Levels resizeLevels (const Levels& levels, int fromBars, int toBars)
{
    auto out = normalLevels();
    const int from = std::clamp (fromBars, 1, maxPatternBars) * stepsPerBar;
    const int to = std::clamp (toBars, 1, maxPatternBars) * stepsPerBar;
    for (int i = 0; i < to; ++i)
        out[static_cast<std::size_t> (i)] = levels[static_cast<std::size_t> (i % from)];
    return out;
}

Pattern patternFromSteps (const std::vector<int>& steps)
{
    Pattern p {};
    for (auto s : steps)
        if (s >= 0 && s < static_cast<int> (p.size()))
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
        t.parts = { Part { .steps = patternFromSteps (hits) } };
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

    /** The part of track id in section ("" for the first), if both exist and the track has type. */
    template <typename Fn>
    void withPart (Song& song, const std::string& id, const std::string& section, TrackType type, Fn&& fn)
    {
        const int s = section.empty() ? 0 : song.sectionIndex (section);
        if (s < 0)
            return;
        withTrack (song, id, [&] (Track& t) {
            if (t.type == type && static_cast<std::size_t> (s) < t.parts.size())
                fn (t.parts[static_cast<std::size_t> (s)]);
        });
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
                if (c.changes.reverb && std::isfinite (*c.changes.reverb)) t.reverb = clampUnit (*c.changes.reverb, 0.0f, 1.0f);
                if (c.changes.delay && std::isfinite (*c.changes.delay)) t.delay = clampUnit (*c.changes.delay, 0.0f, 1.0f);
                if (c.changes.duck && std::isfinite (*c.changes.duck)) t.duck = clampUnit (*c.changes.duck, 0.0f, 1.0f);
            });
        },
        [&] (const ToggleStep& c) {
            withPart (song, c.id, c.section, TrackType::drum, [&] (Part& p) {
                if (c.step >= 0 && c.step < p.bars * stepsPerBar)
                    p.steps[static_cast<std::size_t> (c.step)] = ! p.steps[static_cast<std::size_t> (c.step)];
            });
        },
        [&] (const SetSteps& c) {
            if (! isPatternBars (c.bars))
                return;
            withPart (song, c.id, c.section, TrackType::drum, [&] (Part& p) {
                p.levels = c.levels ? *c.levels : resizeLevels (p.levels, p.bars, c.bars);
                p.bars = c.bars;
                p.steps = c.steps;  // conform clears steps past the bars, and levels of steps that are off
            });
        },
        [&] (const SetStepLevel& c) {
            withPart (song, c.id, c.section, TrackType::drum, [&] (Part& p) {
                if (c.step < 0 || c.step >= p.bars * stepsPerBar)
                    return;
                p.steps[static_cast<std::size_t> (c.step)] = c.level > 0;
                p.levels[static_cast<std::size_t> (c.step)] = static_cast<unsigned char> (std::clamp (c.level, 1, 127));
            });
        },
        [&] (const SetTranspose& c) { song.transpose = c.semitones; },
        [&] (const SetSwing& c) { song.swing = c.swing; },
        [&] (const SetWords& c) {
            if (const int i = c.section.empty() ? 0 : song.sectionIndex (c.section); i >= 0)
                song.sections[static_cast<std::size_t> (i)].words = c.words;
        },
        [&] (const SetSynthSound& c) {
            if (! c.sound.empty() && ! isSafeClipPath (c.sound))
                return;
            const int copy = c.track.empty() ? 0 : song.synthCopy (c.track);
            if (copy == 0)
            {
                song.synthSound = c.sound;
                song.synthPreset.clear();
            }
            else if (copy > 0)
                for (auto& t : song.tracks)
                    if (t.id == c.track)
                    {
                        t.sound = c.sound;
                        t.preset.clear();
                    }
        },
        [&] (const SetDrumSample& c) {
            withTrack (song, c.id, [&] (Track& t) {
                if (t.type == TrackType::drum && (c.sample.empty() || isSafeClipPath (c.sample)))
                    t.sample = c.sample;
            });
        },
        [&] (const SetClips& c) {
            withPart (song, c.id, c.section, TrackType::audio, [&] (Part& p) { p.clips = tidyClips (c.clips); });
        },
        [&] (const AddTrack& c) {
            if (! c.track.id.empty() && song.findTrack (c.track.id) == nullptr)
            {
                auto t = c.track;
                t.volume = clampUnit (t.volume, 0.0f, 1.0f);
                t.pan = std::isfinite (t.pan) ? std::clamp (t.pan, -1.0f, 1.0f) : 0.0f;
                if (t.type == TrackType::synth)
                {
                    if (static_cast<int> (song.synthTracks().size()) >= maxSynthTracks)
                        return;
                    if (song.synthTrack() == nullptr)
                        t.sound.clear();
                    if (song.synthTrack() == nullptr)
                        t.preset.clear();  // the first synth track's sound is the song's synthPreset
                    for (const auto& p : t.parts)
                        if (! checkNotes (p.notes, p.bars).empty())
                            return;
                }
                song.tracks.push_back (std::move (t));  // conform fits its parts to the sections
            }
        },
        [&] (const RemoveTrack& c) {
            // Removing the first synth track: the next one becomes first, and its sound moves to synthPreset.
            const auto synths = song.synthTracks();
            if (synths.size() >= 2 && synths[0]->id == c.id)
            {
                song.synthPreset = synths[1]->preset;
                song.synthSound = synths[1]->sound;
                const auto next = synths[1]->id;
                for (auto& t : song.tracks)
                    if (t.id == next)
                    {
                        t.preset.clear();
                        t.sound.clear();
                    }
            }
            std::erase_if (song.tracks, [&] (const Track& t) { return t.id == c.id; });
        },
        [&] (const SetSynthPreset& c) {
            if (! c.preset.empty() && ! isPresetId (c.preset))
                return;
            const int copy = c.track.empty() ? 0 : song.synthCopy (c.track);
            if (copy == 0)
            {
                song.synthPreset = c.preset;
                song.synthSound.clear();
            }
            else if (copy > 0)
                for (auto& t : song.tracks)
                    if (t.id == c.track)
                    {
                        t.preset = c.preset;
                        t.sound.clear();
                    }
        },
        [&] (const SetNotes& c) {
            if (! checkNotes (c.notes, c.bars).empty())
                return;
            withPart (song, c.id, c.section, TrackType::synth, [&] (Part& p) {
                p.bars = c.bars;
                p.notes = tidyNotes (c.notes, c.bars);
            });
        },
        [&] (const AddSection& c) {
            if (c.section.id.empty() || song.sectionIndex (c.section.id) >= 0 || song.sections.size() >= static_cast<std::size_t> (maxSections))
                return;
            const int after = c.after.empty() ? -1 : song.sectionIndex (c.after);
            const auto at = after < 0 ? song.sections.size() : static_cast<std::size_t> (after + 1);
            song.sections.insert (song.sections.begin() + static_cast<std::ptrdiff_t> (at), c.section);
            for (auto& t : song.tracks)
                t.parts.insert (t.parts.begin() + static_cast<std::ptrdiff_t> (std::min (at, t.parts.size())), Part {});
        },
        [&] (const UpdateSection& c) {
            const int i = song.sectionIndex (c.id);
            if (i < 0)
                return;
            auto& sec = song.sections[static_cast<std::size_t> (i)];
            if (c.name && ! c.name->empty())
                sec.name = *c.name;
            if (! c.bars)
                return;
            const int bars = std::clamp (*c.bars, 1, maxSectionBars);
            sec.bars = bars;
            for (auto& t : song.tracks)
            {
                auto& p = t.parts[static_cast<std::size_t> (i)];
                if (t.type != TrackType::audio && p.bars > bars)
                {
                    const int fit = bars >= 2 ? 2 : 1;  // the longest pattern length that fits
                    if (t.type == TrackType::drum)
                    {
                        p.steps = resizeSteps (p.steps, p.bars, fit);
                        p.levels = resizeLevels (p.levels, p.bars, fit);
                    }
                    else
                        p.notes = resizePattern (p.notes, p.bars, fit);
                    p.bars = fit;
                }
                std::erase_if (p.clips, [bars] (const Clip& clip) { return clip.bar > bars; });
                for (auto& clip : p.clips)
                    if (clip.loopBars > 0)
                        clip.loopBars = std::min (clip.loopBars, bars - clip.bar + 1);
            }
        },
        [&] (const DuplicateSection& c) {
            const int i = song.sectionIndex (c.id);
            if (i < 0 || c.newId.empty() || song.sectionIndex (c.newId) >= 0 || song.sections.size() >= static_cast<std::size_t> (maxSections))
                return;
            auto copy = song.sections[static_cast<std::size_t> (i)];
            copy.id = c.newId;
            if (! c.name.empty())
                copy.name = c.name;
            const auto at = static_cast<std::ptrdiff_t> (i + 1);
            song.sections.insert (song.sections.begin() + at, copy);
            for (auto& t : song.tracks)
                t.parts.insert (t.parts.begin() + at, t.parts[static_cast<std::size_t> (i)]);
        },
        [&] (const MoveSection& c) {
            const int i = song.sectionIndex (c.id);
            if (i < 0)
                return;
            const int to = std::clamp (c.position, 0, static_cast<int> (song.sections.size()) - 1);
            const auto move = [i, to] (auto& v) {
                auto item = std::move (v[static_cast<std::size_t> (i)]);
                v.erase (v.begin() + i);
                v.insert (v.begin() + to, std::move (item));
            };
            move (song.sections);
            for (auto& t : song.tracks)
                move (t.parts);
        },
        [&] (const RemoveSection& c) {
            const int i = song.sectionIndex (c.id);
            if (i < 0 || song.sections.size() <= 1)
                return;
            song.sections.erase (song.sections.begin() + i);
            for (auto& t : song.tracks)
                t.parts.erase (t.parts.begin() + i);
            std::erase (song.order, c.id);
        },
        [&] (const SetOrder& c) {
            song.order = c.order;  // conform drops unknown ids
            song.orderLoops = c.loops;
        },
        [&] (const ReplaceSong& c) { song = c.song; },
        [&] (const AddCredit& c) {
            if (c.credit.file.empty() || c.credit.title.empty())
                return;
            std::erase_if (song.credits, [&c] (const Credit& old) { return old.file == c.credit.file; });
            song.credits.push_back (c.credit);
        },
        [&] (const SetEffects& c) {
            auto& e = song.effects;
            if (c.reverbSize && std::isfinite (*c.reverbSize)) e.reverbSize = *c.reverbSize;
            if (c.delayFeedback && std::isfinite (*c.delayFeedback)) e.delayFeedback = *c.delayFeedback;
            if (c.delaySteps) e.delaySteps = *c.delaySteps;
            if (c.duckSteps) e.duckSteps = *c.duckSteps;
        },
    }, command);
    conform (song);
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
    const auto base = slug (name, "track");
    auto id = base;
    for (int n = 2; song.findTrack (id) != nullptr; ++n)
        id = base + "-" + std::to_string (n);
    return id;
}
}
