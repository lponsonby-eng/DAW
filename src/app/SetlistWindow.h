#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "setlist/Setlist.h"

#include <functional>

namespace livedaw
{
/** The setlist (docs/phase17a-setlist.md): the show's songs in order. It shows a setlist and asks
    the app to change it; the app saves every change to the setlist's file at once. */
class SetlistEditor final : public juce::Component, private juce::ListBoxModel
{
public:
    struct Callbacks
    {
        std::function<void()> newSetlist, openSetlist, addSongs;
        std::function<void (setlist::Setlist)> changed;  // remove and move
        std::function<void (int)> openSong;              // double-click: open this song now
    };
    explicit SetlistEditor (Callbacks);

    /** Shows the setlist; playing is the index of the song open now (-1 if it isn't from the list). */
    void show (const setlist::Setlist&, const juce::String& fileName, int playing);

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    int getNumRows() override;
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
    void selectedRowsChanged (int) override { updateButtons(); }
    void updateButtons();

    Callbacks callbacks;
    setlist::Setlist current;
    bool hasFile = false;
    int playing = -1;
    juce::Label title;
    juce::ListBox list { "Setlist", this };
    juce::TextButton newButton { "New..." }, openButton { "Open..." }, addButton { "Add songs..." }, removeButton { "Remove" },
        upButton { "Move up" }, downButton { "Move down" };
    juce::Label help;
};

class SetlistWindow final : public juce::DocumentWindow
{
public:
    explicit SetlistWindow (SetlistEditor::Callbacks);
    SetlistEditor& editor() noexcept { return setlistEditor; }
    void closeButtonPressed() override { setVisible (false); }

private:
    SetlistEditor setlistEditor;
};
}
