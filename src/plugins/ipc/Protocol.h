#pragma once

#include <atomic>
#include <cstdint>
#include <string>

namespace livedaw::ipc
{
/** Layout of one plugin slot's shared memory. Both processes are built from this header.
    Everything is fixed size; nothing is a pointer. The app creates it (placement new), the host opens it.

    Request/reply, one in flight at a time:
      app:  fill numSamples + midi, then requestSeq.store(n, release), then post the wake signal
      host: requestSeq.load(acquire) > doneSeq → render into output, then doneSeq.store(n, release)
      app:  doneSeq.load(acquire) == requestSeq → read output                                         */
inline constexpr std::uint32_t protocolMagic = 0x4C444157;  // "LDAW"
inline constexpr std::uint32_t protocolVersion = 3;  // 2: presets, 3: the plugin's window and saved sounds
inline constexpr int maxBlockSize = 4096;
inline constexpr int maxChannels = 2;
inline constexpr int maxMidiEvents = 256;
inline constexpr int errorTextSize = 256;
inline constexpr int presetPathSize = 1024;

struct MidiEvent
{
    std::uint32_t sampleOffset = 0;
    std::uint8_t size = 0;  // 1 to 3
    std::uint8_t bytes[3] {};
};

enum class HostState : std::uint32_t
{
    notStarted = 0,
    starting = 1,
    ready = 2,
    failed = 3,  // the host wrote a reason into errorText and is exiting
};

enum class SaveResult : std::uint32_t
{
    failed = 0,
    saved = 1,
    unchanged = 2,  // the sound is as it was when the window opened: no file written
};

struct SlotShared
{
    std::uint32_t magic = protocolMagic;
    std::uint32_t version = protocolVersion;

    // Configuration, written by the app (not on the audio thread), then configSeq bumped.
    double sampleRate = 48000.0;
    std::int32_t maxSamplesPerBlock = 512;
    std::atomic<std::uint64_t> configSeq { 0 };
    std::atomic<std::uint64_t> configAck { 0 };  // host: the config it has prepared for

    // Liveness.
    std::atomic<std::uint64_t> appHeartbeat { 0 };   // app watchdog; the host exits if it stops
    std::atomic<std::uint64_t> hostHeartbeat { 0 };  // host loop; the watchdog restarts it if it stops
    std::atomic<HostState> hostState { HostState::notStarted };
    std::atomic<std::int64_t> hostProcessId { 0 };

    // One request in flight.
    std::atomic<std::uint64_t> requestSeq { 0 };
    std::atomic<std::uint64_t> doneSeq { 0 };
    std::int32_t numSamples = 0;
    std::int32_t numMidiEvents = 0;
    MidiEvent midi[maxMidiEvents] {};
    float output[maxChannels][maxBlockSize] {};

    // Host metrics, for the stats panel.
    std::atomic<std::uint32_t> lastRenderMicros { 0 };
    std::atomic<std::uint32_t> peakRenderMicros { 0 };

    char errorText[errorTextSize] {};

    // The preset, chosen on the app's message thread and loaded on the host's main thread (never
    // its real-time thread). The app writes presetPath (UTF-8; "" means the sound the plugin had
    // when it loaded), then bumps presetSeq. The host copies the path, checks presetSeq didn't
    // move meanwhile, loads it, writes presetError ("" if it loaded), then stores presetAck.
    // The memory outlives the host, so a restarted host loads presetPath before it reports ready.
    char presetPath[presetPathSize] {};
    std::atomic<std::uint64_t> presetSeq { 0 };
    std::atomic<std::uint64_t> presetAck { 0 };
    char presetError[errorTextSize] {};

    // The plugin's own window (phase 21), opened by the host process so a crashing editor can't take
    // the app down. The app sets editorWanted, then bumps editorSeq (again to bring it to the front);
    // the host stores editorOpen (false when the musician closes it), then editorAck.
    std::atomic<std::uint32_t> editorWanted { 0 };
    std::atomic<std::uint64_t> editorSeq { 0 };
    std::atomic<std::uint64_t> editorAck { 0 };
    std::atomic<std::uint32_t> editorOpen { 0 };
    char editorTitle[errorTextSize] {};
    char editorError[errorTextSize] {};

    // Saving the plugin's sound to a file, on the host's main thread: written as presetPath is.
    char savePath[presetPathSize] {};
    std::atomic<std::uint64_t> saveSeq { 0 };
    std::atomic<std::uint64_t> saveAck { 0 };
    std::atomic<std::uint32_t> saveResult { 0 };  // SaveResult
    char saveError[errorTextSize] {};
};

static_assert (std::atomic<std::uint64_t>::is_always_lock_free, "shared atomics must be lock-free");
static_assert (std::atomic<HostState>::is_always_lock_free, "shared atomics must be lock-free");
static_assert (std::atomic<std::int64_t>::is_always_lock_free, "shared atomics must be lock-free");

/** Names derived from a slot's base name. */
inline std::string requestSignalName (const std::string& base) { return base + "-req"; }
}
