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
        o.folderName = "Live DAW";
        o.osxLibrarySubFolder = "Application Support";
        return o;
    }
}

MainComponent::MainComponent()
    : settings (std::make_unique<juce::PropertiesFile> (settingsOptions()))
{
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

    for (auto* label : { &statusLabel, &statsLabel })
    {
        addAndMakeVisible (*label);
        label->setColour (juce::Label::textColourId, juce::Colours::white);
        label->setJustificationType (juce::Justification::topLeft);
        label->setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 14.0f, juce::Font::plain));
    }

    setWantsKeyboardFocus (true);
    setSize (900, 560);

    initialiseAudio();
    startTimerHz (10);
}

MainComponent::~MainComponent()
{
    stopTimer();
    deviceManager.removeChangeListener (this);
    deviceManager.removeAudioCallback (&audioHost);
    saveAudioSettings();
    deviceManager.closeAudioDevice();
}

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

#if JUCE_WINDOWS
    // First run: prefer ASIO, the driver the show runs on.
    if (saved == nullptr)
    {
        for (auto* type : deviceManager.getAvailableDeviceTypes())
            if (type->getTypeName() == "ASIO")
            {
                deviceManager.setCurrentAudioDeviceType ("ASIO", true);
                auto setup = deviceManager.getAudioDeviceSetup();
                setup.bufferSize = preferredBufferSize;
                deviceManager.setAudioDeviceSetup (setup, true);
                break;
            }
    }
#endif

    deviceManager.addAudioCallback (&audioHost);
    deviceManager.addChangeListener (this);
    refreshStatus();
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
    auto selector = std::make_unique<juce::AudioDeviceSelectorComponent> (deviceManager, 0, 0, 2, 2, false, false, true, false);
    selector->setSize (560, 420);
    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned (selector.release());
    options.dialogTitle = "Audio settings";
    options.dialogBackgroundColour = background;
    options.useNativeTitleBar = true;
    options.resizable = false;
    options.launchAsync();
}

void MainComponent::panic()
{
    engine.panic();
    toneButton.setToggleState (false, juce::dontSendNotification);
}

bool MainComponent::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        panic();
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
    statusLabel.setText (text, juce::dontSendNotification);
}

void MainComponent::timerCallback()
{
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
    g.drawText ("Version " + juce::String (std::string (buildVersion())) + " - phase 1: first sound",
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

    area.removeFromTop (12);
    auto panicRow = area.removeFromTop (72);
    panicButton.setBounds (panicRow.removeFromLeft (260));
    panicRow.removeFromLeft (16);
    unmuteButton.setBounds (panicRow.removeFromLeft (120).reduced (0, 14));

    area.removeFromTop (24);
    area.removeFromBottom (52);
    statusLabel.setBounds (area.removeFromTop (70).reduced (8, 0));
    statsLabel.setBounds (area.removeFromTop (90).reduced (8, 0));
}
}
