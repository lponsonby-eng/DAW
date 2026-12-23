#include "app/SetlistWindow.h"

namespace livedaw
{
SetlistEditor::SetlistEditor (Callbacks c) : callbacks (std::move (c))
{
    addAndMakeVisible (title);
    title.setColour (juce::Label::textColourId, juce::Colours::white);
    title.setFont (juce::FontOptions (17.0f, juce::Font::bold));
    addAndMakeVisible (list);
    list.setRowHeight (28);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colour (0xff2a2135));
    for (auto* b : { &newButton, &openButton, &addButton, &removeButton, &upButton, &downButton })
    {
        addAndMakeVisible (*b);
        b->setWantsKeyboardFocus (false);
    }
    addAndMakeVisible (help);
    help.setColour (juce::Label::textColourId, juce::Colour (0xffb3a8bf));
    help.setJustificationType (juce::Justification::topLeft);
    help.setText ("Next song (in the main window, the N key, or a controller button) opens the song marked NEXT: at once when stopped, "
                  "or when the playing section ends. Double-click a song to open it now. Changes are saved to the setlist file straight away.",
                  juce::dontSendNotification);

    newButton.onClick = [this] { if (callbacks.newSetlist) callbacks.newSetlist(); };
    openButton.onClick = [this] { if (callbacks.openSetlist) callbacks.openSetlist(); };
    addButton.onClick = [this] { if (callbacks.addSongs) callbacks.addSongs(); };
    removeButton.onClick = [this] {
        const int row = list.getSelectedRow();
        if (row >= 0 && callbacks.changed)
            callbacks.changed (setlist::removed (current, static_cast<std::size_t> (row)));
        list.selectRow (std::min (row, static_cast<int> (current.songs.size()) - 2));
    };
    const auto move = [this] (int by) {
        const int row = list.getSelectedRow();
        const int to = row + by;
        if (row < 0 || to < 0 || to >= static_cast<int> (current.songs.size()) || ! callbacks.changed)
            return;
        callbacks.changed (setlist::moved (current, static_cast<std::size_t> (row), static_cast<std::size_t> (to)));
        list.selectRow (to);
    };
    upButton.onClick = [move] { move (-1); };
    downButton.onClick = [move] { move (1); };
}

void SetlistEditor::show (const setlist::Setlist& s, const juce::String& fileName, int playingIndex)
{
    hasFile = fileName.isNotEmpty();
    title.setText (hasFile ? juce::String::fromUTF8 (s.title.c_str()) + "   (" + fileName + ")" : juce::String ("No setlist: New... or Open..."),
                   juce::dontSendNotification);
    if (s != current || playingIndex != playing)
    {
        current = s;
        playing = playingIndex;
        list.updateContent();
        list.repaint();
    }
    updateButtons();
}

void SetlistEditor::updateButtons()
{
    const int row = list.getSelectedRow();
    addButton.setEnabled (hasFile && current.songs.size() < setlist::maxSongs);
    removeButton.setEnabled (row >= 0);
    upButton.setEnabled (row > 0);
    downButton.setEnabled (row >= 0 && row + 1 < static_cast<int> (current.songs.size()));
}

int SetlistEditor::getNumRows() { return static_cast<int> (current.songs.size()); }

void SetlistEditor::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (row < 0 || row >= getNumRows())
        return;
    if (selected)
        g.fillAll (juce::Colour (0xff3b3148));
    const auto& entry = current.songs[static_cast<std::size_t> (row)];
    const bool isPlaying = row == playing;
    const bool isNext = row == playing + 1;
    g.setColour (isPlaying ? juce::Colour (0xff6fd08c) : juce::Colours::white);
    g.setFont (juce::FontOptions (14.5f, isPlaying ? juce::Font::bold : juce::Font::plain));
    const juce::String mark = isPlaying ? juce::String::fromUTF8 ("\xe2\x96\xb6 ") : juce::String ("   ");
    g.drawText (mark + juce::String (row + 1) + ".  " + juce::String::fromUTF8 (setlist::displayName (entry).c_str()), 8, 0, width - 80, height,
                juce::Justification::centredLeft, true);
    if (isNext)
    {
        const juce::Rectangle<float> badge (static_cast<float> (width - 62), 7.0f, 50.0f, static_cast<float> (height - 14));
        g.setColour (juce::Colour (0xffe8a33d));
        g.fillRoundedRectangle (badge, 3.0f);
        g.setColour (juce::Colours::black);
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.drawText ("NEXT", badge, juce::Justification::centred, false);
    }
}

void SetlistEditor::listBoxItemDoubleClicked (int row, const juce::MouseEvent&)
{
    if (callbacks.openSong)
        callbacks.openSong (row);
}

void SetlistEditor::resized()
{
    auto r = getLocalBounds().reduced (12);
    title.setBounds (r.removeFromTop (28));
    r.removeFromTop (6);
    auto buttons = r.removeFromBottom (32);
    for (auto* b : { &newButton, &openButton, &addButton, &removeButton, &upButton, &downButton })
    {
        b->setBounds (buttons.removeFromLeft (92).reduced (2, 2));
    }
    r.removeFromBottom (6);
    help.setBounds (r.removeFromBottom (54));
    r.removeFromBottom (6);
    list.setBounds (r);
}

void SetlistEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colour (0xff1f1927)); }

SetlistWindow::SetlistWindow (SetlistEditor::Callbacks c)
    : juce::DocumentWindow ("Setlist", juce::Colour (0xff1f1927), juce::DocumentWindow::closeButton), setlistEditor (std::move (c))
{
    setUsingNativeTitleBar (true);
    setContentNonOwned (&setlistEditor, false);
    setResizable (true, false);
    setResizeLimits (580, 360, 1600, 1400);
    centreWithSize (600, 520);
}
}
