#include "app/RecreateWindow.h"

namespace livedaw
{
namespace
{
    const juce::Colour muted (0xffb3a8bf);
}

RecreatePanel::RecreatePanel()
{
    for (auto* b : { &chooseButton, &buildButton })
    {
        addAndMakeVisible (*b);
        b->setWantsKeyboardFocus (false);
    }
    chooseButton.setTooltip ("An audio file of a song you have the right to use: WAV, AIFF, FLAC or MP3");
    chooseButton.onClick = [this] { if (onChooseSong) onChooseSong (stemsToggle.getToggleState()); };
    buildButton.setTooltip ("Replace the current song with one built from this analysis (one undo takes it back)");
    buildButton.onClick = [this] { if (onBuild && state.analysis != nullptr) onBuild (options()); };

    for (auto* t : { &stemsToggle, &drumsToggle })
    {
        addAndMakeVisible (*t);
        t->setWantsKeyboardFocus (false);
    }
    stemsToggle.setTooltip ("Split drums, bass, vocals and the rest before taking the song apart: better parts, and stems "
                            "as audio tracks. Needs Demucs (analysis/requirements-stems.txt); takes a few minutes.");
    drumsToggle.setToggleState (true, juce::dontSendNotification);
    drumsToggle.onClick = [this] { updateControls(); };

    addAndMakeVisible (synthLabel);
    addAndMakeVisible (synthBox);
    synthBox.addItem ("Bass line, else riff", 1);
    synthBox.addItem ("Bass line", 2);
    synthBox.addItem ("Riff", 3);
    synthBox.addItem ("Nothing", 4);
    synthBox.setSelectedId (1, juce::dontSendNotification);
    synthBox.onChange = [this] { updateControls(); };
    addAndMakeVisible (audioLabel);
    addAndMakeVisible (audioBox);
    audioBox.addItem ("None", 1);
    audioBox.addItem ("The original, per section", 2);
    audioBox.addItem ("The stems, per section", 3);
    audioBox.setSelectedId (1, juce::dontSendNotification);
    audioBox.onChange = [this] { updateControls(); };
    for (auto* l : { &synthLabel, &audioLabel, &statusLabel, &noteLabel })
        l->setColour (juce::Label::textColourId, muted);

    addAndMakeVisible (statusLabel);
    addAndMakeVisible (noteLabel);
    addAndMakeVisible (summary);
    summary.setMultiLine (true);
    summary.setReadOnly (true);
    summary.setScrollbarsShown (true);
    summary.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain));
    summary.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff2a2135));
    summary.setText ("Choose a song you own. It's taken apart on this computer: the tempo, the key and chords, the sections, "
                     "and per section the drums and the bass line. Nothing is uploaded.\n\nThe result is a starting point to "
                     "play and change, not a copy: check it by ear.");
    show ({});
}

recreate::BuildOptions RecreatePanel::options() const
{
    recreate::BuildOptions o;
    o.drums = drumsToggle.getToggleState();
    switch (synthBox.getSelectedId())
    {
        case 2: o.synth = recreate::SynthPart::bass; break;
        case 3: o.synth = recreate::SynthPart::riff; break;
        case 4: o.synth = recreate::SynthPart::none; break;
        default: o.synth = recreate::SynthPart::automatic; break;
    }
    switch (audioBox.getSelectedId())
    {
        case 2: o.audio = recreate::AudioParts::original; break;
        case 3: o.audio = recreate::AudioParts::stems; break;
        default: o.audio = recreate::AudioParts::none; break;
    }
    return o;
}

void RecreatePanel::show (const State& s)
{
    state = s;
    statusLabel.setText (state.status, juce::dontSendNotification);
    if (state.analysis != nullptr && state.generation != shownGeneration)
    {
        shownGeneration = state.generation;
        summary.setText (juce::String::fromUTF8 (recreate::describe (*state.analysis).c_str()));
        if (state.analysis->stems)
            audioBox.setSelectedId (3, juce::dontSendNotification);
    }
    updateControls();
}

void RecreatePanel::updateControls()
{
    chooseButton.setEnabled (! state.busy);
    chooseButton.setButtonText (state.busy ? "Taking apart..." : "Choose song...");
    stemsToggle.setEnabled (! state.busy && state.stemsInstalled);
    if (! state.stemsInstalled)
        stemsToggle.setToggleState (false, juce::dontSendNotification);
    const auto* a = state.analysis;
    buildButton.setEnabled (a != nullptr && ! state.busy);
    synthBox.setItemEnabled (3, a != nullptr && std::any_of (a->groups.begin(), a->groups.end(), [] (const auto& g) { return g.riff.has_value(); }));
    audioBox.setItemEnabled (3, a != nullptr && a->stems);

    juce::String note;
    if (a != nullptr)
    {
        const auto o = options();
        if (o.audio != recreate::AudioParts::none && ! state.songSaved)
            note = "Audio tracks are copied next to the song: Save As first, or choose None.";
        else if (o.synth != recreate::SynthPart::none && recreate::synthPart (*a, o) == recreate::SynthPart::none)
            note = "No notes were found for the synth to play.";
        else
            note = "Build song replaces the current song. Undo takes it back.";
    }
    noteLabel.setText (note, juce::dontSendNotification);
}

void RecreatePanel::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff1f1927));
}

void RecreatePanel::resized()
{
    auto r = getLocalBounds().reduced (12);
    auto top = r.removeFromTop (30);
    chooseButton.setBounds (top.removeFromLeft (150));
    top.removeFromLeft (12);
    stemsToggle.setBounds (top.removeFromLeft (230));
    top.removeFromLeft (12);
    statusLabel.setBounds (top);
    r.removeFromTop (8);

    auto bottom = r.removeFromBottom (30);
    buildButton.setBounds (bottom.removeFromRight (140));
    bottom.removeFromRight (12);
    drumsToggle.setBounds (bottom.removeFromLeft (90));
    synthLabel.setBounds (bottom.removeFromLeft (86));
    synthBox.setBounds (bottom.removeFromLeft (170).reduced (0, 2));
    bottom.removeFromLeft (12);
    audioLabel.setBounds (bottom.removeFromLeft (92));
    audioBox.setBounds (bottom.removeFromLeft (210).reduced (0, 2));
    r.removeFromBottom (4);
    noteLabel.setBounds (r.removeFromBottom (22));
    r.removeFromBottom (4);
    summary.setBounds (r);
}

RecreateWindow::RecreateWindow()
    : juce::DocumentWindow ("Recreate a song", juce::Colour (0xff1f1927), juce::DocumentWindow::closeButton)
{
    setUsingNativeTitleBar (true);
    setContentNonOwned (&recreatePanel, false);
    setResizable (true, false);
    setResizeLimits (820, 360, 2400, 1600);
    centreWithSize (960, 600);
}
}
