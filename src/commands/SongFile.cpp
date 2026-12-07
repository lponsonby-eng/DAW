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
        onlyKeys (j, where, { "file", "bar", "loopBars" });
        Clip c;
        c.file = readString (j, where, "file", {}, true);
        if (! isSafeClipPath (c.file))
            fail (path (where, "file"), "must be a path inside the song's folder, like \"audio/bass.wav\" (no \"..\", no drive or leading /)");
        c.bar = readInt (j, where, "bar", 1, maxBar, 1, true);
        c.loopBars = readInt (j, where, "loopBars", 0, maxLoopBars, 0);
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

    Track readTrack (const Json& j, const std::string& where)
    {
        if (! j.is_object())
            fail (where, "must be an object");
        const auto type = readString (j, where, "type", {}, true);
        if (type != "drum" && type != "audio" && type != "synth")
            fail (path (where, "type"), "must be \"drum\", \"audio\" or \"synth\"");
        Track t;
        t.type = type == "drum" ? TrackType::drum : type == "audio" ? TrackType::audio : TrackType::synth;
        if (t.type == TrackType::drum)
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

        if (t.type == TrackType::drum)
        {
            const auto instrument = instrumentFromString (readString (j, where, "instrument", {}, true));
            if (! instrument)
                fail (path (where, "instrument"), "must be one of: kick, snare, hat");
            t.instrument = *instrument;
            if (const auto* steps = field (j, where, "steps", false))
            {
                if (! steps->is_array())
                    fail (path (where, "steps"), "must be a list of step numbers from 1 to 16");
                for (const auto& s : *steps)
                {
                    if (! s.is_number_integer() || s.get<int>() < 1 || s.get<int>() > stepsPerBar)
                        fail (path (where, "steps"), "must be a list of step numbers from 1 to 16");
                    t.steps[static_cast<std::size_t> (s.get<int>() - 1)] = true;
                }
            }
        }
        else if (t.type == TrackType::synth)
        {
            t.bars = readInt (j, where, "bars", 1, 4, 1);
            if (! isPatternBars (t.bars))
                fail (path (where, "bars"), "must be 1, 2 or 4");
            if (const auto* notes = field (j, where, "notes", false))
            {
                if (! notes->is_array())
                    fail (path (where, "notes"), "must be a list");
                if (notes->size() > static_cast<std::size_t> (maxSynthNotes))
                    fail (path (where, "notes"), "has " + std::to_string (notes->size()) + " notes; a pattern holds at most "
                                                     + std::to_string (maxSynthNotes));
                for (std::size_t i = 0; i < notes->size(); ++i)
                    t.notes.push_back (readNote ((*notes)[i], path (where, "notes") + "[" + std::to_string (i) + "]", t.bars));
            }
            t.notes = tidyNotes (std::move (t.notes), t.bars);
        }
        else if (const auto* clips = field (j, where, "clips", false))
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
                t.clips.push_back (std::move (c));
            }
            t.clips = tidyClips (std::move (t.clips));
        }
        return t;
    }

    Song readSong (const Json& j)
    {
        if (! j.is_object())
            fail ("the song", "must be a JSON object");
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
            onlyKeys (*synth, "synth", { "preset" });
            s.synthPreset = readString (*synth, "synth", "preset", {}, true);
            if (! isPresetId (s.synthPreset))
                fail ("synth.preset", "must be a preset's path inside Surge's patches folder, like \"Basses/Bass 1.fxp\"");
        }

        const auto* tracks = field (j, "", "tracks", true);
        if (! tracks->is_array())
            fail ("tracks", "must be a list");
        std::set<std::string> ids;
        for (std::size_t i = 0; i < tracks->size(); ++i)
        {
            auto t = readTrack ((*tracks)[i], "tracks[" + std::to_string (i) + "]");
            if (! ids.insert (t.id).second)
                fail ("tracks[" + std::to_string (i) + "].id", "\"" + t.id + "\" is used by another track");
            if (t.type == TrackType::synth && s.synthTrack() != nullptr)
                fail ("tracks[" + std::to_string (i) + "]", "is a second synth track; a song has at most one (it plays the plugin)");
            s.tracks.push_back (std::move (t));
        }
        return s;
    }
}

std::string songToJson (const Song& song)
{
    Json j;
    j["format"] = songFormat;
    j["version"] = song.synthTrack() != nullptr ? songFormatVersion : 1;
    j["title"] = song.title;
    j["bpm"] = json::number (song.bpm);
    j["metronome"] = song.metronome;
    j["masterVolume"] = json::number (song.masterVolume);
    if (! song.synthPreset.empty())
        j["synth"]["preset"] = song.synthPreset;
    j["tracks"] = Json::array();
    for (const auto& t : song.tracks)
    {
        Json track;
        track["id"] = t.id;
        track["name"] = t.name;
        track["type"] = t.type == TrackType::drum ? "drum" : t.type == TrackType::audio ? "audio" : "synth";
        if (t.type == TrackType::drum)
            track["instrument"] = toString (t.instrument);
        track["volume"] = json::number (t.volume);
        track["pan"] = json::number (t.pan);
        track["mute"] = t.mute;
        track["solo"] = t.solo;
        if (t.type == TrackType::drum)
        {
            track["steps"] = Json::array();
            for (int i = 0; i < stepsPerBar; ++i)
                if (t.steps[static_cast<std::size_t> (i)])
                    track["steps"].push_back (i + 1);
        }
        else if (t.type == TrackType::synth)
        {
            track["bars"] = t.bars;
            track["notes"] = Json::array();
            for (const auto& n : t.notes)
                track["notes"].push_back (Json { { "step", n.step + 1 }, { "key", noteName (n.key) }, { "length", n.length }, { "velocity", n.velocity } });
        }
        else
        {
            track["clips"] = Json::array();
            for (const auto& c : t.clips)
                track["clips"].push_back (Json { { "file", c.file }, { "bar", c.bar }, { "loopBars", c.loopBars } });
        }
        j["tracks"].push_back (track);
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
