#pragma once

#include "plugins/ChildProcess.h"
#include "plugins/PluginSlot.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace livedaw
{
/** The watchdog: runs one slot's host process on a background thread, and restarts it if it
    exits or hangs. While the host is down, the slot is offline, so only that slot goes quiet. */
class HostSupervisor
{
public:
    struct Options
    {
        std::string hostExecutable;
        std::string pluginPath;                // empty: the host's built-in test synth
        std::vector<std::string> extraArgs;    // passed to the host (test hooks)
        int pollMs = 20;
        int hangTimeoutMs = 500;               // no host heartbeat for this long: restart it
        int startTimeoutMs = 15000;            // a plugin taking longer than this to load is a failure
    };

    enum class State { stopped, starting, running, failed };

    struct Status
    {
        State state = State::stopped;
        long processId = 0;
        std::uint64_t restarts = 0;
        double lastRecoveryMs = 0.0;   // from detecting the failure to the slot being back online
        double worstRecoveryMs = 0.0;
        double startupMs = 0.0;        // first start: launch to ready
        std::string lastFailure;       // why the last restart happened
        std::string error;             // why the host is in State::failed
    };

    HostSupervisor (PluginSlot&, Options);
    ~HostSupervisor();

    void start();
    void stop();  // stops the watchdog and the host; the slot goes offline

    /** Changes the plugin; the host restarts with it. */
    void setPlugin (const std::string& path);
    /** For tests and the manual test script: kill the host as a crash would. */
    void killHost();

    Status status() const;

private:
    using Clock = std::chrono::steady_clock;
    void run();
    void launch();
    void restart (const std::string& reason);
    void setState (State);

    PluginSlot& slot;
    Options options;

    std::thread thread;
    std::atomic<bool> shouldStop { false };
    std::mutex wakeLock;
    std::condition_variable wake;

    mutable std::mutex statusLock;  // guards status and options.pluginPath
    Status current;
    std::atomic<bool> pluginChanged { false };

    // Watchdog-thread state.
    ChildProcess process;
    Clock::time_point launchedAt, failedAt, lastBeatAt;
    std::uint64_t lastBeat = 0;
    bool recovering = false, firstStart = true;
};
}
