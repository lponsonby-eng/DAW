#include "app/MainComponent.h"
#include "common/BuildInfo.h"

namespace livedaw
{
MainComponent::MainComponent()
{
    setSize (900, 560);
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff16181d));
    g.setColour (juce::Colours::white);
    g.setFont (juce::FontOptions (28.0f, juce::Font::bold));
    auto area = getLocalBounds().reduced (24);
    g.drawText ("Live DAW", area.removeFromTop (40), juce::Justification::topLeft);
    g.setFont (juce::FontOptions (15.0f));
    g.setColour (juce::Colour (0xff8b90a0));
    g.drawText ("Version " + juce::String (std::string (buildVersion())) + " - skeleton build (phase 0)",
                area.removeFromTop (24), juce::Justification::topLeft);
}
}
