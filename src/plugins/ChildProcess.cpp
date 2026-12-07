#include "plugins/ChildProcess.h"

#include <stdexcept>

#if defined(_WIN32)
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
#else
  #include <cerrno>
  #include <cstring>
  #include <csignal>
  #include <spawn.h>
  #include <sys/wait.h>
  extern char** environ;
#endif

namespace livedaw
{
ChildProcess::~ChildProcess() { kill(); }

#if defined(_WIN32)
namespace
{
    std::wstring widen (const std::string& s)
    {
        if (s.empty())
            return {};
        const int n = MultiByteToWideChar (CP_UTF8, 0, s.data(), static_cast<int> (s.size()), nullptr, 0);
        std::wstring w (static_cast<std::size_t> (n), L'\0');
        MultiByteToWideChar (CP_UTF8, 0, s.data(), static_cast<int> (s.size()), w.data(), n);
        return w;
    }

    // Quoting rules of CommandLineToArgvW.
    std::wstring quote (const std::wstring& arg)
    {
        if (! arg.empty() && arg.find_first_of (L" \t\"") == std::wstring::npos)
            return arg;
        std::wstring out = L"\"";
        int backslashes = 0;
        for (auto c : arg)
        {
            if (c == L'\\') { ++backslashes; continue; }
            if (c == L'"')
                out.append (static_cast<std::size_t> (backslashes * 2 + 1), L'\\');
            else
                out.append (static_cast<std::size_t> (backslashes), L'\\');
            backslashes = 0;
            out.push_back (c);
        }
        out.append (static_cast<std::size_t> (backslashes * 2), L'\\');
        out.push_back (L'"');
        return out;
    }
}

void ChildProcess::start (const std::string& executable, const std::vector<std::string>& args)
{
    kill();
    std::wstring commandLine = quote (widen (executable));
    for (const auto& a : args)
        commandLine += L" " + quote (widen (a));

    STARTUPINFOW si {};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi {};
    if (! CreateProcessW (nullptr, commandLine.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        throw std::runtime_error ("couldn't start " + executable + " (Windows error " + std::to_string (GetLastError()) + ")");
    CloseHandle (pi.hThread);
    handle = pi.hProcess;
    pid = static_cast<long> (pi.dwProcessId);
    reaped = false;
}

void ChildProcess::forceKill (long id) noexcept
{
    if (id <= 0)
        return;
    if (HANDLE h = OpenProcess (PROCESS_TERMINATE, FALSE, static_cast<DWORD> (id)))
    {
        TerminateProcess (h, 1);
        CloseHandle (h);
    }
}

bool ChildProcess::isRunning()
{
    if (reaped)
        return false;
    return WaitForSingleObject (static_cast<HANDLE> (handle), 0) == WAIT_TIMEOUT;
}

void ChildProcess::kill() noexcept
{
    if (reaped)
        return;
    auto h = static_cast<HANDLE> (handle);
    if (WaitForSingleObject (h, 0) == WAIT_TIMEOUT)
    {
        TerminateProcess (h, 1);
        WaitForSingleObject (h, 5000);
    }
    CloseHandle (h);
    handle = nullptr;
    reaped = true;
}
#else
void ChildProcess::start (const std::string& executable, const std::vector<std::string>& args)
{
    kill();
    std::vector<char*> argv;
    argv.push_back (const_cast<char*> (executable.c_str()));
    for (const auto& a : args)
        argv.push_back (const_cast<char*> (a.c_str()));
    argv.push_back (nullptr);

    pid_t child = 0;
    if (const int err = posix_spawn (&child, executable.c_str(), nullptr, nullptr, argv.data(), environ); err != 0)
        throw std::runtime_error ("couldn't start " + executable + ": " + std::strerror (err));
    pid = static_cast<long> (child);
    reaped = false;
}

void ChildProcess::forceKill (long id) noexcept
{
    if (id > 0)
        ::kill (static_cast<pid_t> (id), SIGKILL);
}

bool ChildProcess::isRunning()
{
    if (reaped)
        return false;
    int status = 0;
    const auto r = waitpid (static_cast<pid_t> (pid), &status, WNOHANG);
    if (r == 0)
        return true;
    reaped = true;  // exited (and now reaped), or not our child any more
    return false;
}

void ChildProcess::kill() noexcept
{
    if (reaped)
        return;
    ::kill (static_cast<pid_t> (pid), SIGKILL);
    int status = 0;
    while (waitpid (static_cast<pid_t> (pid), &status, 0) < 0 && errno == EINTR) {}
    reaped = true;
}
#endif
}
