#include "plugins/PluginSlot.h"

#include <cstring>

#include <algorithm>
#include <new>

namespace livedaw
{
PluginSlot::PluginSlot (const std::string& name)
    : baseName (name),
      memory (ipc::SharedMemory::create (name, sizeof (ipc::SlotShared))),
      wake (ipc::WakeSignal::create (ipc::requestSignalName (name))),
      shm (new (memory->data()) ipc::SlotShared())
{
    for (auto& channel : ring)
        channel.assign (static_cast<std::size_t> (ringSize), 0.0f);
}

void PluginSlot::prepare (double sampleRate, int maxSamplesPerBlock) noexcept
{
    shm->sampleRate = sampleRate;
    shm->maxSamplesPerBlock = std::clamp (maxSamplesPerBlock, 1, ipc::maxBlockSize);
    shm->configSeq.fetch_add (1, std::memory_order_release);
    resetAudioState (true);
}

std::uint64_t PluginSlot::requestPreset (const std::string& path) noexcept
{
    const auto n = std::min (path.size(), static_cast<std::size_t> (ipc::presetPathSize - 1));
    std::memcpy (shm->presetPath, path.data(), n);
    shm->presetPath[n] = '\0';
    return shm->presetSeq.fetch_add (1, std::memory_order_acq_rel) + 1;
}

PluginSlot::PresetStatus PluginSlot::presetStatus() const
{
    PresetStatus s;
    s.requested = shm->presetSeq.load (std::memory_order_acquire);
    s.done = shm->presetAck.load (std::memory_order_acquire);
    char copy[ipc::errorTextSize];
    std::memcpy (copy, shm->presetError, sizeof copy);
    copy[ipc::errorTextSize - 1] = '\0';
    s.error = copy;
    return s;
}

void PluginSlot::requestEditor (bool open, const std::string& title) noexcept
{
    const auto n = std::min (title.size(), static_cast<std::size_t> (ipc::errorTextSize - 1));
    std::memcpy (shm->editorTitle, title.data(), n);
    shm->editorTitle[n] = '\0';
    shm->editorWanted.store (open ? 1u : 0u);
    shm->editorSeq.fetch_add (1, std::memory_order_acq_rel);
}

namespace
{
    std::string textFrom (const char (&from)[ipc::errorTextSize])
    {
        char copy[ipc::errorTextSize];
        std::memcpy (copy, from, sizeof copy);
        copy[ipc::errorTextSize - 1] = '\0';
        return copy;
    }
}

PluginSlot::EditorStatus PluginSlot::editorStatus() const
{
    EditorStatus s;
    s.settled = shm->editorAck.load (std::memory_order_acquire) == shm->editorSeq.load (std::memory_order_acquire);
    s.open = shm->editorOpen.load (std::memory_order_acquire) != 0;
    s.error = textFrom (shm->editorError);
    return s;
}

std::uint64_t PluginSlot::requestSave (const std::string& path) noexcept
{
    const auto n = std::min (path.size(), static_cast<std::size_t> (ipc::presetPathSize - 1));
    std::memcpy (shm->savePath, path.data(), n);
    shm->savePath[n] = '\0';
    return shm->saveSeq.fetch_add (1, std::memory_order_acq_rel) + 1;
}

PluginSlot::SaveStatus PluginSlot::saveStatus() const
{
    SaveStatus s;
    s.done = shm->saveAck.load (std::memory_order_acquire);
    s.result = static_cast<ipc::SaveResult> (shm->saveResult.load());
    s.error = textFrom (shm->saveError);
    return s;
}

void PluginSlot::setOnline (bool shouldBeOnline) noexcept
{
    online.store (shouldBeOnline, std::memory_order_release);
}

bool PluginSlot::isReady() const noexcept
{
    return online.load (std::memory_order_acquire)
        && shm->hostState.load (std::memory_order_acquire) == ipc::HostState::ready
        && shm->configAck.load (std::memory_order_acquire) == shm->configSeq.load (std::memory_order_acquire);
}

PluginSlot::Stats PluginSlot::stats() const noexcept
{
    return { blockCount.load(), lateCount.load(), requestCount.load(), replyCount.load(), droppedMidiCount.load() };
}

void PluginSlot::resetAudioState (bool clearMidi) noexcept
{
    if (clearMidi)
    {
        numPending = 0;
        carryOver = false;
    }
    ringRead = ringCount = 0;
    // Any reply still on its way belongs to the old state: never play it.
    lastConsumed = shm->requestSeq.load (std::memory_order_relaxed);
}

void PluginSlot::queueMidi (const std::uint8_t* bytes, int size, int sampleOffset) noexcept
{
    if (size < 1 || size > 3)
        return;
    if (numPending >= ipc::maxMidiEvents)
    {
        droppedMidiCount.fetch_add (1, std::memory_order_relaxed);
        return;
    }
    auto& e = pending[static_cast<std::size_t> (numPending++)];
    e.sampleOffset = static_cast<std::uint32_t> (std::max (0, sampleOffset));
    e.size = static_cast<std::uint8_t> (size);
    std::copy (bytes, bytes + size, e.bytes);
}

void PluginSlot::queueAllNotesOff() noexcept
{
    for (std::uint8_t ch = 0; ch < 16; ++ch)
    {
        const std::uint8_t allNotesOff[] = { static_cast<std::uint8_t> (0xb0 | ch), 123, 0 };
        const std::uint8_t allSoundOff[] = { static_cast<std::uint8_t> (0xb0 | ch), 120, 0 };
        queueMidi (allNotesOff, 3, 0);
        queueMidi (allSoundOff, 3, 0);
    }
}

void PluginSlot::consumeReply() noexcept
{
    const int n = std::clamp (lastRequestSamples, 0, ipc::maxBlockSize);
    for (int i = 0; i < n; ++i)
    {
        if (ringCount == ringSize)  // full: drop the oldest sample rather than grow latency
        {
            ringRead = (ringRead + 1) % ringSize;
            --ringCount;
        }
        const int write = (ringRead + ringCount) % ringSize;
        for (int ch = 0; ch < ipc::maxChannels; ++ch)
            ring[ch][static_cast<std::size_t> (write)] = shm->output[ch][i];
        ++ringCount;
    }
    replyCount.fetch_add (1, std::memory_order_relaxed);
}

void PluginSlot::sendRequest (int numSamples) noexcept
{
    shm->numSamples = numSamples;
    shm->numMidiEvents = numPending;
    for (int i = 0; i < numPending; ++i)
    {
        auto e = pending[static_cast<std::size_t> (i)];
        if (carryOver)
            e.sampleOffset = 0;
        e.sampleOffset = std::min (e.sampleOffset, static_cast<std::uint32_t> (std::max (0, numSamples - 1)));
        shm->midi[i] = e;
    }
    numPending = 0;
    carryOver = false;
    lastRequestSamples = numSamples;
    const auto next = shm->requestSeq.load (std::memory_order_relaxed) + 1;
    shm->requestSeq.store (next, std::memory_order_release);
    wake->post();
    requestCount.fetch_add (1, std::memory_order_relaxed);
}

void PluginSlot::process (float* const* output, int numChannels, int numSamples) noexcept
{
    pullAudio (output, numChannels, numSamples);
    pushRequest (numSamples);
}

void PluginSlot::pullAudio (float* const* output, int numChannels, int numSamples) noexcept
{
    blockCount.fetch_add (1, std::memory_order_relaxed);

    const bool ready = isReady();
    if (! ready)
    {
        if (wasReady || numPending > 0 || ringCount > 0)
            resetAudioState (true);  // a dead or restarting host gets no MIDI; the new one starts clean
        wasReady = false;
        pulledReady = false;
        return;
    }
    if (! wasReady)
    {
        resetAudioState (false);  // keep MIDI queued in this block
        wasReady = true;
    }

    // 1. Collect the host's reply for the previous request, if it has arrived.
    const auto requested = shm->requestSeq.load (std::memory_order_relaxed);
    const auto done = shm->doneSeq.load (std::memory_order_acquire);
    const bool inFlight = requested != done;
    pulledReady = true;
    pulledInFlight = inFlight;
    if (! inFlight && done > lastConsumed)
    {
        consumeReply();
        lastConsumed = done;
    }
    else if (inFlight)
    {
        lateCount.fetch_add (1, std::memory_order_relaxed);
    }

    // 2. Play what we have; anything missing is silence.
    const int available = std::min (numSamples, ringCount);
    for (int i = 0; i < available; ++i)
    {
        const auto at = static_cast<std::size_t> ((ringRead + i) % ringSize);
        for (int ch = 0; ch < numChannels; ++ch)
            if (output[ch] != nullptr)
                output[ch][i] += ring[std::min (ch, ipc::maxChannels - 1)][at];
    }
    ringRead = (ringRead + available) % ringSize;
    ringCount -= available;

}

void PluginSlot::pushRequest (int numSamples) noexcept
{
    if (! pulledReady)
    {
        numPending = 0;  // a dead or restarting host gets no MIDI
        carryOver = false;
        return;
    }
    // 3. Send this block's request, or keep the MIDI for the next one.
    if (pulledInFlight || numSamples > ipc::maxBlockSize)
        carryOver = numPending > 0;
    else
        sendRequest (numSamples);
}
}
