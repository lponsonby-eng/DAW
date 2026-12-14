#include "logs/SessionLog.h"

#include <algorithm>
#include <system_error>

namespace livedaw::logs
{
namespace fs = std::filesystem;

bool SessionLog::open (const fs::path& folder, std::string_view header, std::string_view time)
{
    std::error_code ec;
    fs::create_directories (folder, ec);
    path = folder / "session.log";
    if (fs::exists (path, ec))
        fs::rename (path, folder / "previous session.log", ec);
    out.open (path, std::ios::out | std::ios::trunc);
    recent.clear();
    linesInFile = 0;
    if (! out)
        return false;
    add (header, time);
    return true;
}

void SessionLog::add (std::string_view line, std::string_view time)
{
    std::string text;
    text.reserve (time.size() + 2 + line.size());
    text.append (time).append ("  ");
    for (const char c : line)
        text.push_back (c == '\n' || c == '\r' ? ' ' : c);
    recent.push_back (text);
    while (recent.size() > maxLines)
        recent.pop_front();
    write (text);
}

void SessionLog::write (const std::string& text)
{
    if (! out.is_open())
        return;
    out << text << '\n';
    out.flush();  // a crash right after must not lose it
    // Keep the file to between maxLines and twice that: rewrite it from memory now and then.
    if (++linesInFile >= 2 * maxLines)
    {
        out.close();
        out.open (path, std::ios::out | std::ios::trunc);
        for (const auto& l : recent)
            out << l << '\n';
        out.flush();
        linesInFile = recent.size();
    }
}

std::vector<std::string> SessionLog::lastLines (std::size_t n) const
{
    const auto from = recent.size() > n ? recent.size() - n : 0;
    return { recent.begin() + static_cast<std::ptrdiff_t> (from), recent.end() };
}

namespace
{
std::string formatTime (std::time_t t, const char* format)
{
    std::tm local {};
#if defined(_WIN32)
    localtime_s (&local, &t);
#else
    localtime_r (&t, &local);
#endif
    char buf[64];
    return std::strftime (buf, sizeof buf, format, &local) > 0 ? std::string (buf) : std::string();
}
}

std::string timeText (std::time_t t) { return formatTime (t, "%Y-%m-%d %H:%M:%S"); }

std::string crashReportName (std::time_t t) { return "crash " + formatTime (t, "%Y-%m-%d %H-%M-%S") + ".txt"; }

std::string crashReportText (std::string_view version, std::string_view time, std::string_view what, std::string_view stack,
                             const std::vector<std::string>& lastLines)
{
    std::string s;
    s.append ("Live DAW crash report\n");
    s.append ("Version: ").append (version).append ("\n");
    s.append ("Time: ").append (time).append ("\n");
    s.append ("What: ").append (what.empty() ? std::string_view ("unknown") : what).append ("\n\n");
    s.append ("Stack:\n").append (stack.empty() ? std::string_view ("(not available)") : stack);
    if (s.back() != '\n')
        s.push_back ('\n');
    s.append ("\nThe session log's last ").append (std::to_string (lastLines.size())).append (" lines:\n");
    for (const auto& l : lastLines)
        s.append (l).append ("\n");
    return s;
}

std::vector<fs::path> crashReportsSince (const fs::path& folder, fs::file_time_type since)
{
    std::vector<std::pair<fs::file_time_type, fs::path>> found;
    std::error_code ec;
    for (fs::directory_iterator it (folder, ec), end; ! ec && it != end; it.increment (ec))
    {
        const auto name = it->path().filename().string();
        if (! it->is_regular_file (ec) || name.rfind ("crash ", 0) != 0 || it->path().extension() != ".txt")
            continue;
        const auto when = it->last_write_time (ec);
        if (! ec && when > since)
            found.emplace_back (when, it->path());
    }
    std::sort (found.begin(), found.end(), [] (const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<fs::path> paths;
    for (auto& f : found)
        paths.push_back (std::move (f.second));
    return paths;
}
}
