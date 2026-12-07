#include "plugins/HostConnection.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <stdexcept>

namespace livedaw
{
HostConnection::HostConnection (const std::string& baseName)
    : memory (ipc::SharedMemory::open (baseName, sizeof (ipc::SlotShared))),
      wake (ipc::WakeSignal::open (ipc::requestSignalName (baseName))),
      shm (static_cast<ipc::SlotShared*> (memory->data()))
{
    if (shm->magic != ipc::protocolMagic || shm->version != ipc::protocolVersion)
        throw std::runtime_error ("slot " + baseName + " uses a different protocol version");
    shm->hostProcessId.store (ipc::currentProcessId());
    shm->hostState.store (ipc::HostState::starting);
}

void HostConnection::applyConfigIfChanged (Renderer& renderer)
{
    const auto seq = shm->configSeq.load (std::memory_order_acquire);
    if (seq == shm->configAck.load (std::memory_order_relaxed))
        return;
    renderer.prepare (shm->sampleRate, std::min<int> (shm->maxSamplesPerBlock, ipc::maxBlockSize));
    shm->configAck.store (seq, std::memory_order_release);
}

void HostConnection::markReady (Renderer& renderer)
{
    shm->configAck.store (0);  // force a prepare for whatever the app has configured
    if (shm->configSeq.load (std::memory_order_acquire) == 0)
        renderer.prepare (shm->sampleRate, std::min<int> (shm->maxSamplesPerBlock, ipc::maxBlockSize));
    applyConfigIfChanged (renderer);
    // A request a previous host died on is dropped, not rendered.
    shm->doneSeq.store (shm->requestSeq.load (std::memory_order_acquire), std::memory_order_release);
    shm->hostState.store (ipc::HostState::ready, std::memory_order_release);
}

void HostConnection::markFailed (const std::string& reason) noexcept
{
    const auto n = std::min (reason.size(), static_cast<std::size_t> (ipc::errorTextSize - 1));
    std::memcpy (shm->errorText, reason.data(), n);
    shm->errorText[n] = '\0';
    shm->hostState.store (ipc::HostState::failed, std::memory_order_release);
}

bool HostConnection::servicePreset (Renderer& renderer, bool startup)
{
    auto seq = shm->presetSeq.load (std::memory_order_acquire);
    if (! startup && seq == shm->presetAck.load (std::memory_order_relaxed))
        return false;
    // Copy the path, then check the app didn't write a new one meanwhile.
    std::string path;
    for (;;)
    {
        char copy[ipc::presetPathSize];
        std::memcpy (copy, shm->presetPath, sizeof copy);
        copy[ipc::presetPathSize - 1] = '\0';
        path = copy;
        const auto again = shm->presetSeq.load (std::memory_order_acquire);
        if (again == seq)
            break;
        seq = again;
    }
    std::string error;
    if (startup && path.empty())
        error.clear();  // nothing chosen: keep the plugin's own sound
    else if (! renderer.loadPreset (path, error) && error.empty())
        error = "the preset didn't load";
    const auto n = std::min (error.size(), static_cast<std::size_t> (ipc::errorTextSize - 1));
    std::memcpy (shm->presetError, error.data(), n);
    shm->presetError[n] = '\0';
    shm->presetAck.store (seq, std::memory_order_release);
    return true;
}

bool HostConnection::serviceOnce (Renderer& renderer, int timeoutMs)
{
    const auto pending = [this] {
        return shm->requestSeq.load (std::memory_order_acquire) != shm->doneSeq.load (std::memory_order_relaxed);
    };
    if (! pending())
        wake->wait (timeoutMs);
    shm->hostHeartbeat.fetch_add (1, std::memory_order_relaxed);
    applyConfigIfChanged (renderer);

    const auto request = shm->requestSeq.load (std::memory_order_acquire);
    if (request == shm->doneSeq.load (std::memory_order_relaxed))
        return false;

    const auto started = std::chrono::steady_clock::now();
    const int numSamples = std::clamp<int> (shm->numSamples, 0, ipc::maxBlockSize);
    const int numMidi = std::clamp<int> (shm->numMidiEvents, 0, ipc::maxMidiEvents);
    float* channels[ipc::maxChannels] = { shm->output[0], shm->output[1] };
    renderer.render (shm->midi, numMidi, channels, ipc::maxChannels, numSamples);

    const auto micros = static_cast<std::uint32_t> (
        std::chrono::duration_cast<std::chrono::microseconds> (std::chrono::steady_clock::now() - started).count());
    shm->lastRenderMicros.store (micros, std::memory_order_relaxed);
    if (micros > shm->peakRenderMicros.load (std::memory_order_relaxed))
        shm->peakRenderMicros.store (micros, std::memory_order_relaxed);

    shm->doneSeq.store (request, std::memory_order_release);
    return true;
}
}
