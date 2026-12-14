// The profiling pass at 64 samples (docs/phase20-ready-for-real-use.md). Hidden: run by hand with
//   livedaw_tests "[.profile]"
// It prints the engine's average and worst block times against the 64-sample budget.

#include <catch2/catch_test_macros.hpp>

#include "commands/Command.h"
#include "commands/SongFile.h"
#include "engine/Engine.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <filesystem>
#include <memory>
#include <vector>

#if ! defined(_WIN32)
 #include <time.h>
#endif

using namespace livedaw;
using namespace livedaw::commands;

namespace
{
struct Timing
{
    double meanUs = 0, p99Us = 0, maxUs = 0;
    double maxCpuUs = -1;  // the worst block's time on this thread's CPU: wall time minus preemption
};

double threadCpuUs()
{
#if defined(_WIN32)
    return -1;
#else
    timespec t {};
    clock_gettime (CLOCK_THREAD_CPUTIME_ID, &t);
    return static_cast<double> (t.tv_sec) * 1e6 + static_cast<double> (t.tv_nsec) / 1e3;
#endif
}

Timing profile (Song song, int blockSize, double seconds)
{
    constexpr double rate = 48000.0;
    Engine engine;
    engine.prepare (rate, blockSize);
    conform (song);
    engine.songs().publishNow (std::make_shared<const Song> (std::move (song)));
    engine.setFollowOrder (true);
    engine.play();
    std::vector<float> l (static_cast<std::size_t> (blockSize)), r (l);
    std::array<float*, 2> out { l.data(), r.data() };
    const int blocks = static_cast<int> (seconds * rate / blockSize);
    for (int i = 0; i < 200; ++i)  // warm up
        engine.process (out.data(), 2, blockSize);
    std::vector<double> us, cpu;
    us.reserve (static_cast<std::size_t> (blocks));
    for (int i = 0; i < blocks; ++i)
    {
        const auto cpuStart = threadCpuUs();
        const auto start = std::chrono::steady_clock::now();
        engine.process (out.data(), 2, blockSize);
        us.push_back (std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - start).count());
        if (cpuStart >= 0)
            cpu.push_back (threadCpuUs() - cpuStart);
        engine.songs().collect();
    }
    Timing t;
    for (const double v : us)
        t.meanUs += v;
    t.meanUs /= static_cast<double> (us.size());
    std::sort (us.begin(), us.end());
    t.p99Us = us[us.size() * 99 / 100];
    t.maxUs = us.back();
    if (! cpu.empty())
    {
        const auto worst = std::max_element (cpu.begin(), cpu.end());
        t.maxCpuUs = *worst;
        if (std::getenv ("LIVEDAW_PROFILE_WHERE") != nullptr)
        {
            // The five worst blocks on the CPU: the same ones every run would mean real work, not noise.
            std::vector<std::pair<double, int>> ranked;
            for (std::size_t i = 0; i < cpu.size(); ++i)
                ranked.emplace_back (cpu[i], static_cast<int> (i));
            std::partial_sort (ranked.begin(), ranked.begin() + 5, ranked.end(), std::greater<>());
            for (int i = 0; i < 5; ++i)
                std::printf ("    block %6d (bar %5.2f): %6.1f us on CPU\n", ranked[static_cast<std::size_t> (i)].second,
                             (ranked[static_cast<std::size_t> (i)].second + 200) * blockSize / (4.0 * 60.0 / 124.0 * rate), ranked[static_cast<std::size_t> (i)].first);
        }
    }
    return t;
}

void report (const char* what, int blockSize, const Timing& t)
{
    const double budgetUs = blockSize / 48.0 * 1000.0;
    std::printf ("%-24s %3d samples: mean %6.1f us (%4.1f%%), p99 %6.1f us, worst %7.1f us (%5.1f%%), worst on CPU %6.1f us, of %6.1f us\n", what,
                 blockSize, t.meanUs, 100.0 * t.meanUs / budgetUs, t.p99Us, t.maxUs, 100.0 * t.maxUs / budgetUs, t.maxCpuUs, budgetUs);
}
}

TEST_CASE ("profile: the engine at 64 samples", "[.profile]")
{
    auto load = loadSongFile (std::filesystem::path (LIVEDAW_SONGS_DIR) / "example.json");
    REQUIRE (load.song);
    auto song = *load.song;

    // The example song as written (no plugin, no audio files loaded: the engine's own work).
    for (const int blockSize : { 64, 128 })
        report ("example song", blockSize, profile (song, blockSize, 30.0));

    // Heavier: every track sending to the reverb and delay, ducking under the kick.
    auto heavy = song;
    for (auto& t : heavy.tracks)
    {
        t.reverb = 0.4f;
        t.delay = 0.3f;
        if (t.id != "kick")
            t.duck = 0.5f;
    }
    for (const int blockSize : { 32, 64 })
        report ("all sends and ducking", blockSize, profile (heavy, blockSize, 30.0));
    SUCCEED();
}
