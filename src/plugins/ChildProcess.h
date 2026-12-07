#pragma once

#include <string>
#include <vector>

namespace livedaw
{
/** Starts and stops a child process without pipes, so a chatty child can never block. Not for the audio thread. */
class ChildProcess
{
public:
    ChildProcess() = default;
    ~ChildProcess();  // kills the process if it is still running

    /** Throws std::runtime_error if the process can't be started. */
    void start (const std::string& executable, const std::vector<std::string>& args);
    bool isRunning();
    void kill() noexcept;  // force-kills and reaps; safe to call when not running
    long processId() const noexcept { return pid; }

    /** Kills any process by id without reaping it (its parent does that). Used to simulate a crash. */
    static void forceKill (long processId) noexcept;

    ChildProcess (const ChildProcess&) = delete;
    ChildProcess& operator= (const ChildProcess&) = delete;

private:
    long pid = 0;
    void* handle = nullptr;  // Windows process handle
    bool reaped = true;
};
}
