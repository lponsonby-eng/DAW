#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "commands/Command.h"

#include <array>
#include <functional>
#include <optional>

namespace livedaw
{
/** One track: name, then 16 step buttons (drum tracks) or its clips (audio tracks), then volume,
    pan, mute and solo. It shows a song and reports edits as commands; it never changes the song
    itself. */
class TrackRow final : public juce::Component
{
public:
    using EditFn = std::function<void (const commands::Command&, const juce::String& label, const std::optional<std::string>& coalesceKey)>;

    /** How a clip's file is doing: shown on its chip. */
    struct ClipState
    {
        enum class Kind { loading, ready, failed } kind = Kind::loading;
        juce::String detail;  // the error, or the size
    };
    using ClipStateFn = std::function<ClipState (const std::string& file)>;
    using AddClipFn = std::function<void (const std::string& trackId, int bar)>;
    using MatchClipFn = std::function<void (const std::string& file)>;  // a clip's file, relative to the song

    TrackRow (EditFn onEdit, ClipStateFn clipState, AddClipFn onAddClip, MatchClipFn onMatchClip);

    void show (const commands::Track&);
    void setPlayhead (int step);  // -1 for none
    /** Updates the clips' loading status (cheap; call from a timer). */
    void refreshClipStates();

    void resized() override;
    void paint (juce::Graphics&) override;

    static constexpr int height = 34;

private:
    EditFn edit;
    void showClipMenu (std::size_t index);
    void layoutClips();

    ClipStateFn clipState;
    AddClipFn addClip;
    MatchClipFn matchClip;
    std::string id;
    juce::String name;
    bool audio = false;
    std::vector<commands::Clip> clips;
    juce::Label nameLabel;
    std::array<juce::TextButton, commands::stepsPerBar> steps;
    std::vector<std::unique_ptr<juce::TextButton>> clipButtons;
    juce::TextButton addClipButton { "+ clip" };
    juce::Rectangle<int> clipArea;
    juce::Slider volume, pan;
    juce::TextButton muteButton { "M" }, soloButton { "S" };
    int playhead = -1;
};
}
