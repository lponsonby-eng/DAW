#pragma once

#include <juce_audio_devices/juce_audio_devices.h>

#include "controllers/ControlActions.h"
#include "controllers/Mapping.h"
#include "controllers/Router.h"
#include "engine/Engine.h"
#include "engine/SpscQueue.h"

#include <functional>
#include <memory>
#include <vector>

namespace livedaw
{
/**
 * Connects MIDI input devices to controller mappings. Each enabled device gets its own router
 * (from the first mapping whose match fits its name, or none), registered as that device's
 * MIDI callback. Messages no binding claims go to the plugin, as before phase 5.
 *
 * Message thread: refresh() when devices may have changed; drain() from a timer.
 */
class ControllerHub
{
public:
    ControllerHub (juce::AudioDeviceManager&, Engine&);
    ~ControllerHub();

    /** Loads mappings: files in userFolder replace bundled files of the same name. Returns
        problems found (a bad file is skipped, not fatal). */
    juce::StringArray loadMappings (const juce::File& bundledFolder, const juce::File& userFolder);

    /** Matches enabled MIDI inputs to routers: adds new devices, drops gone ones. */
    void refresh();

    struct Event
    {
        juce::String device;
        controllers::ControlEvent event;  // binding < 0: not mapped, went to the plugin
    };
    /** Every handled or passed-through message since the last call, oldest first. */
    void drain (const std::function<void (const Event&)>& fn);

    /** MIDI learn: binds the control in event (from device) to action and saves the device's
        mapping to the user folder, then reloads. Returns what was learned, or the problem. */
    juce::String learn (const juce::String& device, const controllers::ControlEvent& event, controllers::Action action, int track);

    /** One line per device: its name and the mapping it uses. */
    juce::StringArray describe() const;
    /** Connected devices with no PANIC control (no mapping, or a mapping without one). */
    juce::StringArray devicesWithoutPanic() const;

    /** Forgets knob pickup state (new song or mapping). */
    controllers::ControlActions& actions() noexcept { return controlActions; }

private:
    struct Device;

    juce::AudioDeviceManager& deviceManager;
    Engine& engine;
    std::vector<controllers::Mapping> mappings;
    std::vector<juce::String> mappingFiles;  // file name of each mapping
    juce::File bundled, user;
    std::vector<std::unique_ptr<controllers::RouteTable>> tables;  // kept until exit: routers may read them
    std::vector<std::unique_ptr<Device>> devices;
    controllers::ControlActions controlActions;
};
}
