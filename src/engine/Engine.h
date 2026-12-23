#pragma once

#include "commands/NoteRecorder.h"
#include "commands/Song.h"
#include "engine/ClipBank.h"
#include "engine/DrumVoice.h"
#include "engine/SampleVoice.h"
#include "engine/Limiter.h"
#include "engine/Delay.h"
#include "engine/Filter.h"
#include "engine/Reverb.h"
#include "engine/SectionClock.h"
#include "engine/MidiQueue.h"
#include "engine/SnapshotExchange.h"
#include "engine/SpscQueue.h"
#include "plugins/ipc/Protocol.h"
#include "record/RecordRing.h"

#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <vector>

namespace livedaw
{
class PluginSlot;

/** Counters the audio thread publishes for the UI. Read with relaxed loads. */
struct EngineStats
{
    std::uint64_t blocks = 0;
    std::uint64_t overruns = 0;       // blocks whose processing took longer than the block lasts
    std::uint64_t panics = 0;         // PANICs the audio thread has carried out
    double lastLoad = 0.0;            // processing time / block duration, latest block
    double peakLoad = 0.0;            // highest load since the last resetPeak()
    float limiterGain = 1.0f;         // the master limiter's gain at the end of the latest block (1 = not acting)
    float limiterLowestGain = 1.0f;   // its lowest gain since the last resetPeak()
    std::uint64_t badBlocks = 0;      // blocks where a NaN or infinity was replaced by silence
};

/**
 * The real-time audio engine: the song's tracks (16-step patterns on
 * built-in drum voices, audio clips started on bar lines, and the synth track's note pattern played
 * on the plugin) through a mixer, the metronome, a test tone, one out-of-process plugin slot, a
 * sample-accurate bar clock, and PANIC.
 *
 * The synth track (docs/phase9-synth-tracks.md): the plugin's audio comes back one block late, so
 * after each block the engine works out the next block's pattern notes, by running the same bar
 * clock on from where this block ended, and sends them with this block's request. They sound on
 * their exact sample, in time with the drums. Pattern notes go out on MIDI channel 2, live keys on
 * the channel they came in on. With a synth track, the plugin's audio goes through that track's
 * volume, pan, mute and solo and the song's master volume; without one, it's mixed in as it is.
 *
 * Songs arrive through songs(): a snapshot published "now" is used from the
 * next block; one published "at bar" is swapped in at the first sample of
 * the next bar line while playing. Decoded clip audio arrives separately,
 * through clipBanks() (publishNow only); a clip whose audio isn't there yet
 * runs silently and fades in where it should be once the audio arrives.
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
    static constexpr float metronomeLevel = 0.3f;     // before the song's master volume
    static constexpr double clickSeconds = 0.03;
    static constexpr int maxTracks = 64;              // tracks beyond this are not played

    /** Before audio starts: the slot plugin copy 0 plays (nullptr for none). It must outlive the engine's use of it. */
    void setPluginSlot (PluginSlot* slot) noexcept { setPluginSlot (0, slot); }
    /** Before audio starts: the slot plugin copy n plays, n below commands::maxSynthTracks (docs/phase16b-synths.md).
        The n-th synth track plays copy n. */
    void setPluginSlot (int copy, PluginSlot* slot) noexcept
    {
        if (copy >= 0 && copy < commands::maxSynthTracks)
            copies[static_cast<std::size_t> (copy)].slot = slot;
    }
    /** Which plugin copy the keys (MIDI input) play: the selected synth track's. Any thread. */
    void setKeysCopy (int copy) noexcept { keysCopy.store (std::clamp (copy, 0, commands::maxSynthTracks - 1)); }
    int keysCopyIndex() const noexcept { return keysCopy.load(); }

    /** Off the audio thread, before audio starts. Prepares the plugin slot too. */
    void prepare (double sampleRate, int maxBlockSize) noexcept;

    /** Audio thread. Writes numChannels x numSamples of output. */
    void process (float* const* output, int numChannels, int numSamples) noexcept { process (nullptr, 0, output, numChannels, numSamples); }
    /** The same, with the device's open inputs: a microphone or instrument (see setInput). */
    void process (const float* const* input, int numInputs, float* const* output, int numChannels, int numSamples) noexcept;

    // --- Controls (any thread) --------------------------------------------
    void setToneEnabled (bool enabled) noexcept { toneEnabled.store (enabled); }
    void setToneFrequency (float hz) noexcept { toneHz.store (hz); }
    void setToneLevel (float linear) noexcept { toneLevel.store (linear); }

    /** The master filter knob (phase 16): -1 (low-pass closed) .. 0 (off) .. 1 (high-pass open). A
        performance control, not part of the song. */
    void setFilter (float amount) noexcept { filterKnob.store (std::isfinite (amount) ? std::clamp (amount, -1.0f, 1.0f) : 0.0f); }
    float filter() const noexcept { return filterKnob.load(); }
    /** Whether the reverb and delay are running (some track sends to them, or their tails are still ringing). */
    bool effectsRunning() const noexcept { return effectsRunningNow.load (std::memory_order_relaxed); }

    // --- Song and transport (any thread) -------------------------------------
    SnapshotExchange<commands::Song>& songs() noexcept { return songExchange; }
    /** Decoded audio for clips. A bank at another sample rate than the engine's is ignored. */
    SnapshotExchange<ClipBank>& clipBanks() noexcept { return bankExchange; }
    /** Auditioning a sample in the browser (phase 13): each publication plays from its start, at
        previewLevel, outside the song's mixer (but before the limiter and PANIC). An empty
        DecodedAudio stops it. */
    SnapshotExchange<DecodedAudio>& previews() noexcept { return previewExchange; }
    static constexpr float previewLevel = 0.5f;
    /** Starts from the top of a bar. Play and stop are not song edits, so they aren't undoable. */
    void play() noexcept { transportRequest.store (requestPlay); }
    /** Like play(), after one bar of metronome clicks and nothing else (bar 0); then bar 1 as play() starts it. */
    void playWithCountIn() noexcept { transportRequest.store (requestPlayCountIn); }
    bool isCountingIn() const noexcept { return countingInNow.load (std::memory_order_relaxed); }
    void stop() noexcept { transportRequest.store (requestStop); }
    bool isPlaying() const noexcept { return playingNow.load(); }
    /** The transport stops when the playing section reaches its end (its last bar ends), rather
        than looping or moving on: how a setlist's Next song ends a song (docs/phase17a-setlist.md).
        Any thread; cleared when the transport stops for any reason. */
    void stopAtSectionEnd (bool on) noexcept { stopAtEnd.store (on); }

    /** The cue output for in-ear monitors (docs/phase17b-cue-and-recording.md). firstChannel is the
        first output of the pair, counting from 0 (2 = outputs 3+4), or -1 for none. With a cue,
        the metronome and count-in play on the cue only; the cue also carries the song at
        songLevel (0..1). The click is at clickLevel (0..2, 1 = as on the main outputs). Any thread. */
    void setCue (int firstChannel, float songLevel, float clickLevel) noexcept
    {
        cueSongLevel.store (std::clamp (songLevel, 0.0f, 1.0f));
        cueClickLevel.store (std::clamp (clickLevel, 0.0f, 2.0f));
        cueFirst.store (firstChannel >= 2 ? firstChannel : -1);
    }
    int cueChannel() const noexcept { return cueFirst.load(); }
    /** Whether the last block had a cue (the device has the chosen pair). Any thread. */
    bool cueActive() const noexcept { return cueActiveNow.load (std::memory_order_relaxed); }

    // --- A microphone or instrument (docs/phase21-redesign.md) ------------------------------
    /** How the device's open inputs join the mix: at level (0..2), with this much reverb (0..1).
        One open input plays in the middle; two are left and right. It joins after the filter and
        beat repeat, before the limiter; an echo throw catches it too. Any thread. */
    void setInput (float level, float reverbSend) noexcept
    {
        inputLevel.store (std::isfinite (level) ? std::clamp (level, 0.0f, 2.0f) : 0.0f);
        inputReverb.store (std::isfinite (reverbSend) ? std::clamp (reverbSend, 0.0f, 1.0f) : 0.0f);
    }
    /** Off until switched on, and PANIC switches it off: Unmute never reopens a howling microphone. */
    void setInputOn (bool on) noexcept { inputOn.store (on); }
    bool isInputOn() const noexcept { return inputOn.load(); }
    /** The loudest input sample since the last call, before the level, whether it's on or not. One reader. */
    float takeInputPeak() noexcept { return inputPeak.exchange (0.0f); }

    /** Where the main outputs go to be recorded (the show recorder's ring), or null. Set it before
        audio starts and keep the ring alive while the engine runs. */
    void setRecordRing (record::RecordRing* ring) noexcept { recordRing.store (ring); }

    // --- MIDI clock out and performance macros (docs/phase17c-clock-and-macros.md) -------------

    /** A MIDI clock message and when it's due: 0xF8 clock, 0xFA start, 0xFC stop. */
    struct ClockEvent
    {
        std::uint8_t status = 0xF8;
        std::int64_t sample = 0;  // its sample (sampleClock time)
        std::int64_t nanos = 0;   // its time on std::chrono::steady_clock, before output latency
    };
    void setClockOut (bool on) noexcept { clockOn.store (on); }
    /** The clock sender's thread: the next clock message, in order. */
    bool popClockEvent (ClockEvent& e) noexcept { return clockEvents.pop (e); }
    /** Clock messages lost because nobody took them (no sender running). Any thread. */
    std::uint64_t clockDropped() const noexcept { return clockDroppedCount.load (std::memory_order_relaxed); }

    /** Beat repeat, held (any thread, including the MIDI thread). */
    void setBeatRepeat (bool held) noexcept { repeatHeld.store (held); }
    /** The repeat's length in 32nd notes: 8 (1/4), 4 (1/8), 2 (1/16) or 1 (1/32). */
    void setRepeatLength (int thirtySeconds) noexcept { repeatLength.store (std::clamp (thirtySeconds, 1, 8)); }
    int repeatLengthNow() const noexcept { return repeatLength.load(); }
    bool beatRepeatHeld() const noexcept { return repeatHeld.load(); }
    bool beatRepeating() const noexcept { return repeatingNow.load (std::memory_order_relaxed); }
    /** Echo throw, held: the whole mix into the delay. */
    void setEchoThrow (bool held) noexcept { throwHeld.store (held); }
    bool echoThrowing() const noexcept { return throwHeld.load(); }
    bool stoppingAtSectionEnd() const noexcept { return stopAtEnd.load(); }
    /** How many times the transport stopped because of stopAtSectionEnd (to tell such a stop from Stop). */
    std::uint64_t sectionEndStops() const noexcept { return sectionEndStopCount.load(); }
    // --- Sections (phase 12) ------------------------------------------------
    /** Launches a section by id: it starts when the playing one reaches its end, or at the next
        bar line. Launched while stopped, Play starts there. A newer launch replaces one waiting. */
    void launch (std::string_view sectionId, bool atNextBar) noexcept
    {
        launchKey.store (sectionKey (sectionId));
        launchNextBar.store (atNextBar);
        launchSeq.fetch_add (1);
    }
    void cancelLaunch() noexcept
    {
        launchKey.store (0);
        launchSeq.fetch_add (1);
    }
    /** At a section's end, play the next one in the song order (and stop or loop at its end). */
    void setFollowOrder (bool on) noexcept { followOrder.store (on); }
    /** The section playing (or about to, when stopped: where Play starts), and the one launched
        and waiting (0: none), as sectionKey()s of their ids. */
    std::uint64_t playingSectionKey() const noexcept { return playingKeyNow.load (std::memory_order_relaxed); }
    std::uint64_t launchedSectionKey() const noexcept { return launchedKeyNow.load (std::memory_order_relaxed); }
    /** The bar within the playing section, from 1; 0 when stopped or counting in. */
    int sectionBar() const noexcept { return playingNow.load() ? sectionBarNow.load (std::memory_order_relaxed) : 0; }
    /** The song order entry playing (0-based), or -1. */
    int orderPosition() const noexcept { return orderPosNow.load (std::memory_order_relaxed); }

    // --- The session grid (phase 18, docs/phase18-session-grid.md) ----------------------------
    /** A track plays its part in another section (sectionId), or follows the playing section
        again (sectionId ""), from the next bar line or when the playing section starts over.
        Launched while stopped, it starts with Play. Message thread. */
    void launchCell (std::string_view trackId, std::string_view sectionId, bool atNextBar) noexcept
    {
        cellRequests.push ({ sectionKey (trackId), sectionId.empty() ? 0 : sectionKey (sectionId), false, atNextBar });
    }
    /** A track stops, at the same moment a launch would. Message thread. */
    void stopCell (std::string_view trackId, bool atNextBar) noexcept { cellRequests.push ({ sectionKey (trackId), 0, true, atNextBar }); }

    /** What the grid shows for the song's track at index (as last published). */
    struct CellView
    {
        std::uint64_t playing = 0;  // the section whose part plays (0: stopped, or the transport is)
        bool stopped = false;       // the track was stopped from the grid
        bool pinned = false;        // it plays another section's part rather than following
        bool waiting = false;       // a launch is waiting
        std::uint64_t waitingKey = 0;  // ... for this section (0: back to following)
        bool waitingStop = false;      // ... to stop it
    };
    CellView cellView (int trackIndex) const noexcept
    {
        CellView v;
        if (trackIndex < 0 || trackIndex >= maxTracks)
            return v;
        const auto i = static_cast<std::size_t> (trackIndex);
        v.playing = cellPlayingNow[i].load (std::memory_order_relaxed);
        v.waitingKey = cellWaitingNow[i].load (std::memory_order_relaxed);
        const auto f = cellFlagsNow[i].load (std::memory_order_relaxed);
        v.stopped = (f & 1) != 0;
        v.pinned = (f & 2) != 0;
        v.waiting = (f & 4) != 0;
        v.waitingStop = (f & 8) != 0;
        return v;
    }

    /** Bar lines passed since the app started (the first bar of each play counts). */
    std::uint64_t barCount() const noexcept { return barsPassed.load(); }
    /** The bar playing now, counted from 1 at play (clip bars use the same numbers); 0 when stopped. */
    int currentBar() const noexcept { return playingNow.load() ? currentBarNow.load (std::memory_order_relaxed) : 0; }
    /** Beats into the current bar, for display. */
    double beatInBar() const noexcept;

    // --- Recording (phase 10) ------------------------------------------------
    /** While on and playing (count-in included), every key-down and key-up the engine takes from
        its MIDI input is stamped with the song position and queued for the message thread. */
    void setRecording (bool on) noexcept { recording.store (on); }
    /** Taken off every stamp: what the musician hears is this late (output latency, plugin block). */
    void setRecordLatency (int samples) noexcept { recordLatency.store (std::max (0, samples)); }
    /** Message thread: the next key stamp, if any. */
    bool popKeyStamp (commands::KeyStamp& out) noexcept { return keyStamps.pop (out); }
    /** The song position a key played now would get, in 16ths from bar 1 (as stamps count). */
    double recordPosition() const noexcept;
    std::uint64_t droppedKeyStamps() const noexcept { return keyStampsDropped.load (std::memory_order_relaxed); }

    /** MIDI input threads. Played at the start of the next block. Dropped while muted. */
    bool pushMidi (const std::uint8_t* bytes, int size) { return midiIn.push (bytes, size); }

    /**
     * PANIC: all notes off, mute, reset. Takes effect in the next block the
     * audio thread processes, fading everything (tone and plugins) to
     * silence within that block, and sending all-notes-off and
     * all-sound-off to every plugin, and stops the transport. The engine stays muted, and ignores
     * MIDI input, until unmute() is called.
     */
    void panic() noexcept { panicRequested.store (true); }
    /** Stops the transport and sends all-notes-off to the plugin, without muting (the audio
        interface was lost: nothing may hang when it's back). Done at the next block. */
    void releaseAll() noexcept
    {
        transportRequest.store (requestStop);
        allNotesOffRequested.store (true);
    }
    void unmute() noexcept { muted.store (false); }

    bool isMuted() const noexcept { return muted.load(); }
    bool isToneEnabled() const noexcept { return toneEnabled.load(); }

    EngineStats stats() const noexcept;
    void resetPeak() noexcept
    {
        peakLoadBits.store (0);
        limiterLowestBits.store (std::bit_cast<std::uint32_t> (1.0f));
    }

private:
    // Settings written by any thread, read by the audio thread.
    std::atomic<bool> toneEnabled { false };
    std::atomic<float> toneHz { defaultToneHz };
    std::atomic<float> toneLevel { defaultToneLevel };
    std::atomic<bool> panicRequested { false };
    std::atomic<bool> allNotesOffRequested { false };
    std::atomic<bool> muted { false };

    void transportSample (const commands::Song*& song) noexcept;
    void mapTracks (const commands::Song* song) noexcept;
    void mixTracks (float& left, float& right, int sample, float* sends) noexcept;
    void applyEffects (float& left, float& right, const float* sends) noexcept;
    void startBar() noexcept;
    void startClips (const commands::Song& song) noexcept;
    void resolveClipAudio() noexcept;
    void stopClips (bool fade) noexcept;
    void scheduleSynth (const commands::Song* song, int numSamples) noexcept;
    void triggerSynthStep (const commands::Song* song, const SectionPosition& at, std::int64_t stepInBar, int offset, std::int64_t atSample,
                           const TrackCell* cellSet) noexcept;
    /** A track's part in a section (clamped: a conformed song has one per section). */
    static const commands::Part& partIn (const commands::Track& t, int section) noexcept
    {
        return t.parts[static_cast<std::size_t> (std::clamp (section, 0, static_cast<int> (t.parts.size()) - 1))];
    }
    const commands::Part& playingPart (const commands::Track& t) const noexcept { return partIn (t, position.section); }
    void takeLaunchRequest() noexcept;
    PendingLaunch pendingLaunch (const commands::Song* song) const noexcept;
    void usedLaunch (const PendingLaunch& after) noexcept;
    void findPlayingSection (const commands::Song* song) noexcept;
    void publishSectionState() noexcept;
    void stopTransport() noexcept;
    void releaseSynthNotesDue (std::int64_t at, int offset) noexcept;
    void releaseSynthNotes() noexcept;

    static constexpr int requestNone = 0, requestPlay = 1, requestStop = 2, requestPlayCountIn = 3;
    double songPosition (std::int64_t latencySamples) const noexcept;  // in 16ths from bar 1

    MidiQueue midiIn;
    SnapshotExchange<commands::Song> songExchange;
    SnapshotExchange<ClipBank> bankExchange;
    SnapshotExchange<DecodedAudio> previewExchange;
    const DecodedAudio* previewAudio = nullptr;
    std::int64_t previewPos = 0;
    std::atomic<int> transportRequest { requestNone };
    std::atomic<std::uint64_t> launchKey { 0 }, launchSeq { 0 };
    std::atomic<bool> launchNextBar { false }, followOrder { false };
    std::atomic<std::uint64_t> playingKeyNow { 0 }, launchedKeyNow { 0 };
    std::atomic<int> sectionBarNow { 0 }, orderPosNow { -1 };
    std::atomic<bool> playingNow { false };
    std::atomic<bool> countingInNow { false };
    std::atomic<bool> recording { false };
    std::atomic<int> recordLatency { 0 };
    std::atomic<std::uint64_t> positionBits { 0 };  // recordPosition(), double
    std::atomic<std::uint64_t> keyStampsDropped { 0 };
    SpscQueue<commands::KeyStamp, 1024> keyStamps;
    std::atomic<std::uint64_t> barsPassed { 0 };
    std::atomic<int> currentBarNow { 0 };
    std::atomic<std::uint64_t> beatInBarBits { 0 };  // double, for the UI
    /** One copy of the plugin (docs/phase16b-synths.md): its slot, its audio for this block, and
        the pattern notes it's holding. */
    struct SynthCopy
    {
        PluginSlot* slot = nullptr;
        std::array<float, ipc::maxBlockSize> left {}, right {};
        std::array<std::int64_t, 128> offAt {};  // sample (sampleClock time) each held key's note ends; -1 not held
        std::int64_t nextOff = -1;               // the earliest of those, -1 if none
    };
    std::array<SynthCopy, commands::maxSynthTracks> copies;
    std::atomic<int> keysCopy { 0 };
    int pluginSamplesNow = 0;  // this block's samples of plugin audio
    void releaseCopyNotes (SynthCopy&) noexcept;
    void releaseCopyNotesDue (SynthCopy&, std::int64_t at, int offset) noexcept;

    // Stats written by the audio thread.
    std::atomic<std::uint64_t> blockCount { 0 }, overrunCount { 0 }, panicCount { 0 };
    std::atomic<std::uint64_t> lastLoadBits { 0 }, peakLoadBits { 0 };
    std::atomic<std::uint32_t> limiterGainBits { std::bit_cast<std::uint32_t> (1.0f) };
    std::atomic<std::uint32_t> limiterLowestBits { std::bit_cast<std::uint32_t> (1.0f) };
    std::atomic<std::uint64_t> badBlockCount { 0 };
    Limiter limiter;
    Limiter cueLimiter;
    std::atomic<int> cueFirst { -1 };
    std::atomic<float> cueSongLevel { 0.5f }, cueClickLevel { 1.0f };
    std::atomic<bool> cueActiveNow { false };
    std::atomic<float> inputLevel { 1.0f }, inputReverb { 0.0f }, inputPeak { 0.0f };
    std::atomic<bool> inputOn { false };
    float inputGain = 0.0f;  // ramps
    std::atomic<record::RecordRing*> recordRing { nullptr };

    // MIDI clock (docs/phase17c-clock-and-macros.md).
    void clockSample (const commands::Song*, int sampleInBlock) noexcept;
    void pushClock (std::uint8_t status, int sampleInBlock) noexcept;
    std::atomic<bool> clockOn { false };
    SpscQueue<ClockEvent, 2048> clockEvents;
    std::atomic<std::uint64_t> clockDroppedCount { 0 };
    bool clockOnNow = false;
    std::int64_t blockNanos = 0;       // this block's start, steady_clock
    std::int64_t clockAnchorNanos = 0, clockAnchorSample = 0, lastClockNanos = 0;
    std::int64_t lastClockPulse = -1;  // the transport's pulse index in the bar
    double freeClockPhase = 0.0;       // pulses while stopped
    bool songStartedNow = false;       // bar 1 began on this sample
    bool clockStartSent = false;
    int sampleInBlockNow = 0;

    // Beat repeat and echo throw.
    void beatRepeatSample (float& left, float& right, const commands::Song*) noexcept;
    std::atomic<bool> repeatHeld { false }, throwHeld { false }, repeatingNow { false };
    std::atomic<int> repeatLength { 4 };
    std::vector<float> historyLeft, historyRight;  // the mix, for repeating; sized in prepare()
    std::size_t historyPos = 0;
    bool repeatEngaged = false;
    float repeatMix = 0.0f;            // 0 live .. 1 repeating, ramped
    std::int64_t lastRepeatGrid = -1;
    std::size_t repeatStart = 0, repeatSamples = 1, repeatPos = 0;
    float throwGain = 0.0f;
    bool repeatWantedNow = false;
    int repeatThirtySecondsNow = 4;

    // Effects (phase 16): the song's reverb and delay, the kick's duck, the master filter.
    Reverb reverb;
    Delay delay;
    MasterFilter masterFilter;
    bool effectsReady = false;        // prepare() got the effects' memory
    std::atomic<float> filterKnob { 0.0f };
    std::atomic<bool> effectsRunningNow { false };
    std::int64_t effectsTail = 0;     // samples the reverb and delay keep running after the last send
    bool sendsActive = false;         // some track sends (or its send is still fading out)
    float duckEnv = 0.0f;             // 0 (no duck) .. 1 (deepest)
    std::int64_t duckAge = -1;        // samples since the last kick, -1 when no duck is running
    double duckAttack = 96.0, duckRelease = 4800.0;  // samples

    // Audio-thread state (only touched in prepare() and process()).
    double sampleRate = 48000.0;
    double phase = 0.0;          // 0..1
    float gain = 0.0f;           // current tone gain, ramps toward its target
    float masterGain = 1.0f;     // 0 when muted; ramps like the tone
    int fadeSamples = 96;        // fadeSeconds at the current sample rate

    // Bar clock, in exact integer ticks: a beat is 6000 x sampleRate ticks, and each sample
    // advances by the tempo in hundredths of a BPM. Bar lines land on the exact sample at any
    // tempo with 0.01 BPM resolution, with no drift over a long set.
    bool playing = false;
    bool barStartPending = false;  // the next sample starts a bar (play was just pressed)
    bool countInPending = false;   // ...and it's the count-in bar (bar 0)
    std::int64_t ticksPerBeat = 6000LL * 48000;
    std::int64_t tick = 0;         // position within the current bar
    std::int64_t lastBeat = -1;

    // Tracks: engine-side state for each song track, matched by id so tracks can be added,
    // removed or reordered without allocating. Gains ramp per sample toward their targets.
    /** One clip playing on an audio track. Its playhead runs even while its audio is missing. */
    struct ClipVoice
    {
        bool active = false;
        std::uint64_t fileHash = 0;    // the file
        std::uint64_t renderHash = 0;  // the file at this song's tempo and key
        std::int64_t length = 0;       // audio's, kept here: the old bank may be gone when it changes
        int clipBar = 0;              // the start bar of the clip it plays, to notice edits
        std::int64_t pos = 0;         // samples since the clip started
        const DecodedAudio* audio = nullptr;
        float level = 1.0f, target = 1.0f;  // fade in (late audio) and fade out (cut off)
    };

    struct TrackState
    {
        std::uint64_t idHash = 0;
        bool used = false;
        bool audioTrack = false;
        bool synthTrack = false;
        int synthCopy = -1;      // synth tracks: which plugin copy plays it
        DrumVoice voice;
        SampleVoice samples;     // drum tracks with a sample (phase 13)
        ClipVoice clip, fading;  // the playing clip, and the one it cut off as it fades out
        float gainL = 0.0f, gainR = 0.0f, targetL = 0.0f, targetR = 0.0f;
        float reverbSend = 0.0f, delaySend = 0.0f, duck = 0.0f;           // smoothed
        float reverbTarget = 0.0f, delayTarget = 0.0f, duckTarget = 0.0f;
        bool kickSource = false;  // an audible drum track playing a kick: its hits duck the others
    };
    std::array<TrackState, maxTracks> trackStates {};
    void triggerDrum (const commands::Track&, TrackState&, int level) noexcept;
    /** The keys as the plugin hears them: moved by the song's transpose. A key's note-off follows its
        note-on, even if the transpose changed in between. */
    std::array<std::uint8_t, 128> soundingKey {};
    std::array<int, maxTracks> trackSlot {};  // song track index -> trackStates index
    // The session grid: each track's cell and the launch waiting for it, by trackStates index.
    struct CellRequest
    {
        std::uint64_t track = 0;
        std::uint64_t key = 0;
        bool stop = false;
        bool atNextBar = false;
    };
    SpscQueue<CellRequest, 256> cellRequests;
    std::array<TrackCell, maxTracks> cells {};
    std::array<CellLaunch, maxTracks> cellLaunches {};
    std::array<std::atomic<std::uint64_t>, maxTracks> cellPlayingNow {}, cellWaitingNow {};
    std::array<std::atomic<std::uint8_t>, maxTracks> cellFlagsNow {};
    void takeCellRequests() noexcept;
    void publishCells (const commands::Song*) noexcept;
    int slotOf (std::uint64_t idHash) const noexcept;
    CellPlay trackPlay (const commands::Song&, const commands::Track&, int slot, const SectionPosition&, const TrackCell* cellSet) const noexcept;
    int mappedTracks = 0;
    const commands::Song* mappedSong = nullptr;
    const ClipBank* mappedBank = nullptr;
    int songBar = 0;  // 1-based bar since play was pressed
    // Sections: where we are, and the launch waiting (audio thread).
    SectionPosition position;
    std::uint64_t playingKey = 0;     // position.section's id key, to find it again after edits
    std::atomic<bool> stopAtEnd { false };
    std::atomic<std::uint64_t> sectionEndStopCount { 0 };
    bool stopAtEndNow = false;        // stopAtEnd, read once per block so the transport and the synth lookahead agree
    std::uint64_t pendingKey = 0;     // the launched section's key, 0 if none
    bool pendingNextBar = false;
    std::uint64_t seenLaunchSeq = 0;
    float songGain = 0.0f, songGainTarget = 0.0f;  // the song's master volume, ramped
    float gainStep = 1.0f / 96.0f;                 // per sample: a full swing takes fadeSeconds
    std::int64_t lastStep = -1;

    // The synth track: the plugin's audio for this block, and the pattern notes it's holding.
    static constexpr std::uint8_t synthChannel = 1;  // MIDI channel 2 (0-based); keys stay on their own
    bool synthMapped = false;                        // the song has a synth track: the plugin copies go through them
    std::int64_t lastSynthStep = -1;                 // the last absolute step whose notes were sent
    std::int64_t sampleClock = 0;                    // samples processed since prepare()

    // Metronome click.
    int clickRemaining = 0;
    int clickLength = 1440;
    double clickPhase = 0.0, clickIncrement = 0.0;
    float clickAmplitude = 0.0f, clickDecay = 0.0f;
};
}
