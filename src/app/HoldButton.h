#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace livedaw
{
/** A button that's on while it's held down (performance macros, docs/phase17c-clock-and-macros.md).
    A right-click opens its menu instead. */
class HoldButton final : public juce::TextButton
{
public:
    using juce::TextButton::TextButton;

    std::function<void (bool held)> onHold;
    std::function<void()> onMenu;

    /** Lights the button when the macro is on from anywhere (a controller too). */
    void showOn (bool on)
    {
        if (on != lit)
        {
            lit = on;
            if (on)
            {
                setColour (juce::TextButton::buttonColourId, juce::Colour (0xffe8a33d));
                setColour (juce::TextButton::textColourOffId, juce::Colours::black);
            }
            else
            {
                removeColour (juce::TextButton::buttonColourId);
                removeColour (juce::TextButton::textColourOffId);
            }
            repaint();
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            if (onMenu)
                onMenu();
            return;
        }
        holding = true;
        juce::TextButton::mouseDown (e);
        if (onHold)
            onHold (true);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        juce::TextButton::mouseUp (e);
        if (holding)
        {
            holding = false;
            if (onHold)
                onHold (false);
        }
    }

private:
    bool holding = false, lit = false;
};
}
