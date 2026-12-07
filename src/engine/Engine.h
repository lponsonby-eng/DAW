#pragma once

#include <atomic>
#include <cstdint>

namespace livedaw
{
/** Counters the audio thread publishes for the UI. Read with relaxed loads. */
struct EngineStats
{
    std::uint64_t blocks = 0;
    std::uint64_t overruns = 0;       // blocks whose processing took longer than the block lasts
    std::uint64_t panics = 0;         // PANICs the audio thread has carried out
    double lastLoad = 0.0;            // processing time / block duration, latest block
    double peakLoad = 0.0;            // highest load since the last resetPeak()
};

/**
 * The real-time audio engine. For now it plays a test tone and handles
 * PANIC; transport, mixer and plugins arrive in later phases.
 *
 * Threading: prepare() runs before audio starts, off the audio thread.
 * process() runs on the audio thread and never allocates, locks or does
 * I/O. Every other method is safe to call from any thread at any time: they
 * only touch atomics that process() reads at the start of each block.
 */
class Engine
{
public:
    static constexpr float defaultToneHz = 440.0f;
    static constexpr float defaultToneLevel = 0.1f;   // about -20 dBFS
    static constexpr double fadeSeconds = 0.002;      // click-free on/off and PANIC fade

    void prepare (double sampleRate, int maxBlockSize) noexcept;

    /** Audio thread. Writes numChannels x numSamples of output. */
    void process (float* const* output, int numChannels, int numSamples) noexcept;

    // --- Controls (any thread) --------------------------------------------
    void setToneEnabled (bool enabled) noexcept { toneEnabled.store (enabled); }
    void setToneFrequency (float hz) noexcept { toneHz.store (hz); }
    void setToneLevel (float linear) noexcept { toneLevel.store (linear); }

    /**
     * PANIC: all notes off, mute, reset. Takes effect in the next block the
     * audio thread processes, fading to silence within that block. The
     * engine stays muted until unmute() is called.
     */
    void panic() noexcept { panicRequested.store (true); }
    void unmute() noexcept { muted.store (false); }

    bool isMuted() const noexcept { return muted.load(); }
    bool isToneEnabled() const noexcept { return toneEnabled.load(); }

    EngineStats stats() const noexcept;
    void resetPeak() noexcept { peakLoadBits.store (0); }

private:
    // Settings written by any thread, read by the audio thread.
    std::atomic<bool> toneEnabled { false };
    std::atomic<float> toneHz { defaultToneHz };
    std::atomic<float> toneLevel { defaultToneLevel };
    std::atomic<bool> panicRequested { false };
    std::atomic<bool> muted { false };

    // Stats written by the audio thread.
    std::atomic<std::uint64_t> blockCount { 0 }, overrunCount { 0 }, panicCount { 0 };
    std::atomic<std::uint64_t> lastLoadBits { 0 }, peakLoadBits { 0 };

    // Audio-thread state (only touched in prepare() and process()).
    double sampleRate = 48000.0;
    double phase = 0.0;          // 0..1
    float gain = 0.0f;           // current output gain, ramps toward its target
    int fadeSamples = 96;        // fadeSeconds at the current sample rate
};
}
