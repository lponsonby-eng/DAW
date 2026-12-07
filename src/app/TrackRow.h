#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "commands/Command.h"

#include <array>
#include <functional>
#include <optional>

namespace livedaw
{
/** One track: name, 16 step buttons, volume, pan, mute and solo. It shows a song and reports
    edits as commands; it never changes the song itself. */
class TrackRow final : public juce::Component
{
public:
    using EditFn = std::function<void (const commands::Command&, const juce::String& label, const std::optional<std::string>& coalesceKey)>;

    explicit TrackRow (EditFn onEdit);

    void show (const commands::Track&);
    void setPlayhead (int step);  // -1 for none

    void resized() override;
    void paint (juce::Graphics&) override;

    static constexpr int height = 34;

private:
    EditFn edit;
    std::string id;
    juce::String name;
    juce::Label nameLabel;
    std::array<juce::TextButton, commands::stepsPerBar> steps;
    juce::Slider volume, pan;
    juce::TextButton muteButton { "M" }, soloButton { "S" };
    int playhead = -1;
};
}
