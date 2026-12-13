// Setlist files (docs/phase17a-setlist.md).

#include <fstream>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "setlist/Setlist.h"

#include <filesystem>

using namespace livedaw::setlist;
using Catch::Matchers::ContainsSubstring;
namespace fs = std::filesystem;

namespace
{
std::string errorFor (const std::string& text)
{
    const auto r = setlistFromJson (text);
    CHECK_FALSE (r.setlist.has_value());
    return r.error;
}
}

TEST_CASE ("a setlist round-trips byte for byte", "[setlist]")
{
    Setlist s;
    s.title = "Friday at the Ünion";
    s.songs = { "opener.json", "covers/second song.json", "../other/third.json" };
    const auto text = setlistToJson (s);
    CHECK (text == "{\n  \"format\": \"livedaw-setlist\",\n  \"version\": 1,\n  \"title\": \"Friday at the Ünion\",\n  \"songs\": [\n"
                   "    { \"file\": \"opener.json\" },\n    { \"file\": \"covers/second song.json\" },\n    { \"file\": \"../other/third.json\" }\n  ]\n}\n");
    const auto back = setlistFromJson (text);
    INFO (back.error);
    REQUIRE (back.setlist.has_value());
    CHECK (*back.setlist == s);
    CHECK (setlistToJson (*back.setlist) == text);
}

TEST_CASE ("bad setlists say what's wrong", "[setlist]")
{
    CHECK_THAT (errorFor ("[1"), ContainsSubstring ("not valid JSON"));
    CHECK_THAT (errorFor (R"({"format": "livedaw-song", "version": 1, "songs": []})"), ContainsSubstring ("isn't a Live DAW setlist"));
    CHECK_THAT (errorFor (R"({"format": "livedaw-setlist", "version": 2, "songs": []})"), ContainsSubstring ("newer Live DAW"));
    CHECK_THAT (errorFor (R"({"format": "livedaw-setlist", "version": 1})"), ContainsSubstring ("songs must be a list"));
    CHECK_THAT (errorFor (R"({"format": "livedaw-setlist", "version": 1, "songs": [{"file": ""}]})"), ContainsSubstring ("songs[0].file must be a song file's path"));
    CHECK_THAT (errorFor (R"({"format": "livedaw-setlist", "version": 1, "songs": [{"file": "a.json", "bpm": 3}]})"), ContainsSubstring ("songs[0]: unknown key \"bpm\""));
    CHECK_THAT (errorFor (R"({"format": "livedaw-setlist", "version": 1, "songs": [], "extra": 1})"), ContainsSubstring ("unknown key \"extra\""));
    CHECK_THAT (errorFor (R"({"format": "livedaw-setlist", "version": 1, "songs": [{"file": "a\\b.json"}]})"), ContainsSubstring ("must use \"/\""));
}

TEST_CASE ("song files are stored relative to the setlist", "[setlist]")
{
    const fs::path folder = fs::path ("shows") / "friday";
    CHECK (relativeEntry (folder, folder / "songs" / "a.json") == "songs/a.json");
    CHECK (relativeEntry (folder, fs::path ("shows") / "covers" / "b.json") == "../covers/b.json");
    CHECK (resolveEntry (folder, "../covers/b.json") == (fs::path ("shows") / "covers" / "b.json").lexically_normal());
    CHECK (resolveEntry (folder, "songs/a.json") == (folder / "songs" / "a.json").lexically_normal());
    CHECK (displayName ("covers/Second Song.json") == "Second Song");
    CHECK (displayName ("plain") == "plain");
}

TEST_CASE ("songs can be added, moved and removed", "[setlist]")
{
    Setlist s;
    s = added (s, "a.json");
    s = added (s, "b.json");
    s = added (s, "c.json", 0);
    CHECK (s.songs == std::vector<std::string> { "c.json", "a.json", "b.json" });
    CHECK (moved (s, 0, 2).songs == std::vector<std::string> { "a.json", "b.json", "c.json" });
    CHECK (moved (s, 2, 0).songs == std::vector<std::string> { "b.json", "c.json", "a.json" });
    CHECK (moved (s, 0, 9) == s);
    CHECK (removed (s, 1).songs == std::vector<std::string> { "c.json", "b.json" });
    CHECK (removed (s, 7) == s);
    CHECK (added (s, "") == s);
}

TEST_CASE ("the example setlist opens and its songs are there", "[setlist]")
{
    const std::filesystem::path folder (LIVEDAW_SONGS_DIR);
    const auto loaded = livedaw::setlist::loadSetlistFile (folder / "example-show.livedaw-set");
    REQUIRE (loaded.setlist);
    CHECK (loaded.setlist->title == "Example show");
    REQUIRE (loaded.setlist->songs.size() == 2);
    for (const auto& entry : loaded.setlist->songs)
    {
        INFO (entry);
        CHECK (std::filesystem::exists (livedaw::setlist::resolveEntry (folder, entry)));
    }
    // Saved back byte for byte, so the file in the repo is in the app's own layout.
    std::ifstream in (folder / "example-show.livedaw-set", std::ios::binary);
    const std::string text ((std::istreambuf_iterator<char> (in)), std::istreambuf_iterator<char>());
    CHECK (livedaw::setlist::setlistToJson (*loaded.setlist) == text);
}
