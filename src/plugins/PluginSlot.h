#pragma once

#include "plugins/ipc/Protocol.h"
#include "plugins/ipc/SharedMemory.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace livedaw
{
/** The app's side of one out-of-process plugin.

    The audio thread calls queueMidi() and process() every block. process() sends this block's MIDI to
    the host and plays the audio the host rendered for the previous block: exactly one block of latency,
    and the audio thread never waits. If the host is late, the slot is silent for that block, the late
    block is counted, and MIDI is carried over to the next request so nothing is lost.

    The watchdog (another thread) launches and restarts the host process and calls setOnline(). */
class PluginSlot
{
public:
    /** Creates the shared memory and wake signal. Throws std::runtime_error if it can't. */
    explicit PluginSlot (const std::string& baseName = ipc::uniqueName ("slot"));

    const std::string& name() const noexcept { return baseName; }
    ipc::SlotShared& shared() noexcept { return *shm; }

    // --- Not the audio thread; call while audio is stopped (e.g. audioDeviceAboutToStart).
    void prepare (double sampleRate, int maxSamplesPerBlock) noexcept;

    // --- Message thread.
    /** Asks the host to load a preset (a file path; "" for the plugin's own sound). Returns the
        request's number. The host loads it on its main thread; see presetStatus(). */
    std::uint64_t requestPreset (const std::string& path) noexcept;
    struct PresetStatus
    {
        std::uint64_t requested = 0, done = 0;  // done == requested: the host has finished with it
        std::string error;                       // set when the last one didn't load
    };
    PresetStatus presetStatus() const;

    /** Opens the plugin's own window (or brings it to the front), or closes it. */
    void requestEditor (bool open, const std::string& title = {}) noexcept;
    struct EditorStatus
    {
        bool settled = true;  // the host has done what was last asked
        bool open = false;
        std::string error;
    };
    EditorStatus editorStatus() const;
    /** Asks the host to save the plugin's sound to a file; see saveStatus(). Returns the request's number. */
    std::uint64_t requestSave (const std::string& path) noexcept;
    struct SaveStatus
    {
        std::uint64_t done = 0;
        ipc::SaveResult result = ipc::SaveResult::failed;
        std::string error;
    };
    SaveStatus saveStatus() const;

    // --- Watchdog / control thread.
    void setOnline (bool) noexcept;
    bool isOnline() const noexcept { return online.load (std::memory_order_acquire); }

    // --- Audio thread. Never allocate, lock or wait.
    void queueMidi (const std::uint8_t* bytes, int size, int sampleOffset) noexcept;
    void queueAllNotesOff() noexcept;
    /** Adds the slot's audio into output, then sends this block's request: pullAudio then pushRequest. */
    void process (float* const* output, int numChannels, int numSamples) noexcept;
    /** The first half of process(): adds the audio the host rendered for the previous block. MIDI
        queued after this, before pushRequest(), still goes with this block's request. */
    void pullAudio (float* const* output, int numChannels, int numSamples) noexcept;
    /** The second half: sends this block's request (or keeps its MIDI for the next one). */
    void pushRequest (int numSamples) noexcept;

    struct Stats
    {
        std::uint64_t blocks = 0, lateBlocks = 0, requests = 0, replies = 0, droppedMidi = 0;
    };
    Stats stats() const noexcept;
    /** Online, the host reports ready, and it has prepared for the current config. */
    bool isReady() const noexcept;

private:
    void consumeReply() noexcept;
    void sendRequest (int numSamples) noexcept;
    void resetAudioState (bool clearMidi) noexcept;

    std::string baseName;
    std::unique_ptr<ipc::SharedMemory> memory;
    std::unique_ptr<ipc::WakeSignal> wake;
    ipc::SlotShared* shm = nullptr;
    std::atomic<bool> online { false };

    // Audio-thread state.
    std::array<ipc::MidiEvent, ipc::maxMidiEvents> pending {};
    int numPending = 0;
    bool carryOver = false;  // pending events are from an earlier block: play them at offset 0
    std::uint64_t lastConsumed = 0;
    int lastRequestSamples = 0;
    bool wasReady = false;
    bool pulledReady = false, pulledInFlight = false;  // from pullAudio, for pushRequest
    static constexpr int ringSize = 2 * ipc::maxBlockSize;
    std::vector<float> ring[ipc::maxChannels];  // sized once in the constructor
    int ringRead = 0, ringCount = 0;

    std::atomic<std::uint64_t> blockCount { 0 }, lateCount { 0 }, requestCount { 0 }, replyCount { 0 }, droppedMidiCount { 0 };
};
}
