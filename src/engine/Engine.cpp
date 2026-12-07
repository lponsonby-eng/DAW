#include "engine/Engine.h"

#include "engine/Realtime.h"
#include "plugins/PluginSlot.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <numbers>

namespace livedaw
{
namespace
{
    std::uint64_t toBits (double v) noexcept { return std::bit_cast<std::uint64_t> (v); }
    double fromBits (std::uint64_t b) noexcept { return std::bit_cast<double> (b); }
}

void Engine::prepare (double newSampleRate, int maxBlockSize) noexcept
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
    fadeSamples = std::max (1, static_cast<int> (std::lround (fadeSeconds * sampleRate)));
    phase = 0.0;
    gain = 0.0f;
    masterGain = muted.load() ? 0.0f : 1.0f;
    if (pluginSlot != nullptr)
        pluginSlot->prepare (sampleRate, maxBlockSize);
}

void Engine::process (float* const* output, int numChannels, int numSamples) noexcept
{
    const rt::ScopedAudioThread audioThread;
    const auto started = std::chrono::steady_clock::now();

    // PANIC first: it overrides everything else in this block.
    if (panicRequested.exchange (false))
    {
        toneEnabled.store (false);
        muted.store (true);
        panicCount.fetch_add (1, std::memory_order_relaxed);
        if (pluginSlot != nullptr)
            pluginSlot->queueAllNotesOff();
    }

    // MIDI input goes to the plugin, unless muted after a PANIC.
    const bool isMuted = muted.load();
    midiIn.drain ([this, isMuted] (const MidiQueue::Message& m) {
        if (pluginSlot != nullptr && ! isMuted)
            pluginSlot->queueMidi (m.bytes, m.size, 0);
    });

    const bool audible = toneEnabled.load() && ! isMuted;
    const float target = audible ? toneLevel.load() : 0.0f;
    const double increment = static_cast<double> (toneHz.load()) / sampleRate;
    // Reach the target within fadeSeconds, or within this block if the block
    // is shorter, so a PANIC is always silent by the end of the block.
    const int rampSamples = std::max (1, std::min (fadeSamples, numSamples));
    const float step = std::abs (target - gain) / static_cast<float> (rampSamples);

    for (int i = 0; i < numSamples; ++i)
    {
        if (gain < target)
            gain = std::min (target, gain + step);
        else if (gain > target)
            gain = std::max (target, gain - step);

        const float sample = gain > 0.0f ? gain * static_cast<float> (std::sin (2.0 * std::numbers::pi * phase)) : 0.0f;
        phase += increment;
        phase -= std::floor (phase);

        for (int ch = 0; ch < numChannels; ++ch)
            if (output[ch] != nullptr)  // the driver may pass null for inactive channels
                output[ch][i] = sample;
    }

    if (gain == 0.0f)
        phase = 0.0;  // reset so the next tone starts cleanly

    if (pluginSlot != nullptr)
        pluginSlot->process (output, numChannels, numSamples);

    // Master fade: muting (PANIC) silences everything within this block.
    const float masterTarget = isMuted ? 0.0f : 1.0f;
    if (masterGain != masterTarget || masterTarget == 0.0f)
    {
        const float masterStep = 1.0f / static_cast<float> (rampSamples);
        for (int i = 0; i < numSamples; ++i)
        {
            masterGain = masterTarget > masterGain ? std::min (masterTarget, masterGain + masterStep)
                                                   : std::max (masterTarget, masterGain - masterStep);
            for (int ch = 0; ch < numChannels; ++ch)
                if (output[ch] != nullptr)
                    output[ch][i] *= masterGain;
        }
    }

    // Stats.
    const auto elapsed = std::chrono::duration<double> (std::chrono::steady_clock::now() - started).count();
    const double load = elapsed / (static_cast<double> (std::max (1, numSamples)) / sampleRate);
    blockCount.fetch_add (1, std::memory_order_relaxed);
    if (load > 1.0)
        overrunCount.fetch_add (1, std::memory_order_relaxed);
    lastLoadBits.store (toBits (load), std::memory_order_relaxed);
    if (load > fromBits (peakLoadBits.load (std::memory_order_relaxed)))
        peakLoadBits.store (toBits (load), std::memory_order_relaxed);
}

EngineStats Engine::stats() const noexcept
{
    EngineStats s;
    s.blocks = blockCount.load (std::memory_order_relaxed);
    s.overruns = overrunCount.load (std::memory_order_relaxed);
    s.panics = panicCount.load (std::memory_order_relaxed);
    s.lastLoad = fromBits (lastLoadBits.load (std::memory_order_relaxed));
    s.peakLoad = fromBits (peakLoadBits.load (std::memory_order_relaxed));
    return s;
}
}
