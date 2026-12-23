#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace livedaw::style
{
// The app's one palette (docs/phase21-redesign.md).
inline const juce::Colour background { 0xff1f1927 }, panel { 0xff2a2135 }, control { 0xff3b3148 }, controlHigh { 0xff4a3e5a },
    text { 0xfff5f0f8 }, muted { 0xffb3a8bf }, accent { 0xffcbb8ff }, accentInk { 0xff1b1424 }, on { 0xff7a5fd0 },
    danger { 0xffe5483f }, good { 0xff2e8b57 }, waiting { 0xffe8a33d };

/** JUCE's V4 look with this palette, softer corners and no outlines on buttons. */
class LookAndFeel final : public juce::LookAndFeel_V4
{
public:
    LookAndFeel()
        : LookAndFeel_V4 (ColourScheme (background, control, panel, controlHigh, text, accent, accentInk, on, text))
    {
        setColour (juce::TextButton::buttonColourId, control);
        setColour (juce::TextButton::buttonOnColourId, on);
        setColour (juce::TextButton::textColourOffId, text);
        setColour (juce::TextButton::textColourOnId, juce::Colours::white);
        setColour (juce::Slider::thumbColourId, accent);
        setColour (juce::Slider::trackColourId, accent.withAlpha (0.65f));
        setColour (juce::Slider::backgroundColourId, controlHigh);
        setColour (juce::Slider::rotarySliderFillColourId, accent);
        setColour (juce::Slider::rotarySliderOutlineColourId, controlHigh);
        setColour (juce::ScrollBar::thumbColourId, controlHigh.brighter (0.2f));
        setColour (juce::PopupMenu::highlightedBackgroundColourId, on);
        setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& base, bool over, bool down) override
    {
        auto c = base.withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.45f);
        if (down || over)
            c = c.brighter (down ? 0.25f : 0.1f);
        g.setColour (c);
        const auto r = b.getLocalBounds().toFloat().reduced (0.5f);
        g.fillRoundedRectangle (r, std::min (8.0f, r.getHeight() * 0.22f));
    }
};
}
