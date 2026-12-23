#include "app/TrackRow.h"

namespace livedaw
{
namespace
{
    const juce::Colour stepOn (0xffffb8a8), stepOff (0xff3b3148), stepOffBeat (0xff4f4260), playheadColour (0xffcbb8ff);
}

void NoteStrip::show (const commands::Part& part)
{
    if (part.notes != notes || part.bars != bars)
    {
        notes = part.notes;
        bars = std::max (1, part.bars);
        repaint();
    }
}

void NoteStrip::setPlayhead (int patternStep)
{
    if (patternStep != playhead)
    {
        playhead = patternStep;
        repaint();
    }
}

void NoteStrip::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().reduced (0, 1).toFloat();
    g.setColour (stepOff);
    g.fillRoundedRectangle (r, 3.0f);
    const int steps = bars * commands::stepsPerBar;
    const float stepW = r.getWidth() / static_cast<float> (steps);
    if (playhead >= 0 && playhead < steps)
    {
        g.setColour (playheadColour.withAlpha (0.5f));
        g.fillRect (r.withX (r.getX() + static_cast<float> (playhead) * stepW).withWidth (stepW));
    }
    for (int s = 4; s < steps; s += 4)
    {
        g.setColour (s % commands::stepsPerBar == 0 ? juce::Colour (0xffb3a8bf) : stepOffBeat);
        g.drawVerticalLine (juce::roundToInt (r.getX() + static_cast<float> (s) * stepW), r.getY(), r.getBottom());
    }
    if (notes.empty())
    {
        g.setColour (juce::Colours::grey);
        g.setFont (juce::FontOptions (12.0f));
        g.drawText ("no notes yet: click to add some", r, juce::Justification::centred);
        return;
    }
    // Keys from the lowest to the highest note, at least an octave, fill the height.
    int low = 127, high = 0;
    for (const auto& n : notes)
    {
        low = std::min (low, n.key);
        high = std::max (high, n.key);
    }
    const int span = std::max (12, high - low + 1);
    low -= (span - (high - low + 1)) / 2;
    const float keyH = (r.getHeight() - 2.0f) / static_cast<float> (span);
    g.setColour (stepOn);
    for (const auto& n : notes)
        g.fillRect (juce::Rectangle<float> (r.getX() + static_cast<float> (n.step) * stepW + 0.5f,
                                            r.getBottom() - 1.0f - static_cast<float> (n.key - low + 1) * keyH,
                                            std::max (1.0f, static_cast<float> (n.length) * stepW - 1.0f), std::max (2.0f, keyH)));
}

void StepButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (findColour (buttonColourId).brighter (down ? 0.2f : over ? 0.1f : 0.0f));
    g.fillRoundedRectangle (r, 4.0f);
    if (! getToggleState())
        return;
    const bool accent = level > commands::normalLevel, soft = level < commands::normalLevel;
    g.setColour (accent ? juce::Colours::white : findColour (buttonOnColourId).withMultipliedAlpha (soft ? 0.75f : 1.0f));
    g.fillRoundedRectangle (soft ? r.withTrimmedTop (r.getHeight() * 0.5f) : r, 4.0f);
}

TrackRow::TrackRow (EditFn onEdit, ClipStateFn state, AddClipFn onAddClip, MatchClipFn onMatchClip, OpenNotesFn onOpenNotes)
    : edit (std::move (onEdit)), clipState (std::move (state)), addClip (std::move (onAddClip)), matchClip (std::move (onMatchClip)),
      openNotes (std::move (onOpenNotes))
{
    addChildComponent (noteStrip);
    noteStrip.setTooltip ("The synth's notes. Click to edit them");
    noteStrip.onClick = [this] { openNotes (id); };

    addChildComponent (soundButton);
    soundButton.setTooltip ("Open the synth's own window to change this track's sound. Closing it keeps the sound with the song");
    soundButton.onClick = [this] { if (onEditSound) onEditSound (id); };
    addChildComponent (addClipButton);
    addClipButton.setTooltip ("Add an audio file to this track, starting after its last clip");
    addClipButton.onClick = [this] {
        int bar = 1;
        for (const auto& c : clips)
            bar = std::max (bar, c.bar + std::max (1, c.loopBars));
        addClip (id, clips.empty() ? 1 : bar);
    };

    addAndMakeVisible (nameLabel);
    nameLabel.setColour (juce::Label::textColourId, juce::Colours::white);
    nameLabel.addMouseListener (this, false);

    for (int i = 0; i < commands::stepsPerBar; ++i)
    {
        auto& b = steps[static_cast<std::size_t> (i)];
        addAndMakeVisible (b);
        b.setColour (juce::TextButton::buttonColourId, i % 4 == 0 ? stepOffBeat : stepOff);
        b.setColour (juce::TextButton::buttonOnColourId, stepOn);
        b.setTooltip ("Step " + juce::String (i + 1) + ". Right-click to make it softer or accented");
        b.onMenu = [this, i] { showStepMenu (i); };
        b.onClick = [this, i] {
            const int step = viewBar * commands::stepsPerBar + i;
            edit (commands::ToggleStep { id, step, sectionId }, name + " step " + juce::String (step + 1), std::nullopt);
        };
    }

    for (auto* s : { &volume, &pan })
    {
        addAndMakeVisible (*s);
        s->setSliderStyle (juce::Slider::LinearHorizontal);
        s->setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    }
    volume.setRange (0.0, 1.0, 0.01);
    volume.setTooltip ("Volume");
    volume.onValueChange = [this] {
        commands::TrackChanges c;
        c.volume = static_cast<float> (volume.getValue());
        edit (commands::UpdateTrack { id, c }, name + " volume " + juce::String (volume.getValue(), 2), "vol:" + id);
    };
    pan.setRange (-1.0, 1.0, 0.01);
    pan.setDoubleClickReturnValue (true, 0.0);
    pan.setTooltip ("Pan (double-click to centre)");
    pan.onValueChange = [this] {
        commands::TrackChanges c;
        c.pan = static_cast<float> (pan.getValue());
        edit (commands::UpdateTrack { id, c }, name + " pan " + juce::String (pan.getValue(), 2), "pan:" + id);
    };

    for (auto* b : { &menuButton, &muteButton, &soloButton })
        addAndMakeVisible (*b);
    menuButton.setTooltip ("This track's sound, effects and pattern length");
    menuButton.onClick = [this] { showLengthMenu(); };
    muteButton.setTooltip ("Mute");
    soloButton.setTooltip ("Solo");
    muteButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffd0453f));
    soloButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffd6c13a));
    muteButton.onClick = [this] {
        commands::TrackChanges c;
        c.mute = ! muteButton.getToggleState();
        edit (commands::UpdateTrack { id, c }, name + (*c.mute ? " mute" : " unmute"), std::nullopt);
    };
    soloButton.onClick = [this] {
        commands::TrackChanges c;
        c.solo = ! soloButton.getToggleState();
        edit (commands::UpdateTrack { id, c }, name + (*c.solo ? " solo" : " unsolo"), std::nullopt);
    };

    for (auto* child : getChildren())
        if (dynamic_cast<juce::Button*> (child) != nullptr)
        {
            child->setWantsKeyboardFocus (false);
            child->setMouseClickGrabsKeyboardFocus (false);
        }
    addClipButton.setWantsKeyboardFocus (false);
    volume.setWantsKeyboardFocus (false);
    pan.setWantsKeyboardFocus (false);
}

void TrackRow::show (const commands::Track& track, const std::string& section, int sectionIndex, double bpm)
{
    songBpm = bpm;
    const auto& part = track.parts[static_cast<std::size_t> (std::clamp (sectionIndex, 0, static_cast<int> (track.parts.size()) - 1))];
    sectionId = section;
    id = track.id;
    name = juce::String (track.name);
    nameLabel.setText (name, juce::dontSendNotification);
    audio = track.type == commands::TrackType::audio;
    synth = track.type == commands::TrackType::synth;
    patternBars = std::max (1, part.bars);
    viewBar = wantedBar % patternBars;
    instrument = track.instrument;
    reverbSend = track.reverb;
    delaySend = track.delay;
    duckAmount = track.duck;
    {
        const auto newSample = track.sample.empty() ? juce::String() : juce::String::fromUTF8 (track.sample.c_str()).fromLastOccurrenceOf ("/", false, false);
        if (newSample != sampleName)
        {
            sampleName = newSample;
            resized();
            repaint();
        }
    }
    partSteps = part.steps;
    partLevels = part.levels;
    nameLabel.setTooltip ("id: " + juce::String (track.id) + ", "
                          + (audio ? juce::String ("audio")
                             : synth ? juce::String ("synth, ") + juce::String (patternBars) + (patternBars == 1 ? " bar" : " bars")
                                     : juce::String (std::string (commands::toString (track.instrument))) + ", " + juce::String (patternBars)
                                           + (patternBars == 1 ? " bar" : " bars"))
                          + (track.reverb > 0 || track.delay > 0 || track.duck > 0
                                 ? ", effects: " + juce::String (track.reverb > 0 ? "reverb " : "") + (track.delay > 0 ? "delay " : "") + (track.duck > 0 ? "duck " : "")
                                 : juce::String())
                          + " (right-click for the track menu)");
    nameLabel.setColour (juce::Label::textColourId, track.reverb > 0 || track.delay > 0 || track.duck > 0 ? juce::Colour (0xff9fd8ff) : juce::Colours::white);
    noteStrip.setVisible (synth);
    soundButton.setVisible (synth);
    if (synth)
        noteStrip.show (part);
    for (std::size_t i = 0; i < steps.size(); ++i)
    {
        steps[i].setVisible (! audio && ! synth);
        steps[i].setToggleState (part.steps[static_cast<std::size_t> (viewBar * commands::stepsPerBar) + i], juce::dontSendNotification);
        steps[i].setLevel (part.levels[static_cast<std::size_t> (viewBar * commands::stepsPerBar) + i]);
    }
    addClipButton.setVisible (audio);
    if (audio && (part.clips != clips || clipButtons.size() != part.clips.size()))
    {
        clips = part.clips;
        clipButtons.clear();
        for (std::size_t i = 0; i < clips.size(); ++i)
        {
            auto b = std::make_unique<juce::TextButton>();
            b->setWantsKeyboardFocus (false);
            b->setMouseClickGrabsKeyboardFocus (false);
            b->onClick = [this, i] { showClipMenu (i); };
            addAndMakeVisible (*b);
            clipButtons.push_back (std::move (b));
        }
        layoutClips();
    }
    else if (! audio)
    {
        clips.clear();
        clipButtons.clear();
    }
    refreshClipStates();
    if (! volume.isMouseButtonDown())
        volume.setValue (track.volume, juce::dontSendNotification);
    if (! pan.isMouseButtonDown())
        pan.setValue (track.pan, juce::dontSendNotification);
    muteButton.setToggleState (track.mute, juce::dontSendNotification);
    soloButton.setToggleState (track.solo, juce::dontSendNotification);
}

void TrackRow::refreshClipStates()
{
    for (std::size_t i = 0; i < clipButtons.size() && i < clips.size(); ++i)
    {
        const auto& c = clips[i];
        const auto state = clipState (c);
        auto text = juce::String (c.file).fromLastOccurrenceOf ("/", false, false) + "  @" + juce::String (c.bar);
        if (c.loopBars > 0)
            text << "  loop " << c.loopBars;
        if (c.sourceBpm > 0.0)
            text << "  in time";
        if (c.transpose != 0)
            text << "  " << (c.transpose > 0 ? "+" : "") << c.transpose;
        juce::String tip = juce::String (c.file) + "\nStarts at bar " + juce::String (c.bar)
                         + (c.loopBars > 0 ? ", restarts every " + juce::String (c.loopBars) + " bars" : juce::String (", plays once"))
                         + (c.sourceBpm > 0.0 ? "\nFollows the song's tempo (recorded at " + juce::String (c.sourceBpm, 1) + " BPM)"
                                              : juce::String ("\nPlays at its own speed: click to make it follow the tempo"));
        auto colour = juce::Colour (0xff2f7673);
        switch (state.kind)
        {
            case ClipState::Kind::loading: text << "  ..."; colour = juce::Colour (0xff3b3148); tip << "\nLoading..."; break;
            case ClipState::Kind::ready:   tip << "\n" << state.detail; break;
            case ClipState::Kind::failed:  text << "  !"; colour = juce::Colour (0xff8f3d3d); tip << "\nCan't play: " << state.detail; break;
        }
        auto& b = *clipButtons[i];
        if (b.getButtonText() != text)
            b.setButtonText (text);
        b.setColour (juce::TextButton::buttonColourId, colour);
        b.setTooltip (tip + "\nClick to change");
    }
}

void TrackRow::showClipMenu (std::size_t index)
{
    if (index >= clips.size())
        return;
    const auto clip = clips[index];
    const auto label = name + " clip " + juce::String (clip.file).fromLastOccurrenceOf ("/", false, false);

    juce::PopupMenu loop;
    for (int n : { 0, 1, 2, 4, 8, 16 })
        loop.addItem (n == 0 ? "Play once" : "Every " + juce::String (n) + (n == 1 ? " bar" : " bars"), true, clip.loopBars == n, [this, index, n, label] {
            auto changed = clips;
            changed[index].loopBars = n;
            edit (commands::SetClips { id, changed, sectionId }, label + (n == 0 ? " play once" : " loop " + juce::String (n)), std::nullopt);
        });
    juce::PopupMenu start;
    for (int bar = 1; bar <= 32; ++bar)
    {
        const bool taken = bar != clip.bar && std::any_of (clips.begin(), clips.end(), [bar] (const commands::Clip& c) { return c.bar == bar; });
        start.addItem ("Bar " + juce::String (bar), ! taken, clip.bar == bar, [this, index, bar, label] {
            auto changed = clips;
            changed[index].bar = bar;
            edit (commands::SetClips { id, changed, sectionId }, label + " to bar " + juce::String (bar), std::nullopt);
        });
    }
    juce::PopupMenu menu;
    menu.addSubMenu ("Loop", loop);
    menu.addSubMenu ("Start at", start);

    const auto change = [this, index, label] (const juce::String& what, auto apply) {
        return [this, index, label, what, apply] {
            auto changed = clips;
            if (index >= changed.size())
                return;
            apply (changed[index]);
            edit (commands::SetClips { id, changed, sectionId }, label + " " + what, std::nullopt);
        };
    };
    juce::PopupMenu tempo;
    tempo.addItem ("Play at its own speed", true, clip.sourceBpm <= 0.0, change ("at its own speed", [] (commands::Clip& c) { c.sourceBpm = 0.0; }));
    if (clip.sourceBpm > 0.0)
        tempo.addItem ("Follow the song (recorded at " + juce::String (clip.sourceBpm, 1) + " BPM)", true, true, [] {});
    tempo.addSeparator();
    tempo.addSectionHeader ("Fit it to the song: it lasts exactly");
    const double seconds = clipState (clip).originalSeconds;
    bool any = false;
    for (int bars : { 1, 2, 3, 4, 6, 8, 12, 16, 32 })
    {
        const double bpm = seconds > 0.0 ? bars * 240.0 / seconds : 0.0;
        if (bpm < 20.0 || bpm > 400.0 || songBpm / bpm > 1.42 || songBpm / bpm < 0.71)
            continue;  // it would have to change speed too far to sound right
        any = true;
        tempo.addItem (juce::String (bars) + (bars == 1 ? " bar" : " bars"), change ("fits " + juce::String (bars) + (bars == 1 ? " bar" : " bars"), [bpm, bars] (commands::Clip& c) {
            c.sourceBpm = bpm;
            if (c.loopBars > 0)
                c.loopBars = bars;
        }));
    }
    if (! any)
        tempo.addItem (seconds > 0.0 ? "(no whole number of bars is close)" : "(still loading)", false, false, [] {});
    tempo.addSeparator();
    tempo.addItem ("Type its tempo...", [this, index, label, clip] {
        auto* w = new juce::AlertWindow ("The recording's tempo", "In beats per minute. The clip then follows the song's tempo.", juce::MessageBoxIconType::NoIcon, this);
        w->addTextEditor ("bpm", clip.sourceBpm > 0.0 ? juce::String (clip.sourceBpm, 2) : juce::String (songBpm, 0));
        w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<TrackRow> (this), index, label, clip, w] (int result) {
            const double bpm = w->getTextEditorContents ("bpm").getDoubleValue();
            if (result != 1 || safe == nullptr || bpm < 20.0 || bpm > 400.0 || index >= safe->clips.size() || safe->clips[index] != clip)
                return;
            auto changed = safe->clips;
            changed[index].sourceBpm = bpm;
            safe->edit (commands::SetClips { safe->id, changed, safe->sectionId }, label + " recorded at " + juce::String (bpm, 1) + " BPM", std::nullopt);
        }), true);
    });
    menu.addSubMenu ("Tempo", tempo);

    juce::PopupMenu pitch;
    for (int n = commands::maxTranspose; n >= -commands::maxTranspose; --n)
        pitch.addItem (n == 0 ? juce::String ("As recorded") : (n > 0 ? "+" : "") + juce::String (n) + (std::abs (n) == 1 ? " semitone" : " semitones"), true, n == clip.transpose,
                       change ("pitch " + juce::String (n), [n] (commands::Clip& c) { c.transpose = n; }));
    pitch.addSeparator();
    pitch.addItem ("Move with the song's key", true, clip.followKey,
                   change (clip.followKey ? "keeps its own key" : "moves with the key", [on = ! clip.followKey] (commands::Clip& c) { c.followKey = on; }));
    menu.addSubMenu ("Pitch", pitch);
    menu.addItem ("Find a matching synth sound", [this, file = clip.file] { matchClip (file); });
    menu.addSeparator();
    menu.addItem ("Remove clip", [this, index, label] {
        auto changed = clips;
        changed.erase (changed.begin() + static_cast<std::ptrdiff_t> (index));
        edit (commands::SetClips { id, changed, sectionId }, label + " removed", std::nullopt);
    });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (clipButtons[index].get()));
}

void TrackRow::showStepMenu (int button)
{
    const int step = viewBar * commands::stepsPerBar + button;
    juce::PopupMenu menu;
    menu.addSectionHeader (name + " step " + juce::String (step + 1));
    const int now = partSteps[static_cast<std::size_t> (step)] ? partLevels[static_cast<std::size_t> (step)] : 0;
    for (const auto& [text, level] : { std::pair { "Accent", commands::accentLevel }, std::pair { "Normal", commands::normalLevel }, std::pair { "Soft", commands::softLevel }, std::pair { "Off", 0 } })
        menu.addItem (text, true, level == now, [this, step, level = level, text = juce::String (text)] {
            edit (commands::SetStepLevel { id, step, level, sectionId }, name + " step " + juce::String (step + 1) + " " + text.toLowerCase(), std::nullopt);
        });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&steps[static_cast<std::size_t> (button)]));
}

void TrackRow::layoutClips()
{
    auto r = clipArea;
    const int count = static_cast<int> (clipButtons.size());
    const int addWidth = 64;
    const int each = count == 0 ? 0 : std::min (240, (r.getWidth() - addWidth - 4 * count) / count);
    for (auto& b : clipButtons)
    {
        b->setBounds (r.removeFromLeft (each).reduced (0, 1));
        r.removeFromLeft (4);
    }
    addClipButton.setBounds (r.removeFromLeft (addWidth).reduced (0, 1));
}

void TrackRow::setPlayhead (int step, int bar)
{
    if (synth)
        noteStrip.setPlayhead (step < 0 || bar < 1 ? -1 : ((bar - 1) % patternBars) * commands::stepsPerBar + step);
    if (step >= 0 && bar >= 1 && (bar - 1) % patternBars != viewBar)
        step = -1;  // the playing bar of the pattern isn't the one shown
    if (step != playhead)
    {
        playhead = step;
        repaint();
    }
}

void TrackRow::setKeys (bool on)
{
    if (on == keys)
        return;
    keys = on;
    resized();
    repaint();
}

void TrackRow::paint (juce::Graphics& g)
{
    if (synth && keys)
    {
        // The KEYS badge, under the track's name: the keys play this track and Record records into it.
        const juce::Rectangle<float> badge (static_cast<float> (nameLabel.getX() + 5), 22.0f, 34.0f, 11.0f);
        g.setColour (juce::Colour (0xffe8a33d));
        g.fillRoundedRectangle (badge, 3.0f);
        g.setColour (juce::Colours::black);
        g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
        g.drawText ("KEYS", badge, juce::Justification::centred, false);
    }
    if (sampleName.isNotEmpty() && ! audio && ! synth)
    {
        // The sample's name, small, under the track's name.
        g.setColour (juce::Colour (0xffb3a8bf));
        g.setFont (12.0f);
        g.drawText (sampleName, juce::Rectangle<int> (nameLabel.getX() + 4, 20, nameLabel.getWidth() - 4, 15), juce::Justification::centredLeft, true);
    }
    if (! audio && ! synth && playhead >= 0 && playhead < commands::stepsPerBar)
    {
        g.setColour (playheadColour);
        g.fillRect (steps[static_cast<std::size_t> (playhead)].getBounds().expanded (2, 2));
    }
}

void TrackRow::resized()
{
    auto r = getLocalBounds().reduced (0, 4);
    nameLabel.setBounds (r.removeFromLeft (104));
    if ((sampleName.isNotEmpty() && ! synth && ! audio) || (synth && keys))
        nameLabel.setBounds (nameLabel.getBounds().withHeight (18).withY (2));  // the sample's name or the KEYS badge goes below
    soloButton.setBounds (r.removeFromRight (30));
    r.removeFromRight (4);
    muteButton.setBounds (r.removeFromRight (30));
    r.removeFromRight (4);
    menuButton.setBounds (r.removeFromRight (30));
    r.removeFromRight (6);
    const bool wide = r.getWidth() > 560;
    pan.setBounds (r.removeFromRight (wide ? 66 : 48));
    volume.setBounds (r.removeFromRight (wide ? 100 : 70));
    r.removeFromRight (8);
    // The steps share what's left, in four groups.
    clipArea = r;
    auto notesArea = clipArea;
    soundButton.setBounds (notesArea.removeFromLeft (58));
    noteStrip.setBounds (notesArea.withTrimmedLeft (6));
    const float stepWidth = static_cast<float> (r.getWidth() - 3 * 6) / 16.0f;
    for (int i = 0; i < commands::stepsPerBar; ++i)
    {
        const float x = static_cast<float> (r.getX()) + static_cast<float> (i) * stepWidth + static_cast<float> (i / 4 * 6);
        steps[static_cast<std::size_t> (i)].setBounds (juce::Rectangle<float> (x, static_cast<float> (r.getY()), stepWidth, static_cast<float> (r.getHeight())).toNearestInt().reduced (2, 0));
    }
    layoutClips();
}

void TrackRow::mouseDown (const juce::MouseEvent& e)
{
    if (e.eventComponent == &nameLabel && e.mods.isPopupMenu())
        showLengthMenu();
    else if (e.eventComponent == &nameLabel && synth && onSelectSynth)
        onSelectSynth (id);
}

void TrackRow::showLengthMenu()
{
    juce::PopupMenu menu;
    menu.addSectionHeader (name + (sampleName.isEmpty() ? juce::String() : ": " + sampleName));
    addEffectsMenu (menu);
    if (audio || synth)
    {
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&menuButton));
        return;
    }
    menu.addSeparator();
    juce::PopupMenu length;
    for (int bars : { 1, 2, 4 })
        length.addItem (juce::String (bars) + (bars == 1 ? " bar" : " bars"), true, bars == patternBars, [this, bars] {
            // Longer repeats the pattern; shorter keeps the first bars.
            edit (commands::SetSteps { id, commands::resizeSteps (partSteps, patternBars, bars), bars, sectionId },
                  name + " " + juce::String (bars) + (bars == 1 ? " bar" : " bars"), std::nullopt);
        });
    menu.addSubMenu ("Pattern length", length);
    menu.addSeparator();
    menu.addItem ("Choose sample file...", [this] { if (onChooseSample) onChooseSample (id); });
    menu.addItem ("Browse samples...", [this] { if (onBrowseSamples) onBrowseSamples (id); });
    menu.addItem ("Built-in " + juce::String (std::string (commands::toString (instrument))), sampleName.isNotEmpty(), sampleName.isEmpty(), [this] {
        edit (commands::SetDrumSample { id, {} }, name + ": built-in " + juce::String (std::string (commands::toString (instrument))), std::nullopt);
    });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&menuButton));
}

void TrackRow::addEffectsMenu (juce::PopupMenu& menu)
{
    // Each effect at a few fixed levels: quick to reach on stage, and each choice is one undo.
    const auto levels = [this] (const juce::String& what, float current, auto apply) {
        juce::PopupMenu sub;
        static constexpr int stops[] = { 0, 10, 25, 50, 75, 100 };
        for (int percent : stops)
        {
            const float v = static_cast<float> (percent) / 100.0f;
            sub.addItem (percent == 0 ? juce::String ("Off") : juce::String (percent) + "%", true, std::abs (current - v) < 0.005f, [this, what, v, percent, apply] {
                commands::TrackChanges c;
                apply (c, v);
                edit (commands::UpdateTrack { id, c }, name + " " + what.toLowerCase() + " " + (percent == 0 ? juce::String ("off") : juce::String (percent) + "%"), std::nullopt);
            });
        }
        const bool custom = current > 0.0f && std::none_of (std::begin (stops), std::end (stops), [current] (int p) { return std::abs (current - static_cast<float> (p) / 100.0f) < 0.005f; });
        if (custom)
            sub.addItem (juce::String (current * 100.0f, 1) + "% (set by Claude)", false, true, nullptr);
        return sub;
    };
    menu.addSubMenu ("Reverb send" + juce::String (reverbSend > 0 ? " (" + juce::String (juce::roundToInt (reverbSend * 100)) + "%)" : ""),
                     levels ("Reverb", reverbSend, [] (commands::TrackChanges& c, float v) { c.reverb = v; }));
    menu.addSubMenu ("Delay send" + juce::String (delaySend > 0 ? " (" + juce::String (juce::roundToInt (delaySend * 100)) + "%)" : ""),
                     levels ("Delay", delaySend, [] (commands::TrackChanges& c, float v) { c.delay = v; }));
    menu.addSubMenu ("Duck on kick" + juce::String (duckAmount > 0 ? " (" + juce::String (juce::roundToInt (duckAmount * 100)) + "%)" : ""),
                     levels ("Duck", duckAmount, [] (commands::TrackChanges& c, float v) { c.duck = v; }));
}
}
