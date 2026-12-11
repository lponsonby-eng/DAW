#include "app/ControllerHub.h"

#include "controllers/Learn.h"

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
        // Not mapped: to the plugin, and to the monitor (and MIDI learn). kind says whether a
        // binding could use it.
        ControlEvent e;
        e.binding = -1;
        e.kind = Router::identify (raw, size, e) ? ControlEvent::Kind::press : ControlEvent::Kind::ignored;
        if (e.kind == ControlEvent::Kind::ignored)
        {
            e.size = static_cast<std::uint8_t> (std::min (size, 3));
            for (int i = 0; i < e.size; ++i)
                e.bytes[static_cast<std::size_t> (i)] = raw[i];
        }
        if (size <= 3)
            engine.pushMidi (raw, size);
        else if (e.kind == ControlEvent::Kind::ignored)
            return;  // other SysEx: nothing to do with it
        passedThrough.push (e);  // dropped if the monitor isn't keeping up: it's only for display
    }

    Engine& engine;
    Router router;
    SpscQueue<ControlEvent, 256> passedThrough;
    juce::String identifier, name, mappingName;
    bool hasPanic = false;  // its mapping has a PANIC control
};

ControllerHub::ControllerHub (juce::AudioDeviceManager& dm, Engine& e) : deviceManager (dm), engine (e) {}

ControllerHub::~ControllerHub()
{
    for (auto& d : devices)
        deviceManager.removeMidiInputDeviceCallback (d->identifier, d.get());
}

juce::StringArray ControllerHub::loadMappings (const juce::File& bundledFolder, const juce::File& userFolder)
{
    bundled = bundledFolder;
    user = userFolder;
    juce::StringArray problems;
    std::map<juce::String, juce::File> files;  // by file name: the user's copy wins
    for (const auto& folder : { bundledFolder, userFolder })
        for (const auto& f : folder.findChildFiles (juce::File::findFiles, false, "*.json"))
            files[f.getFileName()] = f;

    mappings.clear();
    mappingFiles.clear();
    for (const auto& [fileName, file] : files)
    {
        auto loaded = loadMappingFile (file.getFullPathName().toStdString());
        if (loaded.mapping)
        {
            mappings.push_back (std::move (*loaded.mapping));
            mappingFiles.push_back (fileName);
        }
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
            device->hasPanic = controllers::hasPanic (*mapping);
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

juce::String ControllerHub::learn (const juce::String& device, const ControlEvent& event, Action action, int track)
{
    const auto* existing = findMapping (mappings, device.toStdString());
    const auto index = existing == nullptr ? -1 : static_cast<int> (existing - mappings.data());
    const auto base = existing != nullptr ? *existing : mappingForDevice (device.toStdString());
    const auto result = controllers::learn (base, event.control, event.channel, event.number, action, track);
    if (! result.mapping)
        return "not learned: " + juce::String (result.problem);

    const auto fileName = index >= 0 ? mappingFiles[static_cast<std::size_t> (index)]
                                     : juce::File::createLegalFileName (device.toLowerCase().replaceCharacter (' ', '-')) + ".json";
    user.createDirectory();
    const auto target = user.getChildFile (fileName);
    if (const auto error = saveMappingFile (target.getFullPathName().toStdString(), *result.mapping); ! error.empty())
        return "not learned: " + juce::String (error);
    const auto problems = loadMappings (bundled, user);
    return "learned " + juce::String (result.description) + " (saved to " + target.getFullPathName() + ")"
         + (problems.isEmpty() ? juce::String() : "; " + problems.joinIntoString ("; "));
}

juce::StringArray ControllerHub::devicesWithoutPanic() const
{
    juce::StringArray names;
    for (const auto& d : devices)
        if (! d->hasPanic)
            names.add (d->name);
    return names;
}

juce::StringArray ControllerHub::describe() const
{
    juce::StringArray lines;
    for (const auto& d : devices)
        lines.add (d->name + ": " + (d->mappingName.isEmpty() ? juce::String ("no mapping, keys to plugin") : d->mappingName));
    return lines;
}
}
