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
    ticksPerBeat = 6000LL * std::max (1LL, static_cast<long long> (std::llround (sampleRate)));
    clickLength = std::max (1, static_cast<int> (std::lround (clickSeconds * sampleRate)));
    clickDecay = static_cast<float> (std::exp (-5.0 / clickLength));  // about -43 dB by the end
    clickRemaining = 0;
    tick = 0;
    lastBeat = -1;
    barStartPending = playing;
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
        transportRequest.store (requestStop);
    }

    // MIDI input goes to the plugin, unless muted after a PANIC.
    const bool isMuted = muted.load();
    midiIn.drain ([this, isMuted] (const MidiQueue::Message& m) {
        if (pluginSlot != nullptr && ! isMuted)
            pluginSlot->queueMidi (m.bytes, m.size, 0);
    });

    // Songs and transport.
    songExchange.receive();
    const commands::Song* song = songExchange.get();
    switch (transportRequest.exchange (requestNone))
    {
        case requestPlay:
            if (! playing)
            {
                playing = true;
                barStartPending = true;
            }
            break;
        case requestStop:
            playing = false;
            clickRemaining = 0;
            break;
        default:
            break;
    }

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

        float sample = gain > 0.0f ? gain * static_cast<float> (std::sin (2.0 * std::numbers::pi * phase)) : 0.0f;
        phase += increment;
        phase -= std::floor (phase);

        if (playing)
            transportSample (song);
        if (clickRemaining > 0)
        {
            const float level = metronomeLevel * (song != nullptr ? song->masterVolume : 1.0f);
            sample += level * clickAmplitude * static_cast<float> (std::cos (2.0 * std::numbers::pi * clickPhase));
            clickPhase += clickIncrement;
            clickPhase -= std::floor (clickPhase);
            clickAmplitude *= clickDecay;
            --clickRemaining;
        }

        for (int ch = 0; ch < numChannels; ++ch)
            if (output[ch] != nullptr)  // the driver may pass null for inactive channels
                output[ch][i] = sample;
    }

    if (gain == 0.0f)
        phase = 0.0;  // reset so the next tone starts cleanly

    playingNow.store (playing, std::memory_order_relaxed);
    beatInBarBits.store (toBits (playing ? static_cast<double> (tick) / static_cast<double> (ticksPerBeat) : 0.0), std::memory_order_relaxed);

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

void Engine::startBar() noexcept
{
    lastBeat = -1;
    barsPassed.fetch_add (1, std::memory_order_relaxed);
}

void Engine::transportSample (const commands::Song*& song) noexcept
{
    const std::int64_t barTicks = commands::beatsPerBar * ticksPerBeat;
    if (barStartPending || tick >= barTicks)
    {
        tick = barStartPending ? 0 : tick - barTicks;  // keep the remainder: no drift
        barStartPending = false;
        songExchange.applyPendingBar();  // queued edits land on this exact sample
        song = songExchange.get();
        startBar();
    }

    const auto beat = tick / ticksPerBeat;
    if (beat != lastBeat)
    {
        lastBeat = beat;
        if (song != nullptr && song->metronome)
        {
            clickRemaining = clickLength;
            clickPhase = 0.0;
            clickIncrement = (beat == 0 ? 1760.0 : 880.0) / sampleRate;  // accent the downbeat
            clickAmplitude = 1.0f;
        }
    }

    const double bpm = song != nullptr ? song->bpm : 120.0;
    tick += std::llround (bpm * 100.0);
}

double Engine::beatInBar() const noexcept
{
    return fromBits (beatInBarBits.load (std::memory_order_relaxed));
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
