#include "engine/Engine.h"

#include "engine/Realtime.h"
#include "plugins/PluginSlot.h"

#include <algorithm>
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
        for (auto& t : trackStates)
            t.voice.stop();
        stopClips (false);  // the master fade below silences them within this block
    }

    // MIDI input goes to the plugin, unless muted after a PANIC.
    const bool isMuted = muted.load();
    midiIn.drain ([this, isMuted] (const MidiQueue::Message& m) {
        if (pluginSlot != nullptr && ! isMuted)
            pluginSlot->queueMidi (m.bytes, m.size, 0);
    });

    // Songs and transport.
    songExchange.receive();
    bankExchange.receive();
    const commands::Song* song = songExchange.get();
    if (song != mappedSong)
        mapTracks (song);
    else if (bankExchange.get() != mappedBank)
        resolveClipAudio();  // before any sample is read: the old bank may be freed at any time now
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
            stopClips (true);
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

        const float tone = gain > 0.0f ? gain * static_cast<float> (std::sin (2.0 * std::numbers::pi * phase)) : 0.0f;
        phase += increment;
        phase -= std::floor (phase);

        if (playing)
            transportSample (song);

        // Song: tracks through the mixer, then the metronome, all under the song's master volume.
        songGain = songGain < songGainTarget ? std::min (songGainTarget, songGain + gainStep)
                                             : std::max (songGainTarget, songGain - gainStep);
        float left = 0.0f, right = 0.0f;
        mixTracks (left, right);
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
        if (t.audioTrack)
        {
            // Audio is usually stereo already: pan works as balance, unity in both channels at centre.
            t.targetL = g * std::min (1.0f, 1.0f - track.pan);
            t.targetR = g * std::min (1.0f, 1.0f + track.pan);

            // A clip that was edited away (removed, or its file changed) fades out.
            const auto stillThere = [&track] (const ClipVoice& v) {
                return std::any_of (track.clips.begin(), track.clips.end(), [&v] (const commands::Clip& c) {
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
        if (! matched[static_cast<std::size_t> (i)])
        {
            t.gainL = t.targetL;  // a new track is silent anyway: start at its level, don't fade in
            t.gainR = t.targetR;
        }
    }

    songGainTarget = song != nullptr ? song->masterVolume : 0.0f;
    if (first)
        songGain = songGainTarget;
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
        const commands::Clip* current = nullptr;
        for (const auto& c : track.clips)
            if (c.bar <= songBar)
                current = &c;
        if (current == nullptr)
            continue;
        const bool starts = current->bar == songBar
                         || (current->loopBars > 0 && (songBar - current->bar) % current->loopBars == 0);
        if (! starts)
            continue;

        auto& t = trackStates[static_cast<std::size_t> (trackSlot[static_cast<std::size_t> (i)])];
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

void Engine::mixTracks (float& left, float& right) noexcept
{
    const auto approach = [this] (float& g, float target) {
        g = g < target ? std::min (target, g + gainStep) : std::max (target, g - gainStep);
    };
    for (int i = 0; i < mappedTracks; ++i)
    {
        auto& t = trackStates[static_cast<std::size_t> (trackSlot[static_cast<std::size_t> (i)])];
        approach (t.gainL, t.targetL);
        approach (t.gainR, t.targetR);
        if (! t.audioTrack)
        {
            const float s = t.voice.next();
            left += s * t.gainL;
            right += s * t.gainR;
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
        left += l * t.gainL;
        right += r * t.gainR;
    }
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
        songBar = barStartPending ? 1 : songBar + 1;
        currentBarNow.store (songBar, std::memory_order_relaxed);
        tick = barStartPending ? 0 : tick - barTicks;  // keep the remainder: no drift
        barStartPending = false;
        songExchange.applyPendingBar();  // queued edits land on this exact sample
        song = songExchange.get();
        if (song != mappedSong)
            mapTracks (song);
        startBar();
        if (song != nullptr)
            startClips (*song);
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

    const auto step = tick / (ticksPerBeat / commands::stepsPerBeat);
    if (step != lastStep)
    {
        lastStep = step;
        if (song != nullptr)
            for (int i = 0; i < mappedTracks; ++i)
            {
                const auto& track = song->tracks[static_cast<std::size_t> (i)];
                if (track.steps[static_cast<std::size_t> (step)])
                    trackStates[static_cast<std::size_t> (trackSlot[static_cast<std::size_t> (i)])].voice.trigger (track.instrument);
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
