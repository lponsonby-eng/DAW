#include "app/ControllerHub.h"

#include <map>

namespace livedaw
{
using namespace controllers;

struct ControllerHub::Device final : public juce::MidiInputCallback
{
    Device (Engine& e, juce::String id, juce::String deviceName) : engine (e), router (e), identifier (std::move (id)), name (std::move (deviceName)) {}

    // MIDI thread.
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& message) override
    {
        const auto* raw = message.getRawData();
        const int size = message.getRawDataSize();
        if (size < 1 || raw[0] == 0xF8 || raw[0] == 0xFE)
            return;  // clock and active sensing would only flood the queues
        if (router.handle (raw, size, juce::Time::getMillisecondCounterHiRes() * 0.001))
            return;
        if (size > 3)
            return;  // other SysEx: nothing to do with it
        engine.pushMidi (raw, size);
        ControlEvent e;  // for the MIDI monitor: not mapped, went to the plugin
        e.binding = -1;
        e.size = static_cast<std::uint8_t> (size);
        for (int i = 0; i < size; ++i)
            e.bytes[static_cast<std::size_t> (i)] = raw[i];
        passedThrough.push (e);  // dropped if the monitor isn't keeping up: it's only for display
    }

    Engine& engine;
    Router router;
    SpscQueue<ControlEvent, 256> passedThrough;
    juce::String identifier, name, mappingName;
};

ControllerHub::ControllerHub (juce::AudioDeviceManager& dm, Engine& e) : deviceManager (dm), engine (e) {}

ControllerHub::~ControllerHub()
{
    for (auto& d : devices)
        deviceManager.removeMidiInputDeviceCallback (d->identifier, d.get());
}

juce::StringArray ControllerHub::loadMappings (const juce::File& bundledFolder, const juce::File& userFolder)
{
    juce::StringArray problems;
    std::map<juce::String, juce::File> files;  // by file name: the user's copy wins
    for (const auto& folder : { bundledFolder, userFolder })
        for (const auto& f : folder.findChildFiles (juce::File::findFiles, false, "*.json"))
            files[f.getFileName()] = f;

    mappings.clear();
    for (const auto& [fileName, file] : files)
    {
        auto loaded = loadMappingFile (file.getFullPathName().toStdString());
        if (loaded.mapping)
            mappings.push_back (std::move (*loaded.mapping));
        else
            problems.add (juce::String (loaded.error));
    }

    // Re-match every device to the new mappings.
    for (auto& d : devices)
        deviceManager.removeMidiInputDeviceCallback (d->identifier, d.get());
    devices.clear();
    controlActions.reset();
    refresh();
    return problems;
}

void ControllerHub::refresh()
{
    const auto available = juce::MidiInput::getAvailableDevices();
    const auto enabled = [&] (const juce::String& id) {
        return deviceManager.isMidiInputDeviceEnabled (id)
            && std::any_of (available.begin(), available.end(), [&id] (const juce::MidiDeviceInfo& i) { return i.identifier == id; });
    };

    for (auto it = devices.begin(); it != devices.end();)
    {
        if (enabled ((*it)->identifier))
        {
            ++it;
            continue;
        }
        deviceManager.removeMidiInputDeviceCallback ((*it)->identifier, it->get());  // no more calls after this
        it = devices.erase (it);
    }

    for (const auto& info : available)
    {
        if (! deviceManager.isMidiInputDeviceEnabled (info.identifier))
            continue;
        if (std::any_of (devices.begin(), devices.end(), [&info] (const auto& d) { return d->identifier == info.identifier; }))
            continue;
        auto device = std::make_unique<Device> (engine, info.identifier, info.name);
        if (const auto* mapping = findMapping (mappings, info.name.toStdString()))
        {
            tables.push_back (std::make_unique<RouteTable> (*mapping));
            device->router.setTable (tables.back().get());
            device->mappingName = juce::String (mapping->name);
        }
        deviceManager.addMidiInputDeviceCallback (info.identifier, device.get());
        devices.push_back (std::move (device));
    }
}

void ControllerHub::drain (const std::function<void (const Event&)>& fn)
{
    for (auto& d : devices)
    {
        ControlEvent e;
        while (d->router.pop (e))
            fn ({ d->name, e });
        while (d->passedThrough.pop (e))
            fn ({ d->name, e });
    }
}

juce::StringArray ControllerHub::describe() const
{
    juce::StringArray lines;
    for (const auto& d : devices)
        lines.add (d->name + ": " + (d->mappingName.isEmpty() ? juce::String ("no mapping, keys to plugin") : d->mappingName));
    return lines;
}
}
