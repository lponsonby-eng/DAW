#include "SetupWindow.h"

namespace livedaw
{
namespace
{
const juce::Colour rowColour { 0xff2a2135 }, doneColour { 0xff2e9e4f }, todoColour { 0xffd98c1c };
constexpr int introHeight = 48;
}

SetupView::SetupView()
{
    addAndMakeVisible (intro);
    intro.setText ("Each step shows what's set now, and its button changes it.",
                   juce::dontSendNotification);
    intro.setColour (juce::Label::textColourId, juce::Colours::white);
    intro.setFont (juce::FontOptions (15.0f));
    intro.setJustificationType (juce::Justification::topLeft);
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

int SetupView::neededHeight() const { return introHeight + 4 * rowHeight; }

void SetupView::paint (juce::Graphics& g)
{
    for (std::size_t i = 0; i < shown.size(); ++i)
    {
        const auto& s = shown[i];
        auto r = juce::Rectangle<int> (0, introHeight + static_cast<int> (i) * rowHeight, getWidth(), rowHeight - 8);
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
        const auto r = juce::Rectangle<int> (0, introHeight + static_cast<int> (i) * rowHeight, getWidth(), rowHeight - 8);
        buttons[i]->setBounds (r.withLeft (r.getRight() - 170).reduced (12, (rowHeight - 8 - 30) / 2));
    }
}
}
