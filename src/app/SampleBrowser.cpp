#include "app/SampleBrowser.h"

namespace livedaw
{
namespace
{
    const char* const roles[] = { "kick", "snare", "clap", "hat", "cymbal", "perc", "drums", "bass", "chord", "lead", "vocal", "fx", "other" };
    const juce::Colour muted (0xffb3a8bf);
}

SampleBrowser::SampleBrowser()
{
    for (auto* l : { &foldersLabel, &statusLabel, &countLabel })
    {
        addAndMakeVisible (*l);
        l->setColour (juce::Label::textColourId, muted);
    }
    foldersLabel.setJustificationType (juce::Justification::topLeft);
    for (auto* b : { &addFolderButton, &removeFolderButton, &scanButton, &useButton })
    {
        addAndMakeVisible (*b);
        b->setWantsKeyboardFocus (false);
    }
    addFolderButton.onClick = [this] { if (onAddFolder) onAddFolder(); };
    scanButton.onClick = [this] { if (onScan) onScan(); };
    removeFolderButton.onClick = [this] {
        if (state.folders.isEmpty() || ! onRemoveFolder)
            return;
        juce::PopupMenu menu;
        for (int i = 0; i < state.folders.size(); ++i)
            menu.addItem (state.folders[i], [this, i] { onRemoveFolder (i); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&removeFolderButton));
    };

    addAndMakeVisible (searchBox);
    searchBox.setTextToShowWhenEmpty ("Search: 909 kick, open hat, bass loop 124...", muted);
    searchBox.onTextChange = [this] { runSearch(); };

    addAndMakeVisible (roleBox);
    roleBox.addItem ("Any role", 1);
    int id = 2;
    for (const auto* r : roles)
        roleBox.addItem (r, id++);
    roleBox.setSelectedId (1, juce::dontSendNotification);
    roleBox.onChange = [this] { runSearch(); };
    addAndMakeVisible (kindBox);
    kindBox.addItem ("One-shots and loops", 1);
    kindBox.addItem ("One-shots", 2);
    kindBox.addItem ("Loops", 3);
    kindBox.setSelectedId (1, juce::dontSendNotification);
    kindBox.onChange = [this] { runSearch(); };

    addAndMakeVisible (list);
    list.setRowHeight (24);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colour (0xff2a2135));
    list.setTooltip ("Click a sample to hear it; double-click to put it on the chosen drum track");

    addAndMakeVisible (trackBox);
    trackBox.setTextWhenNoChoicesAvailable ("No drum tracks");
    useButton.onClick = [this] {
        const int row = list.getSelectedRow();
        const auto track = chosenTrack();
        if (row >= 0 && row < static_cast<int> (results.size()) && ! track.empty() && onUse)
            onUse (*results[static_cast<std::size_t> (row)], track);
    };
}

void SampleBrowser::show (const State& s)
{
    const bool tracksChanged = s.drumTracks != state.drumTracks;
    const auto keepTrack = chosenTrack();
    state = s;
    juce::String folders = state.folders.isEmpty() ? juce::String ("No sample folders yet: Add folder..., then Scan.")
                                                   : "Folders:  " + state.folders.joinIntoString ("   |   ");
    foldersLabel.setText (folders, juce::dontSendNotification);
    statusLabel.setText (state.status, juce::dontSendNotification);
    scanButton.setEnabled (! state.scanning && ! state.folders.isEmpty());
    scanButton.setButtonText (state.scanning ? "Scanning..." : "Scan");
    removeFolderButton.setEnabled (! state.folders.isEmpty());
    if (tracksChanged)
    {
        trackBox.clear (juce::dontSendNotification);
        int select = 0;
        for (std::size_t i = 0; i < state.drumTracks.size(); ++i)
        {
            trackBox.addItem (juce::String (state.drumTracks[i].second), static_cast<int> (i) + 1);
            if (state.drumTracks[i].first == (keepTrack.empty() ? state.selectedTrack : keepTrack))
                select = static_cast<int> (i) + 1;
        }
        if (select == 0 && ! state.drumTracks.empty())
            select = 1;
        trackBox.setSelectedId (select, juce::dontSendNotification);
    }
    useButton.setEnabled (! state.drumTracks.empty() && list.getSelectedRow() >= 0);
    if (state.indexGeneration != shownGeneration)
    {
        shownGeneration = state.indexGeneration;
        runSearch();
    }
}

std::string SampleBrowser::chosenTrack() const
{
    const int i = trackBox.getSelectedId() - 1;
    return i >= 0 && i < static_cast<int> (state.drumTracks.size()) ? state.drumTracks[static_cast<std::size_t> (i)].first : std::string();
}

void SampleBrowser::runSearch()
{
    results.clear();
    if (state.index != nullptr)
    {
        samples::Query q;
        q.text = searchBox.getText().toStdString();
        if (roleBox.getSelectedId() > 1)
            q.role = roleBox.getText().toStdString();
        if (kindBox.getSelectedId() > 1)
            q.loop = kindBox.getSelectedId() == 3;
        q.limit = 500;
        results = samples::search (*state.index, q);
        countLabel.setText (juce::String (static_cast<int> (results.size())) + (results.size() == 500 ? "+" : "") + " of "
                                + juce::String (static_cast<int> (state.index->samples.size())) + " samples",
                            juce::dontSendNotification);
    }
    else
        countLabel.setText ({}, juce::dontSendNotification);
    list.deselectAllRows();
    list.updateContent();
    list.repaint();
}

int SampleBrowser::getNumRows() { return static_cast<int> (results.size()); }

void SampleBrowser::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (row < 0 || row >= static_cast<int> (results.size()))
        return;
    if (selected)
        g.fillAll (juce::Colour (0xff3b3148));
    const auto& s = *results[static_cast<std::size_t> (row)];
    g.setColour (juce::Colours::white);
    g.setFont (14.0f);
    g.drawText (juce::String::fromUTF8 (samples::describe (s).c_str()), 10, 0, width * 2 / 3, height, juce::Justification::centredLeft, true);
    g.setColour (muted);
    g.setFont (12.0f);
    g.drawText (juce::String::fromUTF8 (s.folder.c_str()), width * 2 / 3, 0, width / 3 - 10, height, juce::Justification::centredRight, true);
}

void SampleBrowser::selectedRowsChanged (int row)
{
    useButton.setEnabled (! state.drumTracks.empty() && row >= 0);
    if (row >= 0 && row < static_cast<int> (results.size()) && onPreview)
        onPreview (*results[static_cast<std::size_t> (row)]);
}

void SampleBrowser::listBoxItemDoubleClicked (int row, const juce::MouseEvent&)
{
    const auto track = chosenTrack();
    if (row >= 0 && row < static_cast<int> (results.size()) && ! track.empty() && onUse)
        onUse (*results[static_cast<std::size_t> (row)], track);
}

void SampleBrowser::resized()
{
    auto r = getLocalBounds().reduced (12);
    auto top = r.removeFromTop (30);
    addFolderButton.setBounds (top.removeFromLeft (120).reduced (0, 2));
    top.removeFromLeft (6);
    removeFolderButton.setBounds (top.removeFromLeft (130).reduced (0, 2));
    top.removeFromLeft (6);
    scanButton.setBounds (top.removeFromLeft (110).reduced (0, 2));
    top.removeFromLeft (10);
    statusLabel.setBounds (top);
    foldersLabel.setBounds (r.removeFromTop (40));
    r.removeFromTop (4);
    auto search = r.removeFromTop (30);
    kindBox.setBounds (search.removeFromRight (170).reduced (0, 2));
    search.removeFromRight (6);
    roleBox.setBounds (search.removeFromRight (120).reduced (0, 2));
    search.removeFromRight (6);
    searchBox.setBounds (search.reduced (0, 2));
    r.removeFromTop (6);
    auto bottom = r.removeFromBottom (32);
    useButton.setBounds (bottom.removeFromRight (130).reduced (0, 3));
    bottom.removeFromRight (6);
    trackBox.setBounds (bottom.removeFromRight (180).reduced (0, 3));
    countLabel.setBounds (bottom);
    r.removeFromBottom (6);
    list.setBounds (r);
}

void SampleBrowser::paint (juce::Graphics& g) { g.fillAll (juce::Colour (0xff1f1927)); }

SampleBrowserWindow::SampleBrowserWindow()
    : juce::DocumentWindow ("Samples", juce::Colour (0xff1f1927), juce::DocumentWindow::closeButton)
{
    setUsingNativeTitleBar (true);
    const juce::Colour background (0xff1f1927);
    tabs.addTab ("Library", background, &sampleBrowser, false);
    tabs.addTab ("Online (Freesound)", background, &onlineBrowser, false);
    tabs.setSize (860, 600);
    setContentNonOwned (&tabs, true);
    setResizable (true, false);
    setResizeLimits (600, 360, 2400, 1600);
    centreWithSize (860, 600);
}
}
