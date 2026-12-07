#include "app/MainComponent.h"
#include "common/BuildInfo.h"

namespace livedaw
{
namespace
{
    const juce::Colour background (0xff16181d);
    const juce::Colour panel (0xff20232b);
    const juce::Colour muted (0xff8b90a0);
    const juce::Colour danger (0xffe5484d);
    constexpr int preferredBufferSize = 128;

    juce::PropertiesFile::Options settingsOptions()
    {
        juce::PropertiesFile::Options o;
        o.applicationName = "Live DAW";
        o.filenameSuffix = ".settings";
       #if JUCE_LINUX
        o.folderName = ".config/Live DAW";
       #else
        o.folderName = "Live DAW";
       #endif
        o.osxLibrarySubFolder = "Application Support";
        return o;
    }

    juce::File hostExecutable()
    {
        const auto app = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
#if JUCE_WINDOWS
        return app.getSiblingFile ("LiveDAWPluginHost.exe");
#else
        return app.getSiblingFile ("LiveDAWPluginHost");
#endif
    }

    juce::File defaultPluginFolder()
    {
#if JUCE_WINDOWS
        return juce::File ("C:\\Program Files\\Common Files\\VST3");
#else
        return juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile (".vst3");
#endif
    }

    juce::String ms (double v) { return juce::String (juce::roundToInt (v)) + " ms"; }
}

MainComponent::MainComponent()
    : settings (std::make_unique<juce::PropertiesFile> (settingsOptions()))
{
    try
    {
        slot = std::make_unique<PluginSlot>();
        engine.setPluginSlot (slot.get());
    }
    catch (const std::exception& e)
    {
        slotError = e.what();
    }

    addAndMakeVisible (audioSettingsButton);
    audioSettingsButton.onClick = [this] { openAudioSettings(); };

    addAndMakeVisible (toneButton);
    toneButton.setClickingTogglesState (true);
    toneButton.onClick = [this] { engine.setToneEnabled (toneButton.getToggleState()); };

    addAndMakeVisible (levelSlider);
    levelSlider.setRange (-60.0, 0.0, 0.5);
    levelSlider.setValue (-20.0, juce::dontSendNotification);
    levelSlider.setTextValueSuffix (" dB");
    levelSlider.onValueChange = [this] {
        engine.setToneLevel (juce::Decibels::decibelsToGain (static_cast<float> (levelSlider.getValue())));
    };
    addAndMakeVisible (levelLabel);
    levelLabel.attachToComponent (&levelSlider, true);

    addAndMakeVisible (panicButton);
    panicButton.setColour (juce::TextButton::buttonColourId, danger);
    panicButton.setColour (juce::TextButton::textColourOffId, juce::Colours::white);
    panicButton.onClick = [this] { panic(); };

    addAndMakeVisible (unmuteButton);
    unmuteButton.onClick = [this] { engine.unmute(); };

    addAndMakeVisible (loadPluginButton);
    loadPluginButton.onClick = [this] { choosePlugin(); };
    addAndMakeVisible (testSynthButton);
    testSynthButton.onClick = [this] { usePlugin ({}); };
    addAndMakeVisible (testNoteButton);
    testNoteButton.onStateChange = [this] {
        const bool down = testNoteButton.isDown();
        if (down != testNoteHeld)
        {
            testNoteHeld = down;
            sendTestNote (down);
        }
    };
    addAndMakeVisible (killHostButton);
    killHostButton.onClick = [this] {
        if (supervisor != nullptr)
            supervisor->killHost();
    };

    addAndMakeVisible (playButton);
    playButton.onClick = [this] { togglePlay(); };

    addAndMakeVisible (tempoSlider);
    tempoSlider.setRange (commands::minBpm, commands::maxBpm, 0.1);
    tempoSlider.setTextValueSuffix (" BPM");
    tempoSlider.onValueChange = [this] {
        const auto bpm = tempoSlider.getValue();
        edit (commands::SetTempo { bpm }, "Tempo " + juce::String (bpm, 1), std::string ("tempo"));
    };
    addAndMakeVisible (tempoLabel);
    tempoLabel.attachToComponent (&tempoSlider, true);

    addAndMakeVisible (metronomeButton);
    metronomeButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff2f6fd0));
    metronomeButton.onClick = [this] {
        const bool on = ! store.projected().metronome;
        edit (commands::SetMetronome { on }, on ? "Metronome on" : "Metronome off");
    };

    addAndMakeVisible (waitForBarToggle);
    addAndMakeVisible (cancelQueuedButton);
    cancelQueuedButton.onClick = [this] {
        store.cancelLastPending();
        syncSong();
    };
    addAndMakeVisible (undoButton);
    undoButton.onClick = [this] { undo(); };
    addAndMakeVisible (redoButton);
    redoButton.onClick = [this] { redo(); };

    for (auto* label : { &statusLabel, &statsLabel, &pluginLabel, &songLabel })
    {
        addAndMakeVisible (*label);
        label->setColour (juce::Label::textColourId, juce::Colours::white);
        label->setJustificationType (juce::Justification::topLeft);
        label->setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 14.0f, juce::Font::plain));
    }

    // Buttons would otherwise take focus and swallow Space; keys must always reach PANIC, play and undo.
    for (auto* child : getChildren())
        if (dynamic_cast<juce::Button*> (child) != nullptr)
        {
            child->setWantsKeyboardFocus (false);
            child->setMouseClickGrabsKeyboardFocus (false);
        }

    setWantsKeyboardFocus (true);
    setSize (1000, 900);

    syncSong();
    refreshSongControls();
    initialiseAudio();
    startPluginHost();
    startTimerHz (30);
}

MainComponent::~MainComponent()
{
    stopTimer();
    deviceManager.removeMidiInputDeviceCallback ({}, this);
    deviceManager.removeChangeListener (this);
    deviceManager.removeAudioCallback (&audioHost);
    if (supervisor != nullptr)
        supervisor->stop();
    saveAudioSettings();
    deviceManager.closeAudioDevice();
}

// --- Audio and MIDI ---------------------------------------------------------------------------

void MainComponent::initialiseAudio()
{
    const auto saved = settings->getXmlValue ("audioDevice");
    juce::AudioDeviceManager::AudioDeviceSetup preferred;
    preferred.bufferSize = preferredBufferSize;
    const auto error = deviceManager.initialise (0, 2, saved.get(), true, {}, &preferred);
    if (error.isNotEmpty())
    {
        DBG ("Audio device error: " << error);
    }

    if (saved == nullptr)
    {
#if JUCE_WINDOWS
        // First run: prefer ASIO, the driver the show runs on.
        for (auto* type : deviceManager.getAvailableDeviceTypes())
            if (type->getTypeName() == "ASIO")
            {
                deviceManager.setCurrentAudioDeviceType ("ASIO", true);
                auto setup = deviceManager.getAudioDeviceSetup();
                setup.bufferSize = preferredBufferSize;
                deviceManager.setAudioDeviceSetup (setup, true);
                break;
            }
#endif
        // First run: listen to every MIDI input, so a plugged-in controller just works.
        for (const auto& device : juce::MidiInput::getAvailableDevices())
            deviceManager.setMidiInputDeviceEnabled (device.identifier, true);
    }

    deviceManager.addMidiInputDeviceCallback ({}, this);
    deviceManager.addAudioCallback (&audioHost);
    deviceManager.addChangeListener (this);
    refreshStatus();
}

void MainComponent::handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& message)
{
    // Runs on a MIDI thread. Clock and active sensing would only flood the queue.
    const auto* raw = message.getRawData();
    const int size = message.getRawDataSize();
    if (size < 1 || size > 3 || raw[0] == 0xf8 || raw[0] == 0xfe)
        return;
    engine.pushMidi (raw, size);
}

void MainComponent::sendTestNote (bool on)
{
    const std::uint8_t bytes[] = { static_cast<std::uint8_t> (on ? 0x90 : 0x80), 69, 100 };
    engine.pushMidi (bytes, 3);
}

void MainComponent::saveAudioSettings()
{
    if (auto state = deviceManager.createStateXml())
        settings->setValue ("audioDevice", state.get());
    settings->saveIfNeeded();
}

void MainComponent::changeListenerCallback (juce::ChangeBroadcaster*)
{
    saveAudioSettings();
    engine.resetPeak();
    refreshStatus();
}

void MainComponent::openAudioSettings()
{
    auto selector = std::make_unique<juce::AudioDeviceSelectorComponent> (deviceManager, 0, 0, 2, 2, true, false, true, false);
    selector->setSize (560, 520);
    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned (selector.release());
    options.dialogTitle = "Audio and MIDI settings";
    options.dialogBackgroundColour = background;
    options.useNativeTitleBar = true;
    options.resizable = false;
    options.launchAsync();
}

// --- Plugin host --------------------------------------------------------------------------------

void MainComponent::startPluginHost()
{
    if (slot == nullptr)
        return;
    HostSupervisor::Options options;
    options.hostExecutable = hostExecutable().getFullPathName().toStdString();
    options.pluginPath = settings->getValue ("pluginPath").toStdString();
    supervisor = std::make_unique<HostSupervisor> (*slot, options);
    supervisor->start();
}

void MainComponent::choosePlugin()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose a VST3 instrument", defaultPluginFolder(), "*.vst3");
    const auto chooserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                     | juce::FileBrowserComponent::canSelectDirectories;  // VST3 plugins are usually folders
    chooser->launchAsync (chooserFlags, [this] (const juce::FileChooser& fc) {
        const auto file = fc.getResult();
        if (file != juce::File())
            usePlugin (file.getFullPathName());
    });
}

void MainComponent::usePlugin (const juce::String& path)
{
    settings->setValue ("pluginPath", path);
    settings->saveIfNeeded();
    if (supervisor != nullptr)
        supervisor->setPlugin (path.toStdString());
}

juce::String MainComponent::pluginStatusText()
{
    if (slot == nullptr)
        return "Plugin slot unavailable: " + slotError;
    if (supervisor == nullptr)
        return "Plugin host not started";

    const auto s = supervisor->status();
    const auto path = settings->getValue ("pluginPath");
    const auto name = path.isEmpty() ? juce::String ("built-in test synth") : juce::File (path).getFileName();

    juce::String text;
    text << "Plugin:          " << name << " - ";
    switch (s.state)
    {
        case HostSupervisor::State::stopped:  text << "stopped"; break;
        case HostSupervisor::State::starting: text << "starting..."; break;
        case HostSupervisor::State::running:  text << "running (host pid " << juce::String (s.processId) << ")"; break;
        case HostSupervisor::State::failed:   text << "FAILED: " << juce::String (s.error); break;
    }
    text << "\n";

    const auto stats = slot->stats();
    const auto& shm = slot->shared();
    double blockMs = 0.0;
    if (auto* device = deviceManager.getCurrentAudioDevice())
        blockMs = 1000.0 * device->getCurrentBufferSizeSamples() / device->getCurrentSampleRate();

    text << "Added latency:   1 block (" << juce::String (blockMs, 2) << " ms)"
         << "   late blocks " << juce::String (static_cast<juce::int64> (stats.lateBlocks)) << "\n"
         << "Host render:     last " << juce::String (static_cast<int> (shm.lastRenderMicros.load())) << " us"
         << "   peak " << juce::String (static_cast<int> (shm.peakRenderMicros.load())) << " us"
         << "   startup " << ms (s.startupMs) << "\n"
         << "Host restarts:   " << juce::String (static_cast<juce::int64> (s.restarts));
    if (s.restarts > 0)
        text << "   last recovery " << ms (s.lastRecoveryMs) << "   worst " << ms (s.worstRecoveryMs)
             << "\n                 (" << juce::String (s.lastFailure) << ")";
    return text;
}

// --- Song edits ---------------------------------------------------------------------------------

void MainComponent::edit (const commands::Command& command, const juce::String& label, const std::optional<std::string>& coalesceKey)
{
    if (waitForBarToggle.getToggleState() && engine.isPlaying())
        store.enqueue ({ command }, label.toStdString());
    else
        store.dispatch (command, label.toStdString(), coalesceKey);
    syncSong();
}

void MainComponent::syncSong()
{
    songSync.update (engine.isPlaying());
    if (store.version() != songVersionShown)
        refreshSongControls();
}

void MainComponent::refreshSongControls()
{
    songVersionShown = store.version();
    const auto& song = store.present();
    tempoSlider.setValue (song.bpm, juce::dontSendNotification);
    metronomeButton.setToggleState (song.metronome, juce::dontSendNotification);

    const auto undoLabel = store.undoLabel();
    const auto redoLabel = store.redoLabel();
    undoButton.setButtonText (undoLabel ? "Undo: " + juce::String (*undoLabel) : juce::String ("Undo"));
    redoButton.setButtonText (redoLabel ? "Redo: " + juce::String (*redoLabel) : juce::String ("Redo"));
    undoButton.setEnabled (undoLabel.has_value());
    redoButton.setEnabled (redoLabel.has_value());
    cancelQueuedButton.setEnabled (store.hasPending());
}

void MainComponent::togglePlay()
{
    if (engine.isPlaying())
        engine.stop();
    else
        engine.play();
}

void MainComponent::undo()
{
    store.undo();
    syncSong();
}

void MainComponent::redo()
{
    store.redo();
    syncSong();
}

// --- UI -----------------------------------------------------------------------------------------

void MainComponent::panic()
{
    engine.panic();
    while (store.cancelLastPending()) {}  // nothing queued lands after a PANIC
    syncSong();
    toneButton.setToggleState (false, juce::dontSendNotification);
}

bool MainComponent::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        panic();
        return true;
    }
    if (key == juce::KeyPress::spaceKey)
    {
        togglePlay();
        return true;
    }
    const auto cmd = juce::ModifierKeys::commandModifier;
    if (key == juce::KeyPress ('z', cmd, 0))
    {
        undo();
        return true;
    }
    if (key == juce::KeyPress ('z', cmd | juce::ModifierKeys::shiftModifier, 0) || key == juce::KeyPress ('y', cmd, 0))
    {
        redo();
        return true;
    }
    return false;
}

void MainComponent::refreshStatus()
{
    juce::String text;
    if (auto* device = deviceManager.getCurrentAudioDevice())
    {
        const auto rate = device->getCurrentSampleRate();
        const auto buffer = device->getCurrentBufferSizeSamples();
        const auto latencyMs = 1000.0 * (buffer + device->getOutputLatencyInSamples()) / rate;
        text << device->getTypeName() << ": " << device->getName() << "\n"
             << juce::String (rate / 1000.0, 1) << " kHz, buffer " << buffer << " samples ("
             << juce::String (1000.0 * buffer / rate, 2) << " ms), output latency "
             << juce::String (latencyMs, 1) << " ms";
        if (buffer > preferredBufferSize)
            text << "\nBuffer is above the " << preferredBufferSize << "-sample target";
    }
    else
    {
        text << "No audio device. Choose one in Audio settings.";
    }

    juce::StringArray midiInputs;
    for (const auto& d : juce::MidiInput::getAvailableDevices())
        if (deviceManager.isMidiInputDeviceEnabled (d.identifier))
            midiInputs.add (d.name);
    text << "\nMIDI in: " << (midiInputs.isEmpty() ? juce::String ("none") : midiInputs.joinIntoString (", "));
    statusLabel.setText (text, juce::dontSendNotification);
}

void MainComponent::timerCallback()
{
    syncSong();

    juce::String song;
    if (engine.isPlaying())
    {
        const auto beat = engine.beatInBar();
        song << "Playing   bar " << juce::String (static_cast<juce::int64> (engine.barCount()))
             << "  beat " << juce::String (static_cast<int> (beat) + 1);
    }
    else
    {
        song << "Stopped";
    }
    song << "   " << juce::String (store.present().bpm, 2) << " BPM";
    const auto pending = store.pendingLabels();
    song << "\nWaiting for the next bar: ";
    if (pending.empty())
        song << "nothing";
    for (std::size_t i = 0; i < pending.size(); ++i)
        song << (i > 0 ? ", " : "") << juce::String (pending[i]);
    songLabel.setText (song, juce::dontSendNotification);
    playButton.setButtonText (engine.isPlaying() ? "Stop  (Space)" : "Play  (Space)");

    const auto s = engine.stats();
    juce::String text;
    juce::String dropouts = "n/a";
    if (auto* device = deviceManager.getCurrentAudioDevice())
        if (const auto xruns = device->getXRunCount(); xruns >= 0)
            dropouts = juce::String (xruns);

    text << "Driver dropouts: " << dropouts << "\n"
         << "Engine overruns: " << juce::String (static_cast<juce::int64> (s.overruns))
         << "   load " << juce::String (100.0 * s.lastLoad, 1) << "%"
         << "   peak " << juce::String (100.0 * s.peakLoad, 1) << "%\n"
         << "Device CPU:      " << juce::String (100.0 * deviceManager.getCpuUsage(), 1) << "%\n"
         << "Blocks:          " << juce::String (static_cast<juce::int64> (s.blocks))
         << "   PANICs " << juce::String (static_cast<juce::int64> (s.panics));
    statsLabel.setText (text, juce::dontSendNotification);
    pluginLabel.setText (pluginStatusText(), juce::dontSendNotification);

    const bool isMuted = engine.isMuted();
    unmuteButton.setEnabled (isMuted);
    if (isMuted != mutedShown)
    {
        mutedShown = isMuted;
        repaint();
    }
    if (! engine.isToneEnabled() && toneButton.getToggleState())
        toneButton.setToggleState (false, juce::dontSendNotification);
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (background);
    auto area = getLocalBounds().reduced (24);
    g.setColour (juce::Colours::white);
    g.setFont (juce::FontOptions (26.0f, juce::Font::bold));
    g.drawText ("Live DAW", area.removeFromTop (36), juce::Justification::topLeft);
    g.setColour (muted);
    g.setFont (juce::FontOptions (14.0f));
    g.drawText ("Version " + juce::String (std::string (buildVersion())) + " - phase 3: commands, undo, next-bar queue",
                area.removeFromTop (20), juce::Justification::topLeft);

    if (mutedShown)
    {
        auto banner = getLocalBounds().removeFromBottom (44);
        g.setColour (danger);
        g.fillRect (banner);
        g.setColour (juce::Colours::white);
        g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
        g.drawText ("MUTED after PANIC - press Unmute to continue", banner, juce::Justification::centred);
    }

    g.setColour (panel);
    g.fillRoundedRectangle (statusLabel.getBounds().getUnion (statsLabel.getBounds()).expanded (8).toFloat(), 8.0f);
    g.fillRoundedRectangle (pluginLabel.getBounds().expanded (8).toFloat(), 8.0f);
    g.fillRoundedRectangle (songLabel.getBounds().expanded (8).toFloat(), 8.0f);
}

void MainComponent::resized()
{
    auto area = getLocalBounds().reduced (24);
    area.removeFromTop (64);

    auto controls = area.removeFromTop (48);
    audioSettingsButton.setBounds (controls.removeFromLeft (160).reduced (0, 6));
    controls.removeFromLeft (16);
    toneButton.setBounds (controls.removeFromLeft (120).reduced (0, 6));
    controls.removeFromLeft (130);
    levelSlider.setBounds (controls.removeFromLeft (260));

    auto pluginRow = area.removeFromTop (48);
    loadPluginButton.setBounds (pluginRow.removeFromLeft (160).reduced (0, 6));
    pluginRow.removeFromLeft (16);
    testSynthButton.setBounds (pluginRow.removeFromLeft (140).reduced (0, 6));
    pluginRow.removeFromLeft (16);
    testNoteButton.setBounds (pluginRow.removeFromLeft (150).reduced (0, 6));
    pluginRow.removeFromLeft (16);
    killHostButton.setBounds (pluginRow.removeFromLeft (150).reduced (0, 6));

    area.removeFromTop (12);
    auto panicRow = area.removeFromTop (72);
    panicButton.setBounds (panicRow.removeFromLeft (260));
    panicRow.removeFromLeft (16);
    unmuteButton.setBounds (panicRow.removeFromLeft (120).reduced (0, 14));

    area.removeFromTop (12);
    auto transportRow = area.removeFromTop (48);
    playButton.setBounds (transportRow.removeFromLeft (160).reduced (0, 6));
    transportRow.removeFromLeft (70);
    tempoSlider.setBounds (transportRow.removeFromLeft (300));
    transportRow.removeFromLeft (16);
    metronomeButton.setBounds (transportRow.removeFromLeft (120).reduced (0, 6));

    auto editRow = area.removeFromTop (48);
    waitForBarToggle.setBounds (editRow.removeFromLeft (230).reduced (0, 6));
    cancelQueuedButton.setBounds (editRow.removeFromLeft (130).reduced (0, 6));
    editRow.removeFromLeft (16);
    undoButton.setBounds (editRow.removeFromLeft (240).reduced (0, 6));
    editRow.removeFromLeft (16);
    redoButton.setBounds (editRow.removeFromLeft (240).reduced (0, 6));

    area.removeFromTop (16);
    songLabel.setBounds (area.removeFromTop (40).reduced (8, 0));

    area.removeFromTop (24);
    area.removeFromBottom (52);
    statusLabel.setBounds (area.removeFromTop (70).reduced (8, 0));
    statsLabel.setBounds (area.removeFromTop (80).reduced (8, 0));
    area.removeFromTop (24);
    pluginLabel.setBounds (area.removeFromTop (100).reduced (8, 0));
}
}
