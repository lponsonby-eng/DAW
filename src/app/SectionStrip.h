#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "commands/Song.h"

#include <functional>
#include <vector>

namespace livedaw
{
/** The song's sections as a row of buttons (phase 12): green is playing, with its progress through
    its bars; flashing amber is launched and waiting; the outlined one is shown in the grid.
    Click launches (and shows) a section, Alt-click only shows it, right-click opens its menu. */
class SectionStrip final : public juce::Component, public juce::SettableTooltipClient
{
public:
    struct State
    {
        std::vector<commands::Section> sections;
        int playing = -1;    // index playing (or where Play starts), -1 if unknown
        int launched = -1;   // index waiting to start, -1 if none
        int edited = 0;      // index shown in the grid
        int bar = 0;         // the playing section's bar, from 1; 0 when stopped
        bool isPlaying = false;
        std::vector<bool> byClaude;  // show mode: prepared by Claude, not launched yet (greyed)

        bool operator== (const State&) const = default;
    };

    std::function<void (int index, bool launch)> onSelect;
    std::function<void (int index)> onMenu;
    std::function<void()> onAdd;

    /** pads: the Play screen's big tiles in a grid, without "+" or the edited outline. */
    explicit SectionStrip (bool pads = false);
    void show (const State&);
    /** Called by a timer: the launched section flashes. */
    void tick();

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    juce::Rectangle<int> buttonArea (int index) const;
    juce::Rectangle<int> addArea() const;
    int buttonWidth() const;
    const bool pads;

    State state;
    bool flashOn = true;
};
}
