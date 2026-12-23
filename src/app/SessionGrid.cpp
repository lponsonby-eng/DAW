#include "SessionGrid.h"

#include "engine/SectionClock.h"

namespace livedaw
{
namespace
{
const juce::Colour background { 0xff1f1927 }, cellEmpty { 0xff2a2135 }, cellFull { 0xff3b3148 }, playingColour { 0xff2e9e4f },
    waitingColour { 0xffd98c1c }, stoppedColour { 0xff4a3e5a }, pinnedColour { 0xff7a5fd0 };
}

SessionGridView::SessionGridView()
{
    setTooltip ("Click a cell to launch that track into the section's part; click a section's name to launch the section. "
                "Stop silences a track; Song puts it back on the song.");
}

void SessionGridView::show (const State& s)
{
    const bool resized = s.song.tracks.size() != state.song.tracks.size() || s.song.sections.size() != state.song.sections.size();
    state = s;
    if (resized)
        if (auto* w = findParentComponentOfClass<SessionGridWindow>())
            w->fit();
    repaint();
}

void SessionGridView::tick()
{
    const bool on = (juce::Time::getMillisecondCounter() / 250) % 2 == 0;
    if (on == flashOn)
        return;
    flashOn = on;
    bool waiting = state.launchedSection >= 0;
    for (const auto& c : state.columns)
        waiting = waiting || c.waiting;
    if (waiting)
        repaint();
}

int SessionGridView::columnWidth() const
{
    const int n = std::max (1, static_cast<int> (state.song.tracks.size()));
    return std::max (minColumn, (getWidth() - nameWidth) / n);
}

int SessionGridView::preferredWidth() const { return nameWidth + std::max (1, static_cast<int> (state.song.tracks.size())) * 110; }

int SessionGridView::preferredHeight() const
{
    return headerHeight + static_cast<int> (state.song.sections.size()) * rowHeight + 2 * buttonRow + 8;
}

juce::Rectangle<int> SessionGridView::cellBounds (int track, int section) const
{
    return { nameWidth + track * columnWidth(), headerHeight + section * rowHeight, columnWidth(), rowHeight };
}

bool SessionGridView::hasContent (const commands::Track& t, int section)
{
    if (section < 0 || section >= static_cast<int> (t.parts.size()))
        return false;
    const auto& p = t.parts[static_cast<std::size_t> (section)];
    switch (t.type)
    {
        case commands::TrackType::drum:
            for (int i = 0; i < p.bars * commands::stepsPerBar; ++i)
                if (p.steps[static_cast<std::size_t> (i)])
                    return true;
            return false;
        case commands::TrackType::synth: return ! p.notes.empty();
        case commands::TrackType::audio: return ! p.clips.empty();
    }
    return false;
}

void SessionGridView::paint (juce::Graphics& g)
{
    g.fillAll (background);
    const auto& song = state.song;
    const int sections = static_cast<int> (song.sections.size());
    const int tracks = static_cast<int> (song.tracks.size());
    const int cw = columnWidth();
    g.setFont (14.0f);

    // Section names: the playing one green, a launched one amber.
    for (int s = 0; s < sections; ++s)
    {
        auto r = juce::Rectangle<int> (0, headerHeight + s * rowHeight, nameWidth, rowHeight).reduced (3, 2);
        auto fill = cellFull;
        if (s == state.launchedSection && flashOn)
            fill = waitingColour;
        else if (s == state.playingSection)
            fill = state.isPlaying ? playingColour : playingColour.withAlpha (0.45f);
        g.setColour (fill);
        g.fillRoundedRectangle (r.toFloat(), 4.0f);
        g.setColour (juce::Colours::white);
        g.drawFittedText (juce::String (song.sections[static_cast<std::size_t> (s)].name), r.reduced (6, 0), juce::Justification::centredLeft, 1);
    }

    for (int t = 0; t < tracks; ++t)
    {
        const auto& track = song.tracks[static_cast<std::size_t> (t)];
        const auto col = t < static_cast<int> (state.columns.size()) ? state.columns[static_cast<std::size_t> (t)] : Column {};
        const int x = nameWidth + t * cw;

        // Header: the track's name, blue while it plays another section's part.
        auto header = juce::Rectangle<int> (x, 0, cw, headerHeight).reduced (2, 3);
        g.setColour (col.stopped ? stoppedColour : (col.pinned ? pinnedColour : cellFull));
        g.fillRoundedRectangle (header.toFloat(), 4.0f);
        g.setColour (juce::Colours::white);
        g.drawFittedText (juce::String (track.name), header.reduced (4, 0), juce::Justification::centred, 1);

        for (int s = 0; s < sections; ++s)
        {
            const auto key = sectionKey (song.sections[static_cast<std::size_t> (s)].id);
            auto r = cellBounds (t, s).reduced (3, 3);
            const bool content = hasContent (track, s);
            auto fill = content ? cellFull : cellEmpty;
            if (col.playing == key)
                fill = playingColour;
            else if (col.waiting && ! col.waitingStop && col.waitingKey == key && flashOn)
                fill = waitingColour;
            else if (col.stopped)
                fill = fill.interpolatedWith (stoppedColour, 0.4f);
            g.setColour (fill);
            g.fillRoundedRectangle (r.toFloat(), 4.0f);
            if (content)
            {
                // A small mark: the part has something in it.
                g.setColour (juce::Colours::white.withAlpha (0.75f));
                const auto mark = r.withSizeKeepingCentre (10, 10).toFloat();
                g.fillEllipse (mark);
            }
        }

        // Stop, then Song.
        const int y = headerHeight + sections * rowHeight + 4;
        auto stopR = juce::Rectangle<int> (x, y, cw, buttonRow).reduced (3, 2);
        g.setColour (col.waitingStop && flashOn ? waitingColour : (col.stopped ? stoppedColour.brighter (0.3f) : cellFull));
        g.fillRoundedRectangle (stopR.toFloat(), 4.0f);
        g.setColour (juce::Colours::white);
        g.drawFittedText ("Stop", stopR, juce::Justification::centred, 1);

        auto songR = stopR.translated (0, buttonRow);
        const bool followWaiting = col.waiting && ! col.waitingStop && col.waitingKey == 0;
        const bool following = ! col.pinned && ! col.stopped;
        g.setColour (followWaiting && flashOn ? waitingColour : (following ? cellEmpty : pinnedColour.darker (0.2f)));
        g.fillRoundedRectangle (songR.toFloat(), 4.0f);
        g.setColour (following ? juce::Colours::grey : juce::Colours::white);
        g.drawFittedText ("Song", songR, juce::Justification::centred, 1);
    }

    if (tracks == 0 || sections == 0)
    {
        g.setColour (juce::Colours::grey);
        g.drawFittedText ("The song has no tracks yet.", getLocalBounds(), juce::Justification::centred, 1);
    }
}

void SessionGridView::mouseDown (const juce::MouseEvent& e)
{
    const int sections = static_cast<int> (state.song.sections.size());
    const int tracks = static_cast<int> (state.song.tracks.size());
    const auto p = e.getPosition();
    if (p.x < nameWidth)
    {
        const int s = (p.y - headerHeight) / rowHeight;
        if (p.y >= headerHeight && s < sections && onSection)
            onSection (s);
        return;
    }
    const int t = (p.x - nameWidth) / columnWidth();
    if (t < 0 || t >= tracks)
        return;
    if (p.y < headerHeight)
        return;
    const int row = p.y - headerHeight;
    if (row < sections * rowHeight)
    {
        if (onCell)
            onCell (t, row / rowHeight);
        return;
    }
    const int below = row - sections * rowHeight - 4;
    if (below >= 0 && below < buttonRow && onStop)
        onStop (t);
    else if (below >= buttonRow && below < 2 * buttonRow && onFollow)
        onFollow (t);
}

SessionGridWindow::SessionGridWindow() : juce::DocumentWindow ("Session grid", juce::Colour (0xff1f1927), juce::DocumentWindow::closeButton)
{
    setUsingNativeTitleBar (true);
    setContentNonOwned (&view, false);
    setResizable (true, false);
    centreWithSize (700, 400);
}

void SessionGridWindow::fit()
{
    const auto screen = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
    const int maxW = screen != nullptr ? screen->userArea.getWidth() - 40 : 1600;
    const int maxH = screen != nullptr ? screen->userArea.getHeight() - 80 : 1000;
    setContentComponentSize (std::min (maxW, view.preferredWidth()), std::min (maxH, view.preferredHeight()));
}
}
