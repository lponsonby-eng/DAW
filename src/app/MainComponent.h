#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace livedaw
{
/** Placeholder main view for the phase 0 skeleton. */
class MainComponent final : public juce::Component
{
public:
    MainComponent();
    void paint (juce::Graphics&) override;

private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
}
