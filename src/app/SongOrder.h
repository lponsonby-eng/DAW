#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "commands/Command.h"

#include <functional>
#include <optional>

namespace livedaw
{
/** The song order (docs/phase12-song-sections.md): the list of sections the song plays through
    when "Follow song order" is on. Every change is one SetOrder command through the app's edit
    path, so it can be undone. It shows a song; it never changes it itself. */
class SongOrderEditor final : public juce::Component, private juce::ListBoxModel
{
public:
    using EditFn = std::function<void (const commands::Command&, const juce::String& label, const std::optional<std::string>& coalesceKey)>;

    explicit SongOrderEditor (EditFn onEdit);

    /** Shows the song's order; playingEntry is the entry playing (from 0), or -1. */
    void show (const commands::Song&, int playingEntry);

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    int getNumRows() override;
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;

    void setOrder (std::vector<std::string> order, bool loops, const juce::String& label);
    juce::String nameOf (const std::string& id) const;
    void showAddMenu();

    EditFn edit;
    commands::Song song;
    int playing = -1;
    juce::ListBox list { "Song order", this };
    juce::TextButton addButton { "Add section..." }, removeButton { "Remove" }, upButton { "Move up" },
        downButton { "Move down" }, clearButton { "Clear" };
    juce::ToggleButton loopToggle { "Loop back to the start at the end" };
    juce::Label help;
};

/** A window holding the song order editor. Closing it only hides it. */
class SongOrderWindow final : public juce::DocumentWindow
{
public:
    explicit SongOrderWindow (SongOrderEditor::EditFn onEdit);
    SongOrderEditor& editor() noexcept { return orderEditor; }
    void closeButtonPressed() override { setVisible (false); }

private:
    SongOrderEditor orderEditor;
};
}
