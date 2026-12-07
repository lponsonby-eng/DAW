#include "plugins/HostSupervisor.h"

#include <algorithm>
#include <exception>

namespace livedaw
{
HostSupervisor::HostSupervisor (PluginSlot& s, Options o) : slot (s), options (std::move (o)) {}

HostSupervisor::~HostSupervisor() { stop(); }

void HostSupervisor::start()
{
    if (thread.joinable())
        return;
    shouldStop = false;
    thread = std::thread ([this] { run(); });
}

void HostSupervisor::stop()
{
    if (! thread.joinable())
        return;
    {
        std::lock_guard<std::mutex> l (wakeLock);
        shouldStop = true;
    }
    wake.notify_all();
    thread.join();
    slot.setOnline (false);
    process.kill();
    setState (State::stopped);
}

void HostSupervisor::setPlugin (const std::string& path)
{
    {
        std::lock_guard<std::mutex> l (statusLock);
        options.pluginPath = path;
        pluginChanged = true;
    }
    wake.notify_all();
}

void HostSupervisor::killHost()
{
    // Killed by process id from outside the watchdog thread, so it sees what a crash looks like.
    ChildProcess::forceKill (status().processId);
}

HostSupervisor::Status HostSupervisor::status() const
{
    std::lock_guard<std::mutex> l (statusLock);
    return current;
}

void HostSupervisor::setState (State s)
{
    std::lock_guard<std::mutex> l (statusLock);
    current.state = s;
    if (s != State::running && s != State::starting)
        current.processId = 0;
}

void HostSupervisor::launch()
{
    auto& shm = slot.shared();
    shm.hostState.store (ipc::HostState::notStarted);
    shm.errorText[0] = '\0';
    lastBeat = shm.hostHeartbeat.load();

    std::vector<std::string> args { "--slot", slot.name() };
    std::string plugin;
    {
        std::lock_guard<std::mutex> l (statusLock);
        plugin = options.pluginPath;
        pluginChanged = false;
    }
    if (! plugin.empty())
    {
        args.push_back ("--plugin");
        args.push_back (plugin);
    }
    args.insert (args.end(), options.extraArgs.begin(), options.extraArgs.end());

    launchedAt = Clock::now();
    try
    {
        process.start (options.hostExecutable, args);
    }
    catch (const std::exception& e)
    {
        std::lock_guard<std::mutex> l (statusLock);
        current.state = State::failed;
        current.error = e.what();
        return;
    }
    std::lock_guard<std::mutex> l (statusLock);
    current.state = State::starting;
    current.processId = process.processId();
    current.error.clear();
}

void HostSupervisor::restart (const std::string& reason)
{
    failedAt = Clock::now();
    slot.setOnline (false);
    recovering = true;
    {
        // One update, so nobody sees the new restart count with the old state.
        std::lock_guard<std::mutex> l (statusLock);
        ++current.restarts;
        current.lastFailure = reason;
        current.state = State::starting;
        current.processId = 0;
    }
    process.kill();
    launch();
}

void HostSupervisor::run()
{
    using std::chrono::duration;
    using std::chrono::milliseconds;
    auto& shm = slot.shared();
    launch();

    while (! shouldStop)
    {
        shm.appHeartbeat.fetch_add (1, std::memory_order_relaxed);

        bool changePlugin = false;
        State state;
        {
            std::lock_guard<std::mutex> l (statusLock);
            changePlugin = pluginChanged;
            state = current.state;
        }

        if (changePlugin)
        {
            slot.setOnline (false);
            process.kill();
            recovering = false;
            firstStart = true;
            launch();
        }
        else if (state == State::starting)
        {
            const auto hostState = shm.hostState.load (std::memory_order_acquire);
            if (hostState == ipc::HostState::ready)
            {
                slot.setOnline (true);
                lastBeat = shm.hostHeartbeat.load();
                lastBeatAt = Clock::now();
                const auto now = Clock::now();
                std::lock_guard<std::mutex> l (statusLock);
                current.state = State::running;
                if (recovering)
                {
                    current.lastRecoveryMs = duration<double, std::milli> (now - failedAt).count();
                    current.worstRecoveryMs = std::max (current.worstRecoveryMs, current.lastRecoveryMs);
                    recovering = false;
                }
                if (firstStart)
                {
                    current.startupMs = duration<double, std::milli> (now - launchedAt).count();
                    firstStart = false;
                }
            }
            else if (hostState == ipc::HostState::failed)
            {
                process.kill();
                std::lock_guard<std::mutex> l (statusLock);
                current.state = State::failed;
                current.processId = 0;
                current.error = shm.errorText;  // a plugin that won't load: don't retry in a loop
            }
            else if (! process.isRunning())
            {
                std::lock_guard<std::mutex> l (statusLock);
                current.state = State::failed;
                current.processId = 0;
                current.error = "the host exited while starting";
            }
            else if (Clock::now() - launchedAt > milliseconds (options.startTimeoutMs))
            {
                process.kill();
                std::lock_guard<std::mutex> l (statusLock);
                current.state = State::failed;
                current.processId = 0;
                current.error = "the plugin took too long to load";
            }
        }
        else if (state == State::running)
        {
            const auto beat = shm.hostHeartbeat.load (std::memory_order_relaxed);
            if (beat != lastBeat)
            {
                lastBeat = beat;
                lastBeatAt = Clock::now();
            }
            if (! process.isRunning())
                restart ("the host process exited");
            else if (Clock::now() - lastBeatAt > milliseconds (options.hangTimeoutMs))
                restart ("the host stopped responding");
        }

        std::unique_lock<std::mutex> l (wakeLock);
        wake.wait_for (l, milliseconds (options.pollMs), [this] { return shouldStop.load() || pluginChanged; });
    }
}
}
