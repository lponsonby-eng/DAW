#include "soundmatch/SoundMatch.h"

#include "commands/Song.h"

#include <cmath>
#include <cstdio>

namespace livedaw::soundmatch
{
using nlohmann::json;

json matchRequest (const std::filesystem::path& file, int count)
{
    const auto utf8 = file.u8string();
    json body = json::object();
    body["op"] = "match";
    body["file"] = std::string (utf8.begin(), utf8.end());
    body["count"] = count;
    return body;
}

std::optional<MatchResult> parseMatchReply (const json& message, std::string& error)
{
    const auto bad = [&error] (const std::string& what) -> std::optional<MatchResult> {
        error = "The analysis sidecar's reply is malformed: " + what + ".";
        return std::nullopt;
    };
    if (! message.is_object() || ! message.contains ("query") || ! message["query"].is_object())
        return bad ("no query");
    const auto& q = message["query"];
    if (! q.contains ("start") || ! q["start"].is_number() || ! q.contains ("seconds") || ! q["seconds"].is_number())
        return bad ("query.start and query.seconds must be numbers");
    MatchResult r;
    r.start = q["start"].get<double>();
    r.seconds = q["seconds"].get<double>();
    if (! std::isfinite (r.start) || ! std::isfinite (r.seconds) || r.start < 0 || r.seconds <= 0)
        return bad ("query.start and query.seconds are out of range");
    if (q.contains ("soundingNote") && ! q["soundingNote"].is_null())
    {
        if (! q["soundingNote"].is_number_integer() || q["soundingNote"].get<int>() < 0 || q["soundingNote"].get<int>() > 127)
            return bad ("query.soundingNote must be a MIDI note or null");
        r.soundingNote = q["soundingNote"].get<int>();
    }
    if (! message.contains ("matches") || ! message["matches"].is_array())
        return bad ("no matches list");
    for (const auto& m : message["matches"])
    {
        if (! m.is_object() || ! m.contains ("id") || ! m["id"].is_string() || ! m.contains ("name") || ! m["name"].is_string()
            || ! m.contains ("category") || ! m["category"].is_string() || ! m.contains ("score") || ! m["score"].is_number())
            return bad ("each match needs id, name, category and score");
        Match match { m["id"].get<std::string>(), m["name"].get<std::string>(), m["category"].get<std::string>(), m["score"].get<double>() };
        if (! commands::isPresetId (match.id))
            continue;
        if (! std::isfinite (match.score))
            match.score = 0.0;
        match.score = std::min (1.0, std::max (0.0, match.score));
        r.matches.push_back (std::move (match));
    }
    return r;
}

std::string noteName (int midiNote)
{
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return std::string (names[((midiNote % 12) + 12) % 12]) + std::to_string (midiNote / 12 - 1);
}

std::string describeQuery (const MatchResult& r)
{
    char text[96];
    const int minutes = static_cast<int> (r.start / 60.0);
    std::snprintf (text, sizeof text, "%.1f s from %d:%04.1f, ", r.seconds, minutes, r.start - 60.0 * minutes);
    return text + (r.soundingNote ? "sounding " + noteName (*r.soundingNote) : std::string ("no clear pitch"));
}

std::string menuLabel (const Match& m)
{
    return m.name + "  ·  " + m.category + "  ·  " + std::to_string (static_cast<int> (std::lround (m.score * 100.0))) + " %";
}

std::filesystem::path presetFile (const std::filesystem::path& patchesFolder, const std::string& id)
{
    auto path = patchesFolder;
    std::size_t start = 0;
    while (start <= id.size())
    {
        const auto end = std::min (id.find ('/', start), id.size());
        const auto part = id.substr (start, end - start);
        path /= std::filesystem::path (std::u8string (part.begin(), part.end()));
        start = end + 1;
    }
    return path;
}
}
