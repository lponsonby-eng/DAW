#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "app/Style.h"

#include <functional>

namespace livedaw
{
/** The playing section's words on the Play screen, as large as fits so they read from a step back. */
class WordsView final : public juce::Component
{
public:
    void show (const juce::String& text)
    {
        if (text != words)
        {
            words = text;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat();
        g.setColour (style::panel);
        g.fillRoundedRectangle (area, 10.0f);
        const auto r = area.reduced (18.0f, 14.0f);
        for (float size = 44.0f; size >= 13.0f; size -= 1.0f)
        {
            juce::AttributedString s;
            s.setJustification (juce::Justification::topLeft);
            s.append (words, juce::FontOptions (size), style::text);
            juce::TextLayout layout;
            layout.createLayout (s, r.getWidth());
            if (layout.getHeight() <= r.getHeight() || size < 14.0f)
            {
                layout.draw (g, r);
                return;
            }
        }
    }

private:
    juce::String words;
};

/** Where a section's words are written. */
class WordsEditor final : public juce::Component
{
public:
    WordsEditor (const juce::String& text, int maxBytes, std::function<void (juce::String)> onSave)
    {
        setSize (480, 380);
        addAndMakeVisible (box);
        box.setMultiLine (true);
        box.setReturnKeyStartsNewLine (true);
        box.setFont (juce::FontOptions (18.0f));
        box.setInputRestrictions (maxBytes / 4);  // characters can take 4 bytes each
        box.setTextToShowWhenEmpty ("Lyrics, chords or a reminder. They show large on the Play screen while this section plays.", style::muted);
        box.setText (text, false);
        addAndMakeVisible (save);
        save.onClick = [this, onSave = std::move (onSave)] {
            onSave (box.getText().trimEnd());
            if (auto* w = findParentComponentOfClass<juce::DialogWindow>())
                w->exitModalState (0);
        };
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        save.setBounds (r.removeFromBottom (34).removeFromRight (110));
        r.removeFromBottom (8);
        box.setBounds (r);
    }

private:
    juce::TextEditor box;
    juce::TextButton save { "Save" };
};
}
