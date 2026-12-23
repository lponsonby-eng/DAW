#include "app/SoundFinder.h"

#include "app/Style.h"

namespace livedaw
{
namespace
{
    enum Source { everything = 1, mySamples, freesound, synthSounds };
    enum Kind { anyKind = 1, oneShots, loops };
    constexpr int newTrackId = 1000;

    juce::String str (const nlohmann::json& o, const char* key)
    {
        return o.contains (key) && o[key].is_string() ? juce::String::fromUTF8 (o[key].get<std::string>().c_str()) : juce::String();
    }

    /** "2.0 s, loop, 120 BPM (fits), A minor" for a Freesound result. */
    juce::String details (const nlohmann::json& s)
    {
        juce::StringArray parts;
        if (s.contains ("seconds") && s["seconds"].is_number())
            parts.add (juce::String (s["seconds"].get<double>(), 1) + " s");
        if (const auto kind = str (s, "kind"); kind.isNotEmpty())
            parts.add (kind);
        if (s.contains ("bpm") && s["bpm"].is_number())
            parts.add (juce::String (juce::roundToInt (s["bpm"].get<double>())) + " BPM, follows your tempo");
        if (const auto key = str (s, "key"); key.isNotEmpty())
            parts.add (key + (str (s, "keyFit").isNotEmpty() ? " (" + str (s, "keyFit") + ")" : ""));
        if (const auto role = str (s, "role"); role.isNotEmpty())
            parts.add (role);
        if (const auto problem = str (s, "problem"); problem.isNotEmpty())
            parts.add (problem);
        return parts.joinIntoString (", ");
    }
}

bool SoundFinder::isSound (const juce::var& dragged)
{
    const auto s = dragged.toString();
    return s.startsWith (filePrefix) || s.startsWith (onlinePrefix) || s.startsWith (presetPrefix);
}

SoundFinder::SoundFinder()
{
    for (auto* l : { &statusLabel, &dragLabel })
    {
        addAndMakeVisible (*l);
        l->setColour (juce::Label::textColourId, style::muted);
    }
    dragLabel.setText ("Drag a sound onto a track, or choose one:", juce::dontSendNotification);
    dragLabel.setJustificationType (juce::Justification::centredRight);
    for (auto* b : { &searchButton, &foldersButton, &freesoundButton, &useButton })
    {
        addAndMakeVisible (*b);
        b->setWantsKeyboardFocus (false);
    }
    useButton.setColour (juce::TextButton::buttonColourId, style::accent);
    useButton.setColour (juce::TextButton::textColourOffId, style::accentInk);
    searchButton.onClick = [this] { searchOnline(); };
    foldersButton.onClick = [this] { showFoldersMenu(); };
    freesoundButton.onClick = [this] { showFreesoundMenu(); };
    useButton.onClick = [this] { use (list.getSelectedRow()); };

    addAndMakeVisible (searchBox);
    searchBox.setFont (juce::FontOptions (18.0f));
    searchBox.setTextToShowWhenEmpty ("What are you looking for?  909 kick, vinyl crackle, warm bass...", style::muted);
    searchBox.onTextChange = [this] { rebuild(); };
    searchBox.onReturnKey = [this] { searchOnline(); };

    addAndMakeVisible (sourceBox);
    sourceBox.addItem ("Everything", everything);
    sourceBox.addItem ("My samples", mySamples);
    sourceBox.addItem ("Freesound", freesound);
    sourceBox.addItem ("Synth sounds", synthSounds);
    addAndMakeVisible (kindBox);
    kindBox.addItem ("Any length", anyKind);
    kindBox.addItem ("Single hits", oneShots);
    kindBox.addItem ("Loops", loops);
    for (auto* b : { &sourceBox, &kindBox })
    {
        b->setSelectedId (1, juce::dontSendNotification);
        b->onChange = [this] { rebuild(); };
    }

    addAndMakeVisible (list);
    list.setRowHeight (40);
    list.setColour (juce::ListBox::backgroundColourId, style::panel);
    addAndMakeVisible (trackBox);
}

void SoundFinder::visibilityChanged()
{
    if (isShowing())
        searchBox.grabKeyboardFocus();
}

void SoundFinder::show (const State& s)
{
    const bool changed = s.indexGeneration != state.indexGeneration || s.index != state.index || s.onlineGeneration != state.onlineGeneration || s.presets != state.presets;
    const bool tracksChanged = s.tracks != state.tracks || trackBox.getNumItems() == 0 || s.selectedTrack != state.selectedTrack;
    const auto keep = s.selectedTrack != state.selectedTrack ? s.selectedTrack : chosenTrack();
    state = s;
    if (tracksChanged)
    {
        trackBox.clear (juce::dontSendNotification);
        trackBox.addItem ("A new track", newTrackId);
        trackBox.setSelectedId (newTrackId, juce::dontSendNotification);
        for (std::size_t i = 0; i < state.tracks.size(); ++i)
        {
            trackBox.addItem (juce::String::fromUTF8 (state.tracks[i].second.c_str()), static_cast<int> (i) + 1);
            if (! keep.empty() && state.tracks[i].first == keep)
                trackBox.setSelectedId (static_cast<int> (i) + 1, juce::dontSendNotification);
        }
    }
    searchButton.setEnabled (! state.busy);
    searchButton.setButtonText (state.busy ? "Working..." : "Search Freesound");
    statusLabel.setText (state.onlineStatus.isNotEmpty() ? state.onlineStatus : state.status, juce::dontSendNotification);
    if (changed)
        rebuild();
    useButton.setEnabled (list.getSelectedRow() >= 0);
}

std::string SoundFinder::chosenTrack() const
{
    const int i = trackBox.getSelectedId() - 1;
    return i >= 0 && i < static_cast<int> (state.tracks.size()) ? state.tracks[static_cast<std::size_t> (i)].first : std::string();
}

void SoundFinder::rebuild()
{
    const int row = list.getSelectedRow();
    const auto selected = row >= 0 && row < getNumRows() ? rows[static_cast<std::size_t> (row)].id : juce::String();
    rows.clear();
    const int source = sourceBox.getSelectedId(), kind = kindBox.getSelectedId();
    const auto text = searchBox.getText().trim();
    const auto heading = [this] (const juce::String& title) { rows.push_back ({ {}, title, {}, {} }); };

    if (source == everything || source == mySamples)
    {
        std::vector<const samples::Sample*> found;
        if (state.index != nullptr)
        {
            samples::Query q;
            q.text = text.toStdString();
            if (kind != anyKind)
                q.loop = kind == loops;
            q.limit = source == mySamples ? 500 : 30;
            found = samples::search (*state.index, q);
        }
        heading ("My samples" + juce::String (state.folders.isEmpty() ? ": none yet. Add a folder with My folders..." : state.scanning ? " (scanning...)" : found.empty() ? ": nothing matches" : ""));
        for (const auto* s : found)
        {
            const auto line = juce::String::fromUTF8 (samples::describe (*s).c_str());  // "name  ·  kick  ·  0.4 s"
            const auto name = juce::String::fromUTF8 (s->name.c_str());
            rows.push_back ({ filePrefix + juce::String::fromUTF8 (s->path.c_str()), name, line.substring (name.length()).trimCharactersAtStart (juce::String::fromUTF8 (" \xc2\xb7")),
                              juce::String::fromUTF8 (s->folder.c_str()) });
        }
    }
    if ((source == everything || source == synthSounds) && kind != loops && ! state.presets.isEmpty() && (text.isNotEmpty() || source == synthSounds))
    {
        const auto words = juce::StringArray::fromTokens (text, true);
        const std::size_t before = rows.size();
        const int limit = source == synthSounds ? 1000 : 20;
        int count = 0;
        for (const auto& id : state.presets)
        {
            if (count >= limit)
                break;
            if (std::any_of (words.begin(), words.end(), [&id] (const juce::String& w) { return ! id.containsIgnoreCase (w); }))
                continue;
            if (count++ == 0)
                heading ("Synth sounds");
            rows.push_back ({ presetPrefix + id, id.fromLastOccurrenceOf ("/", false, false).upToLastOccurrenceOf (".", false, false), "synth sound",
                              id.upToLastOccurrenceOf ("/", false, false) });
        }
        if (rows.size() == before && source == synthSounds)
            heading ("Synth sounds: nothing matches");
    }
    if (source == everything || source == freesound)
    {
        heading (! state.hasKey ? juce::String ("Freesound: add your free key with Freesound... to search it")
                 : state.busy ? juce::String ("Freesound: working...")
                 : state.online.empty() ? juce::String ("Freesound: press Enter to search it") : juce::String ("Freesound"));
        if (state.online.is_array())
            for (const auto& s : state.online)
            {
                const bool loop = str (s, "kind") == "loop";
                if ((kind == loops && ! loop) || (kind == oneShots && loop) || ! s.contains ("id"))
                    continue;
                rows.push_back ({ onlinePrefix + juce::String (s["id"].get<std::int64_t>()), str (s, "name"), details (s), str (s, "author") + "  |  " + str (s, "licence") });
            }
    }
    list.updateContent();
    list.deselectAllRows();
    if (selected.isNotEmpty())
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (rows[i].id == selected)
            {
                juce::SparseSet<int> keep;
                keep.addRange ({ static_cast<int> (i), static_cast<int> (i) + 1 });
                list.setSelectedRows (keep, juce::dontSendNotification);
            }
    list.repaint();
    useButton.setEnabled (list.getSelectedRow() >= 0);
}

void SoundFinder::searchOnline()
{
    const auto q = searchBox.getText().trim();
    if (! state.hasKey)
    {
        if (onEnterKey)
            onEnterKey();
        return;
    }
    if (q.isNotEmpty() && ! state.busy && onSearchOnline)
    {
        if (sourceBox.getSelectedId() == mySamples || sourceBox.getSelectedId() == synthSounds)
            sourceBox.setSelectedId (everything, juce::dontSendNotification);
        onSearchOnline (q, nonCommercial);
    }
}

void SoundFinder::use (int row)
{
    if (row >= 0 && row < getNumRows() && rows[static_cast<std::size_t> (row)].id.isNotEmpty() && onUse)
        onUse (rows[static_cast<std::size_t> (row)].id, chosenTrack());
}

void SoundFinder::showFoldersMenu()
{
    juce::PopupMenu menu;
    menu.addItem ("Add a folder...", [this] { if (onAddFolder) onAddFolder(); });
    menu.addItem ("Look for new files", ! state.folders.isEmpty() && ! state.scanning, false, [this] { if (onScan) onScan(); });
    if (! state.folders.isEmpty())
    {
        juce::PopupMenu remove;
        for (int i = 0; i < state.folders.size(); ++i)
            remove.addItem (state.folders[i], [this, i] { if (onRemoveFolder) onRemoveFolder (i); });
        menu.addSubMenu ("Stop searching", remove);
    }
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&foldersButton));
}

void SoundFinder::showFreesoundMenu()
{
    juce::PopupMenu menu;
    menu.addItem (state.hasKey ? "Change my key..." : "Add my key...", [this] { if (onEnterKey) onEnterKey(); });
    menu.addItem ("Also show sounds not allowed at paid gigs", true, nonCommercial, [this] { nonCommercial = ! nonCommercial; });
    menu.addSeparator();
    menu.addSectionHeader (state.credits.isEmpty() ? "No Freesound sounds in this song" : "Credits for this song");
    for (const auto& c : state.credits)
        menu.addItem (c, [c] { juce::SystemClipboard::copyTextToClipboard (c); });
    if (! state.credits.isEmpty())
        menu.addItem ("Copy all", [all = state.credits.joinIntoString ("\n")] { juce::SystemClipboard::copyTextToClipboard (all); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&freesoundButton));
}

void SoundFinder::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (row < 0 || row >= getNumRows())
        return;
    const auto& r = rows[static_cast<std::size_t> (row)];
    if (r.id.isEmpty())
    {
        g.setColour (style::accent);
        g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
        g.drawText (r.title, 10, 0, width - 20, height - 4, juce::Justification::bottomLeft, true);
        return;
    }
    if (selected)
        g.fillAll (style::controlHigh);
    g.setColour (style::text);
    g.setFont (juce::FontOptions (15.0f));
    g.drawText (r.title, 18, 2, width * 2 / 3 - 18, height / 2, juce::Justification::centredLeft, true);
    g.setColour (style::muted);
    g.setFont (juce::FontOptions (12.5f));
    g.drawText (r.detail, 18, height / 2, width * 2 / 3 - 18, height / 2 - 2, juce::Justification::centredLeft, true);
    g.drawText (r.right, width * 2 / 3, 0, width / 3 - 12, height, juce::Justification::centredRight, true);
}

void SoundFinder::selectedRowsChanged (int row)
{
    const bool sound = row >= 0 && row < getNumRows() && rows[static_cast<std::size_t> (row)].id.isNotEmpty();
    useButton.setEnabled (sound);
    if (sound && onPreview)
        onPreview (rows[static_cast<std::size_t> (row)].id);
}

void SoundFinder::listBoxItemDoubleClicked (int row, const juce::MouseEvent&) { use (row); }

juce::var SoundFinder::getDragSourceDescription (const juce::SparseSet<int>& which)
{
    const int row = which.isEmpty() ? -1 : which[0];
    return row >= 0 && row < getNumRows() && rows[static_cast<std::size_t> (row)].id.isNotEmpty() ? juce::var (rows[static_cast<std::size_t> (row)].id) : juce::var();
}

void SoundFinder::resized()
{
    auto r = getLocalBounds().reduced (12);
    auto top = r.removeFromTop (38);
    searchButton.setBounds (top.removeFromRight (150));
    top.removeFromRight (8);
    searchBox.setBounds (top);
    r.removeFromTop (8);
    auto filters = r.removeFromTop (30);
    sourceBox.setBounds (filters.removeFromLeft (150));
    filters.removeFromLeft (8);
    kindBox.setBounds (filters.removeFromLeft (130));
    freesoundButton.setBounds (filters.removeFromRight (120));
    filters.removeFromRight (8);
    foldersButton.setBounds (filters.removeFromRight (120));
    statusLabel.setBounds (r.removeFromTop (28));
    auto bottom = r.removeFromBottom (36);
    useButton.setBounds (bottom.removeFromRight (90));
    bottom.removeFromRight (8);
    trackBox.setBounds (bottom.removeFromRight (190));
    bottom.removeFromRight (8);
    dragLabel.setBounds (bottom);
    r.removeFromBottom (8);
    list.setBounds (r);
}

void SoundFinder::paint (juce::Graphics& g) { g.fillAll (style::background); }

SoundFinderWindow::SoundFinderWindow()
    : juce::DocumentWindow ("Find a sound", style::background, juce::DocumentWindow::closeButton)
{
    setUsingNativeTitleBar (true);
    soundFinder.setSize (760, 560);
    setContentNonOwned (&soundFinder, true);
    setResizable (true, false);
    setResizeLimits (620, 360, 2400, 1600);
    setAlwaysOnTop (true);  // so it stays put while you drag onto the tracks behind it
    centreWithSize (760, 560);
}
}
