#include "EffectsWindow.h"

namespace livedaw
{
namespace
{
juce::String stepsText (int steps)
{
    switch (steps)
    {
        case 2: return "8th";
        case 3: return "dotted 8th";
        case 4: return "quarter";
        case 6: return "dotted quarter";
        case 8: return "half";
        case 16: return "1 bar";
        default: return juce::String (steps) + " 16ths";
    }
}
}

EffectsEditor::EffectsEditor (EditFn onEdit) : edit (std::move (onEdit))
{
    const auto setUp = [this] (juce::Slider& s, juce::Label& l, const juce::String& text) {
        addAndMakeVisible (s);
        addAndMakeVisible (l);
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 110, 22);
        s.setWantsKeyboardFocus (false);
        l.setText (text, juce::dontSendNotification);
        l.setColour (juce::Label::textColourId, juce::Colours::white);
    };
    setUp (size, sizeLabel, "Reverb size");
    size.setRange (0.0, 1.0, 0.01);
    size.textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (v * 100)) + (v < 0.3 ? "% (room)" : v > 0.7 ? "% (hall)" : "%"); };
    size.onValueChange = [this] {
        commands::SetEffects e;
        e.reverbSize = static_cast<float> (size.getValue());
        edit (e, "Reverb size " + size.getTextFromValue (size.getValue()), std::string ("effects:reverbSize"));
    };

    setUp (delaySteps, delayLabel, "Delay time");
    delaySteps.setRange (1.0, commands::maxDelaySteps, 1.0);
    delaySteps.textFromValueFunction = [] (double v) { return stepsText (juce::roundToInt (v)); };
    delaySteps.onValueChange = [this] {
        commands::SetEffects e;
        e.delaySteps = juce::roundToInt (delaySteps.getValue());
        edit (e, "Delay time " + stepsText (*e.delaySteps), std::string ("effects:delaySteps"));
    };

    setUp (feedback, feedbackLabel, "Delay repeats");
    feedback.setRange (0.0, commands::maxDelayFeedback, 0.01);
    feedback.textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (v * 100)) + "% feedback"; };
    feedback.onValueChange = [this] {
        commands::SetEffects e;
        e.delayFeedback = static_cast<float> (feedback.getValue());
        edit (e, "Delay feedback " + juce::String (juce::roundToInt (feedback.getValue() * 100)) + "%", std::string ("effects:delayFeedback"));
    };

    setUp (duckSteps, duckLabel, "Duck time");
    duckSteps.setRange (1.0, commands::maxDuckSteps, 1.0);
    duckSteps.textFromValueFunction = [] (double v) { return stepsText (juce::roundToInt (v)); };
    duckSteps.onValueChange = [this] {
        commands::SetEffects e;
        e.duckSteps = juce::roundToInt (duckSteps.getValue());
        edit (e, "Duck time " + stepsText (*e.duckSteps), std::string ("effects:duckSteps"));
    };

    addAndMakeVisible (help);
    help.setColour (juce::Label::textColourId, juce::Colours::lightgrey);
    help.setJustificationType (juce::Justification::topLeft);
    help.setText ("These settings are shared by the whole song. Each track chooses how much it sends to the reverb "
                  "and delay, and how far each kick ducks it: right-click the track's name. The Filter knob in the "
                  "main window sweeps everything; it isn't saved with the song.",
                  juce::dontSendNotification);
}

void EffectsEditor::show (const commands::Song& song)
{
    size.setValue (song.effects.reverbSize, juce::dontSendNotification);
    delaySteps.setValue (song.effects.delaySteps, juce::dontSendNotification);
    feedback.setValue (song.effects.delayFeedback, juce::dontSendNotification);
    duckSteps.setValue (song.effects.duckSteps, juce::dontSendNotification);
}

void EffectsEditor::resized()
{
    auto r = getLocalBounds().reduced (14);
    for (auto [label, slider] : { std::pair { &sizeLabel, &size }, { &delayLabel, &delaySteps }, { &feedbackLabel, &feedback }, { &duckLabel, &duckSteps } })
    {
        auto row = r.removeFromTop (34);
        label->setBounds (row.removeFromLeft (110));
        slider->setBounds (row);
        r.removeFromTop (6);
    }
    r.removeFromTop (6);
    help.setBounds (r);
}

void EffectsEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colour (0xff1f1927)); }

EffectsWindow::EffectsWindow (EffectsEditor::EditFn onEdit)
    : juce::DocumentWindow ("Effects", juce::Colour (0xff1f1927), juce::DocumentWindow::closeButton), effectsEditor (std::move (onEdit))
{
    setUsingNativeTitleBar (true);
    setContentNonOwned (&effectsEditor, false);
    setResizable (true, false);
    setResizeLimits (420, 260, 1200, 800);
    centreWithSize (520, 300);
}
}
