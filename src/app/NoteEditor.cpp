#include "app/NoteEditor.h"

namespace livedaw
{
namespace
{
    const juce::Colour background (0xff1c1f26), whiteRow (0xff2a2e38), blackRow (0xff23262e), barLine (0xff6a7080),
        beatLine (0xff40444f), noteColour (0xffe8a33d), playheadColour (0x606f7bd6);

    bool isBlack (int key) noexcept
    {
        const int pc = key % 12;
        return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
    }

    constexpr int lengths[] = { 1, 2, 4, 8 };  // 1/16, 1/8, 1/4, 1/2
    constexpr int patternBars[] = { 1, 2, 4 };
}

NoteEditor::NoteEditor (EditFn onEdit) : edit (std::move (onEdit))
{
    clearButton.setTooltip ("Remove every note (one Undo brings them back)");
    clearButton.onClick = [this] {
        if (! part.notes.empty())
            edit (commands::SetNotes { track.id, part.bars, {}, section }, juce::String (track.name) + " notes cleared", std::nullopt);
    };
    for (auto* b : { &octaveDown, &octaveUp, &clearButton })
    {
        addAndMakeVisible (*b);
        b->setWantsKeyboardFocus (false);
    }
    octaveDown.onClick = [this] { setLowKey (lowKey - 12); };
    octaveUp.onClick = [this] { setLowKey (lowKey + 12); };

    for (auto* l : { &rangeLabel, &lengthLabel, &barsLabel, &hintLabel })
    {
        addAndMakeVisible (*l);
        l->setColour (juce::Label::textColourId, juce::Colours::white);
    }
    hintLabel.setColour (juce::Label::textColourId, juce::Colours::grey);
    hintLabel.setText ("Click a cell to add a note, click a note to remove it.", juce::dontSendNotification);

    addAndMakeVisible (lengthBox);
    lengthBox.addItemList ({ "1/16", "1/8", "1/4", "1/2" }, 1);
    lengthBox.setSelectedId (1, juce::dontSendNotification);
    lengthBox.setTooltip ("The length of notes you add");

    addAndMakeVisible (barsBox);
    barsBox.addItemList ({ "1 bar", "2 bars", "4 bars" }, 1);
    barsBox.setTooltip ("The pattern's length; made longer, it repeats to fill");
    barsBox.onChange = [this] {
        const int bars = patternBars[std::clamp (barsBox.getSelectedId() - 1, 0, 2)];
        if (bars == part.bars)
            return;
        edit (commands::SetNotes { track.id, bars, commands::resizePattern (part.notes, part.bars, bars), section },
              juce::String (track.name) + " pattern " + juce::String (bars) + (bars == 1 ? " bar" : " bars"), std::nullopt);
    };
    for (auto* c : { &lengthBox, &barsBox })
        c->setWantsKeyboardFocus (false);
    setLowKey (lowKey);
}

void NoteEditor::show (const commands::Track& t, const commands::Section& sec, int sectionIndex)
{
    const bool firstShow = track.id != t.id;
    track = t;
    part = t.parts[static_cast<std::size_t> (std::clamp (sectionIndex, 0, static_cast<int> (t.parts.size()) - 1))];
    section = sec.id;
    barsBox.setSelectedId (part.bars == 4 ? 3 : part.bars == 2 ? 2 : 1, juce::dontSendNotification);
    clearButton.setEnabled (! part.notes.empty());
    if (firstShow || ! placedOctave)
    {
        // Start on the octave of the lowest note, so the part is in view.
        placedOctave = ! part.notes.empty();
        int lowest = 127;
        for (const auto& n : part.notes)
            lowest = std::min (lowest, n.key);
        setLowKey (part.notes.empty() ? 36 : lowest - lowest % 12);
    }
    else
        setLowKey (lowKey);  // the counts of notes out of view may have changed
}

void NoteEditor::setPlayhead (int patternStep)
{
    if (patternStep != playhead)
    {
        playhead = patternStep;
        repaint();
    }
}

void NoteEditor::setLowKey (int key)
{
    lowKey = std::clamp (key, 0, 108);  // C-1 to C8; the top rows stop at G9
    octaveDown.setEnabled (lowKey > 0);
    octaveUp.setEnabled (lowKey < 108);
    int below = 0, above = 0;
    for (const auto& n : part.notes)
    {
        if (n.key < lowKey)
            ++below;
        else if (n.key >= lowKey + visibleKeys)
            ++above;
    }
    juce::String text = commands::noteName (lowKey) + " to " + commands::noteName (std::min (127, lowKey + visibleKeys - 1));
    if (below > 0)
        text << "   (" << below << " lower)";
    if (above > 0)
        text << "   (" << above << " higher)";
    rangeLabel.setText (text, juce::dontSendNotification);
    repaint();
}

int NoteEditor::noteLength() const
{
    return lengths[std::clamp (lengthBox.getSelectedId() - 1, 0, 3)];
}

juce::Rectangle<int> NoteEditor::gridArea() const
{
    return getLocalBounds().reduced (8).withTrimmedTop (40).withTrimmedBottom (24).withTrimmedLeft (keyColumn);
}

void NoteEditor::paint (juce::Graphics& g)
{
    g.fillAll (background);
    const auto grid = gridArea();
    const int steps = std::max (1, part.bars) * commands::stepsPerBar;
    const float cellW = static_cast<float> (grid.getWidth()) / static_cast<float> (steps);
    const float cellH = static_cast<float> (grid.getHeight()) / static_cast<float> (visibleKeys);
    const auto rowY = [&] (int key) { return static_cast<float> (grid.getBottom()) - static_cast<float> (key - lowKey + 1) * cellH; };

    g.setFont (juce::FontOptions (12.0f));
    for (int k = lowKey; k < lowKey + visibleKeys && k <= 127; ++k)
    {
        g.setColour (isBlack (k) ? blackRow : whiteRow);
        g.fillRect (juce::Rectangle<float> (static_cast<float> (grid.getX()), rowY (k), static_cast<float> (grid.getWidth()), cellH - 1.0f));
        if (k % 12 == 0 || ! isBlack (k))
        {
            g.setColour (k % 12 == 0 ? juce::Colours::white : juce::Colours::grey);
            g.drawText (commands::noteName (k), juce::Rectangle<float> (static_cast<float> (grid.getX() - keyColumn), rowY (k), keyColumn - 6.0f, cellH),
                        juce::Justification::centredRight);
        }
    }
    for (int s = 0; s <= steps; ++s)
    {
        const float x = static_cast<float> (grid.getX()) + static_cast<float> (s) * cellW;
        g.setColour (s % commands::stepsPerBar == 0 ? barLine : s % 4 == 0 ? beatLine : beatLine.withAlpha (0.4f));
        g.drawVerticalLine (juce::roundToInt (x), static_cast<float> (grid.getY()), static_cast<float> (grid.getBottom()));
    }
    if (playhead >= 0 && playhead < steps)
    {
        g.setColour (playheadColour);
        g.fillRect (juce::Rectangle<float> (static_cast<float> (grid.getX()) + static_cast<float> (playhead) * cellW, static_cast<float> (grid.getY()),
                                            cellW, static_cast<float> (grid.getHeight())));
    }
    for (const auto& n : part.notes)
    {
        if (n.key < lowKey || n.key >= lowKey + visibleKeys)
            continue;
        const auto r = juce::Rectangle<float> (static_cast<float> (grid.getX()) + static_cast<float> (n.step) * cellW + 1.0f, rowY (n.key) + 1.0f,
                                               static_cast<float> (n.length) * cellW - 2.0f, cellH - 3.0f);
        g.setColour (noteColour.withMultipliedBrightness (0.55f + 0.45f * static_cast<float> (n.velocity) / 127.0f));
        g.fillRoundedRectangle (r, 2.0f);
    }
}

void NoteEditor::mouseDown (const juce::MouseEvent& e)
{
    const auto grid = gridArea();
    if (track.id.empty() || ! grid.contains (e.getPosition()))
        return;
    const int steps = part.bars * commands::stepsPerBar;
    const int step = std::clamp ((e.x - grid.getX()) * steps / std::max (1, grid.getWidth()), 0, steps - 1);
    const int key = lowKey + std::clamp ((grid.getBottom() - 1 - e.y) * visibleKeys / std::max (1, grid.getHeight()), 0, visibleKeys - 1);
    if (key > 127)
        return;
    const auto notes = commands::clickNote (part.notes, part.bars, step, key, noteLength());
    if (notes == part.notes)
        return;
    const bool added = notes.size() > part.notes.size();
    edit (commands::SetNotes { track.id, part.bars, notes, section },
          juce::String (track.name) + " " + commands::noteName (key) + " at step " + juce::String (step + 1) + (added ? " added" : " removed"), std::nullopt);
}

void NoteEditor::resized()
{
    auto top = getLocalBounds().reduced (8).removeFromTop (32);
    octaveDown.setBounds (top.removeFromLeft (80).reduced (0, 3));
    top.removeFromLeft (4);
    octaveUp.setBounds (top.removeFromLeft (80).reduced (0, 3));
    top.removeFromLeft (8);
    rangeLabel.setBounds (top.removeFromLeft (220));
    clearButton.setBounds (top.removeFromLeft (64).reduced (0, 3));
    barsBox.setBounds (top.removeFromRight (90).reduced (0, 3));
    barsLabel.setBounds (top.removeFromRight (64));
    top.removeFromRight (12);
    lengthBox.setBounds (top.removeFromRight (80).reduced (0, 3));
    lengthLabel.setBounds (top.removeFromRight (80));
    hintLabel.setBounds (getLocalBounds().reduced (8).removeFromBottom (20));
}

NoteEditorWindow::NoteEditorWindow (NoteEditor::EditFn onEdit)
    : juce::DocumentWindow ("Synth notes", juce::Colour (0xff1c1f26), juce::DocumentWindow::closeButton), noteEditor (std::move (onEdit))
{
    setUsingNativeTitleBar (true);
    setContentNonOwned (&noteEditor, false);
    setResizable (true, false);
    setResizeLimits (500, 360, 2400, 1400);
    centreWithSize (900, 520);
}
}
