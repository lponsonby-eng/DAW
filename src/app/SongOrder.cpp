#include "app/SongOrder.h"

#include <algorithm>

namespace livedaw
{
SongOrderEditor::SongOrderEditor (EditFn onEdit) : edit (std::move (onEdit))
{
    addAndMakeVisible (list);
    list.setRowHeight (26);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colour (0xff20232b));
    list.setMultipleSelectionEnabled (false);

    for (auto* b : { &addButton, &removeButton, &upButton, &downButton, &clearButton })
    {
        addAndMakeVisible (*b);
        b->setWantsKeyboardFocus (false);
    }
    addAndMakeVisible (loopToggle);
    addAndMakeVisible (help);
    help.setColour (juce::Label::textColourId, juce::Colour (0xff8b90a0));
    help.setJustificationType (juce::Justification::topLeft);
    help.setText ("With \"Follow song order\" ticked in the main window, each section plays once and the next one in this list "
                  "follows at its end. Launching a section by hand jumps there and carries on from that point in the list.",
                  juce::dontSendNotification);

    addButton.onClick = [this] { showAddMenu(); };
    removeButton.onClick = [this] {
        const int row = list.getSelectedRow();
        if (row < 0 || row >= static_cast<int> (song.order.size()))
            return;
        auto order = song.order;
        const auto name = nameOf (order[static_cast<std::size_t> (row)]);
        order.erase (order.begin() + row);
        setOrder (order, song.orderLoops, "Remove " + name + " from the song order");
        list.selectRow (std::min (row, static_cast<int> (order.size()) - 1));
    };
    const auto move = [this] (int by) {
        const int row = list.getSelectedRow();
        const int to = row + by;
        if (row < 0 || to < 0 || to >= static_cast<int> (song.order.size()))
            return;
        auto order = song.order;
        std::swap (order[static_cast<std::size_t> (row)], order[static_cast<std::size_t> (to)]);
        setOrder (order, song.orderLoops, "Move " + nameOf (order[static_cast<std::size_t> (to)]) + (by < 0 ? " up" : " down") + " in the song order");
        list.selectRow (to);
    };
    upButton.onClick = [move] { move (-1); };
    downButton.onClick = [move] { move (1); };
    clearButton.onClick = [this] { setOrder ({}, song.orderLoops, "Clear the song order"); };
    loopToggle.onClick = [this] {
        const bool loops = loopToggle.getToggleState();
        setOrder (song.order, loops, loops ? "Song order loops" : "Song order stops at the end");
    };
}

void SongOrderEditor::show (const commands::Song& s, int playingEntry)
{
    const bool changed = s.order != song.order || s.sections != song.sections;
    song = s;
    if (playingEntry != playing || changed)
    {
        playing = playingEntry;
        list.updateContent();
        list.repaint();
    }
    loopToggle.setToggleState (song.orderLoops, juce::dontSendNotification);
    const int row = list.getSelectedRow();
    removeButton.setEnabled (row >= 0);
    upButton.setEnabled (row > 0);
    downButton.setEnabled (row >= 0 && row + 1 < static_cast<int> (song.order.size()));
    clearButton.setEnabled (! song.order.empty());
    addButton.setEnabled (song.order.size() < static_cast<std::size_t> (commands::maxOrderLength));
}

void SongOrderEditor::setOrder (std::vector<std::string> order, bool loops, const juce::String& label)
{
    edit (commands::SetOrder { std::move (order), loops }, label, std::nullopt);
}

juce::String SongOrderEditor::nameOf (const std::string& id) const
{
    const int i = song.sectionIndex (id);
    return i < 0 ? juce::String (id) : juce::String (song.sections[static_cast<std::size_t> (i)].name);
}

void SongOrderEditor::showAddMenu()
{
    juce::PopupMenu menu;
    const int row = list.getSelectedRow();
    for (const auto& sec : song.sections)
        menu.addItem (juce::String (sec.name), [this, id = sec.id, row] {
            auto order = song.order;
            // After the selected entry, or at the end.
            const auto at = row >= 0 && row < static_cast<int> (order.size()) ? order.begin() + row + 1 : order.end();
            const int index = static_cast<int> (at - order.begin());
            order.insert (at, id);
            setOrder (order, song.orderLoops, "Add " + nameOf (id) + " to the song order");
            list.selectRow (index);
        });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&addButton));
}

int SongOrderEditor::getNumRows() { return static_cast<int> (song.order.size()); }

void SongOrderEditor::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (row < 0 || row >= static_cast<int> (song.order.size()))
        return;
    if (selected)
        g.fillAll (juce::Colour (0xff3a3f4d));
    if (row == playing)
    {
        g.setColour (juce::Colour (0xff3fb950));
        g.fillRect (0, 0, 4, height);
    }
    const int s = song.sectionIndex (song.order[static_cast<std::size_t> (row)]);
    g.setColour (juce::Colours::white);
    g.setFont (14.0f);
    const auto bars = s < 0 ? 0 : song.sections[static_cast<std::size_t> (s)].bars;
    g.drawText (juce::String (row + 1) + ".  " + nameOf (song.order[static_cast<std::size_t> (row)]), 12, 0, width - 90, height,
                juce::Justification::centredLeft);
    g.setColour (juce::Colour (0xff8b90a0));
    g.drawText (juce::String (bars) + (bars == 1 ? " bar" : " bars"), width - 80, 0, 70, height, juce::Justification::centredRight);
}

void SongOrderEditor::listBoxItemDoubleClicked (int, const juce::MouseEvent&) {}

void SongOrderEditor::resized()
{
    auto r = getLocalBounds().reduced (12);
    auto buttons = r.removeFromRight (150);
    r.removeFromRight (10);
    for (auto* b : { &addButton, &removeButton, &upButton, &downButton, &clearButton })
    {
        b->setBounds (buttons.removeFromTop (30));
        buttons.removeFromTop (6);
    }
    help.setBounds (buttons);
    loopToggle.setBounds (r.removeFromBottom (28));
    r.removeFromBottom (6);
    list.setBounds (r);
}

void SongOrderEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colour (0xff1c1f26)); }

SongOrderWindow::SongOrderWindow (SongOrderEditor::EditFn onEdit)
    : juce::DocumentWindow ("Song order", juce::Colour (0xff1c1f26), juce::DocumentWindow::closeButton), orderEditor (std::move (onEdit))
{
    setUsingNativeTitleBar (true);
    setContentNonOwned (&orderEditor, false);
    setResizable (true, false);
    setResizeLimits (420, 300, 1600, 1400);
    centreWithSize (560, 480);
}
}
