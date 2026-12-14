#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "commands/Song.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace livedaw
{
/** The session grid (docs/phase18-session-grid.md): tracks across, sections down. Each cell is one
    track's part in one section. Click a cell to launch that track into it; click a section's name
    to launch the whole section; under each column, Stop silences the track and Song sends it back
    to following the song. Green plays, amber waits, grey is stopped, a blue header is a track
    playing another section's part. It shows the song and the engine; it changes neither itself. */
class SessionGridView final : public juce::Component, public juce::SettableTooltipClient
{
public:
    struct Column
    {
        std::uint64_t playing = 0;
        bool stopped = false, pinned = false, waiting = false, waitingStop = false;
        std::uint64_t waitingKey = 0;

        bool operator== (const Column&) const = default;
    };

    struct State
    {
        commands::Song song;
        std::vector<Column> columns;  // one per track
        int playingSection = -1;
        int launchedSection = -1;
        bool isPlaying = false;
    };

    std::function<void (int track, int section)> onCell;
    std::function<void (int section)> onSection;
    std::function<void (int track)> onStop;
    std::function<void (int track)> onFollow;

    SessionGridView();
    void show (const State&);
    void tick();  // waiting cells flash

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

    static constexpr int nameWidth = 120, headerHeight = 30, rowHeight = 34, buttonRow = 26, minColumn = 84;
    int preferredWidth() const;
    int preferredHeight() const;

private:
    juce::Rectangle<int> cellBounds (int track, int section) const;
    int columnWidth() const;
    static bool hasContent (const commands::Track&, int section);

    State state;
    bool flashOn = true;
};

class SessionGridWindow final : public juce::DocumentWindow
{
public:
    SessionGridWindow();
    SessionGridView& grid() noexcept { return view; }
    void closeButtonPressed() override { setVisible (false); }
    /** Fits the window to the grid's size, within the screen. */
    void fit();

private:
    SessionGridView view;
};
}
