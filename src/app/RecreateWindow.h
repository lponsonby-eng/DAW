#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "recreate/Recreate.h"

#include <functional>

namespace livedaw
{
/** The Recreate window (docs/phase14-recreate.md): choose a song to take apart, see what was
    found, choose what to build, and build it. It changes nothing itself: the app acts through
    its callbacks. */
class RecreatePanel final : public juce::Component
{
public:
    std::function<void (bool stems)> onChooseSong;
    std::function<void (const recreate::BuildOptions&)> onBuild;

    RecreatePanel();

    struct State
    {
        const recreate::Analysis* analysis = nullptr;  // null until a song has been taken apart
        int generation = 0;                           // goes up with each new analysis
        juce::String status;
        bool busy = false;
        bool songSaved = false;  // audio tracks need the song's folder
        bool stemsInstalled = true;  // false once an analysis said Demucs is missing
    };
    void show (const State&);

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    recreate::BuildOptions options() const;
    void updateControls();

    State state;
    int shownGeneration = -1;
    juce::TextButton chooseButton { "Choose song..." }, buildButton { "Build song" };
    juce::ToggleButton stemsToggle { "Split into stems (Demucs)" }, drumsToggle { "Drums" };
    juce::ComboBox synthBox, audioBox;
    juce::Label statusLabel, synthLabel { {}, "Synth plays" }, audioLabel { {}, "Audio tracks" }, noteLabel;
    juce::TextEditor summary;
};

/** A window holding the panel. Closing it only hides it. */
class RecreateWindow final : public juce::DocumentWindow
{
public:
    RecreateWindow();
    RecreatePanel& panel() noexcept { return recreatePanel; }
    void closeButtonPressed() override { setVisible (false); }

private:
    RecreatePanel recreatePanel;
};
}
