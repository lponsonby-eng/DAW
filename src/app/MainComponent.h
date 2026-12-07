#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "app/AudioHost.h"
#include "engine/Engine.h"

namespace livedaw
{
/** Phase 1 main view: audio device, test tone, PANIC and live stats. */
class MainComponent final : public juce::Component,
                            private juce::Timer,
                            private juce::ChangeListener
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
    void openAudioSettings();
    void initialiseAudio();
    void saveAudioSettings();
    void refreshStatus();

    Engine engine;
    AudioHost audioHost { engine };
    juce::AudioDeviceManager deviceManager;
    std::unique_ptr<juce::PropertiesFile> settings;

    juce::TextButton audioSettingsButton { "Audio settings..." };
    juce::TextButton toneButton { "Test tone" };
    juce::Slider levelSlider;
    juce::Label levelLabel { {}, "Tone level (dB)" };
    juce::TextButton panicButton { "PANIC  (Esc)" };
    juce::TextButton unmuteButton { "Unmute" };
    juce::Label statusLabel;
    juce::Label statsLabel;

    bool mutedShown = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
}
