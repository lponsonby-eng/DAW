#pragma once

#include <cstddef>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace livedaw::logs
{
/**
 * The session log (docs/phase20-ready-for-real-use.md): a line for each thing the musician did,
 * Claude changed, or the device did, so a crash report can say what led up to it.
 * Message thread only. Never on the audio thread.
 */
class SessionLog
{
public:
    static constexpr std::size_t maxLines = 2000;

    /** Starts "session.log" in the folder, keeping the last one as "previous session.log". */
    bool open (const std::filesystem::path& folder, std::string_view header, std::string_view time);
    /** One line, with its time ("2026-12-14 10:30:05"). Line breaks in it become spaces. */
    void add (std::string_view line, std::string_view time);
    /** The newest n lines (from memory, oldest first). */
    std::vector<std::string> lastLines (std::size_t n) const;

    const std::filesystem::path& file() const noexcept { return path; }

private:
    void write (const std::string&);
    std::filesystem::path path;
    std::ofstream out;
    std::deque<std::string> recent;
    std::size_t linesInFile = 0;
};

/** "2026-12-14 10:30:05", local time. */
std::string timeText (std::time_t);
/** "crash 2026-12-14 10-30-05.txt": a file name that sorts by time. */
std::string crashReportName (std::time_t);
/** The crash report: what crashed, when, the stack, then the log's last lines. */
std::string crashReportText (std::string_view version, std::string_view time, std::string_view what, std::string_view stack,
                             const std::vector<std::string>& lastLines);
/** Crash reports in the folder written after the given time (newest first). */
std::vector<std::filesystem::path> crashReportsSince (const std::filesystem::path& folder, std::filesystem::file_time_type since);
}
