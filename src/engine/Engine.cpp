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
    limiter.prepare (sampleRate);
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
    effectsTail = 0;
    duckAge = -1;
    duckEnv = 0.0f;
    synthOffAt.fill (-1);
    nextSynthOff = -1;
    lastSynthStep = -1;
    sampleClock = 0;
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
        releaseSynthNotes();
        if (pluginSlot != nullptr)
            pluginSlot->queueAllNotesOff();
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
        stopClips (false);  // the master fade below silences them within this block
    }

    if (allNotesOffRequested.exchange (false) && pluginSlot != nullptr)
        pluginSlot->queueAllNotesOff();

    // MIDI input goes to the plugin, unless muted after a PANIC.
    const bool isMuted = muted.load();
    const bool stamping = playing && ! isMuted && recording.load();
    const double stampPosition = stamping ? songPosition (recordLatency.load()) : 0.0;
    midiIn.drain ([this, isMuted, stamping, stampPosition] (const MidiQueue::Message& m) {
        if (pluginSlot != nullptr && ! isMuted)
            pluginSlot->queueMidi (m.bytes, m.size, 0);
        const int kind = m.size >= 3 ? (m.bytes[0] & 0xf0) : 0;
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

    // The plugin's audio for this block (rendered from the previous block's request). It's mixed
    // below: through the synth track if the song has one, else as it is.
    const int pluginSamples = std::min (numSamples, ipc::maxBlockSize);
    std::fill (pluginLeft.begin(), pluginLeft.begin() + pluginSamples, 0.0f);
    std::fill (pluginRight.begin(), pluginRight.begin() + pluginSamples, 0.0f);
    if (pluginSlot != nullptr)
    {
        float* pluginOut[] = { pluginLeft.data(), pluginRight.data() };
        pluginSlot->pullAudio (pluginOut, 2, pluginSamples);
    }
    // A buggy plugin can output NaN or infinity: one such sample would poison the mix (and the
    // limiter). The plugin's whole block becomes silence instead.
    bool badBlock = false;
    for (int i = 0; i < pluginSamples && ! badBlock; ++i)
        badBlock = ! std::isfinite (pluginLeft[static_cast<std::size_t> (i)]) || ! std::isfinite (pluginRight[static_cast<std::size_t> (i)]);
    if (badBlock)
    {
        std::fill (pluginLeft.begin(), pluginLeft.begin() + pluginSamples, 0.0f);
        std::fill (pluginRight.begin(), pluginRight.begin() + pluginSamples, 0.0f);
    }
    float lowestGain = 1.0f;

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

        if (playing)
            transportSample (song);

        // Song: tracks through the mixer, then the metronome, all under the song's master volume.
        songGain = songGain < songGainTarget ? std::min (songGainTarget, songGain + gainStep)
                                             : std::max (songGainTarget, songGain - gainStep);
        float left = 0.0f, right = 0.0f;
        const float pluginL = i < pluginSamples ? pluginLeft[static_cast<std::size_t> (i)] : 0.0f;
        const float pluginR = i < pluginSamples ? pluginRight[static_cast<std::size_t> (i)] : 0.0f;
        float sends[4] = { 0.0f, 0.0f, 0.0f, 0.0f };  // reverb L, R, delay L, R
        mixTracks (left, right, pluginL, pluginR, sends);
        if (effectsOn)
            applyEffects (left, right, sends);
        masterFilter.process (left, right);
        if (clickRemaining > 0)
        {
            const float click = metronomeLevel * clickAmplitude * static_cast<float> (std::cos (2.0 * std::numbers::pi * clickPhase));
            left += click;
            right += click;
            clickPhase += clickIncrement;
            clickPhase -= std::floor (clickPhase);
            clickAmplitude *= clickDecay;
            --clickRemaining;
        }
        left = left * songGain + tone;
        right = right * songGain + tone;
        if (previewAudio != nullptr && previewPos < previewAudio->length())
        {
            const auto k = static_cast<std::size_t> (previewPos++);
            const float a = previewAudio->left[k] * previewLevel;
            left += a;
            right += previewAudio->isStereo() ? previewAudio->right[k] * previewLevel : a;
        }
        if (! synthMapped)
        {
            left += pluginL;  // no synth track: the plugin plays as it is, outside the song's mixer
            right += pluginR;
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
        }
    }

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
    publishSectionState();

    // The next block's pattern notes go with this block's request (see the class comment).
    if (playing)
        scheduleSynth (song, numSamples);
    if (pluginSlot != nullptr)
        pluginSlot->pushRequest (numSamples);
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
        return;
    }
    playingKeyNow.store (playingKey, std::memory_order_relaxed);
    launchedKeyNow.store (pendingKey, std::memory_order_relaxed);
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
    for (int i = 0; i < mappedTracks; ++i)
    {
        const auto& track = song->tracks[static_cast<std::size_t> (i)];
        auto& t = trackStates[static_cast<std::size_t> (trackSlot[static_cast<std::size_t> (i)])];
        const bool audible = ! track.mute && (! anySolo || track.solo);
        const float g = audible ? track.volume : 0.0f;
        t.audioTrack = track.type == commands::TrackType::audio;
        t.synthTrack = track.type == commands::TrackType::synth;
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
            const auto& clips = playingPart (track).clips;
            const auto stillThere = [&clips] (const ClipVoice& v) {
                return std::any_of (clips.begin(), clips.end(), [&v] (const commands::Clip& c) {
                    return c.bar == v.clipBar && clipFileHash (c.file) == v.fileHash;
                });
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

    // The synth track: gone, muted or soloed out, its held pattern notes end now.
    const auto* synth = song != nullptr ? song->synthTrack() : nullptr;
    synthMapped = false;
    for (int i = 0; i < mappedTracks; ++i)
        synthMapped = synthMapped || song->tracks[static_cast<std::size_t> (i)].type == commands::TrackType::synth;
    if (synth == nullptr || synth->mute || (anySolo && ! synth->solo))
        releaseSynthNotes();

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
            const auto* audio = bank != nullptr ? bank->find (t.clip.fileHash) : nullptr;
            if (audio != t.clip.audio)
            {
                t.clip.audio = audio;
                if (t.clip.pos > 0)
                {
                    t.clip.level = 0.0f;  // joining mid-clip: fade in where it should be
                    t.clip.target = 1.0f;
                }
            }
        }
        if (t.fading.active)
        {
            const auto* audio = bank != nullptr ? bank->find (t.fading.fileHash) : nullptr;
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
        // Clip bars count from the section's start.
        const int bar = position.bar;
        const commands::Clip* current = nullptr;
        for (const auto& c : playingPart (track).clips)
            if (c.bar <= bar)
                current = &c;
        auto& t = trackStates[static_cast<std::size_t> (trackSlot[static_cast<std::size_t> (i)])];
        if (bar == 1 && position.runBar == 0 && t.clip.active && (current == nullptr || current->bar != 1))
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
                                                  : current->bar == bar && position.runBar == bar - 1;
        if (! starts)
            continue;

        if (t.clip.active && t.clip.audio != nullptr && t.clip.pos < t.clip.audio->length())
        {
            t.fading = t.clip;  // cut off the clip before, with a short fade
            t.fading.target = 0.0f;
        }
        t.clip.active = true;
        t.clip.fileHash = clipFileHash (current->file);
        t.clip.clipBar = current->bar;
        t.clip.pos = 0;
        t.clip.audio = bank != nullptr ? bank->find (t.clip.fileHash) : nullptr;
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

void Engine::mixTracks (float& left, float& right, float pluginL, float pluginR, float* sends) noexcept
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
            out (t, pluginL * t.gainL, pluginR * t.gainR);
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
            if (! starting && previousBar >= 1)  // (play set the start; the count-in's end isn't a move)
                position = nextBar (*song, position, launch, followOrder.load());
            usedLaunch (launch);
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

    const auto step = tick / (ticksPerBeat / commands::stepsPerBeat);
    if (step != lastStep)
    {
        lastStep = step;
        if (song != nullptr && songBar >= 1)
            for (int i = 0; i < mappedTracks; ++i)
            {
                const auto& track = song->tracks[static_cast<std::size_t> (i)];
                const auto& part = playingPart (track);
                const auto partStep = ((position.bar - 1) % part.bars) * commands::stepsPerBar + step;
                if (track.type == commands::TrackType::drum && part.steps[static_cast<std::size_t> (partStep)])
                    triggerDrum (track, trackStates[static_cast<std::size_t> (trackSlot[static_cast<std::size_t> (i)])]);
            }
    }

    const double bpm = song != nullptr ? song->bpm : 120.0;
    tick += std::llround (bpm * 100.0);
}

void Engine::triggerDrum (const commands::Track& track, TrackState& t) noexcept
{
    if (t.kickSource)
        duckAge = 0;  // the duck starts on the kick's own sample
    // A loaded sample plays instead of the built-in sound; until it loads (or if its file is
    // missing) the built-in sound plays, so the track never goes silent.
    const ClipBank* bank = mappedBank != nullptr && mappedBank->sampleRate == sampleRate ? mappedBank : nullptr;
    const DecodedAudio* audio = bank != nullptr && ! track.sample.empty() ? bank->find (clipFileHash (track.sample)) : nullptr;
    if (audio != nullptr)
    {
        t.voice.stop();
        t.samples.trigger (audio);
    }
    else
    {
        t.samples.cutOff();
        t.voice.trigger (track.instrument);
    }
}

// --- The synth track's pattern notes ---------------------------------------------------------

void Engine::scheduleSynth (const commands::Song* song, int numSamples) noexcept
{
    if (pluginSlot == nullptr)
        return;
    const std::int64_t windowStart = sampleClock + numSamples;  // the next block, assumed the same size
    const auto absoluteStep = [] (int bar, std::int64_t stepInBar) { return static_cast<std::int64_t> (bar - 1) * commands::stepsPerBar + stepInBar; };

    // A step the transport reached in this block whose notes weren't sent yet (play was just
    // pressed, or a tempo change moved a step boundary): send it now, at the next block's start.
    releaseSynthNotesDue (windowStart, 0);
    if (lastStep >= 0 && songBar >= 1 && absoluteStep (songBar, lastStep) > lastSynthStep)
    {
        triggerSynthStep (song, position, lastStep, 0, windowStart);
        lastSynthStep = absoluteStep (songBar, lastStep);
    }

    // Run the bar clock on through the next block, exactly as transportSample() will.
    const std::int64_t barTicks = commands::beatsPerBar * ticksPerBeat;
    const std::int64_t ticksPerStep = ticksPerBeat / commands::stepsPerBeat;
    std::int64_t simTick = tick;
    int simBar = songBar;
    const commands::Song* simSong = song;
    SectionPosition simPos = position;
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
                if (previousBar >= 1)
                    simPos = nextBar (*simSong, simPos, launch, followOrder.load());
                if (launch.section < 0)
                    simLaunchKey = 0;
                simKey = sectionKey (simSong->sections[static_cast<std::size_t> (simPos.section)].id);
                if (simPos.stop)
                    break;  // the order ends here: nothing more to play
            }
        }
        releaseSynthNotesDue (at, i);
        const auto step = simTick / ticksPerStep;
        if (simBar >= 1 && absoluteStep (simBar, step) > lastSynthStep)
        {
            triggerSynthStep (simSong, simPos, step, i, at);
            lastSynthStep = absoluteStep (simBar, step);
        }
        simTick += std::llround ((simSong != nullptr ? simSong->bpm : 120.0) * 100.0);
    }
}

void Engine::triggerSynthStep (const commands::Song* song, const SectionPosition& where, std::int64_t stepInBar, int offset, std::int64_t at) noexcept
{
    const auto* track = song != nullptr ? song->synthTrack() : nullptr;
    if (track == nullptr || track->mute || partIn (*track, where.section).notes.empty())
        return;
    if (! track->solo && std::any_of (song->tracks.begin(), song->tracks.end(), [] (const commands::Track& t) { return t.solo; }))
        return;
    const auto& part = partIn (*track, where.section);
    const auto patternStep = static_cast<int> (((where.bar - 1) % part.bars) * commands::stepsPerBar + stepInBar);
    const double samplesPerStep = sampleRate * 60.0 / (song->bpm * commands::stepsPerBeat);
    for (const auto& n : part.notes)
    {
        if (n.step < patternStep)
            continue;
        if (n.step > patternStep)
            break;  // notes are sorted by step
        const auto key = static_cast<std::size_t> (n.key);
        if (synthOffAt[key] >= 0)  // the same key still held from an earlier note: end it first
        {
            const std::uint8_t off[] = { static_cast<std::uint8_t> (0x80 | synthChannel), static_cast<std::uint8_t> (n.key), 0 };
            pluginSlot->queueMidi (off, 3, offset);
        }
        const std::uint8_t on[] = { static_cast<std::uint8_t> (0x90 | synthChannel), static_cast<std::uint8_t> (n.key),
                                    static_cast<std::uint8_t> (n.velocity) };
        pluginSlot->queueMidi (on, 3, offset);
        synthOffAt[key] = at + std::max<std::int64_t> (1, std::llround (n.length * samplesPerStep));
        if (nextSynthOff < 0 || synthOffAt[key] < nextSynthOff)
            nextSynthOff = synthOffAt[key];
    }
}

void Engine::releaseSynthNotesDue (std::int64_t at, int offset) noexcept
{
    if (nextSynthOff < 0 || at < nextSynthOff)
        return;
    nextSynthOff = -1;
    for (std::size_t key = 0; key < synthOffAt.size(); ++key)
    {
        if (synthOffAt[key] < 0)
            continue;
        if (synthOffAt[key] <= at)
        {
            const std::uint8_t off[] = { static_cast<std::uint8_t> (0x80 | synthChannel), static_cast<std::uint8_t> (key), 0 };
            if (pluginSlot != nullptr)
                pluginSlot->queueMidi (off, 3, offset);
            synthOffAt[key] = -1;
        }
        else if (nextSynthOff < 0 || synthOffAt[key] < nextSynthOff)
        {
            nextSynthOff = synthOffAt[key];
        }
    }
}

void Engine::releaseSynthNotes() noexcept
{
    if (nextSynthOff < 0)
        return;
    for (std::size_t key = 0; key < synthOffAt.size(); ++key)
        if (synthOffAt[key] >= 0)
            synthOffAt[key] = 0;  // due now
    releaseSynthNotesDue (std::numeric_limits<std::int64_t>::max(), 0);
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
