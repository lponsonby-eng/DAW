// Phase 11: autosave and crash recovery. See docs/phase11-gig-safety.md.

#include <catch2/catch_test_macros.hpp>

#include "commands/Autosave.h"
#include "commands/SongFile.h"

#include <filesystem>
#include <fstream>
#include <random>

using namespace livedaw::commands;
namespace fs = std::filesystem;

namespace
{
struct TempFolder
{
    fs::path path;
    TempFolder()
    {
        path = fs::temp_directory_path() / ("livedaw-autosave-" + std::to_string (std::random_device {}()));
        fs::remove_all (path);
    }
    ~TempFolder()
    {
        std::error_code ec;
        fs::remove_all (path, ec);
    }
};

Song titled (const std::string& title)
{
    auto s = defaultSong();
    s.title = title;
    return s;
}
}

TEST_CASE ("autosave writes 2 s after the last change, not before", "[autosave]")
{
    TempFolder dir;
    Autosave a (dir.path);
    CHECK_FALSE (a.start().has_value());
    const auto song = titled ("Gig");

    a.tick (0, 1, false, song, "");
    a.tick (100, 2, true, song, "");     // changed
    a.tick (1500, 3, true, song, "");    // changed again: the 2 s start over
    a.tick (3400, 3, true, song, "");
    a.flush();
    CHECK (a.writes() == 0);
    CHECK_FALSE (fs::exists (a.file()));

    a.tick (3500, 3, true, song, "");
    a.flush();
    CHECK (a.writes() == 1);
    CHECK (fs::exists (a.file()));

    // Nothing new: no second write.
    a.tick (9000, 3, true, song, "");
    a.flush();
    CHECK (a.writes() == 1);
}

TEST_CASE ("a crash leaves the marker and the autosave: the next start offers them", "[autosave]")
{
    TempFolder dir;
    {
        Autosave a (dir.path);
        a.start();
        CHECK (fs::exists (a.marker()));
        a.tick (0, 1, false, titled ("x"), "");
        a.tick (10, 2, true, titled ("Changed"), "/songs/gig.json");
        a.tick (3000, 2, true, titled ("Changed"), "/songs/gig.json");
        a.flush();
        // No quitCleanly: as if the app crashed.
    }
    Autosave next (dir.path);
    const auto r = next.start();
    REQUIRE (r.has_value());
    CHECK (r->crashed);
    CHECK (r->song.title == "Changed");
    CHECK (r->sourceFile == "/songs/gig.json");
    CHECK (r->savedAt.size() == 5);  // "21:14"
}

TEST_CASE ("a clean quit with unsaved changes still offers them, not as a crash", "[autosave]")
{
    TempFolder dir;
    {
        Autosave a (dir.path);
        a.start();
        a.tick (0, 1, false, titled ("x"), "");
        a.tick (10, 2, true, titled ("Unsaved"), "");
        a.tick (3000, 2, true, titled ("Unsaved"), "");
        a.quitCleanly();
        CHECK_FALSE (fs::exists (a.marker()));
    }
    Autosave next (dir.path);
    const auto r = next.start();
    REQUIRE (r.has_value());
    CHECK_FALSE (r->crashed);
    CHECK (r->song.title == "Unsaved");
}

TEST_CASE ("saving, or undoing back to the saved song, removes the autosave", "[autosave]")
{
    TempFolder dir;
    Autosave a (dir.path);
    a.start();
    a.tick (0, 1, false, titled ("x"), "");
    a.tick (10, 2, true, titled ("y"), "");
    a.tick (3000, 2, true, titled ("y"), "");
    a.flush();
    REQUIRE (fs::exists (a.file()));
    a.tick (3100, 3, false, titled ("x"), "");  // saved (or undone): nothing unsaved
    a.flush();
    CHECK_FALSE (fs::exists (a.file()));

    // A crash now has nothing to offer.
    Autosave next (dir.path);
    CHECK_FALSE (next.start().has_value());
}

TEST_CASE ("discard drops the autosave; a damaged autosave is ignored", "[autosave]")
{
    TempFolder dir;
    {
        Autosave a (dir.path);
        a.start();
        a.tick (0, 1, true, titled ("y"), "");
        a.tick (3000, 1, true, titled ("y"), "");
        a.flush();
        REQUIRE (fs::exists (a.file()));
        a.discard();
        a.flush();
        CHECK_FALSE (fs::exists (a.file()));
    }
    std::ofstream (dir.path / "autosave.json") << "{ not json";
    Autosave next (dir.path);
    CHECK_FALSE (next.start().has_value());
}

TEST_CASE ("the autosave keeps the whole song exactly", "[autosave]")
{
    auto song = titled ("Exact");
    const auto text = autosaveToJson (song, "C:\\Songs\\gig.json", "21:14");
    const auto r = autosaveFromJson (text);
    REQUIRE (r.has_value());
    CHECK (songToJson (r->song) == songToJson (song));
    CHECK (r->sourceFile == "C:\\Songs\\gig.json");
    CHECK (r->savedAt == "21:14");
}
