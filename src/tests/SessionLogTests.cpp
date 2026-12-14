// The session log and crash reports (docs/phase20-ready-for-real-use.md).

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "logs/SessionLog.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

using namespace livedaw::logs;
using Catch::Matchers::ContainsSubstring;
namespace fs = std::filesystem;

namespace
{
struct TempDir
{
    fs::path path = fs::temp_directory_path() / ("livedaw-log-" + std::to_string (std::hash<std::thread::id> {}(std::this_thread::get_id())));
    TempDir() { fs::remove_all (path); }
    ~TempDir() { fs::remove_all (path); }
};

std::string read (const fs::path& p)
{
    std::ifstream in (p);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

std::size_t lineCount (const fs::path& p)
{
    const auto s = read (p);
    return static_cast<std::size_t> (std::count (s.begin(), s.end(), '\n'));
}
}

TEST_CASE ("the session log writes timed lines at once and keeps the last session", "[logs]")
{
    TempDir dir;
    {
        SessionLog log;
        REQUIRE (log.open (dir.path, "Live DAW 0.1.0 started", "2026-12-14 10:00:00"));
        log.add ("Play", "2026-12-14 10:00:01");
        log.add ("two\nlines", "2026-12-14 10:00:02");
        CHECK (read (log.file()) == "2026-12-14 10:00:00  Live DAW 0.1.0 started\n2026-12-14 10:00:01  Play\n2026-12-14 10:00:02  two lines\n");
        CHECK (log.lastLines (2) == std::vector<std::string> { "2026-12-14 10:00:01  Play", "2026-12-14 10:00:02  two lines" });
    }
    SessionLog next;
    REQUIRE (next.open (dir.path, "again", "2026-12-14 11:00:00"));
    CHECK_THAT (read (dir.path / "previous session.log"), ContainsSubstring ("Play"));
    CHECK (read (next.file()) == "2026-12-14 11:00:00  again\n");
}

TEST_CASE ("the session log keeps its file and memory to a cap", "[logs]")
{
    TempDir dir;
    SessionLog log;
    REQUIRE (log.open (dir.path, "start", "t"));
    for (std::size_t i = 0; i < 3 * SessionLog::maxLines; ++i)
        log.add ("line " + std::to_string (i), "t");
    CHECK (log.lastLines (100000).size() == SessionLog::maxLines);
    CHECK (log.lastLines (1).front() == "t  line " + std::to_string (3 * SessionLog::maxLines - 1));
    const auto lines = lineCount (log.file());
    CHECK (lines >= SessionLog::maxLines);
    CHECK (lines < 2 * SessionLog::maxLines);
    CHECK_THAT (read (log.file()), ContainsSubstring ("line " + std::to_string (3 * SessionLog::maxLines - 1) + "\n"));
}

TEST_CASE ("a crash report says what, when and where, then what led up to it", "[logs]")
{
    const auto text = crashReportText ("0.1.0 (abc123)", "2026-12-14 10:30:05", "access violation", "0: engine\n1: main", { "a  Play", "b  PANIC" });
    CHECK (text == "Live DAW crash report\nVersion: 0.1.0 (abc123)\nTime: 2026-12-14 10:30:05\nWhat: access violation\n\n"
                   "Stack:\n0: engine\n1: main\n\nThe session log's last 2 lines:\na  Play\nb  PANIC\n");
    CHECK_THAT (crashReportText ("v", "t", "", "", {}), ContainsSubstring ("What: unknown") && ContainsSubstring ("(not available)"));
    CHECK (crashReportName (0).rfind ("crash 19", 0) == 0);  // sorts by time
    CHECK (crashReportName (0).size() == std::string ("crash 1970-01-01 00-00-00.txt").size());
}

TEST_CASE ("crash reports newer than the last start are found, newest first", "[logs]")
{
    TempDir dir;
    fs::create_directories (dir.path);
    const auto write = [&] (const std::string& name) { std::ofstream (dir.path / name) << "x"; };
    write ("crash old.txt");
    const auto start = fs::last_write_time (dir.path / "crash old.txt");
    fs::last_write_time (dir.path / "crash old.txt", start - std::chrono::hours (1));
    write ("crash a.txt");
    write ("crash b.txt");
    write ("session.log");
    fs::last_write_time (dir.path / "crash a.txt", start + std::chrono::seconds (10));
    fs::last_write_time (dir.path / "crash b.txt", start + std::chrono::seconds (20));
    const auto found = crashReportsSince (dir.path, start);
    REQUIRE (found.size() == 2);
    CHECK (found[0].filename() == "crash b.txt");
    CHECK (found[1].filename() == "crash a.txt");
    CHECK (crashReportsSince (dir.path / "missing", start).empty());
}
