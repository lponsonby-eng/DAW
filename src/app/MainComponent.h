#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "app/AudioHost.h"
#include "engine/Engine.h"
#include "plugins/HostSupervisor.h"
#include "plugins/PluginSlot.h"

namespace livedaw
{
/** Phase 2 main view: audio device, test tone, one out-of-process plugin, PANIC and live stats. */
class MainComponent final : public juce::Component,
                            private juce::Timer,
                            private juce::ChangeListener,
                            private juce::MidiInputCallback
{
public:
    MainComponent();
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    /** PANIC from anywhere in the UI (button, Escape key; controllers in phase 5). */
    void panic();

private:
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;

    void openAudioSettings();
    void initialiseAudio();
    void saveAudioSettings();
    void refreshStatus();
    void startPluginHost();
    void choosePlugin();
    void usePlugin (const juce::String& path);
    void sendTestNote (bool on);
    juce::String pluginStatusText();

    std::unique_ptr<juce::PropertiesFile> settings;
    std::unique_ptr<PluginSlot> slot;  // null if shared memory couldn't be set up
    Engine engine;
    AudioHost audioHost { engine };
    std::unique_ptr<HostSupervisor> supervisor;
    juce::AudioDeviceManager deviceManager;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String slotError;

    juce::TextButton audioSettingsButton { "Audio settings..." };
    juce::TextButton toneButton { "Test tone" };
    juce::Slider levelSlider;
    juce::Label levelLabel { {}, "Tone level (dB)" };
    juce::TextButton panicButton { "PANIC  (Esc)" };
    juce::TextButton unmuteButton { "Unmute" };
    juce::TextButton loadPluginButton { "Load plugin..." };
    juce::TextButton testSynthButton { "Use test synth" };
    juce::TextButton testNoteButton { "Hold: test note" };
    juce::TextButton killHostButton { "Kill host (test)" };
    juce::Label statusLabel;
    juce::Label statsLabel;
    juce::Label pluginLabel;

    bool mutedShown = false;
    bool testNoteHeld = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
}
