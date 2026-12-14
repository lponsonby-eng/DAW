#pragma once

#include "logs/SessionLog.h"

#include <filesystem>
#include <string>

namespace livedaw
{
/** Crash reports (docs/phase20-ready-for-real-use.md): if the app crashes, a report goes into the
    logs folder: version, time, stack and the session log's last lines; on Windows a minidump too.
    Install once, on the message thread, after the log is open. */
void installCrashHandler (logs::SessionLog& log, const std::filesystem::path& folder, std::string version);

/** For the manual script's deliberate crash: crashes the app, as a real bug would. */
[[noreturn]] void crashForTesting();
}
