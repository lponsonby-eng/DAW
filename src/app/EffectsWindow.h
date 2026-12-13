#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "commands/Command.h"

#include <functional>
#include <optional>

namespace livedaw
{
/** The song's effect settings (docs/phase16-effects.md): reverb size, delay time and feedback,
    duck time. Each change is a SetEffects command through the app's edit path (a drag is one
    undo). Tracks choose how much they send from their own menu. It shows a song; it never
    changes it itself. */
class EffectsEditor final : public juce::Component
{
public:
    using EditFn = std::function<void (const commands::Command&, const juce::String& label, const std::optional<std::string>& coalesceKey)>;

    explicit EffectsEditor (EditFn onEdit);

    void show (const commands::Song&);

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    EditFn edit;
    juce::Slider size, delaySteps, feedback, duckSteps;
    juce::Label sizeLabel, delayLabel, feedbackLabel, duckLabel, help;
};

/** A window holding the effects editor. Closing it only hides it. */
class EffectsWindow final : public juce::DocumentWindow
{
public:
    explicit EffectsWindow (EffectsEditor::EditFn onEdit);
    EffectsEditor& editor() noexcept { return effectsEditor; }
    void closeButtonPressed() override { setVisible (false); }

private:
    EffectsEditor effectsEditor;
};
}
