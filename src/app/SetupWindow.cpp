#include "SetupWindow.h"

namespace livedaw
{
namespace
{
const juce::Colour background { 0xff1e1e22 }, rowColour { 0xff2c2c33 }, doneColour { 0xff2e9e4f }, todoColour { 0xffd98c1c };
constexpr int introHeight = 70, footerHeight = 50;
}

SetupView::SetupView()
{
    addAndMakeVisible (intro);
    intro.setText ("Set up Live DAW for this computer. Each step shows what's set now; a button does it. "
                   "Nothing here is required, and Setup... opens this again any time.",
                   juce::dontSendNotification);
    intro.setColour (juce::Label::textColourId, juce::Colours::white);
    intro.setFont (juce::FontOptions (15.0f));
    intro.setJustificationType (juce::Justification::topLeft);
    addAndMakeVisible (closeButton);
    closeButton.onClick = [this] {
        if (onClose)
            onClose();
    };
}

void SetupView::refresh()
{
    if (! steps)
        return;
    auto next = steps();
    const bool sameShape = next.size() == shown.size()
                        && std::equal (next.begin(), next.end(), shown.begin(), [] (const Step& a, const Step& b) { return a.buttonText == b.buttonText; });
    bool changed = ! sameShape;
    for (std::size_t i = 0; sameShape && i < next.size(); ++i)
        changed = changed || next[i].status != shown[i].status || next[i].done != shown[i].done || next[i].title != shown[i].title;
    shown = std::move (next);
    if (! sameShape)
    {
        buttons.clear();
        for (std::size_t i = 0; i < shown.size(); ++i)
        {
            auto b = std::make_unique<juce::TextButton> (shown[i].buttonText);
            b->onClick = [this, i] {
                if (i < shown.size() && shown[i].action)
                    shown[i].action();
            };
            addAndMakeVisible (*b);
            buttons.push_back (std::move (b));
        }
        resized();
    }
    if (changed)
        repaint();
}

void SetupView::paint (juce::Graphics& g)
{
    g.fillAll (background);
    for (std::size_t i = 0; i < shown.size(); ++i)
    {
        const auto& s = shown[i];
        auto r = juce::Rectangle<int> (12, introHeight + static_cast<int> (i) * rowHeight, getWidth() - 24, rowHeight - 8);
        g.setColour (rowColour);
        g.fillRoundedRectangle (r.toFloat(), 6.0f);
        auto inner = r.reduced (12, 8);
        auto mark = inner.removeFromLeft (28).withSizeKeepingCentre (22, 22).toFloat();
        g.setColour (s.done ? doneColour : todoColour);
        g.fillEllipse (mark);
        g.setColour (juce::Colours::white);
        g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
        g.drawText (s.done ? juce::String (juce::CharPointer_UTF8 ("\xe2\x9c\x93")) : juce::String ("!"), mark, juce::Justification::centred);
        inner.removeFromLeft (8);
        inner.removeFromRight (170);
        g.setFont (juce::FontOptions (16.0f, juce::Font::bold));
        g.drawText (juce::String (static_cast<int> (i) + 1) + ". " + s.title, inner.removeFromTop (22), juce::Justification::centredLeft);
        g.setFont (juce::FontOptions (13.5f));
        g.setColour (juce::Colours::white.withAlpha (0.8f));
        g.drawFittedText (s.status, inner, juce::Justification::topLeft, 3);
    }
}

void SetupView::resized()
{
    intro.setBounds (getLocalBounds().removeFromTop (introHeight).reduced (16, 12));
    for (std::size_t i = 0; i < buttons.size(); ++i)
    {
        const auto r = juce::Rectangle<int> (12, introHeight + static_cast<int> (i) * rowHeight, getWidth() - 24, rowHeight - 8);
        buttons[i]->setBounds (r.withLeft (r.getRight() - 170).reduced (12, (rowHeight - 8 - 30) / 2));
    }
    closeButton.setBounds (getLocalBounds().removeFromBottom (footerHeight).removeFromRight (120).reduced (12, 10));
}

SetupWindow::SetupWindow() : juce::DocumentWindow ("Setup", juce::Colour (0xff1e1e22), juce::DocumentWindow::closeButton)
{
    setUsingNativeTitleBar (true);
    setContentNonOwned (&setup, false);
    setResizable (true, false);
    centreWithSize (720, introHeight + 4 * SetupView::rowHeight + footerHeight);
    setup.onClose = [this] { setVisible (false); };
}
}
