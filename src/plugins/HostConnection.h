#pragma once

#include "plugins/Renderer.h"
#include "plugins/ipc/Protocol.h"
#include "plugins/ipc/SharedMemory.h"

#include <memory>
#include <string>
#include <vector>

namespace livedaw
{
/** The host process's side of a slot: opens the app's shared memory and serves render requests. */
class HostConnection
{
public:
    /** Opens the slot the app created under baseName. Throws std::runtime_error if it can't. */
    explicit HostConnection (const std::string& baseName);

    ipc::SlotShared& shared() noexcept { return *shm; }

    /** Prepares the renderer for the app's current config, adopts any request left by a previous
        host, and reports ready. Call once, after the plugin has loaded. */
    void markReady (Renderer&);

    /** Reports that the plugin couldn't load; the app shows the reason. */
    void markFailed (const std::string& reason) noexcept;

    /** One turn of the host loop: wait up to timeoutMs for a request, beat the heartbeat, apply any
        new config, and render if a request is waiting. Returns true if it rendered a block. */
    bool serviceOnce (Renderer&, int timeoutMs);

    /** Host main thread (never the real-time one): loads the preset the app asked for, if it
        asked for a new one, and reports the outcome. Returns true if it tried one. Call it once
        before markReady (with startup = true) so a restarted host comes back with the same sound,
        then regularly. */
    bool servicePreset (Renderer&, bool startup = false);

    /** What shows the plugin's window; the host's main program implements it (it needs a GUI). */
    class Editor
    {
    public:
        virtual ~Editor() = default;
        virtual bool open (const std::string& title, std::string& error) = 0;  // or brings it to the front
        virtual void close() = 0;
        virtual bool isOpen() const = 0;
    };
    /** Host main thread, regularly: opens or closes the plugin's window as the app asks, and saves
        its sound when asked. Returns true if it did either. */
    bool serviceEditor (Renderer&, Editor*);

private:
    std::string keptPath;                  // the sound the plugin has is the one in this file: no need to load it
    std::vector<std::uint8_t> baseline;    // the sound when the window opened or was last saved
    void applyConfigIfChanged (Renderer&);

    std::unique_ptr<ipc::SharedMemory> memory;
    std::unique_ptr<ipc::WakeSignal> wake;
    ipc::SlotShared* shm = nullptr;
};
}
