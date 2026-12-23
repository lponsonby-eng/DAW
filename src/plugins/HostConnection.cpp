#include "plugins/HostConnection.h"

#include "plugins/Presets.h"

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
    // The window went with the last host, and isn't reopened by itself: it may be what crashed.
    shm->editorOpen.store (0);
    shm->editorAck.store (shm->editorSeq.load());
    if (const auto seq = shm->saveSeq.load(); seq != shm->saveAck.load())
    {
        constexpr char why[] = "The plugin restarted before its sound was saved.";
        std::memcpy (shm->saveError, why, sizeof why);
        shm->saveResult.store (static_cast<std::uint32_t> (ipc::SaveResult::failed));
        shm->saveAck.store (seq);
    }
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
    std::string error, ignored;
    if (startup && path.empty())
        error.clear();  // nothing chosen: keep the plugin's own sound
    else if (! path.empty() && path == keptPath)
        error.clear();  // just saved from this plugin: it already sounds like this
    else if (! renderer.loadPreset (path, error) && error.empty())
        error = "the preset didn't load";
    else
        keptPath.clear();
    if (! baseline.empty() && path != keptPath)
        renderer.saveSound (baseline, ignored);  // a new starting point for what the window changes
    const auto n = std::min (error.size(), static_cast<std::size_t> (ipc::errorTextSize - 1));
    std::memcpy (shm->presetError, error.data(), n);
    shm->presetError[n] = '\0';
    shm->presetAck.store (seq, std::memory_order_release);
    return true;
}

namespace
{
    void writeText (char (&to)[ipc::errorTextSize], const std::string& text)
    {
        const auto n = std::min (text.size(), sizeof to - 1);
        std::memcpy (to, text.data(), n);
        to[n] = '\0';
    }
}

bool HostConnection::serviceEditor (Renderer& renderer, Editor* editor)
{
    bool did = false;
    if (const auto seq = shm->editorSeq.load (std::memory_order_acquire); seq != shm->editorAck.load (std::memory_order_relaxed))
    {
        std::string error, ignored;
        if (editor == nullptr)
            error = "This plugin has no window.";
        else if (shm->editorWanted.load() != 0)
        {
            if (! editor->isOpen())
                renderer.saveSound (baseline, ignored);
            char title[ipc::errorTextSize];
            std::memcpy (title, shm->editorTitle, sizeof title);
            title[sizeof title - 1] = '\0';
            if (! editor->open (title, error) && error.empty())
                error = "The plugin's window didn't open.";
        }
        else
            editor->close();
        writeText (shm->editorError, error);
        shm->editorOpen.store (editor != nullptr && editor->isOpen() ? 1u : 0u);
        shm->editorAck.store (seq, std::memory_order_release);
        did = true;
    }
    else if (editor != nullptr)
        shm->editorOpen.store (editor->isOpen() ? 1u : 0u, std::memory_order_release);

    if (const auto seq = shm->saveSeq.load (std::memory_order_acquire); seq != shm->saveAck.load (std::memory_order_relaxed))
    {
        char path[ipc::presetPathSize];
        std::memcpy (path, shm->savePath, sizeof path);
        path[sizeof path - 1] = '\0';
        std::string error;
        std::vector<std::uint8_t> bytes;
        auto result = ipc::SaveResult::failed;
        if (renderer.saveSound (bytes, error))
        {
            if (! baseline.empty() && bytes == baseline)
                result = ipc::SaveResult::unchanged;
            else if (presets::writeFile (presets::pathFromUtf8 (path), presets::wrapSound (renderer.soundId(), bytes), error))
            {
                result = ipc::SaveResult::saved;
                keptPath = path;
                baseline = std::move (bytes);
            }
        }
        writeText (shm->saveError, error);
        shm->saveResult.store (static_cast<std::uint32_t> (result));
        shm->saveAck.store (seq, std::memory_order_release);
        did = true;
    }
    return did;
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
