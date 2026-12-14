// End-to-end tests with the real host process running its built-in test synth.
// Timings here are generous so they pass on busy CI machines; the strict numbers
// (30 minutes, no dropouts at 128 samples) are measured on real hardware, see
// docs/tests/phase2-plugin-host.md.

#include <catch2/catch_test_macros.hpp>

#include "plugins/ChildProcess.h"
#include "plugins/HostSupervisor.h"
#include "plugins/PluginSlot.h"
#include "ScopedEnv.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <thread>
#include <vector>

using namespace livedaw;
using namespace std::chrono_literals;

namespace
{
constexpr double rate = 48000.0;
constexpr int blockSize = 128;

/** Calls slot.process() at the real block rate on its own thread, like an audio device would. */
class FakeAudioThread
{
public:
    explicit FakeAudioThread (PluginSlot& s) : slot (s)
    {
        thread = std::thread ([this] { run(); });
    }

    ~FakeAudioThread()
    {
        stop = true;
        thread.join();
    }

    void noteOn() { noteRequested = true; }
    float lastPeak() const { return peak.load(); }
    /** RMS over peak of the last block: about 1 for a square wave, about 0.7 for a sine. */
    float lastShape() const { return shape.load(); }

private:
    void run()
    {
        std::vector<float> l (blockSize), r (blockSize);
        std::array<float*, 2> out { l.data(), r.data() };
        const auto period = std::chrono::duration<double> (blockSize / rate);
        auto next = std::chrono::steady_clock::now();
        while (! stop)
        {
            if (noteRequested.exchange (false))
            {
                const std::uint8_t on[] = { 0x90, 69, 110 };
                slot.queueMidi (on, 3, 0);
            }
            std::fill (l.begin(), l.end(), 0.0f);
            slot.process (out.data(), 2, blockSize);
            float p = 0.0f, sum = 0.0f;
            for (auto s : l)
            {
                p = std::max (p, std::abs (s));
                sum += s * s;
            }
            peak = p;
            shape = p > 0.0f ? std::sqrt (sum / blockSize) / p : 0.0f;
            next += std::chrono::duration_cast<std::chrono::steady_clock::duration> (period);
            std::this_thread::sleep_until (next);
        }
    }

    PluginSlot& slot;
    std::thread thread;
    std::atomic<bool> stop { false }, noteRequested { false };
    std::atomic<float> peak { 0.0f }, shape { 0.0f };
};

bool waitFor (const std::function<bool()>& condition, std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (condition())
            return true;
        std::this_thread::sleep_for (5ms);
    }
    return condition();
}

HostSupervisor::Options hostOptions (std::vector<std::string> extraArgs = {})
{
    HostSupervisor::Options o;
    o.hostExecutable = LIVEDAW_PLUGIN_HOST;
    o.extraArgs = std::move (extraArgs);
    return o;
}

bool running (const HostSupervisor& s) { return s.status().state == HostSupervisor::State::running; }
}

TEST_CASE ("the host process plays notes sent from the app", "[host]")
{
    PluginSlot slot;
    slot.prepare (rate, blockSize);
    HostSupervisor supervisor (slot, hostOptions());
    supervisor.start();
    REQUIRE (waitFor ([&] { return running (supervisor); }, 10s));
    CHECK (supervisor.status().startupMs > 0.0);

    FakeAudioThread audio (slot);
    audio.noteOn();
    CHECK (waitFor ([&] { return audio.lastPeak() > 0.1f; }, 2s));
    CHECK (slot.stats().replies > 0);
}

TEST_CASE ("a killed host is restarted in under 2 s and plays again", "[host]")
{
    PluginSlot slot;
    slot.prepare (rate, blockSize);
    HostSupervisor supervisor (slot, hostOptions());
    supervisor.start();
    REQUIRE (waitFor ([&] { return running (supervisor); }, 10s));

    FakeAudioThread audio (slot);
    audio.noteOn();
    REQUIRE (waitFor ([&] { return audio.lastPeak() > 0.1f; }, 2s));

    const auto oldPid = supervisor.status().processId;
    supervisor.killHost();
    REQUIRE (waitFor ([&] { return supervisor.status().restarts == 1 && running (supervisor); }, 5s));

    const auto status = supervisor.status();
    WARN ("recovery after kill: " << status.lastRecoveryMs << " ms");
    CHECK (status.processId != oldPid);
    CHECK (status.lastRecoveryMs < 2000.0);
    CHECK (status.lastFailure == "the host process exited");

    // The new host holds no notes; a new note plays.
    CHECK (waitFor ([&] { return audio.lastPeak() == 0.0f; }, 1s));
    audio.noteOn();
    CHECK (waitFor ([&] { return audio.lastPeak() > 0.1f; }, 2s));
}

TEST_CASE ("two hosts play at once, and killing one leaves the other playing", "[host][synths]")
{
    // One plugin copy per synth track (docs/phase16b-synths.md): each in its own process.
    PluginSlot slotA, slotB;
    slotA.prepare (rate, blockSize);
    slotB.prepare (rate, blockSize);
    HostSupervisor a (slotA, hostOptions()), b (slotB, hostOptions());
    a.start();
    b.start();
    REQUIRE (waitFor ([&] { return running (a) && running (b); }, 10s));
    CHECK (a.status().processId != b.status().processId);

    FakeAudioThread audioA (slotA), audioB (slotB);
    audioA.noteOn();
    audioB.noteOn();
    REQUIRE (waitFor ([&] { return audioA.lastPeak() > 0.1f && audioB.lastPeak() > 0.1f; }, 2s));

    a.killHost();
    // While A is down and restarting, B keeps playing. A loaded machine can make one of B's blocks
    // late (starting a process is busy work), so allow a moment of silence, never an outage.
    auto silentSince = std::chrono::steady_clock::time_point {};
    auto longestSilence = std::chrono::steady_clock::duration::zero();
    const bool restarted = waitFor ([&] {
        const auto now = std::chrono::steady_clock::now();
        if (audioB.lastPeak() < 0.1f)
        {
            if (silentSince == std::chrono::steady_clock::time_point {})
                silentSince = now;
            longestSilence = std::max (longestSilence, now - silentSince);
        }
        else
            silentSince = {};
        return a.status().restarts == 1 && running (a);
    }, 5s);
    REQUIRE (restarted);
    CHECK (longestSilence < 100ms);
    CHECK (b.status().restarts == 0);

    audioA.noteOn();
    CHECK (waitFor ([&] { return audioA.lastPeak() > 0.1f; }, 2s));
}

TEST_CASE ("presets load over shared memory, and a restarted host keeps the sound", "[host]")
{
    const auto dir = std::filesystem::temp_directory_path() / "livedaw-host-preset-tests";
    std::filesystem::create_directories (dir);
    std::ofstream (dir / "square.txt", std::ios::trunc) << "wave=square\n";
    std::ofstream (dir / "bad.txt", std::ios::trunc) << "wave=saw\n";

    PluginSlot slot;
    slot.prepare (rate, blockSize);
    HostSupervisor supervisor (slot, hostOptions());
    supervisor.start();
    REQUIRE (waitFor ([&] { return running (supervisor); }, 10s));
    FakeAudioThread audio (slot);
    audio.noteOn();
    REQUIRE (waitFor ([&] { return audio.lastPeak() > 0.1f; }, 2s));
    CHECK (waitFor ([&] { return audio.lastShape() > 0.0f && audio.lastShape() < 0.85f; }, 1s));  // sine

    const auto loaded = [&slot] (std::uint64_t seq) { return slot.presetStatus().done >= seq; };
    const auto square = slot.requestPreset ((dir / "square.txt").string());
    REQUIRE (waitFor ([&] { return loaded (square); }, 2s));
    CHECK (slot.presetStatus().error.empty());
    CHECK (waitFor ([&] { return audio.lastShape() > 0.95f; }, 1s));

    supervisor.killHost();
    REQUIRE (waitFor ([&] { return supervisor.status().restarts == 1 && running (supervisor); }, 5s));
    audio.noteOn();
    REQUIRE (waitFor ([&] { return audio.lastPeak() > 0.1f; }, 2s));
    CHECK (waitFor ([&] { return audio.lastShape() > 0.95f; }, 1s));  // still square
    CHECK (slot.presetStatus().done == square);

    const auto bad = slot.requestPreset ((dir / "bad.txt").string());
    REQUIRE (waitFor ([&] { return loaded (bad); }, 2s));
    CHECK (slot.presetStatus().error == "line 1: wave must be sine or square");
    CHECK (audio.lastShape() > 0.95f);  // unchanged

    const auto none = slot.requestPreset ("");
    REQUIRE (waitFor ([&] { return loaded (none); }, 2s));
    CHECK (slot.presetStatus().error.empty());
    CHECK (waitFor ([&] { return audio.lastShape() > 0.0f && audio.lastShape() < 0.85f; }, 1s));  // sine again
}

TEST_CASE ("a crashing host is restarted", "[host]")
{
    PluginSlot slot;
    slot.prepare (rate, blockSize);
    HostSupervisor supervisor (slot, hostOptions ({ "--test-crash-after-blocks", "200" }));
    supervisor.start();
    REQUIRE (waitFor ([&] { return running (supervisor); }, 10s));
    FakeAudioThread audio (slot);
    REQUIRE (waitFor ([&] { return supervisor.status().restarts >= 1; }, 10s));
    CHECK (supervisor.status().lastFailure == "the host process exited");
    CHECK (waitFor ([&] { return running (supervisor); }, 5s));
}

TEST_CASE ("a hung host is detected and restarted", "[host]")
{
    PluginSlot slot;
    slot.prepare (rate, blockSize);
    HostSupervisor supervisor (slot, hostOptions ({ "--test-hang-after-blocks", "200" }));
    supervisor.start();
    REQUIRE (waitFor ([&] { return running (supervisor); }, 10s));
    FakeAudioThread audio (slot);
    REQUIRE (waitFor ([&] { return supervisor.status().restarts >= 1; }, 10s));
    CHECK (supervisor.status().lastFailure == "the host stopped responding");
    CHECK (waitFor ([&] { return running (supervisor); }, 5s));
    CHECK (supervisor.status().lastRecoveryMs < 2000.0);
}

TEST_CASE ("a plugin that won't load fails cleanly without a restart loop", "[host]")
{
    PluginSlot slot;
    slot.prepare (rate, blockSize);
    auto options = hostOptions();
    options.pluginPath = "no-such-plugin.vst3";
    HostSupervisor supervisor (slot, options);
    supervisor.start();
    REQUIRE (waitFor ([&] { return supervisor.status().state == HostSupervisor::State::failed; }, 10s));
    std::this_thread::sleep_for (200ms);
    const auto status = supervisor.status();
    CHECK (status.state == HostSupervisor::State::failed);
    CHECK_FALSE (status.error.empty());
    CHECK (status.restarts == 0);
    CHECK_FALSE (slot.isOnline());
}

TEST_CASE ("the host exits by itself when the app stops beating", "[host]")
{
    PluginSlot slot;
    slot.prepare (rate, blockSize);
    ChildProcess host;
    host.start (LIVEDAW_PLUGIN_HOST, { "--slot", slot.name() });
    REQUIRE (waitFor ([&] { return slot.shared().hostState.load() == ipc::HostState::ready; }, 10s));
    // Nobody increments the app heartbeat here, as if the app had crashed.
    CHECK (waitFor ([&] { return ! host.isRunning(); }, 6s));
}

TEST_CASE ("a real VST3 plays, and recovers after its host is killed", "[host][vst3]")
{
    // Opt-in: set LIVEDAW_TEST_VST3 to a VST3 instrument, e.g. the Surge XT.vst3 folder.
    const char* path = std::getenv ("LIVEDAW_TEST_VST3");
    if (path == nullptr || *path == '\0')
        SKIP ("set LIVEDAW_TEST_VST3 to run this test");

    PluginSlot slot;
    slot.prepare (rate, blockSize);
    auto options = hostOptions();
    options.pluginPath = path;
    HostSupervisor supervisor (slot, options);
    supervisor.start();
    REQUIRE (waitFor ([&] { const auto s = supervisor.status().state;
                            return s == HostSupervisor::State::running || s == HostSupervisor::State::failed; }, 30s));
    INFO ("host error: " << supervisor.status().error);
    REQUIRE (running (supervisor));
    WARN ("plugin startup: " << supervisor.status().startupMs << " ms");

    FakeAudioThread audio (slot);
    audio.noteOn();
    CHECK (waitFor ([&] { return audio.lastPeak() > 0.01f; }, 5s));

    supervisor.killHost();
    REQUIRE (waitFor ([&] { return supervisor.status().restarts == 1 && running (supervisor); }, 30s));
    const auto recovery = supervisor.status().lastRecoveryMs;
    WARN ("recovery after kill, including plugin reload: " << recovery << " ms");
    CHECK (recovery < 2000.0);

    audio.noteOn();
    CHECK (waitFor ([&] { return audio.lastPeak() > 0.01f; }, 5s));
    WARN ("late blocks: " << slot.stats().lateBlocks << " of " << slot.stats().blocks);
}

// --- CLAP plugins in the host process (docs/phase8-clap.md), with the test CLAP synth.

namespace
{
HostSupervisor::Options clapOptions()
{
    auto o = hostOptions();
    o.pluginPath = LIVEDAW_TEST_CLAP;
    return o;
}
}

TEST_CASE ("a CLAP plugin plays in the host process, and keeps its preset after a kill", "[host][clap]")
{
    const auto dir = std::filesystem::temp_directory_path() / "livedaw-host-clap-tests";
    std::filesystem::create_directories (dir);
    std::ofstream (dir / "square.state", std::ios::trunc) << "wave=square\n";

    PluginSlot slot;
    slot.prepare (rate, blockSize);
    HostSupervisor supervisor (slot, clapOptions());
    supervisor.start();
    REQUIRE (waitFor ([&] { const auto s = supervisor.status().state;
                            return s == HostSupervisor::State::running || s == HostSupervisor::State::failed; }, 10s));
    INFO ("host error: " << supervisor.status().error);
    REQUIRE (running (supervisor));

    FakeAudioThread audio (slot);
    audio.noteOn();
    REQUIRE (waitFor ([&] { return audio.lastPeak() > 0.1f; }, 2s));
    CHECK (waitFor ([&] { return audio.lastShape() > 0.0f && audio.lastShape() < 0.85f; }, 1s));  // sine

    const auto square = slot.requestPreset ((dir / "square.state").string());
    REQUIRE (waitFor ([&] { return slot.presetStatus().done >= square; }, 2s));
    CHECK (slot.presetStatus().error.empty());
    CHECK (waitFor ([&] { return audio.lastShape() > 0.95f; }, 1s));

    supervisor.killHost();
    REQUIRE (waitFor ([&] { return supervisor.status().restarts == 1 && running (supervisor); }, 5s));
    CHECK (supervisor.status().lastRecoveryMs < 2000.0);
    audio.noteOn();
    REQUIRE (waitFor ([&] { return audio.lastPeak() > 0.1f; }, 2s));
    CHECK (waitFor ([&] { return audio.lastShape() > 0.95f; }, 1s));  // still square

    // PANIC, as the engine sends it.
    slot.queueAllNotesOff();
    CHECK (waitFor ([&] { return audio.lastPeak() == 0.0f; }, 500ms));
}

TEST_CASE ("a crashing CLAP plugin is restarted", "[host][clap]")
{
    test::ScopedEnv crash ("LIVEDAW_TEST_CLAP_CRASH_AFTER_BLOCKS", "200");
    PluginSlot slot;
    slot.prepare (rate, blockSize);
    HostSupervisor supervisor (slot, clapOptions());
    supervisor.start();
    REQUIRE (waitFor ([&] { return running (supervisor); }, 10s));
    FakeAudioThread audio (slot);
    REQUIRE (waitFor ([&] { return supervisor.status().restarts >= 1; }, 10s));
    CHECK (supervisor.status().lastFailure == "the host process exited");
    CHECK (waitFor ([&] { return running (supervisor); }, 5s));
}

TEST_CASE ("a hung CLAP plugin is detected and restarted", "[host][clap]")
{
    test::ScopedEnv hang ("LIVEDAW_TEST_CLAP_HANG_AFTER_BLOCKS", "200");
    PluginSlot slot;
    slot.prepare (rate, blockSize);
    HostSupervisor supervisor (slot, clapOptions());
    supervisor.start();
    REQUIRE (waitFor ([&] { return running (supervisor); }, 10s));
    FakeAudioThread audio (slot);
    REQUIRE (waitFor ([&] { return supervisor.status().restarts >= 1; }, 10s));
    CHECK (supervisor.status().lastFailure == "the host stopped responding");
    CHECK (waitFor ([&] { return running (supervisor); }, 5s));
    CHECK (supervisor.status().lastRecoveryMs < 2000.0);
}

TEST_CASE ("a CLAP plugin that won't start fails cleanly, with its reason", "[host][clap]")
{
    test::ScopedEnv fail ("LIVEDAW_TEST_CLAP_FAIL", "activate");
    PluginSlot slot;
    slot.prepare (rate, blockSize);
    HostSupervisor supervisor (slot, clapOptions());
    supervisor.start();
    REQUIRE (waitFor ([&] { return supervisor.status().state == HostSupervisor::State::failed; }, 10s));
    std::this_thread::sleep_for (200ms);
    const auto status = supervisor.status();
    CHECK (status.state == HostSupervisor::State::failed);
    CHECK (status.error == "Live DAW Test CLAP Synth refused to start at 48000 Hz, 128 samples.");
    CHECK (status.restarts == 0);
}
