#include "app/OnlineBrowser.h"

namespace livedaw
{
namespace
{
    const juce::Colour muted (0xff8b90a0);

    juce::String str (const nlohmann::json& o, const char* key)
    {
        return o.contains (key) && o[key].is_string() ? juce::String::fromUTF8 (o[key].get<std::string>().c_str()) : juce::String();
    }

    /** "loop, 120 BPM (fits), A minor" for a result. */
    juce::String details (const nlohmann::json& s)
    {
        juce::StringArray parts;
        if (s.contains ("duration") && s["duration"].is_number())
            parts.add (juce::String (s["duration"].get<double>(), 1) + " s");
        if (const auto kind = str (s, "kind"); kind.isNotEmpty())
            parts.add (kind);
        if (s.contains ("bpm") && s["bpm"].is_number())
            parts.add (juce::String (juce::roundToInt (s["bpm"].get<double>())) + " BPM" + (str (s, "tempoFit").isNotEmpty() ? " (" + str (s, "tempoFit") + ")" : ""));
        if (const auto key = str (s, "key"); key.isNotEmpty())
            parts.add (key + (str (s, "keyFit").isNotEmpty() ? " (" + str (s, "keyFit") + ")" : ""));
        if (const auto role = str (s, "role"); role.isNotEmpty())
            parts.add (role);
        if (const auto problem = str (s, "problem"); problem.isNotEmpty())
            parts.add (problem);
        return parts.joinIntoString (", ");
    }
}

OnlineBrowser::OnlineBrowser()
{
    for (auto* l : { &keyLabel, &statusLabel, &creditsLabel })
    {
        addAndMakeVisible (*l);
        l->setColour (juce::Label::textColourId, muted);
    }
    creditsLabel.setJustificationType (juce::Justification::topLeft);
    addAndMakeVisible (keyBox);
    keyBox.setPasswordCharacter (0x2022);
    keyBox.setTextToShowWhenEmpty ("Paste your Freesound API key (freesound.org/apiv2/apply)", muted);
    for (auto* b : { &saveKeyButton, &searchButton, &useButton })
    {
        addAndMakeVisible (*b);
        b->setWantsKeyboardFocus (false);
    }
    saveKeyButton.onClick = [this] {
        if (onSaveKey)
            onSaveKey (keyBox.getText().trim());
        keyBox.clear();
    };
    addAndMakeVisible (searchBox);
    searchBox.setTextToShowWhenEmpty ("Search Freesound: vinyl crackle loop, 909 open hat, rain...", muted);
    searchBox.onReturnKey = [this] { search(); };
    searchButton.onClick = [this] { search(); };
    addAndMakeVisible (nonCommercial);
    nonCommercial.setTooltip ("CC BY-NC sounds can't be used at paid gigs. Off: only CC0 and CC BY.");

    addAndMakeVisible (list);
    list.setRowHeight (36);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colour (0xff20232b));
    list.setTooltip ("Click a sound to hear it; double-click to put it on the chosen track");
    addAndMakeVisible (trackBox);
    trackBox.setTextWhenNoChoicesAvailable ("No drum or audio tracks");
    useButton.onClick = [this] { use (list.getSelectedRow()); };
}

void OnlineBrowser::show (const State& s)
{
    const bool tracksChanged = s.tracks != state.tracks;
    const auto keepTrack = chosenTrack();
    state = s;
    keyLabel.setText (state.hasKey ? "Freesound key saved." : "No Freesound key yet:", juce::dontSendNotification);
    statusLabel.setText (state.status, juce::dontSendNotification);
    searchButton.setEnabled (state.hasKey && ! state.busy);
    creditsLabel.setText (state.credits.isEmpty() ? juce::String ("Credits: none yet.")
                                                  : "Credits (saved in the song):\n" + state.credits.joinIntoString ("\n"),
                          juce::dontSendNotification);
    if (tracksChanged)
    {
        trackBox.clear (juce::dontSendNotification);
        int select = 0;
        for (std::size_t i = 0; i < state.tracks.size(); ++i)
        {
            trackBox.addItem (juce::String::fromUTF8 (state.tracks[i].second.c_str()), static_cast<int> (i) + 1);
            if (state.tracks[i].first == (keepTrack.empty() ? state.selectedTrack : keepTrack))
                select = static_cast<int> (i) + 1;
        }
        if (select == 0 && ! state.tracks.empty())
            select = 1;
        trackBox.setSelectedId (select, juce::dontSendNotification);
    }
    if (state.resultsGeneration != shownGeneration)
    {
        shownGeneration = state.resultsGeneration;
        list.deselectAllRows();
        list.updateContent();
    }
    useButton.setEnabled (! state.busy && ! state.tracks.empty() && list.getSelectedRow() >= 0);
    list.repaint();
}

std::string OnlineBrowser::chosenTrack() const
{
    const int i = trackBox.getSelectedId() - 1;
    return i >= 0 && i < static_cast<int> (state.tracks.size()) ? state.tracks[static_cast<std::size_t> (i)].first : std::string();
}

void OnlineBrowser::search()
{
    const auto q = searchBox.getText().trim();
    if (q.isNotEmpty() && state.hasKey && ! state.busy && onSearch)
        onSearch (q, nonCommercial.getToggleState());
}

void OnlineBrowser::use (int row)
{
    const auto track = chosenTrack();
    if (row >= 0 && row < getNumRows() && ! track.empty() && ! state.busy && onUse)
        onUse (state.results[static_cast<std::size_t> (row)], track);
}

int OnlineBrowser::getNumRows() { return state.results.is_array() ? static_cast<int> (state.results.size()) : 0; }

void OnlineBrowser::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (row < 0 || row >= getNumRows())
        return;
    if (selected)
        g.fillAll (juce::Colour (0xff3a3f4d));
    const auto& s = state.results[static_cast<std::size_t> (row)];
    g.setColour (juce::Colours::white);
    g.setFont (14.0f);
    g.drawText (str (s, "name"), 10, 2, width * 2 / 3, height / 2, juce::Justification::centredLeft, true);
    g.setColour (muted);
    g.setFont (12.0f);
    g.drawText (details (s), 10, height / 2, width - 20, height / 2 - 2, juce::Justification::centredLeft, true);
    g.drawText (str (s, "author") + "  |  " + str (s, "licence"), width * 2 / 3, 2, width / 3 - 10, height / 2, juce::Justification::centredRight, true);
}

void OnlineBrowser::selectedRowsChanged (int row)
{
    useButton.setEnabled (! state.busy && ! state.tracks.empty() && row >= 0);
    if (row < 0 || row >= getNumRows() || ! onPreview)
        return;
    if (const auto file = str (state.results[static_cast<std::size_t> (row)], "previewFile"); file.isNotEmpty())
        onPreview (juce::File (file));
}

void OnlineBrowser::listBoxItemDoubleClicked (int row, const juce::MouseEvent&) { use (row); }

void OnlineBrowser::resized()
{
    auto r = getLocalBounds().reduced (12);
    auto key = r.removeFromTop (30);
    keyLabel.setBounds (key.removeFromLeft (150));
    saveKeyButton.setBounds (key.removeFromRight (100).reduced (0, 2));
    key.removeFromRight (6);
    keyBox.setBounds (key.reduced (0, 2));
    r.removeFromTop (6);
    auto search = r.removeFromTop (30);
    searchButton.setBounds (search.removeFromRight (100).reduced (0, 2));
    search.removeFromRight (6);
    nonCommercial.setBounds (search.removeFromRight (240));
    search.removeFromRight (6);
    searchBox.setBounds (search.reduced (0, 2));
    statusLabel.setBounds (r.removeFromTop (26));
    creditsLabel.setBounds (r.removeFromBottom (70));
    r.removeFromBottom (4);
    auto bottom = r.removeFromBottom (32);
    useButton.setBounds (bottom.removeFromRight (130).reduced (0, 3));
    bottom.removeFromRight (6);
    trackBox.setBounds (bottom.removeFromRight (180).reduced (0, 3));
    r.removeFromBottom (6);
    list.setBounds (r);
}

void OnlineBrowser::paint (juce::Graphics& g) { g.fillAll (juce::Colour (0xff1c1f26)); }
}
