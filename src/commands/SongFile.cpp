#include "commands/SongFile.h"
#include "common/JsonFile.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <set>
#include <sstream>

namespace livedaw::commands
{
using Json = nlohmann::ordered_json;

namespace
{
    // --- Reading ------------------------------------------------------------------------------

    struct Invalid
    {
        std::string message;
    };

    [[noreturn]] void fail (const std::string& where, const std::string& what) { throw Invalid { where + " " + what }; }

    void onlyKeys (const Json& obj, const std::string& where, std::initializer_list<const char*> allowed)
    {
        for (const auto& [key, value] : obj.items())
            if (std::none_of (allowed.begin(), allowed.end(), [&key] (const char* a) { return key == a; }))
            {
                std::string names;
                for (auto a : allowed)
                    names += (names.empty() ? "" : ", ") + std::string (a);
                fail (where.empty() ? "the song" : where, "has an unknown key \"" + key + "\" (known keys: " + names + ")");
            }
    }

    std::string path (const std::string& where, const std::string& key) { return where.empty() ? key : where + "." + key; }

    const Json* field (const Json& obj, const std::string& where, const char* key, bool required)
    {
        if (! obj.contains (key))
        {
            if (required)
                fail (path (where, key), "is missing");
            return nullptr;
        }
        return &obj[key];
    }

    double readNumber (const Json& obj, const std::string& where, const char* key, double lo, double hi, double fallback, bool required = false)
    {
        const auto* v = field (obj, where, key, required);
        if (v == nullptr)
            return fallback;
        if (! v->is_number() || v->get<double>() < lo || v->get<double>() > hi)
        {
            std::ostringstream range;
            range << lo << " to " << hi;
            fail (path (where, key), "must be a number from " + range.str());
        }
        return v->get<double>();
    }

    bool readBool (const Json& obj, const std::string& where, const char* key, bool fallback)
    {
        const auto* v = field (obj, where, key, false);
        if (v == nullptr)
            return fallback;
        if (! v->is_boolean())
            fail (path (where, key), "must be true or false");
        return v->get<bool>();
    }

    std::string readString (const Json& obj, const std::string& where, const char* key, const std::string& fallback, bool required = false)
    {
        const auto* v = field (obj, where, key, required);
        if (v == nullptr)
            return fallback;
        if (! v->is_string() || v->get<std::string>().empty())
            fail (path (where, key), "must be non-empty text");
        return v->get<std::string>();
    }

    int readInt (const Json& obj, const std::string& where, const char* key, int lo, int hi, int fallback, bool required = false)
    {
        const auto* v = field (obj, where, key, required);
        if (v == nullptr)
            return fallback;
        if (! v->is_number_integer() || v->get<std::int64_t>() < lo || v->get<std::int64_t>() > hi)
            fail (path (where, key), "must be a whole number from " + std::to_string (lo) + " to " + std::to_string (hi));
        return v->get<int>();
    }

    Clip readClip (const Json& j, const std::string& where)
    {
        if (! j.is_object())
            fail (where, "must be an object");
        onlyKeys (j, where, { "file", "bar", "loopBars", "sourceBpm", "transpose", "followKey" });
        Clip c;
        c.file = readString (j, where, "file", {}, true);
        if (! isSafeClipPath (c.file))
            fail (path (where, "file"), "must be a path inside the song's folder, like \"audio/bass.wav\" (no \"..\", no drive or leading /)");
        c.bar = readInt (j, where, "bar", 1, maxBar, 1, true);
        c.loopBars = readInt (j, where, "loopBars", 0, maxLoopBars, 0);
        c.sourceBpm = readNumber (j, where, "sourceBpm", 0, 400, 0);
        c.transpose = readInt (j, where, "transpose", -maxTranspose, maxTranspose, 0);
        c.followKey = readBool (j, where, "followKey", true);
        return c;
    }

    Note readNote (const Json& j, const std::string& where, int bars)
    {
        if (! j.is_object())
            fail (where, "must be an object");
        onlyKeys (j, where, { "step", "key", "length", "velocity" });
        const int steps = bars * stepsPerBar;
        Note n;
        n.step = readInt (j, where, "step", 1, steps, 1, true) - 1;
        const auto key = readString (j, where, "key", {}, true);
        const auto midi = keyFromName (key);
        if (! midi)
            fail (path (where, "key"), "must be a note name from C-1 to G9, like \"A2\" or \"F#3\" (middle C is C4)");
        n.key = *midi;
        n.length = readInt (j, where, "length", 1, steps, 1);
        n.velocity = readInt (j, where, "velocity", 1, 127, 100);
        return n;
    }

    void readSteps (const Json& j, const std::string& where, Part& p)
    {
        const int steps = p.bars * stepsPerBar;
        const auto rule = "must be a list of step numbers from 1 to " + std::to_string (steps);
        if (const auto* list = field (j, where, "steps", false))
        {
            if (! list->is_array())
                fail (path (where, "steps"), rule);
            for (const auto& v : *list)
            {
                if (! v.is_number_integer() || v.get<int>() < 1 || v.get<int>() > steps)
                    fail (path (where, "steps"), rule);
                p.steps[static_cast<std::size_t> (v.get<int>() - 1)] = true;
            }
        }
    }

    /** "levels": { "5": 127 }: the steps that don't hit at the normal level. */
    void readLevels (const Json& j, const std::string& where, Part& p)
    {
        const auto* levels = field (j, where, "levels", false);
        if (levels == nullptr)
            return;
        const int steps = p.bars * stepsPerBar;
        const auto rule = "must be an object of step numbers (1 to " + std::to_string (steps) + ") with levels from 1 to 127";
        if (! levels->is_object())
            fail (path (where, "levels"), rule);
        for (const auto& [key, v] : levels->items())
        {
            const bool digits = ! key.empty() && key.size() <= 3 && std::all_of (key.begin(), key.end(), [] (char c) { return c >= '0' && c <= '9'; });
            const int step = digits ? std::stoi (key) : 0;
            if (step < 1 || step > steps || ! v.is_number_integer() || v.get<double>() < 1 || v.get<double>() > 127)
                fail (path (where, "levels"), rule);
            p.levels[static_cast<std::size_t> (step - 1)] = static_cast<unsigned char> (v.get<int>());
        }
    }

    int readPatternBars (const Json& j, const std::string& where)
    {
        const int bars = readInt (j, where, "bars", 1, maxPatternBars, 1);
        if (! isPatternBars (bars))
            fail (path (where, "bars"), "must be 1, 2 or 4");
        return bars;
    }

    void readNotes (const Json& j, const std::string& where, Part& p)
    {
        if (const auto* notes = field (j, where, "notes", false))
        {
            if (! notes->is_array())
                fail (path (where, "notes"), "must be a list");
            if (notes->size() > static_cast<std::size_t> (maxSynthNotes))
                fail (path (where, "notes"), "has " + std::to_string (notes->size()) + " notes; a pattern holds at most "
                                                 + std::to_string (maxSynthNotes));
            for (std::size_t i = 0; i < notes->size(); ++i)
                p.notes.push_back (readNote ((*notes)[i], path (where, "notes") + "[" + std::to_string (i) + "]", p.bars));
        }
        p.notes = tidyNotes (std::move (p.notes), p.bars);
    }

    void readClips (const Json& j, const std::string& where, Part& p)
    {
        if (const auto* clips = field (j, where, "clips", false))
        {
            if (! clips->is_array())
                fail (path (where, "clips"), "must be a list");
            std::set<int> bars;
            for (std::size_t i = 0; i < clips->size(); ++i)
            {
                const auto clipWhere = path (where, "clips") + "[" + std::to_string (i) + "]";
                auto c = readClip ((*clips)[i], clipWhere);
                if (! bars.insert (c.bar).second)
                    fail (clipWhere + ".bar", std::to_string (c.bar) + " is the start of another clip on this track");
                p.clips.push_back (std::move (c));
            }
            p.clips = tidyClips (std::move (p.clips));
        }
    }

    /** A track. Before version 3 its content is in the track itself (one part); from version 3 it
        is in "parts", one per section id. */
    Track readTrack (const Json& j, const std::string& where, const Song* sectioned)
    {
        if (! j.is_object())
            fail (where, "must be an object");
        const auto type = readString (j, where, "type", {}, true);
        if (type != "drum" && type != "audio" && type != "synth")
            fail (path (where, "type"), "must be \"drum\", \"audio\" or \"synth\"");
        Track t;
        t.type = type == "drum" ? TrackType::drum : type == "audio" ? TrackType::audio : TrackType::synth;
        if (sectioned != nullptr)
        {
            if (t.type == TrackType::drum)
                onlyKeys (j, where, { "id", "name", "type", "instrument", "sample", "volume", "pan", "mute", "solo", "reverb", "delay", "duck", "parts" });
            else if (t.type == TrackType::synth)
                onlyKeys (j, where, { "id", "name", "type", "volume", "pan", "mute", "solo", "reverb", "delay", "duck", "preset", "sound", "parts" });
            else
                onlyKeys (j, where, { "id", "name", "type", "volume", "pan", "mute", "solo", "reverb", "delay", "duck", "parts" });
        }
        else if (t.type == TrackType::drum)
            onlyKeys (j, where, { "id", "name", "type", "instrument", "volume", "pan", "mute", "solo", "steps" });
        else if (t.type == TrackType::audio)
            onlyKeys (j, where, { "id", "name", "type", "volume", "pan", "mute", "solo", "clips" });
        else
            onlyKeys (j, where, { "id", "name", "type", "volume", "pan", "mute", "solo", "bars", "notes" });
        t.id = readString (j, where, "id", {}, true);
        t.name = readString (j, where, "name", t.id);
        t.volume = static_cast<float> (readNumber (j, where, "volume", 0, 1, 0.7));
        t.pan = static_cast<float> (readNumber (j, where, "pan", -1, 1, 0));
        t.mute = readBool (j, where, "mute", false);
        t.solo = readBool (j, where, "solo", false);
        if (sectioned != nullptr)
        {
            t.reverb = static_cast<float> (readNumber (j, where, "reverb", 0, 1, 0));
            t.delay = static_cast<float> (readNumber (j, where, "delay", 0, 1, 0));
            t.duck = static_cast<float> (readNumber (j, where, "duck", 0, 1, 0));
            if (t.type == TrackType::synth)
            {
                t.preset = readString (j, where, "preset", {});
                if (! t.preset.empty() && ! isPresetId (t.preset))
                    fail (path (where, "preset"), "must be a preset's path inside Surge's patches folder, like \"Basses/Bass 1.fxp\"");
                t.sound = readString (j, where, "sound", {});
                if (! t.sound.empty() && ! isSafeClipPath (t.sound))
                    fail (path (where, "sound"), "must be a path inside the song's folder, like \"sounds/bass.livedaw-sound\"");
            }
        }
        if (t.type == TrackType::drum)
        {
            const auto instrument = instrumentFromString (readString (j, where, "instrument", {}, true));
            if (! instrument)
                fail (path (where, "instrument"), "must be one of: kick, snare, hat");
            t.instrument = *instrument;
            if (sectioned != nullptr)
            {
                t.sample = readString (j, where, "sample", {});
                if (! t.sample.empty() && ! isSafeClipPath (t.sample))
                    fail (path (where, "sample"), "must be a path inside the song's folder, like \"samples/kick.wav\" (no \"..\", no drive or leading /)");
            }
        }

        const auto readPart = [&t] (const Json& pj, const std::string& pwhere, bool partKeys) {
            Part p;
            if (t.type == TrackType::drum)
            {
                if (partKeys)
                {
                    onlyKeys (pj, pwhere, { "bars", "steps", "levels" });
                    p.bars = readPatternBars (pj, pwhere);
                }
                readSteps (pj, pwhere, p);
                if (partKeys)
                    readLevels (pj, pwhere, p);
            }
            else if (t.type == TrackType::synth)
            {
                if (partKeys)
                    onlyKeys (pj, pwhere, { "bars", "notes" });
                p.bars = readPatternBars (pj, pwhere);
                readNotes (pj, pwhere, p);
            }
            else
            {
                if (partKeys)
                    onlyKeys (pj, pwhere, { "clips" });
                readClips (pj, pwhere, p);
            }
            return p;
        };

        if (sectioned == nullptr)
        {
            t.parts = { readPart (j, where, false) };
            return t;
        }
        t.parts.assign (sectioned->sections.size(), Part {});
        if (const auto* parts = field (j, where, "parts", false))
        {
            if (! parts->is_object())
                fail (path (where, "parts"), "must be an object with a part for each section id");
            for (const auto& [sectionId, pj] : parts->items())
            {
                const auto pwhere = path (where, "parts") + "." + sectionId;
                const int s = sectioned->sectionIndex (sectionId);
                if (s < 0)
                    fail (pwhere, "is for a section that isn't in the song's sections");
                if (! pj.is_object())
                    fail (pwhere, "must be an object");
                t.parts[static_cast<std::size_t> (s)] = readPart (pj, pwhere, true);
            }
        }
        return t;
    }

    std::vector<Section> readSections (const Json& j)
    {
        const auto* list = field (j, "", "sections", true);
        if (! list->is_array() || list->empty() || list->size() > static_cast<std::size_t> (maxSections))
            fail ("sections", "must be a list of 1 to " + std::to_string (maxSections) + " sections");
        std::vector<Section> out;
        std::set<std::string> ids;
        for (std::size_t i = 0; i < list->size(); ++i)
        {
            const auto where = "sections[" + std::to_string (i) + "]";
            const auto& sj = (*list)[i];
            if (! sj.is_object())
                fail (where, "must be an object");
            onlyKeys (sj, where, { "id", "name", "bars", "words" });
            Section sec;
            sec.id = readString (sj, where, "id", {}, true);
            if (! ids.insert (sec.id).second)
                fail (path (where, "id"), "\"" + sec.id + "\" is used by another section");
            sec.name = readString (sj, where, "name", sec.id);
            if (sec.name.size() > maxSectionNameLength)
                fail (path (where, "name"), "must be at most " + std::to_string (maxSectionNameLength) + " characters");
            sec.bars = readInt (sj, where, "bars", 1, maxSectionBars, 1, true);
            sec.words = readString (sj, where, "words", {});
            if (sec.words.size() > maxWordsLength)
                fail (path (where, "words"), "must be at most " + std::to_string (maxWordsLength) + " characters");
            out.push_back (std::move (sec));
        }
        return out;
    }

    Song readSong (const Json& j)
    {
        if (! j.is_object())
            fail ("the song", "must be a JSON object");
        const bool sectioned = j.contains ("version") && j["version"].is_number_integer() && j["version"].get<int>() >= 3;
        if (sectioned)
            onlyKeys (j, "", { "format", "version", "title", "bpm", "metronome", "masterVolume", "synth", "sections", "order", "orderLoops", "effects", "tracks", "credits", "transpose", "swing" });
        else
            onlyKeys (j, "", { "format", "version", "title", "bpm", "metronome", "masterVolume", "synth", "tracks" });
        if (! j.contains ("format") || ! j["format"].is_string() || j["format"].get<std::string>() != songFormat)
            fail ("format", "must be \"" + std::string (songFormat) + "\": this isn't a Live DAW song");
        if (! j.contains ("version") || ! j["version"].is_number_integer() || j["version"].get<int>() < 1)
            fail ("version", "must be a whole number from 1");
        if (const auto v = j["version"].get<int>(); v > songFormatVersion)
            fail ("version", "is " + std::to_string (v) + ": the song was saved by a newer Live DAW (this one reads up to "
                                 + std::to_string (songFormatVersion) + ")");

        Song s;
        s.title = readString (j, "", "title", "Untitled");
        s.bpm = readNumber (j, "", "bpm", minBpm, maxBpm, 120.0, true);
        s.metronome = readBool (j, "", "metronome", false);
        s.masterVolume = static_cast<float> (readNumber (j, "", "masterVolume", 0, 1, 0.8));
        if (const auto* synth = field (j, "", "synth", false))
        {
            if (! synth->is_object())
                fail ("synth", "must be an object");
            onlyKeys (*synth, "synth", { "preset", "sound" });
            s.synthSound = readString (*synth, "synth", "sound", {});
            if (! s.synthSound.empty() && ! isSafeClipPath (s.synthSound))
                fail ("synth.sound", "must be a path inside the song's folder, like \"sounds/bass.livedaw-sound\"");
            s.synthPreset = readString (*synth, "synth", "preset", {}, s.synthSound.empty());
            if (s.synthSound.empty() && ! isPresetId (s.synthPreset))
                fail ("synth.preset", "must be a preset's path inside Surge's patches folder, like \"Basses/Bass 1.fxp\"");
        }

        if (sectioned)
        {
            if (const auto* fx = field (j, "", "effects", false))
            {
                if (! fx->is_object())
                    fail ("effects", "must be an object");
                onlyKeys (*fx, "effects", { "reverbSize", "delaySteps", "delayFeedback", "duckSteps" });
                s.effects.reverbSize = static_cast<float> (readNumber (*fx, "effects", "reverbSize", 0, 1, 0.5));
                s.effects.delaySteps = readInt (*fx, "effects", "delaySteps", 1, maxDelaySteps, 3);
                s.effects.delayFeedback = static_cast<float> (readNumber (*fx, "effects", "delayFeedback", 0, maxDelayFeedback, 0.35));
                s.effects.duckSteps = readInt (*fx, "effects", "duckSteps", 1, maxDuckSteps, 2);
            }
            s.sections = readSections (j);
            s.transpose = readInt (j, "", "transpose", -maxTranspose, maxTranspose, 0);
            s.swing = static_cast<float> (readNumber (j, "", "swing", 0, 1, 0));
            if (const auto* order = field (j, "", "order", false))
            {
                if (! order->is_array())
                    fail ("order", "must be a list of section ids");
                for (std::size_t i = 0; i < order->size(); ++i)
                {
                    const auto& v = (*order)[i];
                    if (! v.is_string() || s.sectionIndex (v.get<std::string>()) < 0)
                        fail ("order[" + std::to_string (i) + "]", "must be the id of one of the song's sections");
                    s.order.push_back (v.get<std::string>());
                }
            }
            s.orderLoops = readBool (j, "", "orderLoops", false);
        }

        const auto* tracks = field (j, "", "tracks", true);
        if (! tracks->is_array())
            fail ("tracks", "must be a list");
        std::set<std::string> ids;
        for (std::size_t i = 0; i < tracks->size(); ++i)
        {
            auto t = readTrack ((*tracks)[i], "tracks[" + std::to_string (i) + "]", sectioned ? &s : nullptr);
            if (! ids.insert (t.id).second)
                fail ("tracks[" + std::to_string (i) + "].id", "\"" + t.id + "\" is used by another track");
            if (t.type == TrackType::synth && static_cast<int> (s.synthTracks().size()) >= maxSynthTracks)
                fail ("tracks[" + std::to_string (i) + "]", "is a synth track too many; a song has at most " + std::to_string (maxSynthTracks));
            if (t.type == TrackType::synth && s.synthTrack() == nullptr && ! t.preset.empty())
                fail ("tracks[" + std::to_string (i) + "].preset", "doesn't apply to the first synth track: its sound is \"synth\": {\"preset\": ...}");
            s.tracks.push_back (std::move (t));
        }
        if (sectioned)
            if (const auto* credits = field (j, "", "credits", false))
            {
                if (! credits->is_array())
                    fail ("credits", "must be a list");
                for (std::size_t i = 0; i < credits->size(); ++i)
                {
                    const auto where = "credits[" + std::to_string (i) + "]";
                    const auto& c = (*credits)[i];
                    if (! c.is_object())
                        fail (where, "must be an object");
                    onlyKeys (c, where, { "file", "title", "author", "licence", "url" });
                    Credit credit;
                    credit.file = readString (c, where, "file", {}, true);
                    credit.title = readString (c, where, "title", {}, true);
                    credit.author = readString (c, where, "author", {});
                    credit.licence = readString (c, where, "licence", {});
                    credit.url = readString (c, where, "url", {});
                    s.credits.push_back (std::move (credit));
                }
            }
        if (! sectioned)
            s.sections = { Section { "a", "A", legacySectionBars (s), {} } };  // a song made before sections
        conform (s);
        return s;
    }
}

/** Whether a song uses anything version 8 added. */
static bool usesPhase21 (const Song& song)
{
    if (song.transpose != 0 || song.swing != 0.0f || ! song.synthSound.empty())
        return true;
    if (std::any_of (song.sections.begin(), song.sections.end(), [] (const Section& s) { return ! s.words.empty(); }))
        return true;
    return std::any_of (song.tracks.begin(), song.tracks.end(), [] (const Track& t) {
        return ! t.sound.empty() || std::any_of (t.parts.begin(), t.parts.end(), [] (const Part& p) {
            return p.levels != normalLevels()
                || std::any_of (p.clips.begin(), p.clips.end(), [] (const Clip& c) { return c.sourceBpm != 0.0 || c.transpose != 0 || ! c.followKey; });
        });
    });
}

bool fitsLegacyFormat (const Song& song)
{
    if (usesPhase21 (song))
        return false;
    if (song.sections.size() != 1 || ! song.order.empty() || song.orderLoops)
        return false;
    const auto& sec = song.sections.front();
    if (sec.id != "a" || sec.name != "A" || sec.bars != legacySectionBars (song))
        return false;
    if (song.effects != Effects {} || song.synthTracks().size() > 1 || ! song.credits.empty())
        return false;
    return std::all_of (song.tracks.begin(), song.tracks.end(), [] (const Track& t) {
        return t.reverb == 0.0f && t.delay == 0.0f && t.duck == 0.0f
            && (t.type != TrackType::drum || ((t.parts.empty() || t.parts.front().bars == 1) && t.sample.empty()));
    });
}

namespace
{
    Json stepsJson (const Part& p)
    {
        auto list = Json::array();
        for (int i = 0; i < p.bars * stepsPerBar; ++i)
            if (p.steps[static_cast<std::size_t> (i)])
                list.push_back (i + 1);
        return list;
    }

    Json notesJson (const Part& p)
    {
        auto list = Json::array();
        for (const auto& n : p.notes)
            list.push_back (Json { { "step", n.step + 1 }, { "key", noteName (n.key) }, { "length", n.length }, { "velocity", n.velocity } });
        return list;
    }

    Json clipsJson (const Part& p)
    {
        auto list = Json::array();
        for (const auto& c : p.clips)
        {
            Json cj { { "file", c.file }, { "bar", c.bar }, { "loopBars", c.loopBars } };
            if (c.sourceBpm != 0.0)
                cj["sourceBpm"] = json::number (c.sourceBpm);
            if (c.transpose != 0)
                cj["transpose"] = c.transpose;
            if (! c.followKey)
                cj["followKey"] = false;
            list.push_back (std::move (cj));
        }
        return list;
    }

    bool isEmpty (const Part& p, TrackType type)
    {
        if (type == TrackType::drum)
            return p.bars == 1 && std::none_of (p.steps.begin(), p.steps.end(), [] (bool b) { return b; });
        if (type == TrackType::synth)
            return p.bars == 1 && p.notes.empty();
        return p.clips.empty();
    }
}

std::string songToJson (const Song& unconformed)
{
    Song song = unconformed;  // what a command would leave: written the same way, whoever built it
    conform (song);
    const bool legacy = fitsLegacyFormat (song);
    Json j;
    j["format"] = songFormat;
    const bool samples = std::any_of (song.tracks.begin(), song.tracks.end(), [] (const Track& t) { return ! t.sample.empty(); });
    const bool effects = song.effects != Effects {}
                      || std::any_of (song.tracks.begin(), song.tracks.end(), [] (const Track& t) { return t.reverb != 0.0f || t.delay != 0.0f || t.duck != 0.0f; });
    const bool synths = song.synthTracks().size() > 1;
    j["version"] = ! legacy ? (usesPhase21 (song) ? 8 : ! song.credits.empty() ? 7 : synths ? 6 : effects ? 5 : samples ? 4 : 3) : song.synthTrack() != nullptr ? 2 : 1;
    j["title"] = song.title;
    j["bpm"] = json::number (song.bpm);
    j["metronome"] = song.metronome;
    j["masterVolume"] = json::number (song.masterVolume);
    if (! song.synthPreset.empty())
        j["synth"]["preset"] = song.synthPreset;
    if (! song.synthSound.empty())
        j["synth"]["sound"] = song.synthSound;
    if (song.transpose != 0)
        j["transpose"] = song.transpose;
    if (song.swing != 0.0f)
        j["swing"] = json::number (song.swing);
    if (! legacy)
    {
        j["sections"] = Json::array();
        for (const auto& sec : song.sections)
        {
            Json sj { { "id", sec.id }, { "name", sec.name }, { "bars", sec.bars } };
            if (! sec.words.empty())
                sj["words"] = sec.words;
            j["sections"].push_back (std::move (sj));
        }
        if (! song.order.empty())
        {
            j["order"] = Json::array();
            for (const auto& id : song.order)
                j["order"].push_back (id);
            j["orderLoops"] = song.orderLoops;
        }
        if (song.effects != Effects {})
            j["effects"] = Json { { "reverbSize", json::number (song.effects.reverbSize) }, { "delaySteps", song.effects.delaySteps },
                                  { "delayFeedback", json::number (song.effects.delayFeedback) }, { "duckSteps", song.effects.duckSteps } };
    }
    j["tracks"] = Json::array();
    for (const auto& t : song.tracks)
    {
        Json track;
        track["id"] = t.id;
        track["name"] = t.name;
        track["type"] = t.type == TrackType::drum ? "drum" : t.type == TrackType::audio ? "audio" : "synth";
        if (t.type == TrackType::drum)
            track["instrument"] = toString (t.instrument);
        if (! t.sample.empty())
            track["sample"] = t.sample;
        track["volume"] = json::number (t.volume);
        track["pan"] = json::number (t.pan);
        track["mute"] = t.mute;
        track["solo"] = t.solo;
        for (const auto& [key, value] : { std::pair { "reverb", t.reverb }, std::pair { "delay", t.delay }, std::pair { "duck", t.duck } })
            if (value != 0.0f)
                track[key] = json::number (value);
        if (! t.preset.empty())
            track["preset"] = t.preset;
        if (! t.sound.empty())
            track["sound"] = t.sound;
        if (legacy)
        {
            const Part empty;
            const auto& p = t.parts.empty() ? empty : t.parts.front();
            if (t.type == TrackType::drum)
                track["steps"] = stepsJson (p);
            else if (t.type == TrackType::synth)
            {
                track["bars"] = p.bars;
                track["notes"] = notesJson (p);
            }
            else
                track["clips"] = clipsJson (p);
        }
        else
        {
            Json parts = Json::object();
            for (std::size_t s = 0; s < song.sections.size() && s < t.parts.size(); ++s)
            {
                const auto& p = t.parts[s];
                if (isEmpty (p, t.type))
                    continue;
                Json pj;
                if (t.type == TrackType::drum)
                {
                    if (p.bars != 1)
                        pj["bars"] = p.bars;
                    pj["steps"] = stepsJson (p);
                    for (int i = 0; i < p.bars * stepsPerBar; ++i)
                        if (p.levels[static_cast<std::size_t> (i)] != normalLevel)
                            pj["levels"][std::to_string (i + 1)] = p.levels[static_cast<std::size_t> (i)];
                }
                else if (t.type == TrackType::synth)
                {
                    pj["bars"] = p.bars;
                    pj["notes"] = notesJson (p);
                }
                else
                    pj["clips"] = clipsJson (p);
                parts[song.sections[s].id] = pj;
            }
            track["parts"] = parts;
        }
        j["tracks"].push_back (track);
    }
    if (! song.credits.empty())
    {
        j["credits"] = Json::array();
        for (const auto& c : song.credits)
        {
            Json cj;
            cj["file"] = c.file;
            cj["title"] = c.title;
            if (! c.author.empty())
                cj["author"] = c.author;
            if (! c.licence.empty())
                cj["licence"] = c.licence;
            if (! c.url.empty())
                cj["url"] = c.url;
            j["credits"].push_back (cj);
        }
    }
    return json::print (j);
}

SongLoad songFromJson (std::string_view text)
{
    SongLoad result;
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
        result.song = readSong (j);
    }
    catch (const Invalid& e)
    {
        result.error = e.message;
    }
    return result;
}

SongLoad loadSongFile (const std::filesystem::path& file)
{
    const auto text = json::readTextFile (file);
    if (! text)
        return { std::nullopt, "couldn't open " + file.string() };
    auto result = songFromJson (*text);
    if (! result.song)
        result.error = file.filename().string() + ": " + result.error;
    return result;
}

std::string saveSongFile (const std::filesystem::path& file, const Song& song)
{
    return json::writeTextFileAtomically (file, songToJson (song));
}
}
