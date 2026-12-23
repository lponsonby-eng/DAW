#include "app/SectionStrip.h"

namespace livedaw
{
namespace
{
    const juce::Colour idle (0xff3b3148), playingColour (0xff2e8b57), launchedColour (0xffe8a33d), outline (0xffe0e4ef);
    constexpr int gap = 6, addWidth = 34;
}

SectionStrip::SectionStrip (bool asPads) : pads (asPads)
{
    setTooltip (pads ? "Click a section to launch it: it starts when the playing one ends, or at the next bar. Keys 1-9 too."
                     : "Click a section to edit it (when stopped, Play starts there too). Right-click for its menu. Keys 1-9 launch.");
}

void SectionStrip::show (const State& s)
{
    if (s == state)
        return;
    state = s;
    repaint();
}

void SectionStrip::tick()
{
    const bool on = (juce::Time::getMillisecondCounter() / 250) % 2 == 0;
    if (state.launched >= 0 && on != flashOn)
    {
        flashOn = on;
        repaint();
    }
}

int SectionStrip::buttonWidth() const
{
    const int n = std::max (1, static_cast<int> (state.sections.size()));
    return std::clamp ((getWidth() - addWidth - gap * n) / n, 40, 150);
}

juce::Rectangle<int> SectionStrip::buttonArea (int index) const
{
    if (pads)
    {
        // As square as they'll go: 3 or 4 across, up to 16 sections.
        const int n = std::max (1, static_cast<int> (state.sections.size()));
        const int columns = n <= 2 ? n : n <= 6 ? 3 : 4, rows = (n + columns - 1) / columns;
        const int w = (getWidth() + 10) / columns, h = std::min (260, (getHeight() + 10) / rows);
        return { (index % columns) * w, (index / columns) * h, w - 10, h - 10 };
    }
    return { index * (buttonWidth() + gap), 0, buttonWidth(), getHeight() };
}

juce::Rectangle<int> SectionStrip::addArea() const
{
    if (pads)
        return {};
    const int n = static_cast<int> (state.sections.size());
    return { n * (buttonWidth() + gap), 0, addWidth, getHeight() };
}

void SectionStrip::paint (juce::Graphics& g)
{
    for (int i = 0; i < static_cast<int> (state.sections.size()); ++i)
    {
        const auto& sec = state.sections[static_cast<std::size_t> (i)];
        const auto r = buttonArea (i).toFloat().reduced (1.0f);
        const bool isPlaying = i == state.playing && state.isPlaying;
        const bool isLaunched = i == state.launched;
        const bool byClaude = static_cast<std::size_t> (i) < state.byClaude.size() && state.byClaude[static_cast<std::size_t> (i)];
        g.setColour (isLaunched && flashOn ? launchedColour : isPlaying ? playingColour : byClaude ? idle.darker (0.45f) : idle);
        g.fillRoundedRectangle (r, 5.0f);
        if (byClaude)
        {
            // Prepared by Claude in show mode: dashed, with a tag, until it's launched.
            juce::Path outlinePath;
            outlinePath.addRoundedRectangle (r.reduced (1.5f), 4.0f);
            juce::Path dashed;
            const float dashes[] = { 4.0f, 3.0f };
            juce::PathStrokeType (1.2f).createDashedStroke (dashed, outlinePath, dashes, 2);
            g.setColour (juce::Colour (0xffc58af0));
            g.fillPath (dashed);
            g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
            g.drawText ("Claude", r.reduced (5.0f, 3.0f), juce::Justification::bottomRight, false);
        }
        if (isPlaying && state.bar >= 1 && sec.bars > 1)
        {
            // Progress through the section's bars.
            const float w = r.getWidth() * static_cast<float> (state.bar) / static_cast<float> (sec.bars);
            g.setColour (juce::Colours::white.withAlpha (0.18f));
            g.fillRoundedRectangle (r.withWidth (w), 5.0f);
        }
        if (! state.isPlaying && i == state.playing)
        {
            g.setColour (playingColour);
            g.drawRoundedRectangle (r.reduced (2.0f), 4.0f, 1.5f);  // where Play starts
        }
        if (i == state.edited && ! pads)
        {
            g.setColour (outline);
            g.drawRoundedRectangle (r, 5.0f, 2.0f);
        }
        const auto ink = isLaunched && flashOn ? juce::Colour (0xff1b1424) : byClaude ? juce::Colours::white.withAlpha (0.6f) : juce::Colours::white;
        g.setColour (ink);
        auto text = pads ? r.reduced (16.0f, std::max (2.0f, r.getHeight() * 0.18f)) : r.reduced (8.0f, 3.0f);
        g.setFont (juce::FontOptions (pads ? std::clamp (r.getHeight() * 0.26f, 15.0f, 30.0f) : 14.0f, juce::Font::bold));
        const juce::String number = i < 9 ? juce::String (i + 1) + "  " : juce::String();
        g.drawText (number + juce::String (sec.name), text.removeFromTop (text.getHeight() * 0.6f), juce::Justification::centredLeft, true);
        g.setFont (juce::FontOptions (pads ? 15.0f : 12.0f));
        g.setColour (ink.withMultipliedAlpha (0.8f));
        const auto length = juce::String (sec.bars) + (sec.bars == 1 ? " bar" : " bars");
        g.drawText (! pads ? length : isLaunched ? juce::String ("Up next") : isPlaying ? "Playing, bar " + juce::String (std::max (1, state.bar)) + " of " + juce::String (sec.bars) : length, text, juce::Justification::centredLeft, true);
    }
    if (! pads && state.sections.size() < static_cast<std::size_t> (commands::maxSections))
    {
        const auto r = addArea().toFloat().reduced (1.0f);
        g.setColour (idle);
        g.fillRoundedRectangle (r, 5.0f);
        g.setColour (juce::Colours::white);
        g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
        g.drawText ("+", r, juce::Justification::centred);
    }
}

void SectionStrip::mouseDown (const juce::MouseEvent& e)
{
    if (addArea().contains (e.getPosition()) && state.sections.size() < static_cast<std::size_t> (commands::maxSections))
    {
        if (onAdd)
            onAdd();
        return;
    }
    for (int i = 0; i < static_cast<int> (state.sections.size()); ++i)
        if (buttonArea (i).contains (e.getPosition()))
        {
            if (e.mods.isPopupMenu())
            {
                if (onMenu)
                    onMenu (i);
            }
            else if (onSelect)
                onSelect (i, ! e.mods.isAltDown());
            return;
        }
}
}
