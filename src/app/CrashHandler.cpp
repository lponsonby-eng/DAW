#include "CrashHandler.h"

#include <juce_core/juce_core.h>

#include <ctime>
#include <fstream>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <dbghelp.h>
#endif

namespace livedaw
{
namespace
{
logs::SessionLog* crashLog = nullptr;
std::filesystem::path crashFolder;
std::string crashVersion;

void onCrash (void* platformInfo)
{
    // The process is going down: do what can be done, simply. A second crash in here just ends it.
    static bool inHere = false;
    if (inHere)
        return;
    inHere = true;
    const auto now = std::time (nullptr);
    std::string what = "a crash";
#if JUCE_WINDOWS
    if (auto* info = static_cast<EXCEPTION_POINTERS*> (platformInfo); info != nullptr && info->ExceptionRecord != nullptr)
    {
        char code[32];
        std::snprintf (code, sizeof code, "exception 0x%08lX", static_cast<unsigned long> (info->ExceptionRecord->ExceptionCode));
        what = code;
    }
#else
    if (platformInfo != nullptr)
        what = "signal " + std::to_string (static_cast<int> (reinterpret_cast<std::intptr_t> (platformInfo)));
#endif
    const auto stack = juce::SystemStats::getStackBacktrace().toStdString();
    const auto lines = crashLog != nullptr ? crashLog->lastLines (200) : std::vector<std::string> {};
    const auto name = logs::crashReportName (now);
    std::ofstream (crashFolder / name) << logs::crashReportText (crashVersion, logs::timeText (now), what, stack, lines);
    if (crashLog != nullptr)
        crashLog->add ("Crashed: report " + name, logs::timeText (now));

#if JUCE_WINDOWS
    // A minidump next to it, for a debugger.
    auto dumpPath = crashFolder / name;
    dumpPath.replace_extension (".dmp");
    const HANDLE file = CreateFileW (dumpPath.wstring().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE)
    {
        MINIDUMP_EXCEPTION_INFORMATION info {};
        info.ThreadId = GetCurrentThreadId();
        info.ExceptionPointers = static_cast<EXCEPTION_POINTERS*> (platformInfo);
        info.ClientPointers = FALSE;
        MiniDumpWriteDump (GetCurrentProcess(), GetCurrentProcessId(), file, MiniDumpNormal, platformInfo != nullptr ? &info : nullptr, nullptr, nullptr);
        CloseHandle (file);
    }
#endif
}
}

void installCrashHandler (logs::SessionLog& log, const std::filesystem::path& folder, std::string version)
{
    crashLog = &log;
    crashFolder = folder;
    crashVersion = std::move (version);
    juce::SystemStats::setApplicationCrashHandler (onCrash);
}

void crashForTesting()
{
    volatile int* nowhere = nullptr;
    *nowhere = 42;
    std::abort();
}
}
