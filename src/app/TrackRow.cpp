#include "app/TrackRow.h"

namespace livedaw
{
namespace
{
    const juce::Colour stepOn (0xffe8a33d), stepOff (0xff2a2e38), stepOffBeat (0xff353a46), playheadColour (0xff6f7bd6);
}

TrackRow::TrackRow (EditFn onEdit) : edit (std::move (onEdit))
{
    addAndMakeVisible (nameLabel);
    nameLabel.setColour (juce::Label::textColourId, juce::Colours::white);

    for (int i = 0; i < commands::stepsPerBar; ++i)
    {
        auto& b = steps[static_cast<std::size_t> (i)];
        addAndMakeVisible (b);
        b.setColour (juce::TextButton::buttonColourId, i % 4 == 0 ? stepOffBeat : stepOff);
        b.setColour (juce::TextButton::buttonOnColourId, stepOn);
        b.setTooltip ("Step " + juce::String (i + 1));
        b.onClick = [this, i] {
            edit (commands::ToggleStep { id, i }, name + " step " + juce::String (i + 1), std::nullopt);
        };
    }

    for (auto* s : { &volume, &pan })
    {
        addAndMakeVisible (*s);
        s->setSliderStyle (juce::Slider::LinearHorizontal);
        s->setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    }
    volume.setRange (0.0, 1.0, 0.01);
    volume.setTooltip ("Volume");
    volume.onValueChange = [this] {
        commands::TrackChanges c;
        c.volume = static_cast<float> (volume.getValue());
        edit (commands::UpdateTrack { id, c }, name + " volume " + juce::String (volume.getValue(), 2), "vol:" + id);
    };
    pan.setRange (-1.0, 1.0, 0.01);
    pan.setDoubleClickReturnValue (true, 0.0);
    pan.setTooltip ("Pan (double-click to centre)");
    pan.onValueChange = [this] {
        commands::TrackChanges c;
        c.pan = static_cast<float> (pan.getValue());
        edit (commands::UpdateTrack { id, c }, name + " pan " + juce::String (pan.getValue(), 2), "pan:" + id);
    };

    for (auto* b : { &muteButton, &soloButton })
        addAndMakeVisible (*b);
    muteButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffd0453f));
    soloButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffd6c13a));
    muteButton.onClick = [this] {
        commands::TrackChanges c;
        c.mute = ! muteButton.getToggleState();
        edit (commands::UpdateTrack { id, c }, name + (*c.mute ? " mute" : " unmute"), std::nullopt);
    };
    soloButton.onClick = [this] {
        commands::TrackChanges c;
        c.solo = ! soloButton.getToggleState();
        edit (commands::UpdateTrack { id, c }, name + (*c.solo ? " solo" : " unsolo"), std::nullopt);
    };

    for (auto* child : getChildren())
        if (dynamic_cast<juce::Button*> (child) != nullptr)
        {
            child->setWantsKeyboardFocus (false);
            child->setMouseClickGrabsKeyboardFocus (false);
        }
    volume.setWantsKeyboardFocus (false);
    pan.setWantsKeyboardFocus (false);
}

void TrackRow::show (const commands::Track& track)
{
    id = track.id;
    name = juce::String (track.name);
    nameLabel.setText (name, juce::dontSendNotification);
    nameLabel.setTooltip ("id: " + juce::String (track.id) + ", " + juce::String (std::string (commands::toString (track.instrument))));
    for (std::size_t i = 0; i < steps.size(); ++i)
        steps[i].setToggleState (track.steps[i], juce::dontSendNotification);
    if (! volume.isMouseButtonDown())
        volume.setValue (track.volume, juce::dontSendNotification);
    if (! pan.isMouseButtonDown())
        pan.setValue (track.pan, juce::dontSendNotification);
    muteButton.setToggleState (track.mute, juce::dontSendNotification);
    soloButton.setToggleState (track.solo, juce::dontSendNotification);
}

void TrackRow::setPlayhead (int step)
{
    if (step != playhead)
    {
        playhead = step;
        repaint();
    }
}

void TrackRow::paint (juce::Graphics& g)
{
    if (playhead >= 0 && playhead < commands::stepsPerBar)
    {
        g.setColour (playheadColour);
        g.fillRect (steps[static_cast<std::size_t> (playhead)].getBounds().expanded (2, 2));
    }
}

void TrackRow::resized()
{
    auto r = getLocalBounds().reduced (0, 3);
    nameLabel.setBounds (r.removeFromLeft (96));
    for (int i = 0; i < commands::stepsPerBar; ++i)
    {
        if (i > 0 && i % 4 == 0)
            r.removeFromLeft (6);
        steps[static_cast<std::size_t> (i)].setBounds (r.removeFromLeft (26).reduced (2, 0));
    }
    r.removeFromLeft (12);
    volume.setBounds (r.removeFromLeft (90));
    r.removeFromLeft (8);
    pan.setBounds (r.removeFromLeft (60));
    r.removeFromLeft (8);
    muteButton.setBounds (r.removeFromLeft (28));
    r.removeFromLeft (4);
    soloButton.setBounds (r.removeFromLeft (28));
}
}
