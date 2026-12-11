#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "commands/Command.h"

#include <functional>
#include <optional>

namespace livedaw
{
/** The synth track's note grid (docs/phase9-synth-tracks.md): steps across, two octaves of keys
    down. A click adds a note of the chosen length, or removes the note under it. Every change is
    one SetNotes command through the app's edit path, so it can be undone or wait for the next bar.
    It shows a song; it never changes it itself. */
class NoteEditor final : public juce::Component
{
public:
    using EditFn = std::function<void (const commands::Command&, const juce::String& label, const std::optional<std::string>& coalesceKey)>;

    explicit NoteEditor (EditFn onEdit);

    /** Shows this synth track's part in one section (as it will be once queued edits land). */
    void show (const commands::Track&, const commands::Section&, int sectionIndex);
    /** The playhead as a step within the pattern, or -1. */
    void setPlayhead (int patternStep);

    void resized() override;
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    static constexpr int visibleKeys = 24;
    static constexpr int keyColumn = 44;

    juce::Rectangle<int> gridArea() const;
    void setLowKey (int key);
    int noteLength() const;

    EditFn edit;
    commands::Track track;
    commands::Part part;      // track's part in the section shown
    std::string section;      // that section's id
    bool placedOctave = false;
    int lowKey = 36;  // C2
    int playhead = -1;

    juce::TextButton octaveDown { "Octave -" }, octaveUp { "Octave +" }, clearButton { "Clear" };
    juce::Label rangeLabel, lengthLabel { {}, "New notes:" }, barsLabel { {}, "Pattern:" }, hintLabel;
    juce::ComboBox lengthBox, barsBox;
};

/** A window holding the note editor, opened from the synth track's row. Closing it only hides it. */
class NoteEditorWindow final : public juce::DocumentWindow
{
public:
    explicit NoteEditorWindow (NoteEditor::EditFn onEdit);
    NoteEditor& editor() noexcept { return noteEditor; }
    void closeButtonPressed() override { setVisible (false); }

private:
    NoteEditor noteEditor;
};
}
