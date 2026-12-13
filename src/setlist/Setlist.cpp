#include "setlist/Setlist.h"

#include "common/JsonFile.h"

#include <algorithm>

namespace livedaw::setlist
{
using json::Json;

std::string setlistToJson (const Setlist& s)
{
    Json j;
    j["format"] = setlistFormat;
    j["version"] = setlistFormatVersion;
    j["title"] = s.title;
    j["songs"] = Json::array();
    for (const auto& f : s.songs)
        j["songs"].push_back (Json { { "file", f } });
    return json::print (j);
}

SetlistLoad setlistFromJson (std::string_view text)
{
    const auto fail = [] (std::string e) { return SetlistLoad { std::nullopt, std::move (e) }; };
    Json j;
    try
    {
        j = Json::parse (text);
    }
    catch (const std::exception& e)
    {
        return fail (std::string ("not valid JSON: ") + e.what());
    }
    if (! j.is_object())
        return fail ("must be a JSON object");
    if (! j.contains ("format") || ! j["format"].is_string() || j["format"].get<std::string>() != setlistFormat)
        return fail ("isn't a Live DAW setlist (\"format\" must be \"livedaw-setlist\")");
    if (! j.contains ("version") || ! j["version"].is_number_integer())
        return fail ("version must be a whole number");
    if (j["version"].get<int>() > setlistFormatVersion)
        return fail ("was made by a newer Live DAW (setlist version " + std::to_string (j["version"].get<int>()) + "; this one reads up to "
                     + std::to_string (setlistFormatVersion) + ")");
    for (const auto& [key, value] : j.items())
        if (key != "format" && key != "version" && key != "title" && key != "songs")
            return fail ("unknown key \"" + key + "\"");
    Setlist s;
    if (j.contains ("title"))
    {
        if (! j["title"].is_string())
            return fail ("title must be text");
        s.title = j["title"].get<std::string>();
    }
    if (! j.contains ("songs") || ! j["songs"].is_array())
        return fail ("songs must be a list");
    if (j["songs"].size() > maxSongs)
        return fail ("songs has more than " + std::to_string (maxSongs) + " entries");
    for (std::size_t i = 0; i < j["songs"].size(); ++i)
    {
        const auto& e = j["songs"][i];
        const auto where = "songs[" + std::to_string (i) + "]";
        if (! e.is_object())
            return fail (where + " must be an object with a \"file\"");
        for (const auto& [key, value] : e.items())
            if (key != "file")
                return fail (where + ": unknown key \"" + key + "\"");
        if (! e.contains ("file") || ! e["file"].is_string() || e["file"].get<std::string>().empty())
            return fail (where + ".file must be a song file's path");
        const auto file = e["file"].get<std::string>();
        if (file.find ('\0') != std::string::npos || file.find ('\\') != std::string::npos)
            return fail (where + ".file must use \"/\" between folders");
        s.songs.push_back (file);
    }
    return { std::move (s), {} };
}

SetlistLoad loadSetlistFile (const std::filesystem::path& file)
{
    const auto text = json::readTextFile (file);
    if (! text)
        return { std::nullopt, "couldn't open " + file.filename().string() };
    return setlistFromJson (*text);
}

std::string saveSetlistFile (const std::filesystem::path& file, const Setlist& s)
{
    return json::writeTextFileAtomically (file, setlistToJson (s));
}

std::string relativeEntry (const std::filesystem::path& setlistFolder, const std::filesystem::path& songFile)
{
    std::error_code ec;
    auto rel = std::filesystem::relative (songFile, setlistFolder, ec);
    if (ec || rel.empty())
        rel = songFile;  // another drive: keep the full path
    const auto u8 = rel.generic_u8string();
    return std::string (u8.begin(), u8.end());
}

std::filesystem::path resolveEntry (const std::filesystem::path& setlistFolder, std::string_view entry)
{
    const std::u8string u8 (entry.begin(), entry.end());
    const std::filesystem::path p (u8);
    return (p.is_absolute() ? p : setlistFolder / p).lexically_normal();
}

std::string displayName (std::string_view entry)
{
    auto name = entry.substr (entry.find_last_of ('/') == std::string_view::npos ? 0 : entry.find_last_of ('/') + 1);
    if (name.size() > 5 && name.substr (name.size() - 5) == ".json")
        name.remove_suffix (5);
    return std::string (name);
}

Setlist moved (Setlist s, std::size_t from, std::size_t to)
{
    if (from >= s.songs.size() || to >= s.songs.size() || from == to)
        return s;
    auto entry = s.songs[from];
    s.songs.erase (s.songs.begin() + static_cast<std::ptrdiff_t> (from));
    s.songs.insert (s.songs.begin() + static_cast<std::ptrdiff_t> (to), std::move (entry));
    return s;
}

Setlist removed (Setlist s, std::size_t index)
{
    if (index < s.songs.size())
        s.songs.erase (s.songs.begin() + static_cast<std::ptrdiff_t> (index));
    return s;
}

Setlist added (Setlist s, std::string entry, std::optional<std::size_t> at)
{
    if (s.songs.size() >= maxSongs || entry.empty())
        return s;
    const auto where = at ? std::min (*at, s.songs.size()) : s.songs.size();
    s.songs.insert (s.songs.begin() + static_cast<std::ptrdiff_t> (where), std::move (entry));
    return s;
}
}
