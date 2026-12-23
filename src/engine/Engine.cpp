#include "engine/Engine.h"

#include "engine/Realtime.h"
#include "plugins/PluginSlot.h"

#include <algorithm>
#include <limits>
#include <bit>
#include <chrono>
#include <cmath>
#include <numbers>
#include <string>

namespace livedaw
{
namespace
{
/** The 16th a tick falls in, 0 to 15: with swing, each offbeat 16th starts up to a third of a step late. */
std::int64_t stepAt (std::int64_t tick, std::int64_t ticksPerBeat, const commands::Song* song) noexcept
{
    const std::int64_t ticksPerStep = ticksPerBeat / commands::stepsPerBeat;
    const auto step = tick / ticksPerStep;
    if (song != nullptr && song->swing > 0.0f && step % 2 == 1
        && static_cast<double> (tick - step * ticksPerStep) < static_cast<double> (song->swing) * static_cast<double> (ticksPerStep) / 3.0)
        return step - 1;
    return step;
}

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
    lastStep = -1;
    barStartPending = playing;
    gainStep = 1.0f / static_cast<float> (fadeSamples);
    for (auto& t : trackStates)
    {
        t.voice.prepare (sampleRate);
        t.clip = {};
        t.fading = {};
    }
    mappedBank = nullptr;  // re-resolve: a bank for the old rate no longer counts
    phase = 0.0;
    gain = 0.0f;
    masterGain = muted.load() ? 0.0f : 1.0f;
    inputGain = 0.0f;
    limiter.prepare (sampleRate);
    cueLimiter.prepare (sampleRate);
    try
    {
        reverb.prepare (sampleRate);
        delay.prepare (sampleRate);
        effectsReady = true;
    }
    catch (...)
    {
        effectsReady = false;  // no memory for them: the song plays dry
    }
    masterFilter.prepare (sampleRate);
    try
    {
        const auto historySize = static_cast<std::size_t> (std::ceil (2.0 * sampleRate)) + 1;
        if (historyLeft.size() != historySize)
        {
            historyLeft.assign (historySize, 0.0f);
            historyRight.assign (historySize, 0.0f);
        }
    }
    catch (...)
    {
        historyLeft.clear();  // no memory: beat repeat does nothing
        historyRight.clear();
    }
    cells = {};
    historyPos = 0;
    repeatEngaged = false;
    repeatMix = 0.0f;
    lastRepeatGrid = -1;
    throwGain = 0.0f;
    lastClockPulse = -1;
    freeClockPhase = 0.0;
    effectsTail = 0;
    duckAge = -1;
    duckEnv = 0.0f;
    lastSynthStep = -1;
    sampleClock = 0;
    for (auto& c : copies)
    {
        c.offAt.fill (-1);
        c.nextOff = -1;
        if (c.slot != nullptr)
            c.slot->prepare (sampleRate, maxBlockSize);
    }
}

void Engine::process (const float* const* input, int numInputs, float* const* output, int numChannels, int numSamples) noexcept
{
    const rt::ScopedAudioThread audioThread;
    const auto started = std::chrono::steady_clock::now();

    stopAtEndNow = stopAtEnd.load (std::memory_order_relaxed);
    clockOnNow = clockOn.load (std::memory_order_relaxed);
    {
        // When this block's first sample is heard, smoothed: callbacks wobble by a millisecond or
        // two, the audio clock doesn't. Follow the wall clock slowly; jump only after a gap.
        const auto wall = std::chrono::duration_cast<std::chrono::nanoseconds> (started.time_since_epoch()).count();
        const auto predicted = clockAnchorNanos + static_cast<std::int64_t> (static_cast<double> (sampleClock - clockAnchorSample) * 1.0e9 / sampleRate);
        if (clockAnchorNanos == 0 || std::abs (wall - predicted) > 5'000'000)
        {
            clockAnchorNanos = wall;
            clockAnchorSample = sampleClock;
            blockNanos = wall;
        }
        else
        {
            clockAnchorNanos += (wall - predicted) / 64;
            blockNanos = predicted + (wall - predicted) / 64;
        }
    }
    sampleInBlockNow = 0;
    const bool repeatWanted = repeatHeld.load (std::memory_order_relaxed);
    const bool throwWanted = throwHeld.load (std::memory_order_relaxed);
    repeatWantedNow = repeatWanted;
    repeatThirtySecondsNow = repeatLength.load (std::memory_order_relaxed);
    const int cueAt = cueFirst.load (std::memory_order_relaxed);
    const bool cueOn = cueAt >= 2 && cueAt + 1 < numChannels;  // the device has the pair
    const float cueSong = cueSongLevel.load (std::memory_order_relaxed);
    const float cueClick = cueClickLevel.load (std::memory_order_relaxed);
    cueActiveNow.store (cueOn, std::memory_order_relaxed);

    // PANIC first: it overrides everything else in this block.
    if (panicRequested.exchange (false))
    {
        toneEnabled.store (false);
        inputOn.store (false);
        muted.store (true);
        panicCount.fetch_add (1, std::memory_order_relaxed);
        releaseSynthNotes();
        for (auto& c : copies)
            if (c.slot != nullptr)
                c.slot->queueAllNotesOff();
        transportRequest.store (requestStop);
        for (auto& t : trackStates)
        {
            t.voice.stop();
            t.samples.stop();
        }
        if (previewAudio != nullptr)
            previewPos = previewAudio->length();  // PANIC stops an audition too
        if (effectsReady)
        {
            reverb.clear();  // no tails ring on after a PANIC
            delay.clear();
        }
        effectsTail = 0;
        duckAge = -1;
        duckEnv = 0.0f;
        repeatHeld.store (false);  // PANIC ends the performance macros too
        throwHeld.store (false);
        repeatEngaged = false;
        repeatMix = 0.0f;
        throwGain = 0.0f;
        stopClips (false);  // the master fade below silences them within this block
    }

    if (allNotesOffRequested.exchange (false))
        for (auto& c : copies)
            if (c.slot != nullptr)
                c.slot->queueAllNotesOff();

    // MIDI input goes to the plugin, unless muted after a PANIC.
    const bool isMuted = muted.load();
    const bool stamping = playing && ! isMuted && recording.load();
    const double stampPosition = stamping ? songPosition (recordLatency.load()) : 0.0;
    auto* keysSlot = copies[static_cast<std::size_t> (keysCopy.load())].slot;
    const int transpose = songExchange.get() != nullptr ? songExchange.get()->transpose : 0;
    midiIn.drain ([this, keysSlot, isMuted, stamping, stampPosition, transpose] (const MidiQueue::Message& m) {
        const int kind = m.size >= 3 ? (m.bytes[0] & 0xf0) : 0;
        if (keysSlot != nullptr && ! isMuted)
        {
            if (kind == 0x90 || kind == 0x80 || kind == 0xa0)
            {
                auto& sounding = soundingKey[m.bytes[1] & 0x7f];  // stored + 1; 0 is not held
                if (kind == 0x90 && m.bytes[2] > 0)
                    sounding = static_cast<std::uint8_t> (std::clamp ((m.bytes[1] & 0x7f) + transpose, 0, 127) + 1);
                const std::uint8_t moved[] = { m.bytes[0], sounding > 0 ? static_cast<std::uint8_t> (sounding - 1) : m.bytes[1], m.bytes[2] };
                keysSlot->queueMidi (moved, 3, 0);
                if (kind == 0x80 || (kind == 0x90 && m.bytes[2] == 0))
                    sounding = 0;
            }
            else
                keysSlot->queueMidi (m.bytes, m.size, 0);
        }
        if (stamping && (kind == 0x90 || kind == 0x80))
        {
            const commands::KeyStamp k { stampPosition, m.bytes[1] & 0x7f, m.bytes[2] & 0x7f, kind == 0x90 && m.bytes[2] > 0, playingKey };
            if (! keyStamps.push (k))
                keyStampsDropped.fetch_add (1, std::memory_order_relaxed);
        }
    });

    // Songs and transport.
    songExchange.receive();
    bankExchange.receive();
    previewExchange.receive();
    if (previewExchange.get() != previewAudio)
    {
        previewAudio = previewExchange.get();
        previewPos = 0;
    }
    const commands::Song* song = songExchange.get();
    if (song != mappedSong)
        mapTracks (song);
    else if (bankExchange.get() != mappedBank)
        resolveClipAudio();  // before any sample is read: the old bank may be freed at any time now
    if (! playing)
        takeLaunchRequest();  // while stopped, a launch picks where Play starts
    takeCellRequests();
    switch (const int request = transportRequest.exchange (requestNone))
    {
        case requestPlay:
        case requestPlayCountIn:
            if (! playing)
            {
                playing = true;
                barStartPending = true;
                countInPending = request == requestPlayCountIn;
                lastSynthStep = -1;
                // Where play starts is known now, so key stamps in the count-in carry it.
                if (song != nullptr && ! song->sections.empty())
                {
                    auto launch = pendingLaunch (song);
                    position = startPosition (*song, launch, followOrder.load());
                    usedLaunch (launch);
                    playingKey = sectionKey (song->sections[static_cast<std::size_t> (position.section)].id);
                }
            }
            break;
        case requestStop:
            stopTransport();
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

    // Each plugin copy's audio for this block (rendered from the previous block's request). It's
    // mixed below: through its synth track if the song has synth tracks, else copy 0 as it is.
    const int pluginSamples = std::min (numSamples, ipc::maxBlockSize);
    pluginSamplesNow = pluginSamples;
    bool badBlock = false;
    for (auto& c : copies)
    {
        std::fill (c.left.begin(), c.left.begin() + pluginSamples, 0.0f);
        std::fill (c.right.begin(), c.right.begin() + pluginSamples, 0.0f);
        if (c.slot == nullptr)
            continue;
        float* pluginOut[] = { c.left.data(), c.right.data() };
        c.slot->pullAudio (pluginOut, 2, pluginSamples);
        // A buggy plugin can output NaN or infinity: one such sample would poison the mix (and the
        // limiter). That copy's whole block becomes silence instead.
        bool bad = false;
        for (int i = 0; i < pluginSamples && ! bad; ++i)
            bad = ! std::isfinite (c.left[static_cast<std::size_t> (i)]) || ! std::isfinite (c.right[static_cast<std::size_t> (i)]);
        if (bad)
        {
            badBlock = true;
            std::fill (c.left.begin(), c.left.begin() + pluginSamples, 0.0f);
            std::fill (c.right.begin(), c.right.begin() + pluginSamples, 0.0f);
        }
    }
    float lowestGain = 1.0f;

    const float* micLeft = numInputs > 0 && input != nullptr ? input[0] : nullptr;
    const float* micRight = numInputs > 1 && input != nullptr && input[1] != nullptr ? input[1] : micLeft;
    const float inputTarget = micLeft != nullptr && inputOn.load() && ! isMuted ? inputLevel.load() : 0.0f;
    const float inputReverbNow = inputReverb.load();
    float heard = 0.0f;

    // Effects for this block: the delay follows the tempo, the duck its release.
    masterFilter.setAmount (filterKnob.load (std::memory_order_relaxed));
    if (song != nullptr)
    {
        const double samplesPerStep = sampleRate * 60.0 / (song->bpm * commands::stepsPerBeat);
        delay.setTime (song->effects.delaySteps * samplesPerStep);
        delay.setFeedback (song->effects.delayFeedback);
        reverb.setSize (song->effects.reverbSize);
        duckAttack = std::max (1.0, 0.002 * sampleRate);
        duckRelease = std::max (1.0, song->effects.duckSteps * samplesPerStep);
        if (throwWanted)
            sendsActive = true;  // an echo throw starts the delay even when no track sends
        if (inputReverbNow > 0.0f && (inputTarget > 0.0f || inputGain > 0.0f))
            sendsActive = true;
        if (sendsActive && effectsReady)
        {
            // After the last send stops: long enough for the reverb, and for the delay's repeats to fall below -80 dB.
            const double fb = std::max (0.01, static_cast<double> (song->effects.delayFeedback));
            const double repeats = std::ceil (std::log (1.0e-4) / std::log (fb));
            effectsTail = static_cast<std::int64_t> (std::min (60.0 * sampleRate, std::max (8.0 * sampleRate, repeats * song->effects.delaySteps * samplesPerStep + sampleRate)));
        }
    }
    const bool effectsOn = effectsReady && effectsTail > 0;

    for (int i = 0; i < numSamples; ++i)
    {
        if (gain < target)
            gain = std::min (target, gain + step);
        else if (gain > target)
            gain = std::max (target, gain - step);

        const float tone = gain > 0.0f ? gain * static_cast<float> (std::sin (2.0 * std::numbers::pi * phase)) : 0.0f;
        phase += increment;
        phase -= std::floor (phase);

        sampleInBlockNow = i;
        songStartedNow = false;
        if (playing)
            transportSample (song);
        if (clockOnNow)
            clockSample (song, i);

        // Song: tracks through the mixer, then the metronome, all under the song's master volume.
        songGain = songGain < songGainTarget ? std::min (songGainTarget, songGain + gainStep)
                                             : std::max (songGainTarget, songGain - gainStep);
        float left = 0.0f, right = 0.0f;
        float sends[4] = { 0.0f, 0.0f, 0.0f, 0.0f };  // reverb L, R, delay L, R
        mixTracks (left, right, i, sends);
        float voiceLeft = 0.0f, voiceRight = 0.0f;
        if (micLeft != nullptr)
        {
            const float l = micLeft[i], r = micRight[i];
            inputGain = inputGain < inputTarget ? std::min (inputTarget, inputGain + gainStep) : std::max (inputTarget, inputGain - gainStep);
            if (std::isfinite (l) && std::isfinite (r))  // a bad sample from the driver is dropped, not the whole mix
            {
                heard = std::max ({ heard, std::abs (l), std::abs (r) });
                voiceLeft = l * inputGain;
                voiceRight = r * inputGain;
                sends[0] += voiceLeft * inputReverbNow;
                sends[1] += voiceRight * inputReverbNow;
            }
        }
        // Echo throw: the whole mix into the delay while held (ramped, so it never clicks).
        {
            const float throwTarget = throwWanted && effectsOn ? 1.0f : 0.0f;
            if (throwGain != throwTarget)
                throwGain = throwTarget > throwGain ? std::min (throwTarget, throwGain + gainStep) : std::max (throwTarget, throwGain - gainStep);
            if (throwGain > 0.0f)
            {
                sends[2] += (left + voiceLeft) * throwGain;
                sends[3] += (right + voiceRight) * throwGain;
                sendsActive = true;
            }
        }
        if (effectsOn)
            applyEffects (left, right, sends);
        masterFilter.process (left, right);
        if (repeatWanted || repeatEngaged)
            beatRepeatSample (left, right, song);
        else if (! historyLeft.empty())
        {
            historyLeft[historyPos] = left;  // keep the history going, ready for the next repeat
            historyRight[historyPos] = right;
            historyPos = historyPos + 1 == historyLeft.size() ? 0 : historyPos + 1;
        }
        float click = 0.0f;
        if (clickRemaining > 0)
        {
            click = metronomeLevel * clickAmplitude * static_cast<float> (std::cos (2.0 * std::numbers::pi * clickPhase));
            if (! cueOn)  // with a cue the click goes there, never to the PA
            {
                left += click;
                right += click;
            }
            clickPhase += clickIncrement;
            clickPhase -= std::floor (clickPhase);
            clickAmplitude *= clickDecay;
            --clickRemaining;
        }
        left = left * songGain + voiceLeft + tone;
        right = right * songGain + voiceRight + tone;
        if (previewAudio != nullptr && previewPos < previewAudio->length())
        {
            const auto k = static_cast<std::size_t> (previewPos++);
            const float a = previewAudio->left[k] * previewLevel;
            left += a;
            right += previewAudio->isStereo() ? previewAudio->right[k] * previewLevel : a;
        }
        if (! synthMapped && i < pluginSamples)
        {
            left += copies[0].left[static_cast<std::size_t> (i)];  // no synth track: the keys' plugin plays as it is, outside the song's mixer
            right += copies[0].right[static_cast<std::size_t> (i)];
        }

        // The last stage before the PANIC fade: nothing louder than -1 dBFS, nothing that isn't a number.
        if (! std::isfinite (left) || ! std::isfinite (right))
        {
            left = right = 0.0f;
            badBlock = true;
        }
        limiter.process (left, right);
        lowestGain = std::min (lowestGain, limiter.currentGain());

        if (numChannels == 1)
        {
            if (output[0] != nullptr)
                output[0][i] = 0.5f * (left + right);
        }
        else
        {
            for (int ch = 0; ch < numChannels; ++ch)
                if (output[ch] != nullptr)  // the driver may pass null for inactive channels
                    output[ch][i] = (ch % 2 == 0) ? left : right;
            if (cueOn)
            {
                float cueLeft = left * cueSong + click * cueClick;
                float cueRight = right * cueSong + click * cueClick;
                cueLimiter.process (cueLeft, cueRight);
                if (output[cueAt] != nullptr)
                    output[cueAt][i] = cueLeft;
                if (output[cueAt + 1] != nullptr)
                    output[cueAt + 1][i] = cueRight;
            }
        }
    }

    if (micLeft == nullptr)
        inputGain = 0.0f;
    if (heard > inputPeak.load (std::memory_order_relaxed))
        inputPeak.store (heard, std::memory_order_relaxed);
    if (gain == 0.0f)
        phase = 0.0;  // reset so the next tone starts cleanly
    if (effectsOn && ! sendsActive)
    {
        effectsTail -= numSamples;
        if (effectsTail <= 0)
        {
            effectsTail = 0;
            reverb.clear();  // silent by now: start the next send from exact silence
            delay.clear();
        }
    }
    effectsRunningNow.store (effectsOn, std::memory_order_relaxed);
    repeatingNow.store (repeatEngaged, std::memory_order_relaxed);

    limiterGainBits.store (std::bit_cast<std::uint32_t> (limiter.currentGain()), std::memory_order_relaxed);
    if (lowestGain < std::bit_cast<float> (limiterLowestBits.load (std::memory_order_relaxed)))
        limiterLowestBits.store (std::bit_cast<std::uint32_t> (lowestGain), std::memory_order_relaxed);
    if (badBlock)
        badBlockCount.fetch_add (1, std::memory_order_relaxed);

    playingNow.store (playing, std::memory_order_relaxed);
    countingInNow.store (playing && songBar < 1, std::memory_order_relaxed);
    positionBits.store (toBits (playing ? songPosition (recordLatency.load()) : 0.0), std::memory_order_relaxed);
    beatInBarBits.store (toBits (playing ? static_cast<double> (tick) / static_cast<double> (ticksPerBeat) : 0.0), std::memory_order_relaxed);

    // A launch is taken here, before the lookahead, so the synth notes and the transport agree on
    // where it lands.
    if (playing)
        takeLaunchRequest();
    takeCellRequests();
    publishSectionState();

    // The next block's pattern notes go with this block's request (see the class comment).
    if (playing)
        scheduleSynth (song, numSamples);
    for (auto& c : copies)
        if (c.slot != nullptr)
            c.slot->pushRequest (numSamples);
    sampleClock += numSamples;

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

    // The show recording: exactly what the main outputs carry, after the limiter and the fade.
    if (auto* ring = recordRing.load (std::memory_order_relaxed); ring != nullptr && output[0] != nullptr)
        ring->push (output[0], numChannels > 1 ? output[1] : nullptr, numSamples);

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

namespace
{
    std::uint64_t hashId (const std::string& id) noexcept  // FNV-1a: reads the string, never allocates
    {
        std::uint64_t h = 1469598103934665603ULL;
        for (unsigned char c : id)
            h = (h ^ c) * 1099511628211ULL;
        return h == 0 ? 1 : h;
    }
}

void Engine::stopTransport() noexcept
{
    if (clockStartSent)
    {
        clockStartSent = false;
        if (clockOnNow)
            pushClock (0xFC, sampleInBlockNow);
    }
    lastClockPulse = -1;
    cells = {};  // each Play starts the song as written
    cellLaunches = {};
    stopAtEnd.store (false, std::memory_order_relaxed);
    stopAtEndNow = false;
    if (playing)
        releaseSynthNotes();
    playing = false;
    clickRemaining = 0;
    stopClips (true);
}

void Engine::takeLaunchRequest() noexcept
{
    const auto seq = launchSeq.load();
    if (seq == seenLaunchSeq)
        return;
    seenLaunchSeq = seq;
    pendingKey = launchKey.load();
    pendingNextBar = launchNextBar.load();
}

PendingLaunch Engine::pendingLaunch (const commands::Song* song) const noexcept
{
    PendingLaunch p;
    if (song != nullptr && pendingKey != 0)
    {
        p.section = findSection (*song, pendingKey);
        p.atNextBar = pendingNextBar;
    }
    return p;
}

void Engine::usedLaunch (const PendingLaunch& after) noexcept
{
    if (after.section < 0)
        pendingKey = 0;  // it fired (or its section went away)
}

void Engine::findPlayingSection (const commands::Song* song) noexcept
{
    // After an edit, the playing section may have moved, been renamed... or removed: find it by id,
    // or fall back to the first.
    if (song == nullptr || song->sections.empty())
        return;
    const int found = playingKey != 0 ? findSection (*song, playingKey) : -1;
    position.section = found >= 0 ? found : 0;
    position.bar = std::clamp (position.bar, 1, song->sections[static_cast<std::size_t> (position.section)].bars);
    playingKey = sectionKey (song->sections[static_cast<std::size_t> (position.section)].id);
}

void Engine::takeCellRequests() noexcept
{
    CellRequest r;
    while (cellRequests.pop (r))
    {
        const int slot = slotOf (r.track);
        if (slot >= 0)
            cellLaunches[static_cast<std::size_t> (slot)] = { true, r.key, r.stop, r.atNextBar };
    }
}

int Engine::slotOf (std::uint64_t idHash) const noexcept
{
    for (std::size_t j = 0; j < trackStates.size(); ++j)
        if (trackStates[j].used && trackStates[j].idHash == idHash)
            return static_cast<int> (j);
    return -1;
}

void Engine::publishCells (const commands::Song* song) noexcept
{
    for (int i = 0; i < maxTracks; ++i)
    {
        const auto at = static_cast<std::size_t> (i);
        std::uint64_t playingCell = 0, waitingCell = 0;
        std::uint8_t flags = 0;
        if (song != nullptr && i < mappedTracks && song == mappedSong && ! song->sections.empty())
        {
            const auto slot = static_cast<std::size_t> (trackSlot[at]);
            const auto& cell = cells[slot];
            const auto& launch = cellLaunches[slot];
            if (cell.stopped)
                flags |= 1;
            if (cell.key != 0 && ! cell.stopped)
                flags |= 2;
            if (launch.pending)
            {
                flags |= 4;
                if (launch.stop)
                    flags |= 8;
                waitingCell = launch.key;
            }
            if (playing && songBar >= 1 && ! cell.stopped)
            {
                const auto play = cellPlay (*song, cell, position);
                playingCell = sectionKey (song->sections[static_cast<std::size_t> (play.section)].id);
            }
        }
        cellPlayingNow[at].store (playingCell, std::memory_order_relaxed);
        cellWaitingNow[at].store (waitingCell, std::memory_order_relaxed);
        cellFlagsNow[at].store (flags, std::memory_order_relaxed);
    }
}

void Engine::publishSectionState() noexcept
{
    const auto* song = songExchange.get();
    if (! playing && song != nullptr && ! song->sections.empty())
    {
        // Stopped: show where Play would start.
        auto launch = pendingLaunch (song);
        const auto start = startPosition (*song, launch, followOrder.load());
        playingKeyNow.store (sectionKey (song->sections[static_cast<std::size_t> (start.section)].id), std::memory_order_relaxed);
        launchedKeyNow.store (0, std::memory_order_relaxed);
        sectionBarNow.store (0, std::memory_order_relaxed);
        orderPosNow.store (start.orderPos, std::memory_order_relaxed);
        publishCells (song);
        return;
    }
    playingKeyNow.store (playingKey, std::memory_order_relaxed);
    launchedKeyNow.store (pendingKey, std::memory_order_relaxed);
    publishCells (song);
    sectionBarNow.store (songBar >= 1 ? position.bar : 0, std::memory_order_relaxed);
    orderPosNow.store (position.orderPos, std::memory_order_relaxed);
}

void Engine::mapTracks (const commands::Song* song) noexcept
{
    const bool first = mappedSong == nullptr;
    mappedSong = song;
    mappedTracks = song == nullptr ? 0 : static_cast<int> (std::min<std::size_t> (song->tracks.size(), maxTracks));

    // 1. Keep the state of tracks that are still there (matched by id), wherever they moved.
    std::array<bool, maxTracks> kept {};
    std::array<bool, maxTracks> matched {};
    for (int i = 0; i < mappedTracks; ++i)
    {
        const auto h = hashId (song->tracks[static_cast<std::size_t> (i)].id);
        for (std::size_t j = 0; j < trackStates.size(); ++j)
            if (trackStates[j].used && ! kept[j] && trackStates[j].idHash == h)
            {
                kept[j] = true;
                matched[static_cast<std::size_t> (i)] = true;
                trackSlot[static_cast<std::size_t> (i)] = static_cast<int> (j);
                break;
            }
    }
    // 2. Free the state of tracks that have gone.
    for (std::size_t j = 0; j < trackStates.size(); ++j)
        if (trackStates[j].used && ! kept[j])
        {
            trackStates[j].used = false;
            trackStates[j].voice.stop();
            trackStates[j].samples.stop();
            trackStates[j].clip = {};
            trackStates[j].fading = {};
        }
    // 3. New tracks take free state.
    for (int i = 0; i < mappedTracks; ++i)
    {
        if (matched[static_cast<std::size_t> (i)])
            continue;
        for (std::size_t j = 0; j < trackStates.size(); ++j)
            if (! trackStates[j].used)
            {
                auto& t = trackStates[j];
                t.used = true;
                t.idHash = hashId (song->tracks[static_cast<std::size_t> (i)].id);
                t.voice.stop();
                t.samples.stop();
                t.clip = {};
                t.fading = {};
                trackSlot[static_cast<std::size_t> (i)] = static_cast<int> (j);
                break;
            }
    }

    // 4. Mixer targets: volume, equal-power pan, mute and solo.
    bool anySolo = false;
    for (int i = 0; i < mappedTracks; ++i)
        anySolo = anySolo || song->tracks[static_cast<std::size_t> (i)].solo;
    std::array<bool, commands::maxSynthTracks> copyAudible {};
    int synthsSeen = 0;
    for (int i = 0; i < mappedTracks; ++i)
    {
        const auto& track = song->tracks[static_cast<std::size_t> (i)];
        auto& t = trackStates[static_cast<std::size_t> (trackSlot[static_cast<std::size_t> (i)])];
        const bool audible = ! track.mute && (! anySolo || track.solo);
        const float g = audible ? track.volume : 0.0f;
        t.audioTrack = track.type == commands::TrackType::audio;
        t.synthTrack = track.type == commands::TrackType::synth;
        t.synthCopy = -1;
        if (t.synthTrack && synthsSeen < commands::maxSynthTracks)
        {
            t.synthCopy = synthsSeen++;
            copyAudible[static_cast<std::size_t> (t.synthCopy)] = audible;
        }
        if (t.synthTrack)
        {
            // The plugin is stereo: pan works as balance, as for audio.
            t.targetL = g * std::min (1.0f, 1.0f - track.pan);
            t.targetR = g * std::min (1.0f, 1.0f + track.pan);
            t.clip = {};
            t.fading = {};
            t.voice.stop();
            t.samples.stop();
        }
        else if (t.audioTrack)
        {
            // Audio is usually stereo already: pan works as balance, unity in both channels at centre.
            t.targetL = g * std::min (1.0f, 1.0f - track.pan);
            t.targetR = g * std::min (1.0f, 1.0f + track.pan);

            // A clip that was edited away (removed, or its file changed) fades out.
            const auto& clips = partIn (track, cellPlay (*song, cells[static_cast<std::size_t> (trackSlot[static_cast<std::size_t> (i)])], position).section).clips;
            const auto stillThere = [&clips, song] (ClipVoice& v) {
                for (const auto& c : clips)
                    if (c.bar == v.clipBar && clipFileHash (c.file) == v.fileHash)
                    {
                        const auto r = commands::clipRender (c, *song);  // the tempo or key may have moved
                        v.renderHash = clipRenderHash (v.fileHash, r.speed, r.semitones);
                        return true;
                    }
                return false;
            };
            if (t.clip.active && ! stillThere (t.clip))
            {
                t.fading = t.clip;
                t.fading.target = 0.0f;
                t.clip.active = false;
            }
        }
        else
        {
            const double angle = (static_cast<double> (track.pan) + 1.0) * std::numbers::pi / 4.0;
            t.targetL = g * static_cast<float> (std::cos (angle));
            t.targetR = g * static_cast<float> (std::sin (angle));
            t.clip = {};
            t.fading = {};
        }
        t.reverbTarget = track.reverb;
        t.delayTarget = track.delay;
        t.duckTarget = track.duck;
        t.kickSource = audible && track.type == commands::TrackType::drum && track.instrument == commands::Instrument::kick;
        sendsActive = sendsActive || t.reverbTarget > 0.0f || t.delayTarget > 0.0f;  // start the effects in this block
        if (! matched[static_cast<std::size_t> (i)])
        {
            t.gainL = t.targetL;  // a new track is silent anyway: start at its level, don't fade in
            t.gainR = t.targetR;
            t.reverbSend = t.reverbTarget;
            t.delaySend = t.delayTarget;
            t.duck = t.duckTarget;
        }
    }

    // A synth track gone, muted or soloed out: its copy's held pattern notes end now.
    synthMapped = synthsSeen > 0;
    for (std::size_t k = 0; k < copies.size(); ++k)
        if (! copyAudible[k])
            releaseCopyNotes (copies[k]);

    songGainTarget = song != nullptr ? song->masterVolume : 0.0f;
    if (first)
        songGain = songGainTarget;
    findPlayingSection (song);
    resolveClipAudio();
}

void Engine::resolveClipAudio() noexcept
{
    mappedBank = bankExchange.get();
    const ClipBank* bank = mappedBank != nullptr && mappedBank->sampleRate == sampleRate ? mappedBank : nullptr;
    for (auto& t : trackStates)
    {
        if (! t.used)
            continue;
        if (t.clip.active)
        {
            const auto* audio = bank != nullptr ? bank->find (t.clip.renderHash, t.clip.fileHash) : nullptr;
            if (audio != t.clip.audio)
            {
                // The same file at another speed: carry on from the same place in the music.
                if (audio != nullptr && t.clip.length > 0 && audio->length() != t.clip.length)
                    t.clip.pos = static_cast<std::int64_t> (static_cast<double> (t.clip.pos) * static_cast<double> (audio->length()) / static_cast<double> (t.clip.length));
                t.clip.audio = audio;
                t.clip.length = audio != nullptr ? audio->length() : 0;
                if (t.clip.pos > 0)
                {
                    t.clip.level = 0.0f;  // joining mid-clip: fade in where it should be
                    t.clip.target = 1.0f;
                }
            }
        }
        if (t.fading.active)
        {
            const auto* audio = bank != nullptr ? bank->find (t.fading.renderHash, t.fading.fileHash) : nullptr;
            if (audio != t.fading.audio)
                t.fading = {};  // nothing sensible to fade out: drop it
        }
    }
}

void Engine::stopClips (bool fade) noexcept
{
    for (auto& t : trackStates)
    {
        if (fade && t.clip.active && t.clip.audio != nullptr)
        {
            t.fading = t.clip;
            t.fading.target = 0.0f;
        }
        else if (! fade)
        {
            t.fading = {};
        }
        t.clip = {};
    }
}

void Engine::startClips (const commands::Song& song) noexcept
{
    const ClipBank* bank = mappedBank != nullptr && mappedBank->sampleRate == sampleRate ? mappedBank : nullptr;
    for (int i = 0; i < mappedTracks; ++i)
    {
        const auto& track = song.tracks[static_cast<std::size_t> (i)];
        if (track.type != commands::TrackType::audio)
            continue;
        // The clip in charge at this bar is the last one starting at or before it (clips are sorted).
        // Clip bars count from the section's start (the track's own cell's section, phase 18).
        const int slot = trackSlot[static_cast<std::size_t> (i)];
        auto& t = trackStates[static_cast<std::size_t> (slot)];
        const auto play = cellPlay (song, cells[static_cast<std::size_t> (slot)], position);
        if (play.stopped)
        {
            if (t.clip.active)
            {
                t.fading = t.clip;  // stopped from the grid: fade out
                t.fading.target = 0.0f;
                t.clip.active = false;
            }
            continue;
        }
        const int bar = play.bar;
        const int runBar = play.runBar;
        const commands::Clip* current = nullptr;
        for (const auto& c : partIn (track, play.section).clips)
            if (c.bar <= bar)
                current = &c;
        if (bar == 1 && runBar == 0 && t.clip.active && (current == nullptr || current->bar != 1))
        {
            // Another section starts, with no clip of its own here: the clip from before fades out.
            t.fading = t.clip;
            t.fading.target = 0.0f;
            t.clip.active = false;
        }
        if (current == nullptr)
            continue;
        // A looping clip restarts every loopBars from its start bar, on every pass of the section;
        // a clip played once plays once each time the section starts (not again as it loops).
        const bool starts = current->loopBars > 0 ? (bar - current->bar) % current->loopBars == 0
                                                  : current->bar == bar && runBar == bar - 1;
        if (! starts)
            continue;

        if (t.clip.active && t.clip.audio != nullptr && t.clip.pos < t.clip.audio->length())
        {
            t.fading = t.clip;  // cut off the clip before, with a short fade
            t.fading.target = 0.0f;
        }
        t.clip.active = true;
        t.clip.fileHash = clipFileHash (current->file);
        const auto render = commands::clipRender (*current, song);
        t.clip.renderHash = clipRenderHash (t.clip.fileHash, render.speed, render.semitones);
        t.clip.clipBar = current->bar;
        t.clip.pos = 0;
        t.clip.audio = bank != nullptr ? bank->find (t.clip.renderHash, t.clip.fileHash) : nullptr;
        t.clip.length = t.clip.audio != nullptr ? t.clip.audio->length() : 0;
        t.clip.level = 1.0f;
        t.clip.target = 1.0f;
    }
}

void Engine::applyEffects (float& left, float& right, const float* sends) noexcept
{
    float wetL = 0.0f, wetR = 0.0f, echoL = 0.0f, echoR = 0.0f;
    reverb.process (sends[0], sends[1], wetL, wetR);
    delay.process (sends[2], sends[3], echoL, echoR);
    left += wetL + echoL;
    right += wetR + echoR;
}

void Engine::mixTracks (float& left, float& right, int sample, float* sends) noexcept
{
    const auto approach = [this] (float& g, float target) {
        g = g < target ? std::min (target, g + gainStep) : std::max (target, g - gainStep);
    };
    // The duck: a quick dip on each kick, swelling back over the release.
    if (duckAge >= 0)
    {
        const double age = static_cast<double> (duckAge++);
        if (age < duckAttack)
            duckEnv = static_cast<float> (age / duckAttack);
        else if (age < duckAttack + duckRelease)
        {
            const double rest = 1.0 - (age - duckAttack) / duckRelease;
            duckEnv = static_cast<float> (rest * rest);
        }
        else
        {
            duckEnv = 0.0f;
            duckAge = -1;
        }
    }
    bool sending = false;
    const auto out = [&] (TrackState& t, float l, float r) {
        if (t.duck != 0.0f || t.duckTarget != 0.0f)
        {
            approach (t.duck, t.duckTarget);
            const float g = 1.0f - t.duck * duckEnv;
            l *= g;
            r *= g;
        }
        left += l;
        right += r;
        if (t.reverbSend != 0.0f || t.reverbTarget != 0.0f || t.delaySend != 0.0f || t.delayTarget != 0.0f)
        {
            approach (t.reverbSend, t.reverbTarget);
            approach (t.delaySend, t.delayTarget);
            sends[0] += l * t.reverbSend;
            sends[1] += r * t.reverbSend;
            sends[2] += l * t.delaySend;
            sends[3] += r * t.delaySend;
            sending = true;
        }
    };
    for (int i = 0; i < mappedTracks; ++i)
    {
        auto& t = trackStates[static_cast<std::size_t> (trackSlot[static_cast<std::size_t> (i)])];
        approach (t.gainL, t.targetL);
        approach (t.gainR, t.targetR);
        if (t.synthTrack)
        {
            if (t.synthCopy >= 0 && sample < pluginSamplesNow)
            {
                const auto& c = copies[static_cast<std::size_t> (t.synthCopy)];
                out (t, c.left[static_cast<std::size_t> (sample)] * t.gainL, c.right[static_cast<std::size_t> (sample)] * t.gainR);
            }
            else
                out (t, 0.0f, 0.0f);  // still smooths its gains and sends
            continue;
        }
        if (! t.audioTrack)
        {
            const float s = t.voice.next();
            float sl = s, sr = s;
            t.samples.next (sl, sr);
            out (t, sl * t.gainL, sr * t.gainR);
            continue;
        }
        float l = 0.0f, r = 0.0f;
        for (auto* v : { &t.clip, &t.fading })
        {
            if (! v->active)
                continue;
            if (v->audio != nullptr)
            {
                if (v->pos >= v->audio->length())
                {
                    v->active = false;  // the clip has finished
                    continue;
                }
                approach (v->level, v->target);
                const auto idx = static_cast<std::size_t> (v->pos);
                const float a = v->audio->left[idx];
                const float b = v->audio->isStereo() ? v->audio->right[idx] : a;
                l += a * v->level;
                r += b * v->level;
                if (v->level == 0.0f && v->target == 0.0f)
                    v->active = false;  // faded out
            }
            else if (v->target == 0.0f)
            {
                v->active = false;
                continue;
            }
            ++v->pos;
        }
        out (t, l * t.gainL, r * t.gainR);
    }
    sendsActive = sending;
}

void Engine::startBar() noexcept
{
    lastBeat = -1;
    lastStep = -1;
    barsPassed.fetch_add (1, std::memory_order_relaxed);
}

void Engine::transportSample (const commands::Song*& song) noexcept
{
    const std::int64_t barTicks = commands::beatsPerBar * ticksPerBeat;
    if (barStartPending || tick >= barTicks)
    {
        const bool starting = barStartPending;
        const int previousBar = songBar;
        songBar = barStartPending ? (countInPending ? 0 : 1) : songBar + 1;
        if (songBar == 1 && (barStartPending || previousBar == 0))
            songStartedNow = true;
        countInPending = false;
        currentBarNow.store (songBar, std::memory_order_relaxed);
        tick = barStartPending ? 0 : tick - barTicks;  // keep the remainder: no drift
        barStartPending = false;
        songExchange.applyPendingBar();  // queued edits land on this exact sample
        song = songExchange.get();
        if (song != mappedSong)
            mapTracks (song);
        if (song != nullptr && ! song->sections.empty())
        {
            auto launch = pendingLaunch (song);
            const bool hadLaunch = launch.section >= 0;
            if (! starting && previousBar >= 1 && stopAtEndNow
                && position.bar >= song->sections[static_cast<std::size_t> (std::clamp (position.section, 0, static_cast<int> (song->sections.size()) - 1))].bars)
            {
                // Asked to stop at the section's end (Next song in a setlist): stop on this bar line.
                position = {};
                sectionEndStopCount.fetch_add (1, std::memory_order_relaxed);
                stopTransport();
                return;
            }
            if (! starting && previousBar >= 1)  // (play set the start; the count-in's end isn't a move)
                position = nextBar (*song, position, launch, followOrder.load());
            const bool sectionLaunched = hadLaunch && launch.section < 0 && ! starting && previousBar >= 1;
            usedLaunch (launch);
            if (songBar >= 1)
                cellsAtBarLine (*song, cells.data(), cellLaunches.data(), maxTracks, position, sectionLaunched, starting || previousBar == 0);
            playingKey = sectionKey (song->sections[static_cast<std::size_t> (position.section)].id);
            if (position.stop)
            {
                // The song order ended: stop on this bar line.
                position = {};
                stopTransport();
                return;
            }
        }
        startBar();
        if (song != nullptr && songBar >= 1)  // nothing but clicks in the count-in
            startClips (*song);
    }

    const auto beat = tick / ticksPerBeat;
    if (beat != lastBeat)
    {
        lastBeat = beat;
        if (songBar < 1 || (song != nullptr && song->metronome))
        {
            clickRemaining = clickLength;
            clickPhase = 0.0;
            clickIncrement = (beat == 0 ? 1760.0 : 880.0) / sampleRate;  // accent the downbeat
            clickAmplitude = 1.0f;
        }
    }

    const auto step = stepAt (tick, ticksPerBeat, song);
    if (step != lastStep)
    {
        lastStep = step;
        if (song != nullptr && songBar >= 1)
            for (int i = 0; i < mappedTracks; ++i)
            {
                const auto& track = song->tracks[static_cast<std::size_t> (i)];
                if (track.type != commands::TrackType::drum)
                    continue;
                const int slot = trackSlot[static_cast<std::size_t> (i)];
                const auto play = cellPlay (*song, cells[static_cast<std::size_t> (slot)], position);
                if (play.stopped)
                    continue;
                const auto& part = partIn (track, play.section);
                const auto partStep = ((play.bar - 1) % part.bars) * commands::stepsPerBar + step;
                if (part.steps[static_cast<std::size_t> (partStep)])
                    triggerDrum (track, trackStates[static_cast<std::size_t> (trackSlot[static_cast<std::size_t> (i)])], part.levels[static_cast<std::size_t> (partStep)]);
            }
    }

    const double bpm = song != nullptr ? song->bpm : 120.0;
    tick += std::llround (bpm * 100.0);
}

void Engine::pushClock (std::uint8_t status, int sampleInBlock) noexcept
{
    ClockEvent e;
    e.status = status;
    e.sample = sampleClock + sampleInBlock;
    e.nanos = std::max (lastClockNanos, blockNanos + static_cast<std::int64_t> (static_cast<double> (sampleInBlock) * 1.0e9 / sampleRate));
    lastClockNanos = e.nanos;  // never out of order, even after a jump
    if (! clockEvents.push (e))
        clockDroppedCount.fetch_add (1, std::memory_order_relaxed);
}

void Engine::clockSample (const commands::Song* song, int sampleInBlock) noexcept
{
    if (playing)
    {
        // Locked to the transport: a pulse on every 24th of a beat, the first on bar 1's downbeat.
        if (songStartedNow)
        {
            pushClock (0xFA, sampleInBlock);  // Start, just before bar 1's first clock
            clockStartSent = true;
        }
        // tick has already moved on to the next sample: this sample's is one step back.
        const std::int64_t pulse = (tick - std::llround ((song != nullptr ? song->bpm : 120.0) * 100.0)) / (ticksPerBeat / 24);
        if (pulse != lastClockPulse)
        {
            lastClockPulse = pulse;
            pushClock (0xF8, sampleInBlock);
            freeClockPhase = 1.0;
        }
        // Count down to the next pulse too, so after a stop the free-running clock carries on evenly.
        freeClockPhase -= (song != nullptr ? song->bpm : 120.0) * 24.0 / 60.0 / sampleRate;
        return;
    }
    // Stopped: keep the tempo going so connected gear stays locked.
    const double bpm = song != nullptr ? song->bpm : 120.0;
    if (freeClockPhase <= 0.0)
    {
        pushClock (0xF8, sampleInBlock);
        freeClockPhase += 1.0;
    }
    freeClockPhase -= bpm * 24.0 / 60.0 / sampleRate;
}

void Engine::beatRepeatSample (float& left, float& right, const commands::Song* song) noexcept
{
    const std::size_t size = historyLeft.size();
    if (size == 0)
        return;
    const float liveLeft = left, liveRight = right;
    const std::int64_t tickHere = tick - std::llround ((song != nullptr ? song->bpm : 120.0) * 100.0);  // this sample's tick

    // Start on the next line of the repeat's length, repeating what just played.
    if (repeatWantedNow && ! repeatEngaged && playing && songBar >= 1)
    {
        const std::int64_t gridTicks = ticksPerBeat * repeatThirtySecondsNow / 8;
        const std::int64_t grid = tickHere / gridTicks;
        if (lastRepeatGrid >= 0 && grid != lastRepeatGrid)
        {
            const double bpm = song != nullptr ? song->bpm : 120.0;
            repeatSamples = std::clamp<std::size_t> (static_cast<std::size_t> (std::llround (sampleRate * 60.0 / bpm * repeatThirtySecondsNow / 8.0)), 1, size - 1);
            repeatStart = (historyPos + size - repeatSamples) % size;
            repeatPos = 0;
            repeatEngaged = true;
        }
        lastRepeatGrid = grid;
    }
    else if (! repeatEngaged)
        lastRepeatGrid = playing ? tickHere / (ticksPerBeat * repeatThirtySecondsNow / 8) : -1;

    if (repeatEngaged)
    {
        const bool on = repeatWantedNow && playing;
        const float target = on ? 1.0f : 0.0f;
        repeatMix = target > repeatMix ? std::min (target, repeatMix + gainStep) : std::max (target, repeatMix - gainStep);
        // A short fade at each end of the slice, so the loop's seam doesn't click.
        const auto fade = static_cast<std::size_t> (fadeSamples);
        const std::size_t fromEnd = repeatSamples - repeatPos;
        float seam = 1.0f;
        if (repeatSamples > 4 * fade)
            seam = std::min ({ 1.0f, static_cast<float> (repeatPos) / static_cast<float> (fade), static_cast<float> (fromEnd) / static_cast<float> (fade) });
        const std::size_t at = (repeatStart + repeatPos) % size;
        const float g = repeatMix * seam;
        left = liveLeft * (1.0f - repeatMix) + historyLeft[at] * g;
        right = liveRight * (1.0f - repeatMix) + historyRight[at] * g;
        repeatPos = repeatPos + 1 == repeatSamples ? 0 : repeatPos + 1;
        if (! on && repeatMix == 0.0f)
        {
            repeatEngaged = false;
            left = liveLeft;
            right = liveRight;
        }
    }
    // The song carries on underneath: the history keeps the live mix.
    historyLeft[historyPos] = liveLeft;
    historyRight[historyPos] = liveRight;
    historyPos = historyPos + 1 == size ? 0 : historyPos + 1;
}

void Engine::triggerDrum (const commands::Track& track, TrackState& t, int stepLevel) noexcept
{
    // Squared, as most instruments take velocity: soft is about -10 dB, an accent +4 dB.
    const float v = static_cast<float> (stepLevel) / static_cast<float> (commands::normalLevel);
    const float level = v * v;
    if (t.kickSource)
        duckAge = 0;  // the duck starts on the kick's own sample
    // A loaded sample plays instead of the built-in sound; until it loads (or if its file is
    // missing) the built-in sound plays, so the track never goes silent.
    const ClipBank* bank = mappedBank != nullptr && mappedBank->sampleRate == sampleRate ? mappedBank : nullptr;
    const DecodedAudio* audio = bank != nullptr && ! track.sample.empty() ? bank->find (clipFileHash (track.sample)) : nullptr;
    if (audio != nullptr)
    {
        t.voice.stop();
        t.samples.trigger (audio, level);
    }
    else
    {
        t.samples.cutOff();
        t.voice.trigger (track.instrument, level);
    }
}

// --- The synth track's pattern notes ---------------------------------------------------------

void Engine::scheduleSynth (const commands::Song* song, int numSamples) noexcept
{
    if (std::none_of (copies.begin(), copies.end(), [] (const SynthCopy& c) { return c.slot != nullptr; }))
        return;
    const std::int64_t windowStart = sampleClock + numSamples;  // the next block, assumed the same size
    const auto absoluteStep = [] (int bar, std::int64_t stepInBar) { return static_cast<std::int64_t> (bar - 1) * commands::stepsPerBar + stepInBar; };

    // A step the transport reached in this block whose notes weren't sent yet (play was just
    // pressed, or a tempo change moved a step boundary): send it now, at the next block's start.
    releaseSynthNotesDue (windowStart, 0);
    if (lastStep >= 0 && songBar >= 1 && absoluteStep (songBar, lastStep) > lastSynthStep)
    {
        triggerSynthStep (song, position, lastStep, 0, windowStart, cells.data());
        lastSynthStep = absoluteStep (songBar, lastStep);
    }

    // Run the bar clock on through the next block, exactly as transportSample() will.
    const std::int64_t barTicks = commands::beatsPerBar * ticksPerBeat;
    std::int64_t simTick = tick;
    int simBar = songBar;
    const commands::Song* simSong = song;
    SectionPosition simPos = position;
    auto simCells = cells;
    auto simLaunches = cellLaunches;
    std::uint64_t simKey = playingKey;
    auto simLaunchKey = pendingKey;
    for (int i = 0; i < numSamples; ++i)
    {
        const std::int64_t at = windowStart + i;
        if (simTick >= barTicks)
        {
            const int previousBar = simBar;
            ++simBar;
            simTick -= barTicks;
            if (songExchange.hasPendingBar())
                simSong = songExchange.peekPendingBar();  // edits waiting for this bar line land on it
            // The section clock moves on exactly as transportSample() will move it.
            if (simSong != nullptr && ! simSong->sections.empty())
            {
                const int found = findSection (*simSong, simKey);
                simPos.section = found >= 0 ? found : 0;
                PendingLaunch launch;
                if (simLaunchKey != 0)
                    launch = { findSection (*simSong, simLaunchKey), pendingNextBar };
                if (previousBar >= 1 && stopAtEndNow && simPos.bar >= simSong->sections[static_cast<std::size_t> (simPos.section)].bars)
                    break;  // the transport stops here: nothing more to play
                const bool hadLaunch = launch.section >= 0;
                if (previousBar >= 1)
                    simPos = nextBar (*simSong, simPos, launch, followOrder.load());
                if (launch.section < 0)
                    simLaunchKey = 0;
                if (simBar >= 1)
                    cellsAtBarLine (*simSong, simCells.data(), simLaunches.data(), maxTracks, simPos, hadLaunch && launch.section < 0 && previousBar >= 1,
                                    previousBar == 0);
                simKey = sectionKey (simSong->sections[static_cast<std::size_t> (simPos.section)].id);
                if (simPos.stop)
                    break;  // the order ends here: nothing more to play
            }
        }
        releaseSynthNotesDue (at, i);
        const auto step = stepAt (simTick, ticksPerBeat, simSong);
        if (simBar >= 1 && absoluteStep (simBar, step) > lastSynthStep)
        {
            triggerSynthStep (simSong, simPos, step, i, at, simCells.data());
            lastSynthStep = absoluteStep (simBar, step);
        }
        simTick += std::llround ((simSong != nullptr ? simSong->bpm : 120.0) * 100.0);
    }
}

void Engine::triggerSynthStep (const commands::Song* song, const SectionPosition& where, std::int64_t stepInBar, int offset, std::int64_t at,
                               const TrackCell* cellSet) noexcept
{
    if (song == nullptr)
        return;
    const bool anySolo = std::any_of (song->tracks.begin(), song->tracks.end(), [] (const commands::Track& t) { return t.solo; });
    const double samplesPerStep = sampleRate * 60.0 / (song->bpm * commands::stepsPerBeat);
    int copyIndex = 0;
    for (const auto& track : song->tracks)
    {
        if (track.type != commands::TrackType::synth)
            continue;
        if (copyIndex >= commands::maxSynthTracks)
            break;
        auto& copy = copies[static_cast<std::size_t> (copyIndex++)];
        if (copy.slot == nullptr || track.mute || (anySolo && ! track.solo))
            continue;
        const int slot = slotOf (sectionKey (track.id));
        const auto play = slot >= 0 ? cellPlay (*song, cellSet[slot], where) : CellPlay { where.section, where.bar, where.runBar, false };
        if (play.stopped)
            continue;
        const auto& part = partIn (track, play.section);
        if (part.notes.empty())
            continue;
        const auto patternStep = static_cast<int> (((play.bar - 1) % part.bars) * commands::stepsPerBar + stepInBar);
        for (const auto& n : part.notes)
        {
            if (n.step < patternStep)
                continue;
            if (n.step > patternStep)
                break;  // notes are sorted by step
            const auto sounding = static_cast<std::uint8_t> (std::clamp (n.key + song->transpose, 0, 127));
            const auto key = static_cast<std::size_t> (sounding);
            if (copy.offAt[key] >= 0)  // the same key still held from an earlier note: end it first
            {
                const std::uint8_t off[] = { static_cast<std::uint8_t> (0x80 | synthChannel), sounding, 0 };
                copy.slot->queueMidi (off, 3, offset);
            }
            const std::uint8_t on[] = { static_cast<std::uint8_t> (0x90 | synthChannel), sounding,
                                        static_cast<std::uint8_t> (n.velocity) };
            copy.slot->queueMidi (on, 3, offset);
            copy.offAt[key] = at + std::max<std::int64_t> (1, std::llround (n.length * samplesPerStep));
            if (copy.nextOff < 0 || copy.offAt[key] < copy.nextOff)
                copy.nextOff = copy.offAt[key];
        }
    }
}

void Engine::releaseSynthNotesDue (std::int64_t at, int offset) noexcept
{
    for (auto& c : copies)
        releaseCopyNotesDue (c, at, offset);
}

void Engine::releaseCopyNotesDue (SynthCopy& copy, std::int64_t at, int offset) noexcept
{
    if (copy.nextOff < 0 || at < copy.nextOff)
        return;
    copy.nextOff = -1;
    for (std::size_t key = 0; key < copy.offAt.size(); ++key)
    {
        if (copy.offAt[key] < 0)
            continue;
        if (copy.offAt[key] <= at)
        {
            const std::uint8_t off[] = { static_cast<std::uint8_t> (0x80 | synthChannel), static_cast<std::uint8_t> (key), 0 };
            if (copy.slot != nullptr)
                copy.slot->queueMidi (off, 3, offset);
            copy.offAt[key] = -1;
        }
        else if (copy.nextOff < 0 || copy.offAt[key] < copy.nextOff)
        {
            copy.nextOff = copy.offAt[key];
        }
    }
}

void Engine::releaseSynthNotes() noexcept
{
    for (auto& c : copies)
        releaseCopyNotes (c);
}

void Engine::releaseCopyNotes (SynthCopy& copy) noexcept
{
    if (copy.nextOff < 0)
        return;
    for (auto& when : copy.offAt)
        if (when >= 0)
            when = 0;  // due now
    releaseCopyNotesDue (copy, std::numeric_limits<std::int64_t>::max(), 0);
}

double Engine::songPosition (std::int64_t latencySamples) const noexcept
{
    // Where the transport is at the start of the next sample; a bar about to start (play was just
    // pressed) counts as its first sample.
    // In the section's own time: 16ths since it started playing (bar 1 is 0); negative in the count-in.
    const int bar = barStartPending ? (countInPending ? 0 : 1) : (songBar < 1 ? 0 : position.runBar + 1);
    const double ticks = barStartPending ? 0.0 : static_cast<double> (tick);
    const auto* song = songExchange.get();
    const double ticksPerSample = std::round ((song != nullptr ? song->bpm : 120.0) * 100.0);
    const double ticksPerStep = static_cast<double> (ticksPerBeat / commands::stepsPerBeat);
    return static_cast<double> (bar - 1) * commands::stepsPerBar + (ticks - static_cast<double> (latencySamples) * ticksPerSample) / ticksPerStep;
}

double Engine::recordPosition() const noexcept
{
    return fromBits (positionBits.load (std::memory_order_relaxed));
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
    s.limiterGain = std::bit_cast<float> (limiterGainBits.load (std::memory_order_relaxed));
    s.limiterLowestGain = std::bit_cast<float> (limiterLowestBits.load (std::memory_order_relaxed));
    s.badBlocks = badBlockCount.load (std::memory_order_relaxed);
    return s;
}
}
