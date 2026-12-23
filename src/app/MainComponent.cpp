#include "app/MainComponent.h"

#include <limits>

#include "plugins/PluginFiles.h"
#include "plugins/Presets.h"
#include "soundmatch/SoundMatch.h"
#include "claude/Prompt.h"
#include "commands/SongFile.h"
#include "common/BuildInfo.h"
#include "app/CrashHandler.h"
#include "app/FindPython.h"
#include "samples/OnlineSounds.h"
#include "samples/UseSound.h"
#include "app/Style.h"

namespace livedaw
{
namespace
{
    const juce::Colour background (0xff1f1927);
    const juce::Colour panel (0xff2a2135);
    const juce::Colour muted (0xffb3a8bf);
    const juce::Colour danger (0xffe5483f);
    constexpr const char* audioFileExtensions = "wav;aif;aiff;flac;ogg;mp3";
    constexpr int preferredBufferSize = 128;
    constexpr int headerHeight = 60, bannerHeight = 48;

    juce::PropertiesFile::Options settingsOptions()
    {
        juce::PropertiesFile::Options o;
        o.applicationName = "Live DAW";
        o.filenameSuffix = ".settings";
       #if JUCE_LINUX
        o.folderName = ".config/Live DAW";
       #else
        o.folderName = "Live DAW";
       #endif
        o.osxLibrarySubFolder = "Application Support";
        return o;
    }

    juce::File hostExecutable()
    {
        const auto app = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
#if JUCE_WINDOWS
        return app.getSiblingFile ("LiveDAWPluginHost.exe");
#else
        return app.getSiblingFile ("LiveDAWPluginHost");
#endif
    }

    /** Where Load plugin... starts: next to the current plugin, else the standard VST3 folder
        (CLAP plugins are in the CLAP folder beside it). */
    juce::File defaultPluginFolder (const juce::String& currentPlugin)
    {
        if (currentPlugin.isNotEmpty())
        {
            const juce::File current (currentPlugin);
            if (current.getParentDirectory().isDirectory())
                return current.getParentDirectory();
        }
#if JUCE_WINDOWS
        return juce::File ("C:\\Program Files\\Common Files\\VST3");
#else
        return juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile (".vst3");
#endif
    }

    juce::String ms (double v) { return juce::String (juce::roundToInt (v)) + " ms"; }
}

MainComponent::MainComponent()
    : settings (std::make_unique<juce::PropertiesFile> (settingsOptions()))
{
    try
    {
        for (int k = 0; k < commands::maxSynthTracks; ++k)
        {
            slots[static_cast<std::size_t> (k)] = std::make_unique<PluginSlot>();
            engine.setPluginSlot (k, slots[static_cast<std::size_t> (k)].get());
        }
    }
    catch (const std::exception& e)
    {
        slotError = e.what();
    }

    addAndMakeVisible (audioSettingsButton);
    audioSettingsButton.onClick = [this] { openAudioSettings(); };

    addAndMakeVisible (toneButton);
    toneButton.setClickingTogglesState (true);
    toneButton.onClick = [this] { engine.setToneEnabled (toneButton.getToggleState()); };

    addAndMakeVisible (levelSlider);
    levelSlider.setRange (-60.0, 0.0, 0.5);
    levelSlider.setValue (-20.0, juce::dontSendNotification);
    levelSlider.setTextValueSuffix (" dB");
    levelSlider.onValueChange = [this] {
        engine.setToneLevel (juce::Decibels::decibelsToGain (static_cast<float> (levelSlider.getValue())));
    };
    addAndMakeVisible (levelLabel);
    

    addAndMakeVisible (panicButton);
    panicButton.setColour (juce::TextButton::buttonColourId, danger);
    panicButton.setColour (juce::TextButton::textColourOffId, juce::Colours::white);
    panicButton.onClick = [this] { panic(); };

    addAndMakeVisible (unmuteButton);
    unmuteButton.onClick = [this] { engine.unmute(); };

    addAndMakeVisible (loadPluginButton);
    loadPluginButton.onClick = [this] { choosePlugin(); };
    addAndMakeVisible (testSynthButton);
    testSynthButton.onClick = [this] { usePlugin ({}); };
    addAndMakeVisible (testNoteButton);
    testNoteButton.onStateChange = [this] {
        const bool down = testNoteButton.isDown();
        if (down != testNoteHeld)
        {
            testNoteHeld = down;
            sendTestNote (down);
        }
    };
    addAndMakeVisible (killHostButton);
    killHostButton.setTooltip ("Test: kill the plugin host of the synth track the keys play, as a crash would");
    killHostButton.onClick = [this] {
        if (auto& s = supervisors[static_cast<std::size_t> (keysCopy (store.present()))]; s != nullptr)
            s->killHost();
    };

    addAndMakeVisible (matchButton);
    matchButton.setTooltip ("Find the Surge XT presets that sound most like an audio file (a stem or a loop of one synth part)");
    matchButton.onClick = [this] {
        chooser = std::make_unique<juce::FileChooser> ("A sound to match", songFolder(), "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc) {
            if (fc.getResult().existsAsFile())
                matchSound (fc.getResult());
        });
    };

    addAndMakeVisible (freezeButton);
    freezeButton.setTooltip ("Blocks the UI for 5 seconds, to check that PANIC and transport on the controller still work");
    freezeButton.onClick = [] { juce::Thread::sleep (5000); };

    addAndMakeVisible (samplesButton);
    samplesButton.setTooltip ("Index your sample folders, search them, hear a sample and put it on a drum track");
    samplesButton.onClick = [this] { openSampleBrowser ({}); };
    addAndMakeVisible (recreateButton);
    recreateButton.setTooltip ("Take a song you own apart (tempo, key, sections, drums, bass) and build a playable song from it");
    recreateButton.onClick = [this] { openRecreate(); };
    loadSampleIndex();
    addAndMakeVisible (learnButton);
    learnButton.setTooltip ("Bind a knob, pad or button on your controller: choose what it should do, then move or press it");
    learnButton.onClick = [this] { showLearnMenu(); };

    addAndMakeVisible (playButton);
    playButton.onClick = [this] { togglePlay(); };
    addChildComponent (otherDeviceButton);
    otherDeviceButton.setTooltip ("The audio interface hasn't come back: choose another output (e.g. the computer's own) to carry on");
    otherDeviceButton.onClick = [this] { openAudioSettings(); };
    addAndMakeVisible (recordButton);

    recordButton.setTooltip ("Record what you play on the keys into the synth track's pattern, quantised to 16ths. "
                             "From stop: one bar of count-in first. Press again (or Stop) to end the take; one Undo takes it out.");
    recordButton.setWantsKeyboardFocus (false);
    recordButton.onClick = [this] { toggleRecord(); };

    addAndMakeVisible (tempoSlider);
    tempoSlider.setRange (commands::minBpm, commands::maxBpm, 0.1);
    tempoSlider.setTextValueSuffix (" BPM");
    tempoSlider.onValueChange = [this] {
        const auto bpm = tempoSlider.getValue();
        edit (commands::SetTempo { bpm }, "Tempo " + juce::String (bpm, 1), std::string ("tempo"));
    };
    addAndMakeVisible (tempoLabel);
    

    addAndMakeVisible (metronomeButton);
    metronomeButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff7a5fd0));
    metronomeButton.onClick = [this] {
        const bool on = ! store.projected().metronome;
        edit (commands::SetMetronome { on }, on ? "Metronome on" : "Metronome off");
    };

    addAndMakeVisible (waitForBarToggle);
    addAndMakeVisible (cancelQueuedButton);
    cancelQueuedButton.onClick = [this] {
        store.cancelLastPending();
        syncSong();
    };
    addAndMakeVisible (undoButton);
    undoButton.onClick = [this] { undo(); };
    addAndMakeVisible (redoButton);
    redoButton.onClick = [this] { redo(); };

    for (auto* label : { &statusLabel, &statsLabel, &pluginLabel, &songLabel, &monitorLabel })
    {
        addAndMakeVisible (*label);
        label->setColour (juce::Label::textColourId, juce::Colours::white);
        label->setJustificationType (juce::Justification::topLeft);
        label->setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain));
    }

    for (auto* b : { &newButton, &openButton, &saveButton, &saveAsButton })
        addAndMakeVisible (*b);
    newButton.onClick = [this] { newSong(); };
    openButton.onClick = [this] { openSong(); };
    saveButton.onClick = [this] { saveSong (false); };
    saveAsButton.onClick = [this] { saveSong (true); };
    addAndMakeVisible (addAudioButton);
    addAudioButton.setTooltip ("A track that plays an audio file (a stem or a loop) in time with the bars");
    addAudioButton.onClick = [this] { addAudioTrack(); };
    addAndMakeVisible (addSynthButton);
    addSynthButton.setTooltip ("A track of notes that play the synth plugin in time with the drums (one per song)");
    addSynthButton.onClick = [this] { addSynthTrack(); };
    addAndMakeVisible (feelButton);
    feelButton.setTooltip ("Swing, and moving the whole song to another key");
    feelButton.setWantsKeyboardFocus (false);
    feelButton.onClick = [this] { showFeelMenu(); };
    addChildComponent (wordsView);
    addAndMakeVisible (effectsButton);
    effectsButton.setTooltip ("The song's reverb, delay and duck settings (each track's sends: right-click its name)");
    effectsButton.setWantsKeyboardFocus (false);
    effectsButton.onClick = [this] {
        if (effectsWindow == nullptr)
            effectsWindow = std::make_unique<EffectsWindow> (
                [this] (const commands::Command& c, const juce::String& label, const std::optional<std::string>& key) { edit (c, label, key); });
        effectsWindow->editor().show (store.projected());
        effectsWindow->setVisible (true);
        effectsWindow->toFront (true);
    };
    addAndMakeVisible (cueButton);
    cueButton.setTooltip ("A second pair of outputs for in-ear monitors: the click goes there, never to the PA");
    cueButton.setWantsKeyboardFocus (false);
    cueButton.onClick = [this] { showCueMenu(); };
    addAndMakeVisible (recordShowButton);
    recordShowButton.setTooltip ("Record what the audience hears to a WAV file (right-click: the recordings folder)");
    recordShowButton.setWantsKeyboardFocus (false);
    recordShowButton.onClick = [this] {
        if (juce::ModifierKeys::currentModifiers.isPopupMenu())
            showRecordingMenu();
        else
            toggleShowRecording();
    };
    engine.setRecordRing (&showRecorder.ring());
    addAndMakeVisible (setlistButton);
    setlistButton.setTooltip ("The show's songs in order (docs/phase17a-setlist.md)");
    setlistButton.setWantsKeyboardFocus (false);
    setlistButton.onClick = [this] { showSetlist(); };
    addAndMakeVisible (nextSongButton);
    nextSongButton.setTooltip ("Open the setlist's next song: now if stopped, or when the playing section ends");
    nextSongButton.setWantsKeyboardFocus (false);
    nextSongButton.onClick = [this] { nextSong(); };
    addAndMakeVisible (filterKnob);
    filterKnob.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    filterKnob.setTextBoxStyle (juce::Slider::TextBoxRight, true, 90, 20);
    filterKnob.setRange (-1.0, 1.0, 0.01);
    filterKnob.setValue (0.0, juce::dontSendNotification);
    filterKnob.setDoubleClickReturnValue (true, 0.0);
    filterKnob.setWantsKeyboardFocus (false);
    filterKnob.textFromValueFunction = [] (double v) {
        const int p = juce::roundToInt (std::abs (v) * 100);
        return p == 0 ? juce::String ("open") : (v < 0 ? "low-pass " : "high-pass ") + juce::String (p) + "%";
    };
    filterKnob.updateText();
    filterKnob.setTooltip ("Master filter: turn left to cut the highs, right to cut the lows. Double-click to open it again. Not saved with the song.");
    filterKnob.onValueChange = [this] { engine.setFilter (static_cast<float> (filterKnob.getValue())); };
    addAndMakeVisible (repeatButton);
    repeatButton.setTooltip ("Hold: loop the last beat slice in time (right-click: its length). Also on a controller: Setup > Learn MIDI...");
    repeatButton.setWantsKeyboardFocus (false);
    repeatButton.onHold = [this] (bool held) { engine.setBeatRepeat (held); };
    repeatButton.onMenu = [this] { showRepeatMenu(); };
    addAndMakeVisible (throwButton);
    throwButton.setTooltip ("Hold: the whole mix into the delay; let go and the echoes ring out");
    throwButton.setWantsKeyboardFocus (false);
    throwButton.onHold = [this] (bool held) { engine.setEchoThrow (held); };
    addAndMakeVisible (inputButton);
    inputButton.setTooltip ("Sing or play through the app: which input your microphone or instrument is on, its level and reverb");
    inputButton.setWantsKeyboardFocus (false);
    inputButton.onClick = [this] { showInputMenu(); };
    addAndMakeVisible (micButton);
    micButton.setTooltip ("Your microphone or instrument, on or off. PANIC switches it off");
    micButton.setWantsKeyboardFocus (false);
    micButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff2f8f5b));
    micButton.onClick = [this] { setMicOn (! engine.isInputOn()); };
    addAndMakeVisible (clockButton);
    clockButton.setTooltip ("Send MIDI clock (and Start/Stop) to lights or other gear");
    clockButton.setWantsKeyboardFocus (false);
    clockButton.onClick = [this] { showClockMenu(); };
    engine.setRepeatLength (juce::jlimit (1, 8, settings->getIntValue ("repeatLength", 4)));
    clockSender = std::make_unique<sync::ClockSender> (
        [this] (std::uint8_t& status, std::int64_t& nanos) {
            Engine::ClockEvent e;
            if (! engine.popClockEvent (e))
                return false;
            status = e.status;
            nanos = e.nanos;
            return true;
        },
        [this] (std::uint8_t status) {
            if (clockOutput != nullptr)
                clockOutput->sendMessageNow (juce::MidiMessage (static_cast<int> (status)));
        });
    if (const auto id = settings->getValue ("clockOutput"); id.isNotEmpty())
        openClockOutput (id);
    addAndMakeVisible (filterLabel);
    filterLabel.setText ("Filter", juce::dontSendNotification);
    filterLabel.setColour (juce::Label::textColourId, juce::Colours::white);
    addAndMakeVisible (songTitleLabel);
    songTitleLabel.setColour (juce::Label::textColourId, juce::Colours::white);
    songTitleLabel.setFont (juce::FontOptions (18.0f, juce::Font::bold));
    addAndMakeVisible (sectionStrip);
    sectionStrip.onSelect = [this] (int index, bool) {
        // Making: a click chooses what to edit, and where Play starts; it never cuts into what's playing.
        if (! engine.isPlaying())
            launchSection (index);
        showSection (index);
    };
    addAndMakeVisible (stagePads);
    stagePads.onSelect = [this] (int index, bool) {
        launchSection (index);
        showSection (index);
    };
    sectionStrip.onMenu = [this] (int index) { showSectionMenu (index); };
    sectionStrip.onAdd = [this] { addSection(); };
    addAndMakeVisible (switchAtBox);
    switchAtBox.addItem ("Switch at section end", 1);
    switchAtBox.addItem ("Switch at next bar", 2);
    switchAtBox.setSelectedId (settings->getBoolValue ("switchAtNextBar", false) ? 2 : 1, juce::dontSendNotification);
    switchAtBox.setTooltip ("When a launched section starts: when the playing one reaches its end (so phrases aren't cut), or at the next bar line");
    switchAtBox.onChange = [this] { settings->setValue ("switchAtNextBar", switchAtBox.getSelectedId() == 2); };
    switchAtBox.setWantsKeyboardFocus (false);
    addAndMakeVisible (followToggle);
    followToggle.setToggleState (settings->getBoolValue ("followOrder", false), juce::dontSendNotification);
    engine.setFollowOrder (followToggle.getToggleState());
    followToggle.setTooltip ("Play the sections in the song order (Order...) instead of looping the one playing");
    followToggle.setWantsKeyboardFocus (false);
    followToggle.onClick = [this] {
        engine.setFollowOrder (followToggle.getToggleState());
        settings->setValue ("followOrder", followToggle.getToggleState());
    };
    addAndMakeVisible (orderButton);
    orderButton.setTooltip ("Edit the song order: the sections the song plays through with \"Follow song order\" ticked");
    orderButton.setWantsKeyboardFocus (false);
    orderButton.onClick = [this] {
        if (orderWindow == nullptr)
            orderWindow = std::make_unique<SongOrderWindow> (
                [this] (const commands::Command& c, const juce::String& label, const std::optional<std::string>& key) { edit (c, label, key); });
        orderWindow->editor().show (store.projected(), engine.isPlaying() && followToggle.getToggleState() ? engine.orderPosition() : -1);
        orderWindow->setVisible (true);
        orderWindow->toFront (true);
    };
    addAndMakeVisible (gridButton);
    gridButton.setTooltip ("The session grid: launch each track into any section's part, stop it, or put it back on the song");
    gridButton.setWantsKeyboardFocus (false);
    gridButton.onClick = [this] { showGrid(); };
    addAndMakeVisible (barViewLabel);
    barViewLabel.setText ("Bar", juce::dontSendNotification);
    barViewLabel.setColour (juce::Label::textColourId, juce::Colours::white);
    for (int i = 0; i < commands::maxPatternBars; ++i)
    {
        auto& b = barViewButtons[static_cast<std::size_t> (i)];
        addAndMakeVisible (b);
        b.setButtonText (juce::String (i + 1));
        b.setClickingTogglesState (false);
        b.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff7a5fd0));
        b.setTooltip ("Show bar " + juce::String (i + 1) + " of the drum patterns (2- and 4-bar patterns; right-click a track's name to set its length)");
        b.setWantsKeyboardFocus (false);
        b.onClick = [this, i] { setViewBar (i); };
    }
    setViewBar (0);

    addAndMakeVisible (trackViewport);
    trackViewport.setViewedComponent (&trackList, false);
    trackViewport.setScrollBarsShown (true, false);
    trackViewport.setWantsKeyboardFocus (false);

    // Buttons would otherwise take focus and swallow Space; keys must always reach PANIC, play and undo.
    for (auto* child : getChildren())
        if (dynamic_cast<juce::Button*> (child) != nullptr)
        {
            child->setWantsKeyboardFocus (false);
            child->setMouseClickGrabsKeyboardFocus (false);
        }

    claudePanel = std::make_unique<ClaudePanel> (static_cast<claude::SessionHost&> (*this), *settings);
    showGuard.setOn (claudePanel->showMode());
    claudePanel->onShowMode = [this] (bool on) {
        showGuard.setOn (on);
        note (on ? "Show mode on: Claude can only prepare new sections" : "Show mode off");
    };
    soundMatcher = std::make_unique<SoundMatcher> (*settings);
    addAndMakeVisible (*claudePanel);

    setWantsKeyboardFocus (true);
    setSize (1280, 760);  // the window sizes itself to the display

    // The last song, if it's still there; otherwise a new one.
    if (const juce::File last (settings->getValue ("songFile")); last.existsAsFile())
        openSongFile (last);
    else
        savedVersion = store.version();

    applyInput();
    applyCue();

    // The last setlist, and where in it we were.
    if (const juce::File set (settings->getValue ("setlistFile")); set.existsAsFile())
    {
        openSetlistFile (set);
        const int pos = settings->getIntValue ("setlistPos", -1);
        if (pos >= 0 && pos < static_cast<int> (setlist.songs.size())
            && juce::File (setlist::resolveEntry (set.getParentDirectory().getFullPathName().toStdString(), setlist.songs[static_cast<std::size_t> (pos)]).string()) == songFile)
            setlistPos = pos;
        refreshSetlistControls();
    }

    startLogging();
    addAndMakeVisible (setupView);
    setupView.steps = [this] { return setupSteps(); };

    for (auto [tab, which] : { std::pair<juce::TextButton*, Page> { &makeTab, Page::make }, { &playTab, Page::play }, { &setupTab, Page::setup } })
    {
        addAndMakeVisible (*tab);
        tab->setColour (juce::TextButton::buttonOnColourId, style::accent);
        tab->setColour (juce::TextButton::textColourOnId, style::accentInk);
        tab->onClick = [this, which = which] { setPage (which); };
    }
    makeTab.setTooltip ("Build and edit songs");
    playTab.setTooltip ("Perform: big sections, effects and the setlist. Editing is locked, and Claude can only prepare new sections");
    setupTab.setTooltip ("Audio, controllers, plugins and test tools");
    addAndMakeVisible (songMenuButton);
    songMenuButton.setTooltip ("New, open, save, recreate a recording, setlist");
    songMenuButton.onClick = [this] { showSongMenu(); };
    addAndMakeVisible (addSoundButton);
    addSoundButton.setColour (juce::TextButton::buttonColourId, style::accent);
    addSoundButton.setColour (juce::TextButton::textColourOffId, style::accentInk);
    addSoundButton.onClick = [this] { showAddSoundMenu(); };
    addAndMakeVisible (sectionMenuButton);
    sectionMenuButton.setTooltip ("Rename, resize, copy, move or delete the section shown");
    sectionMenuButton.onClick = [this] { showSectionMenu (editIndex (store.projected())); };
    addAndMakeVisible (claudeButton);
    claudeButton.setTooltip ("Show or hide Claude");
    claudeButton.onClick = [this] {
        (page == Page::play ? claudeOpenPlay : claudeOpenMake) = ! claudeOpen();
        updatePageVisibility();
        resized();
    };
    addAndMakeVisible (healthButton);
    healthButton.onClick = [this] { setPage (Page::setup); };
    addAndMakeVisible (positionLabel);
    positionLabel.setJustificationType (juce::Justification::centredRight);
    positionLabel.setFont (juce::FontOptions (16.0f, juce::Font::bold));
    addAndMakeVisible (stageLabel);
    stageLabel.setFont (juce::FontOptions (32.0f, juce::Font::bold));
    stageLabel.setMinimumHorizontalScale (0.6f);
    playButton.setColour (juce::TextButton::buttonColourId, style::accent);
    playButton.setColour (juce::TextButton::textColourOffId, style::accentInk);
    playButton.setTooltip ("Space");
    panicButton.setTooltip ("Silence everything now (Esc)");
    for (auto* child : getChildren())
        if (dynamic_cast<juce::Button*> (child) != nullptr || child == &setupView)
        {
            child->setWantsKeyboardFocus (false);
            child->setMouseClickGrabsKeyboardFocus (false);
        }
    if (! settings->getBoolValue ("setupShown", false))
    {
        settings->setValue ("setupShown", true);
        setPage (Page::setup);
    }
    else
        setPage (settings->getValue ("page") == "play" ? Page::play : Page::make);  // back on stage after a crash

    // Unsaved changes from last time (a crash, or quitting without saving)?
    autosave = std::make_unique<commands::Autosave> (
        std::filesystem::path (settings->getFile().getParentDirectory().getFullPathName().toStdString()));
    if (auto recovery = autosave->start())
        offerRecovery (std::move (*recovery));

    syncSong();
    refreshSongControls();
    initialiseAudio();
    startPluginHost();
    startTimerHz (30);
}

MainComponent::~MainComponent()
{
    stopTimer();
    autosave->quitCleanly();  // unsaved changes stay in the autosave, offered at the next start
    deviceManager.removeChangeListener (this);
    deviceManager.removeAudioCallback (&audioHost);
    engine.setClockOut (false);
    clockSender->stop();
    clockOutput.reset();
    showRecorder.stop();
    engine.setRecordRing (nullptr);
    for (auto& s : supervisors)
        if (s != nullptr)
            s->stop();
    saveAudioSettings();
    deviceManager.closeAudioDevice();
}

// --- Audio and MIDI ---------------------------------------------------------------------------

void MainComponent::initialiseAudio()
{
    const auto saved = settings->getXmlValue ("audioDevice");
    juce::AudioDeviceManager::AudioDeviceSetup preferred;
    preferred.bufferSize = preferredBufferSize;
    const auto error = deviceManager.initialise (inputsWanted(), 2, saved.get(), true, {}, &preferred);
    if (error.isNotEmpty())
    {
        DBG ("Audio device error: " << error);
    }

    if (saved == nullptr)
    {
#if JUCE_WINDOWS
        // First run: prefer ASIO, the driver the show runs on.
        for (auto* type : deviceManager.getAvailableDeviceTypes())
            if (type->getTypeName() == "ASIO")
            {
                deviceManager.setCurrentAudioDeviceType ("ASIO", true);
                auto setup = deviceManager.getAudioDeviceSetup();
                setup.bufferSize = preferredBufferSize;
                deviceManager.setAudioDeviceSetup (setup, true);
                break;
            }
#endif
        // First run: listen to every MIDI input, so a plugged-in controller just works.
        for (const auto& device : juce::MidiInput::getAvailableDevices())
            deviceManager.setMidiInputDeviceEnabled (device.identifier, true);
    }

    loadControllerMappings();
    deviceManager.addAudioCallback (&audioHost);
    deviceManager.addChangeListener (this);
    refreshStatus();
}

void MainComponent::loadControllerMappings()
{
    // Shipped mappings are copied next to the app; your changes (MIDI learn) live in the settings folder.
    const auto bundled = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile ("controllers");
    const auto user = settings->getFile().getSiblingFile ("controllers");
    mappingProblems = controllerHub.loadMappings (bundled, user);
}

namespace
{
    juce::String describeMidi (const controllers::ControlEvent& e)
    {
        using controllers::ControlKind;
        if (e.binding >= 0)
        {
            switch (e.control)
            {
                case ControlKind::mmc:
                    switch (e.number)
                    {
                        case 0x01: return "MMC stop";
                        case 0x02: return "MMC play";
                        case 0x04: return "MMC forward";
                        case 0x05: return "MMC rewind";
                        case 0x06: return "MMC record";
                        case 0x09: return "MMC pause";
                        default:   return "MMC " + juce::String (e.number);
                    }
                case ControlKind::realtime:
                    return e.number == 0xFA ? "MIDI start" : e.number == 0xFB ? "MIDI continue" : "MIDI stop";
                case ControlKind::note:
                case ControlKind::cc:
                case ControlKind::program:
                    break;
            }
        }
        if (e.size < 1)
            return "?";
        const int status = e.bytes[0];
        const int channel = (status & 0x0F) + 1;
        const auto ch = " ch" + juce::String (channel);
        switch (status & 0xF0)
        {
            case 0x90: return (e.bytes[2] > 0 ? "note on " : "note off ") + juce::String (e.bytes[1]) + ch + (e.bytes[2] > 0 ? " vel " + juce::String (e.bytes[2]) : juce::String());
            case 0x80: return "note off " + juce::String (e.bytes[1]) + ch;
            case 0xB0: return "CC " + juce::String (e.bytes[1]) + " = " + juce::String (e.bytes[2]) + ch;
            case 0xC0: return "program " + juce::String (e.bytes[1]) + ch;
            case 0xE0: return "pitch bend" + ch;
            case 0xD0: return "aftertouch" + ch;
            case 0xA0: return "poly aftertouch" + ch;
            default:   return juce::String::toHexString (e.bytes.data(), e.size);
        }
    }
}

void MainComponent::showLearnMenu()
{
    using controllers::Action;
    juce::PopupMenu menu;
    if (learning)
    {
        menu.addItem ("Stop learning (" + learning->what + ")", [this] { learning.reset(); });
        menu.addSeparator();
    }
    const auto item = [this, &menu] (const juce::String& text, Action a, int track = 0) {
        menu.addItem (text, [this, a, track, text] { startLearning (a, track, text); });
    };
    item ("PANIC", Action::panic);
    item ("Play / stop", Action::playStop);
    item ("Play", Action::play);
    item ("Stop", Action::stop);
    item ("Undo", Action::undo);
    item ("Redo", Action::redo);
    item ("Cancel queued", Action::cancelQueued);
    item ("Metronome", Action::metronome);
    item ("Record", Action::record);
    item ("Next section", Action::nextSection);
    item ("Tempo (knob)", Action::tempo);
    item ("Master volume (knob)", Action::masterVolume);
    item ("Filter (knob)", Action::filter);
    item ("Next song", Action::nextSong);
    item ("Beat repeat (hold)", Action::beatRepeat);
    item ("Echo throw (hold)", Action::echoThrow);
    menu.addSeparator();
    const auto song = store.projected();
    {
        juce::PopupMenu sections;
        for (std::size_t i = 0; i < song.sections.size() && i < static_cast<std::size_t> (controllers::maxSectionNumber); ++i)
        {
            const int number = static_cast<int> (i) + 1;
            const auto text = "Launch section " + juce::String (number) + " (" + juce::String (song.sections[i].name) + ")";
            sections.addItem (text, [this, number, text] { startLearning (Action::launchSection, number, text.toLowerCase()); });
        }
        menu.addSubMenu ("Sections", sections);
    }
    for (std::size_t i = 0; i < song.tracks.size() && i < static_cast<std::size_t> (controllers::maxTrackNumber); ++i)
    {
        juce::PopupMenu sub;
        const auto name = juce::String (song.tracks[i].name);
        const int track = static_cast<int> (i) + 1;
        const auto add = [this, &sub, track, name] (const juce::String& what, Action a) {
            sub.addItem (what, [this, a, track, name, what] { startLearning (a, track, "track " + juce::String (track) + " (" + name + ") " + what.toLowerCase()); });
        };
        add ("Volume (knob)", Action::trackVolume);
        add ("Pan (knob)", Action::trackPan);
        add ("Mute", Action::trackMute);
        add ("Solo", Action::trackSolo);
        menu.addSubMenu ("Track " + juce::String (track) + ": " + name, sub);
    }
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&learnButton));
}

void MainComponent::startLearning (controllers::Action action, int track, const juce::String& what)
{
    learning = Learning { action, track, what, juce::Time::getMillisecondCounterHiRes() + 15000.0 };
}

void MainComponent::handleControl (const ControllerHub::Event& ev)
{
    if (learning && ev.event.kind != controllers::ControlEvent::Kind::ignored)
    {
        // Learn from the first control that moves: a note-on, CC, program change, MMC or start/stop.
        const bool noteOff = ev.event.control == controllers::ControlKind::note
                          && ((ev.event.bytes[0] & 0xF0) == 0x80 || ev.event.bytes[2] == 0);
        if (! noteOff)
        {
            note (ev.device + ":  " + controllerHub.learn (ev.device, ev.event, learning->action, learning->track));
            learning.reset();
            while (monitorLines.size() > 8)
                monitorLines.remove (0);
            return;
        }
    }

    auto line = ev.device + ":  " + describeMidi (ev.event) + "  ->  ";
    if (ev.event.binding < 0)
    {
        line << "plugin";
    }
    else
    {
        const auto r = controllerHub.actions().apply (ev.event, store.projected(), engine.filter());
        switch (r.kind)
        {
            case controllers::ActionResult::Kind::edit:         edit (*r.command, juce::String (r.label), r.coalesceKey); break;
            case controllers::ActionResult::Kind::undo:         if (! lockedOnStage ("Undo")) undo(); break;
            case controllers::ActionResult::Kind::redo:         if (! lockedOnStage ("Redo")) redo(); break;
            case controllers::ActionResult::Kind::cancelQueued: store.cancelLastPending(); syncSong(); break;
            case controllers::ActionResult::Kind::record:       if (! lockedOnStage ("Record")) toggleRecord(); break;
            case controllers::ActionResult::Kind::launchSection:
                if (r.section < 0)
                    launchNextSection();
                else
                {
                    launchSection (r.section);
                    showSection (r.section);
                }
                break;
            case controllers::ActionResult::Kind::nextSong:     nextSong(); break;
            case controllers::ActionResult::Kind::filter:
                engine.setFilter (r.filter);
                filterKnob.setValue (r.filter, juce::dontSendNotification);
                break;
            case controllers::ActionResult::Kind::none:         break;
        }
        line << juce::String (r.note);
    }
    // Repeated knob moves replace their own line rather than scrolling everything away.
    const auto prefix = line.upToFirstOccurrenceOf (" = ", false, false);
    if (! monitorLines.isEmpty() && ev.event.control == controllers::ControlKind::cc && prefix != line && monitorLines[monitorLines.size() - 1].startsWith (prefix))
        monitorLines.set (monitorLines.size() - 1, line);
    else
        note (line);
    while (monitorLines.size() > 8)
        monitorLines.remove (0);
}

void MainComponent::sendTestNote (bool on)
{
    const std::uint8_t bytes[] = { static_cast<std::uint8_t> (on ? 0x90 : 0x80), 69, 100 };
    engine.pushMidi (bytes, 3);
}

void MainComponent::saveAudioSettings()
{
    // While the interface is lost, the device manager's state is "nothing open": saving that would
    // forget the interface we're trying to get back. Save only a working device, or a deliberate change.
    auto* device = deviceManager.getCurrentAudioDevice();
    const bool working = device != nullptr && device->isPlaying();
    if (! working && audioSettingsWindow == nullptr)
        return;
    if (auto state = deviceManager.createStateXml())
        settings->setValue ("audioDevice", state.get());
    settings->saveIfNeeded();
}

void MainComponent::changeListenerCallback (juce::ChangeBroadcaster*)
{
    saveAudioSettings();
    engine.resetPeak();
    refreshStatus();
}

void MainComponent::openAudioSettings()
{
    auto selector = std::make_unique<juce::AudioDeviceSelectorComponent> (deviceManager, 0, 0, 2, 2, true, false, true, false);
    selector->setSize (560, 520);
    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned (selector.release());
    options.dialogTitle = "Audio and MIDI settings";
    options.dialogBackgroundColour = background;
    options.useNativeTitleBar = true;
    options.resizable = false;
    audioSettingsWindow = options.launchAsync();
}

// --- Plugin host --------------------------------------------------------------------------------

void MainComponent::startPluginHost()
{
    syncPluginCopies();
}

void MainComponent::syncPluginCopies()
{
    const int wanted = std::max (1, static_cast<int> (store.present().synthTracks().size()));
    for (int k = 0; k < commands::maxSynthTracks; ++k)
    {
        const auto i = static_cast<std::size_t> (k);
        if (slots[i] == nullptr)
            continue;
        if (k < wanted && supervisors[i] == nullptr)
        {
            HostSupervisor::Options options;
            options.hostExecutable = hostExecutable().getFullPathName().toStdString();
            options.pluginPath = settings->getValue ("pluginPath").toStdString();
            supervisors[i] = std::make_unique<HostSupervisor> (*slots[i], options);
            supervisors[i]->start();
            presetSent[i].reset();  // a fresh host: send its sound again
        }
        else if (k >= wanted && supervisors[i] != nullptr)
        {
            supervisors[i]->stop();  // the slot goes offline: silent, its notes dropped
            supervisors[i].reset();
            presetSent[i].reset();
        }
    }
}

void MainComponent::selectKeysTrack (const std::string& trackId)
{
    keysTrackId = trackId;
    const auto projected = store.projected();
    engine.setKeysCopy (keysCopy (projected));
    for (std::size_t i = 0; i < trackRows.size() && i < projected.tracks.size(); ++i)
        trackRows[i]->setKeys (projected.tracks[i].id == keysTrackId);
}

int MainComponent::keysCopy (const commands::Song& song)
{
    if (song.synthCopy (keysTrackId) < 0)
    {
        const auto* first = song.synthTrack();
        keysTrackId = first != nullptr ? first->id : std::string();
    }
    return std::max (0, song.synthCopy (keysTrackId));
}

void MainComponent::choosePlugin()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose a VST3 or CLAP instrument", defaultPluginFolder (settings->getValue ("pluginPath")),
                                                   "*.vst3;*.clap");
    const auto chooserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                     | juce::FileBrowserComponent::canSelectDirectories;  // VST3 plugins are usually folders
    chooser->launchAsync (chooserFlags, [this] (const juce::FileChooser& fc) {
        const auto file = fc.getResult();
        if (file != juce::File())
            usePlugin (file.getFullPathName());
    });
}

void MainComponent::usePlugin (const juce::String& path)
{
    settings->setValue ("pluginPath", path);
    settings->saveIfNeeded();
    for (auto& s : supervisors)
        if (s != nullptr)
            s->setPlugin (path.toStdString());
}

void MainComponent::matchSound (const juce::File& audio)
{
    if (! soundMatcher->match (audio))
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Sound match", soundMatcher->problem());
}

void MainComponent::showMatches (const SoundMatcher::Reply& reply)
{
    if (! reply.result)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "No match for " + reply.file.getFileName(), reply.error);
        return;
    }
    const auto projected = store.projected();
    const int copy = keysCopy (projected);
    const auto current = projected.presetOfCopy (copy);
    const auto* target = projected.findTrack (keysTrackId);
    // The selected synth track gets the sound (the keys' sound with no synth track).
    const juce::String who = target != nullptr ? juce::String (target->name) : juce::String ("Synth");
    juce::PopupMenu menu;
    menu.addSectionHeader (reply.file.getFileName() + ": " + juce::String::fromUTF8 (soundmatch::describeQuery (*reply.result).c_str()));
    if (projected.synthTracks().size() > 1)
        menu.addSectionHeader ("For " + who + " (the synth track the keys play)");
    for (const auto& m : reply.result->matches)
        menu.addItem (juce::String::fromUTF8 (soundmatch::menuLabel (m).c_str()), true, m.id == current, [this, m, who, id = keysTrackId] {
            edit (commands::SetSynthPreset { m.id, id }, who + ": " + juce::String::fromUTF8 (m.name.c_str()));
        });
    if (! current.empty())
    {
        menu.addSeparator();
        menu.addItem ("The plugin's own sound", [this, who, id = keysTrackId] { edit (commands::SetSynthPreset { "", id }, who + ": the plugin's own sound"); });
    }
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&matchButton));
}

juce::File MainComponent::patchesFolder() const
{
    if (const auto configured = settings->getValue ("surgePatchesFolder"); configured.isNotEmpty())
        return juce::File (configured);
#if JUCE_WINDOWS
    return juce::File ("C:\\ProgramData\\Surge XT\\patches_factory");
#elif JUCE_MAC
    return juce::File ("/Library/Application Support/Surge XT/patches_factory");
#else
    return juce::File ("/usr/share/surge-xt/patches_factory");
#endif
}

void MainComponent::syncSynthPreset()
{
    const auto& present = store.present();  // the present song: queued changes land at the bar
    for (int k = 0; k < commands::maxSynthTracks; ++k)
    {
        const auto i = static_cast<std::size_t> (k);
        if (slots[i] == nullptr || supervisors[i] == nullptr)
            continue;
        const auto id = present.presetOfCopy (k);
        const auto sound = present.soundOfCopy (k);
        std::string path;
        if (! sound.empty())
            path = songFolder().getChildFile (juce::String::fromUTF8 (sound.c_str())).getFullPathName().toStdString();
        if (const auto wanted = sound.empty() ? id : path; presetSent[i] && *presetSent[i] == wanted)
            continue;
        else
            presetSent[i] = wanted;
        if (sound.empty() && ! id.empty())
        {
            const auto file = soundmatch::presetFile (presets::pathFromUtf8 (patchesFolder().getFullPathName().toStdString()), id).u8string();
            path.assign (file.begin(), file.end());
        }
        presetRequest[i] = slots[i]->requestPreset (path);
    }
}

void MainComponent::editSynthSound (const std::string& trackId)
{
    if (lockedOnStage ("the synth's window"))
        return;
    if (songFile == juce::File())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Save the song first",
                                                "The sound you make is kept next to the song file, so the song needs a folder. Save it, then edit the sound.");
        return;
    }
    const auto song = store.projected();
    const int copy = trackId.empty() ? 0 : song.synthCopy (trackId);
    if (copy < 0)
        return;
    auto& s = slots[static_cast<std::size_t> (copy)];
    if (s == nullptr || ! s->isReady())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "The synth isn't running",
                                                "Load a plugin on the Setup screen first, or wait a moment if it's starting.");
        return;
    }
    const auto* track = song.findTrack (trackId);
    letProcessComeToFront (s->shared().hostProcessId.load());
    s->requestEditor (true, (track != nullptr ? track->name : std::string ("Synth")) + ": edit the sound, then close this window to keep it");
    editing[static_cast<std::size_t> (copy)] = { true, trackId, 0, {}, {} };
    if (track != nullptr)
        selectKeysTrack (trackId);  // the keys play what's being edited
}

void MainComponent::keepSound (int copy)
{
    auto& e = editing[static_cast<std::size_t> (copy)];
    const auto song = store.projected();
    const auto* track = song.findTrack (e.trackId);
    if (songFile == juce::File() || (! e.trackId.empty() && track == nullptr))
        return;
    // A new file each time, so undo can go back to the last one.
    const auto name = juce::File::createLegalFileName (track != nullptr ? juce::String::fromUTF8 (track->name.c_str()) : juce::String ("Synth"));
    auto file = songFolder().getChildFile ("sounds").getChildFile ((name.isEmpty() ? juce::String ("Sound") : name) + ".livedaw-sound");
    file = file.getNonexistentSibling (false);
    e.file = file.getRelativePathFrom (songFolder()).replaceCharacter ('\\', '/').toStdString();
    e.saveRequest = slots[static_cast<std::size_t> (copy)]->requestSave (file.getFullPathName().toStdString());
    e.saveBy = juce::Time::getMillisecondCounterHiRes() + 5000.0;
}

void MainComponent::tickSynthEditors()
{
    for (int k = 0; k < commands::maxSynthTracks; ++k)
    {
        auto& e = editing[static_cast<std::size_t> (k)];
        auto& s = slots[static_cast<std::size_t> (k)];
        if (s == nullptr)
            continue;
        if (e.open)
            if (const auto status = s->editorStatus(); status.settled && ! status.open)
            {
                e.open = false;
                if (! status.error.empty())
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "No window", juce::String::fromUTF8 (status.error.c_str()));
                else if (e.saveRequest == 0)
                    keepSound (k);
            }
        if (e.saveRequest == 0)
            continue;
        const auto save = s->saveStatus();
        if (save.done < e.saveRequest && juce::Time::getMillisecondCounterHiRes() < e.saveBy)
            continue;
        const bool done = save.done >= e.saveRequest;
        e.saveRequest = 0;
        if (done && save.result == ipc::SaveResult::saved)
        {
            const auto song = store.projected();
            const auto* track = song.findTrack (e.trackId);
            if (e.trackId.empty() || track != nullptr)
            {
                // At once, even while edits wait for the bar: it's what the synth already sounds like.
                store.commit ({ commands::SetSynthSound { e.file, e.trackId } }, (track != nullptr ? track->name : std::string ("Synth")) + ": edited sound");
                syncSong();
                refreshSongControls();
            }
        }
        else if (! done || save.result == ipc::SaveResult::failed)
            note ("The synth's sound wasn't kept: " + (done ? juce::String::fromUTF8 (save.error.c_str()) : juce::String ("the plugin didn't answer")));
    }
    if (afterSoundsKept && std::none_of (editing.begin(), editing.end(), [] (const SynthEditing& e) { return e.saveRequest != 0; }))
    {
        const auto then = std::move (afterSoundsKept);
        afterSoundsKept = nullptr;
        then();
    }
}

void MainComponent::whenSoundsKept (std::function<void()> then)
{
    bool waiting = false;
    for (int k = 0; k < commands::maxSynthTracks; ++k)
        if (auto& e = editing[static_cast<std::size_t> (k)]; e.open && slots[static_cast<std::size_t> (k)] != nullptr)
        {
            if (e.saveRequest == 0)
                keepSound (k);
            waiting = waiting || e.saveRequest != 0;
        }
    if (waiting)
        afterSoundsKept = std::move (then);
    else
        then();
}

void MainComponent::closeSynthEditors()
{
    for (int k = 0; k < commands::maxSynthTracks; ++k)
        if (auto& e = editing[static_cast<std::size_t> (k)]; e.open && slots[static_cast<std::size_t> (k)] != nullptr)
        {
            e.open = false;
            slots[static_cast<std::size_t> (k)]->requestEditor (false);
        }
}

juce::String MainComponent::presetStatusText (int copy)
{
    const auto i = static_cast<std::size_t> (copy);
    const auto id = store.present().presetOfCopy (copy);
    const auto sound = store.present().soundOfCopy (copy);
    const juce::String name = ! sound.empty() ? "yours, saved with the song" : id.empty() ? juce::String ("none (the plugin's own sound)") : juce::String::fromUTF8 (commands::presetName (id).c_str());
    if (slots[i] == nullptr || presetRequest[i] == 0)
        return name;
    const auto status = slots[i]->presetStatus();
    if (status.done < presetRequest[i])
        return name + " (loading...)";
    if (! status.error.empty())
        return name + " - couldn't load: " + juce::String::fromUTF8 (status.error.c_str());
    return name;
}

juce::String MainComponent::pluginStatusText()
{
    if (slots[0] == nullptr)
        return "Plugin slot unavailable: " + slotError;
    if (supervisors[0] == nullptr)
        return "Plugin host not started";
    const auto& slot = slots[0];

    const auto s = supervisors[0]->status();
    const auto path = settings->getValue ("pluginPath");
    const auto name = juce::String::fromUTF8 (plugins::displayName (path.toStdString()).c_str());

    juce::String text;
    text << "Plugin:          " << name << "\nHost:            ";
    switch (s.state)
    {
        case HostSupervisor::State::stopped:  text << "stopped"; break;
        case HostSupervisor::State::starting: text << "starting..."; break;
        case HostSupervisor::State::running:  text << "running, pid " << juce::String (s.processId); break;
        case HostSupervisor::State::failed:   text << "FAILED: " << juce::String (s.error); break;
    }
    text << "\n";

    const auto stats = slot->stats();
    const auto& shm = slot->shared();
    double blockMs = 0.0;
    if (auto* device = deviceManager.getCurrentAudioDevice())
        blockMs = 1000.0 * device->getCurrentBufferSizeSamples() / device->getCurrentSampleRate();

    text << "Added latency:   1 block (" << juce::String (blockMs, 2) << " ms)"
         << "   late blocks " << juce::String (static_cast<juce::int64> (stats.lateBlocks)) << "\n"
         << "Host render:     last " << juce::String (static_cast<int> (shm.lastRenderMicros.load())) << " us"
         << "   peak " << juce::String (static_cast<int> (shm.peakRenderMicros.load())) << " us"
         << "\nHost startup:    " << ms (s.startupMs) << "\n"
         << "Host restarts:   " << juce::String (static_cast<juce::int64> (s.restarts))
         << "\nSynth preset:    " << presetStatusText (0)
         << "\n" << soundMatcher->statusText();
    if (prefetchedPath.isNotEmpty())
        text << "\nNext song audio: " << juce::String (clipLoader.prefetchedReady()) << " ready, "
             << juce::String (clipLoader.prefetchedLoading()) << " loading";
    if (s.restarts > 0)
        text << "\nRecovery:        last " << ms (s.lastRecoveryMs) << "   worst " << ms (s.worstRecoveryMs)
             << "\n                 (" << juce::String (s.lastFailure) << ")";
    // The other plugin copies (docs/phase16b-synths.md): one line each.
    const auto synths = store.present().synthTracks();
    for (int k = 1; k < commands::maxSynthTracks; ++k)
    {
        const auto& sup = supervisors[static_cast<std::size_t> (k)];
        if (sup == nullptr)
            continue;
        const auto cs = sup->status();
        const juce::String who = k < static_cast<int> (synths.size()) ? juce::String (synths[static_cast<std::size_t> (k)]->name) : juce::String ("-");
        text << "\nCopy " << (k + 1) << " (" << who << "): ";
        switch (cs.state)
        {
            case HostSupervisor::State::stopped:  text << "stopped"; break;
            case HostSupervisor::State::starting: text << "starting..."; break;
            case HostSupervisor::State::running:  text << "running"; break;
            case HostSupervisor::State::failed:   text << "FAILED: " << juce::String (cs.error); break;
        }
        if (cs.restarts > 0)
            text << ", " << juce::String (static_cast<juce::int64> (cs.restarts)) << " restarts";
        text << ", " << presetStatusText (k);
    }
    return text;
}

// --- Song edits ---------------------------------------------------------------------------------

void MainComponent::edit (const commands::Command& command, const juce::String& label, const std::optional<std::string>& coalesceKey)
{
    if (! coalesceKey)  // (a knob drag is one line in the monitor already)
        logLine ("Edit: " + label);
    if (waitForBarToggle.getToggleState() && engine.isPlaying())
        store.enqueue ({ command }, label.toStdString());
    else
        store.dispatch (command, label.toStdString(), coalesceKey);
    syncSong();
}

void MainComponent::syncSong()
{
    songSync.update (engine.isPlaying());
    if (store.version() != songVersionShown)
        refreshSongControls();
}

void MainComponent::refreshSongControls()
{
    songVersionShown = store.version();
    const auto& song = store.present();
    tempoSlider.setValue (song.bpm, juce::dontSendNotification);
    metronomeButton.setToggleState (song.metronome, juce::dontSendNotification);

    const auto undoLabel = store.undoLabel();
    const auto redoLabel = store.redoLabel();
    undoButton.setButtonText (undoLabel ? "Undo: " + juce::String (*undoLabel) : juce::String ("Undo"));
    redoButton.setButtonText (redoLabel ? "Redo: " + juce::String (*redoLabel) : juce::String ("Redo"));
    undoButton.setEnabled (undoLabel.has_value());
    redoButton.setEnabled (redoLabel.has_value());
    cancelQueuedButton.setEnabled (store.hasPending());

    // The grid shows the song as it will be once queued edits land.
    const auto projected = store.projected();
    rebuildTrackRows (projected);
    const int shown = editIndex (projected);
    editSection = projected.sections[static_cast<std::size_t> (shown)].id;  // (it may have gone)
    for (std::size_t i = 0; i < trackRows.size(); ++i)
    {
        trackRows[i]->setViewBar (viewBar);
        trackRows[i]->show (projected.tracks[i], editSection, shown, projected.bpm);
    }
    engine.setKeysCopy (keysCopy (projected));  // also picks the first synth track if the selection went
    for (std::size_t i = 0; i < trackRows.size(); ++i)
        trackRows[i]->setKeys (projected.synthTracks().size() > 0 && projected.tracks[i].id == keysTrackId);
    refreshSectionStrip();
    if (sampleWindow != nullptr && sampleWindow->isVisible())
        refreshSampleBrowser();  // drum tracks added, removed or renamed
    if (recreateWindow != nullptr && recreateWindow->isVisible())
        refreshRecreate();  // the song may have been saved
    addSynthButton.setEnabled (static_cast<int> (projected.synthTracks().size()) < commands::maxSynthTracks);
    refreshNoteEditor (projected);

    updateWantedClips();

    const bool dirty = store.version() != savedVersion;
    songTitleLabel.setText (juce::String (song.title) + (songFile != juce::File() ? "   (" + songFile.getFileName() + ")" : juce::String())
                                + (dirty ? "  *" : ""), juce::dontSendNotification);
}

void MainComponent::rebuildTrackRows (const commands::Song& song)
{
    std::vector<std::string> ids;
    for (const auto& t : song.tracks)
        ids.push_back (t.id);
    if (ids == shownTrackIds)
        return;
    shownTrackIds = ids;
    trackRows.clear();
    stageMutes.clear();
    for (const auto& trackId : ids)
    {
        auto b = std::make_unique<juce::TextButton>();
        b->setWantsKeyboardFocus (false);
        b->setMouseClickGrabsKeyboardFocus (false);
        b->setTooltip ("Lit: heard. Click to mute or bring back");
        b->onClick = [this, trackId] {
            if (const auto* t = store.projected().findTrack (trackId))
            {
                commands::TrackChanges c;
                c.mute = ! t->mute;
                edit (commands::UpdateTrack { trackId, c }, juce::String (t->name) + (*c.mute ? " mute" : " unmute"));
            }
        };
        addChildComponent (*b);
        b->setVisible (page == Page::play);
        stageMutes.push_back (std::move (b));
    }
    for (std::size_t i = 0; i < ids.size(); ++i)
    {
        auto row = std::make_unique<TrackRow> (
            [this] (const commands::Command& c, const juce::String& label, const std::optional<std::string>& key) { edit (c, label, key); },
            [this] (const commands::Clip& clip) { return clipStateFor (clip); },
            [this] (const std::string& trackId, int bar) { addClip (trackId, bar); },
            [this] (const std::string& file) { matchSound (songFolder().getChildFile (juce::String::fromUTF8 (file.c_str()))); },
            [this] (const std::string& trackId) { openNotes (trackId); });
        row->onChooseSample = [this] (const std::string& trackId) { chooseSampleFile (trackId); };
        row->onBrowseSamples = [this] (const std::string& trackId) { openSampleBrowser (trackId); };
        row->onEditSound = [this] (const std::string& trackId) { editSynthSound (trackId); };
        row->onSelectSynth = [this] (const std::string& trackId) { selectKeysTrack (trackId); };
        trackList.addAndMakeVisible (*row);
        trackRows.push_back (std::move (row));
    }
    resized();
}

// --- Song files ---------------------------------------------------------------------------------

juce::File MainComponent::songFolder() const
{
    if (const juce::File saved (settings->getValue ("songFolder")); saved.isDirectory())
        return saved;
    // The example songs are copied next to the app at build time.
    const auto bundled = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile ("songs");
    if (bundled.isDirectory())
        return bundled;
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
}

// --- The session log and crash reports (docs/phase20-ready-for-real-use.md) ----------------------

void MainComponent::startLogging()
{
    logFolder = std::filesystem::path (settings->getFile().getParentDirectory().getChildFile ("logs").getFullPathName().toStdString());
    // Reports written since the last start mean it crashed.
    const auto lastStart = settings->getValue ("lastStartFileTime");
    std::vector<std::filesystem::path> reports;
    if (lastStart.isNotEmpty())
        reports = logs::crashReportsSince (logFolder, std::filesystem::file_time_type (std::filesystem::file_time_type::duration (lastStart.getLargeIntValue())));
    const juce::String version { std::string (buildVersion()) };
    sessionLog.open (logFolder, ("Live DAW " + version + " started on " + juce::SystemStats::getOperatingSystemName()).toStdString(),
                     logs::timeText (std::time (nullptr)));
    installCrashHandler (sessionLog, logFolder, version.toStdString());
    std::error_code ec;
    const auto now = std::filesystem::last_write_time (sessionLog.file(), ec);
    if (! ec)
        settings->setValue ("lastStartFileTime", juce::String (static_cast<juce::int64> (now.time_since_epoch().count())));
    settings->saveIfNeeded();
    if (! reports.empty())
    {
        logLine ("The last session crashed: " + juce::String (reports.front().filename().string()));
        juce::Timer::callAfterDelay (600, [safe = juce::Component::SafePointer<MainComponent> (this), report = reports.front()] {
            if (safe != nullptr)
                safe->offerCrashReport (report);
        });
    }
}

void MainComponent::offerCrashReport (const std::filesystem::path& report)
{
    juce::AlertWindow::showAsync (
        juce::MessageBoxOptions()
            .withIconType (juce::MessageBoxIconType::WarningIcon)
            .withTitle ("Live DAW crashed last time")
            .withMessage ("A crash report was saved:\n" + juce::String (report.string())
                          + "\n\nIt says what crashed and what led up to it. Attach it if you ask for help; nothing is sent anywhere.")
            .withButton ("Show the report", 1)
            .withButton ("OK", 0)
            .withAssociatedComponent (this),
        [report] (int result) {
            if (result == 1)
                juce::File (report.string()).revealToUser();
        });
}

// --- Make, Play and Setup (phase 21) --------------------------------------------------------------

void MainComponent::setPage (Page next)
{
    page = next;
    if (page != Page::setup)
        settings->setValue ("page", page == Page::play ? "play" : "make");
    if (page == Page::play && ! claudePanel->showMode())
    {
        showModeByPlay = true;
        claudePanel->setShowMode (true);
    }
    else if (page == Page::make && showModeByPlay)
    {
        showModeByPlay = false;
        claudePanel->setShowMode (false);
    }
    if (page == Page::play && take != nullptr)
        endTake (false);
    if (page == Page::play)
        whenSoundsKept ([this] { closeSynthEditors(); });  // nothing floats over the stage screen
    if (page == Page::setup)
        setupView.refresh();
    updatePageVisibility();
    resized();
    repaint();
    grabKeyboardFocus();
}

void MainComponent::updatePageVisibility()
{
    makeTab.setToggleState (page == Page::make, juce::dontSendNotification);
    playTab.setToggleState (page == Page::play, juce::dontSendNotification);
    setupTab.setToggleState (page == Page::setup, juce::dontSendNotification);
    claudeButton.setToggleState (claudeOpen(), juce::dontSendNotification);

    const bool make = page == Page::make, play = page == Page::play, setup = page == Page::setup;
    const auto show = [] (bool visible, std::initializer_list<juce::Component*> components) {
        for (auto* c : components)
            c->setVisible (visible);
    };
    show (make, { &songMenuButton, &addSoundButton, &sectionMenuButton, &recordButton, &tempoSlider, &tempoLabel, &metronomeButton, &undoButton,
                  &redoButton, &waitForBarToggle, &sectionStrip, &trackViewport, &effectsButton, &feelButton, &barViewLabel });
    show (play, { &stagePads, &stageLabel, &filterKnob, &filterLabel, &repeatButton, &throwButton, &nextSongButton, &setlistButton, &recordShowButton,
                  &switchAtBox, &followToggle });
    show (make || play, { &claudeButton, &gridButton, &orderButton });
    show (setup, { &setupView, &toneButton, &levelSlider, &levelLabel, &testNoteButton, &killHostButton, &freezeButton, &testSynthButton, &cueButton, &inputButton,
                   &clockButton, &statusLabel, &statsLabel, &pluginLabel, &songLabel, &monitorLabel });
    // Reached through menus and Setup's steps now.
    show (false, { &audioSettingsButton, &loadPluginButton, &matchButton, &samplesButton, &recreateButton, &learnButton, &newButton, &openButton, &saveButton,
                   &saveAsButton, &addAudioButton, &addSynthButton });
    for (auto& b : barViewButtons)
        b.setVisible (make);
    micButton.setVisible (play && inputsWanted() > 0);
    wordsView.setVisible (play && wordsShown);
    for (auto& b : stageMutes)
        b->setVisible (play);
    cancelQueuedButton.setVisible (make && store.hasPending());
    claudePanel->setVisible (claudeOpen());
}

bool MainComponent::lockedOnStage (const juce::String& what)
{
    if (page != Page::play)
        return false;
    note (what + " is locked on the Play screen");
    return true;
}

void MainComponent::showSongMenu()
{
    juce::PopupMenu menu;
    menu.addItem ("New song", [this] { whenSongSaved ([this] { newSong(); }); });
    menu.addItem ("Open...", [this] { whenSongSaved ([this] { openSong(); }); });
    menu.addItem ("Save", [this] { saveSong (false); });
    menu.addItem ("Save as...", [this] { saveSong (true); });
    menu.addSeparator();
    menu.addItem ("Recreate a recording...", [this] { openRecreate(); });
    menu.addSeparator();
    menu.addItem ("Setlist...", [this] { showSetlist(); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&songMenuButton));
}

void MainComponent::showAddSoundMenu()
{
    juce::PopupMenu menu;
    menu.addItem ("Find a sound (samples, Freesound, synth sounds)...", [this] { openSampleBrowser ({}); });
    menu.addItem ("An audio file or loop...", [this] { addAudioTrack(); });
    menu.addItem ("A synth part to play or draw", addSynthButton.isEnabled(), false, [this] { addSynthTrack(); });
    menu.addItem ("A synth sound like a recording...", [this] { matchButton.onClick(); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&addSoundButton));
}

void MainComponent::refreshHeader()
{
    // One light for "ready to play".
    juce::String health = "Audio OK";
    auto colour = style::good;
    const auto noPanic = controllerHub.devicesWithoutPanic();
    if (deviceManager.getCurrentAudioDevice() == nullptr)
        health = "No audio", colour = style::danger;
    else if (! noPanic.isEmpty())
        health = "No PANIC button", colour = style::waiting.darker (0.3f);
    healthButton.setButtonText (health);
    healthButton.setColour (juce::TextButton::buttonColourId, colour);
    healthButton.setTooltip (noPanic.isEmpty() ? juce::String ("Opens Setup") : "No PANIC set up on " + noPanic.joinIntoString (", ") + ". Opens Setup");

    const auto& song = store.present();
    const int playing = playingIndex (song), launched = findSection (song, engine.launchedSectionKey());
    const auto nameOf = [&song] (int i) { return i < 0 ? juce::String() : juce::String (song.sections[static_cast<std::size_t> (i)].name); };
    juce::String position = "Stopped";
    if (take != nullptr)
        position = engine.isCountingIn() || ! takeSawPlaying ? juce::String ("Count-in") : "Recording: " + juce::String (take->recorded()) + (take->recorded() == 1 ? " note" : " notes");
    else if (engine.isPlaying())
        position = nameOf (playing) + "  " + juce::String (std::max (1, engine.sectionBar())) + "." + juce::String (static_cast<int> (engine.beatInBar()) + 1);
    positionLabel.setText (position, juce::dontSendNotification);

    if (page == Page::play)
    {
        const bool any = std::any_of (song.sections.begin(), song.sections.end(), [] (const commands::Section& s) { return ! s.words.empty(); });
        if (any != wordsShown)
        {
            wordsShown = any;
            wordsView.setVisible (any);
            resized();
        }
        if (any && playing >= 0)
            wordsView.show (juce::String::fromUTF8 (song.sections[static_cast<std::size_t> (playing)].words.c_str()));
        juce::String stage = nameOf (playing);
        if (! engine.isPlaying())
            stage << "   ready";
        else if (playing >= 0)
            stage << "   " << std::max (1, engine.sectionBar()) << " / " << song.sections[static_cast<std::size_t> (playing)].bars;
        if (engine.isPlaying() && launched >= 0)
            stage << "      Next: " << nameOf (launched);
        stageLabel.setText (stage, juce::dontSendNotification);
        for (std::size_t i = 0; i < stageMutes.size() && i < song.tracks.size(); ++i)
        {
            stageMutes[i]->setButtonText (juce::String (song.tracks[i].name));
            stageMutes[i]->setToggleState (! song.tracks[i].mute, juce::dontSendNotification);
        }
    }
    cancelQueuedButton.setVisible (page == Page::make && store.hasPending());
}

std::vector<SetupView::Step> MainComponent::setupSteps()
{
    std::vector<SetupView::Step> steps;

    SetupView::Step audio { "Audio device", {}, false, "Audio settings...", [this] { openAudioSettings(); } };
    if (auto* device = deviceManager.getCurrentAudioDevice())
    {
        const int buffer = device->getCurrentBufferSizeSamples();
        audio.status = device->getTypeName() + ": " + device->getName() + ", " + juce::String (buffer) + " samples at "
                     + juce::String (device->getCurrentSampleRate() / 1000.0, 1) + " kHz.";
#if JUCE_WINDOWS
        const bool asio = device->getTypeName() == "ASIO";
        if (! asio)
            audio.status << " Use your interface's ASIO driver (or ASIO4ALL) for low latency.";
#else
        const bool asio = true;
#endif
        if (buffer > 128)
            audio.status << " Choose 128 samples or less for playing live.";
        audio.done = asio && buffer <= 128;
    }
    else
    {
        audio.status = "No audio device is open. Choose your interface, its ASIO driver on Windows, at 128 samples.";
    }
    steps.push_back (audio);

    SetupView::Step midi { "Controllers", {}, false, "Learn MIDI...", [this] { showLearnMenu(); } };
    const auto devices = controllerHub.describe();
    const auto noPanic = controllerHub.devicesWithoutPanic();
    if (devices.isEmpty())
        midi.status = "No MIDI inputs are enabled. Plug in your controllers and tick them under Audio settings... > MIDI inputs.";
    else
    {
        midi.status = devices.joinIntoString ("; ") + ".";
        if (! noPanic.isEmpty())
            midi.status << " No PANIC on " << noPanic.joinIntoString (", ") << ": Learn MIDI... > PANIC, then press the button to use.";
        midi.done = noPanic.isEmpty();
    }
    steps.push_back (midi);

    SetupView::Step samples { "Sample folders", {}, false, "Find a sound...", [this] { openSampleBrowser ({}); } };
    const auto folders = sampleFolders();
    samples.done = ! folders.isEmpty();
    samples.status = folders.isEmpty() ? juce::String ("No sample folders yet. In Find a sound, use My folders... to add yours: then you and Claude can search them.")
                                       : juce::String (folders.size()) + (folders.size() == 1 ? " folder: " : " folders: ") + folders.joinIntoString (", ");
    steps.push_back (samples);

    SetupView::Step extras { "Your synth", {}, false, "Load plugin...", [this] { choosePlugin(); } };
    const auto python = findPython (settings->getValue ("claudePython"), "sidecar");
    const auto plugin = settings->getValue ("pluginPath");
    extras.status = python.isEmpty() ? juce::String ("Python is missing, so Claude and Freesound can't run: install the app with its installer, which includes it. ")
                                     : juce::String();
    extras.status << (plugin.isEmpty() ? juce::String ("No plugin loaded: Load plugin... and choose Surge XT (free) or another instrument.")
                                        : "Plugin: " + juce::File (plugin).getFileNameWithoutExtension() + ".");
    extras.done = python.isNotEmpty() && plugin.isNotEmpty();
    steps.push_back (extras);
    return steps;
}

void MainComponent::logLine (const juce::String& line) { sessionLog.add (line.toStdString(), logs::timeText (std::time (nullptr))); }

void MainComponent::note (const juce::String& line)
{
    monitorLines.add (line);
    logLine (line);
}

void MainComponent::offerRecovery (commands::Autosave::Recovery recovery)
{
    const juce::String title (recovery.song.title);
    const juce::String when = recovery.savedAt.empty() ? juce::String() : " from " + juce::String (recovery.savedAt);
    const juce::String message = juce::String (recovery.crashed ? "Live DAW didn't close properly. " : "Live DAW was closed without saving. ")
                                 + "Recover the unsaved changes to \"" + title + "\"" + when + "?";
    recoveryQuestionOpen = true;
    auto shared = std::make_shared<commands::Autosave::Recovery> (std::move (recovery));
    juce::AlertWindow::showAsync (
        juce::MessageBoxOptions()
            .withIconType (juce::MessageBoxIconType::QuestionIcon)
            .withTitle ("Recover unsaved changes?")
            .withMessage (message)
            .withButton ("Recover", 1)
            .withButton ("Discard", 0)
            .withAssociatedComponent (this),
        [safe = juce::Component::SafePointer<MainComponent> (this), shared] (int result) {
            if (safe == nullptr)
                return;
            auto& self = *safe;
            self.recoveryQuestionOpen = false;
            if (result != 1)
            {
                self.autosave->discard();
                return;
            }
            // Opened as unsaved: the song file itself is untouched until Save. Clips are found
            // from the original song's folder.
            self.store.reset (shared->song);
            const juce::File source (juce::String (shared->sourceFile));
            self.songFile = shared->sourceFile.empty() || ! juce::File::isAbsolutePath (juce::String (shared->sourceFile)) ? juce::File() : source;
            self.savedVersion = std::numeric_limits<std::uint64_t>::max();  // unsaved
            self.note ("Recovered unsaved changes to \"" + juce::String (shared->song.title) + "\"");
            self.syncSong();
            self.refreshSongControls();
        });
}

void MainComponent::newSong()
{
    store.reset (commands::defaultSong());
    songFile = juce::File();
    savedVersion = store.version();
    settings->setValue ("songFile", juce::String());
    syncSong();
    refreshSongControls();
}

void MainComponent::openSong()
{
    chooser = std::make_unique<juce::FileChooser> ("Open a song", songFolder(), "*.json");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc) {
                              if (const auto file = fc.getResult(); file != juce::File())
                                  openSongFile (file);
                          });
}

namespace
{
std::filesystem::path pathOf (const juce::File& f) { return std::filesystem::path (f.getFullPathName().toStdString()); }
}

void MainComponent::openSongFile (const juce::File& file)
{
    const auto loaded = commands::loadSongFile (file.getFullPathName().toStdString());
    if (! loaded.song)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Couldn't open the song",
                                                juce::String (loaded.error));
        return;
    }
    store.reset (*loaded.song);
    songFile = file;
    savedVersion = store.version();
    settings->setValue ("songFile", file.getFullPathName());
    settings->setValue ("songFolder", file.getParentDirectory().getFullPathName());
    // Opened some other way than the setlist: find its place there, if it has one.
    if (setlistFile != juce::File()
        && (setlistPos < 0 || setlistPos >= static_cast<int> (setlist.songs.size())
            || juce::File (setlist::resolveEntry (pathOf (setlistFile.getParentDirectory()), setlist.songs[static_cast<std::size_t> (setlistPos)]).string()) != file))
    {
        setlistPos = -1;
        for (std::size_t i = 0; i < setlist.songs.size(); ++i)
            if (juce::File (setlist::resolveEntry (pathOf (setlistFile.getParentDirectory()), setlist.songs[i]).string()) == file)
            {
                setlistPos = static_cast<int> (i);
                break;
            }
        settings->setValue ("setlistPos", setlistPos);
        refreshSetlistControls();
    }
    settings->saveIfNeeded();
    syncSong();
    refreshSongControls();
}

// --- The setlist (docs/phase17a-setlist.md) ---------------------------------------------------

void MainComponent::showSetlist()
{
    if (setlistWindow == nullptr)
    {
        SetlistEditor::Callbacks c;
        c.newSetlist = [this] { newSetlist(); };
        c.openSetlist = [this] { openSetlist(); };
        c.addSongs = [this] { addSetlistSongs(); };
        c.changed = [this] (setlist::Setlist s) { changeSetlist (std::move (s)); };
        c.openSong = [this] (int index) { openSetlistSong (index); };
        setlistWindow = std::make_unique<SetlistWindow> (std::move (c));
    }
    refreshSetlistControls();
    setlistWindow->setVisible (true);
    setlistWindow->toFront (true);
}

void MainComponent::newSetlist()
{
    setlistChooser = std::make_unique<juce::FileChooser> ("New setlist", songFolder().getChildFile ("Show.livedaw-set"), "*.livedaw-set");
    setlistChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                     | juce::FileBrowserComponent::warnAboutOverwriting,
                                 [this] (const juce::FileChooser& fc) {
                                     auto file = fc.getResult();
                                     if (file == juce::File())
                                         return;
                                     file = file.withFileExtension ("livedaw-set");
                                     setlist::Setlist fresh;
                                     fresh.title = file.getFileNameWithoutExtension().toStdString();
                                     if (const auto error = setlist::saveSetlistFile (pathOf (file), fresh); ! error.empty())
                                     {
                                         juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Couldn't save the setlist",
                                                                                 juce::String (error));
                                         return;
                                     }
                                     openSetlistFile (file);
                                 });
}

void MainComponent::openSetlist()
{
    setlistChooser = std::make_unique<juce::FileChooser> ("Open a setlist", songFolder(), "*.livedaw-set");
    setlistChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                 [this] (const juce::FileChooser& fc) {
                                     if (const auto file = fc.getResult(); file != juce::File())
                                         openSetlistFile (file);
                                 });
}

void MainComponent::openSetlistFile (const juce::File& file)
{
    auto loaded = setlist::loadSetlistFile (pathOf (file));
    if (! loaded.setlist)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Couldn't open the setlist", juce::String (loaded.error));
        return;
    }
    setlist = std::move (*loaded.setlist);
    setlistFile = file;
    nextSongArmed = false;
    engine.stopAtSectionEnd (false);
    // The song open now, if it's on the list.
    setlistPos = -1;
    for (std::size_t i = 0; i < setlist.songs.size(); ++i)
        if (juce::File (setlist::resolveEntry (pathOf (file.getParentDirectory()), setlist.songs[i]).string()) == songFile)
        {
            setlistPos = static_cast<int> (i);
            break;
        }
    settings->setValue ("setlistFile", file.getFullPathName());
    settings->setValue ("setlistPos", setlistPos);
    settings->saveIfNeeded();
    refreshSetlistControls();
}

void MainComponent::addSetlistSongs()
{
    if (setlistFile == juce::File())
        return;
    setlistChooser = std::make_unique<juce::FileChooser> ("Add songs to the setlist", songFolder(), "*.json");
    setlistChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                     | juce::FileBrowserComponent::canSelectMultipleItems,
                                 [this] (const juce::FileChooser& fc) {
                                     auto changed = setlist;
                                     for (const auto& f : fc.getResults())
                                         if (changed.songs.size() < setlist::maxSongs)
                                             changed = setlist::added (std::move (changed),
                                                                       setlist::relativeEntry (pathOf (setlistFile.getParentDirectory()), pathOf (f)));
                                     changeSetlist (std::move (changed));
                                 });
}

void MainComponent::changeSetlist (setlist::Setlist changed)
{
    if (setlistFile == juce::File() || changed == setlist)
        return;
    // Keep the open song's place across moves and removals.
    const auto openEntry = setlistPos >= 0 && setlistPos < static_cast<int> (setlist.songs.size())
                             ? std::optional<std::string> (setlist.songs[static_cast<std::size_t> (setlistPos)])
                             : std::nullopt;
    if (const auto error = setlist::saveSetlistFile (pathOf (setlistFile), changed); ! error.empty())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Couldn't save the setlist", juce::String (error));
        return;
    }
    setlist = std::move (changed);
    setlistPos = -1;
    if (openEntry)
        for (std::size_t i = 0; i < setlist.songs.size(); ++i)
            if (setlist.songs[i] == *openEntry)
            {
                setlistPos = static_cast<int> (i);
                break;
            }
    settings->setValue ("setlistPos", setlistPos);
    prefetchedPath.clear();
    refreshSetlistControls();
}

void MainComponent::whenSongSaved (std::function<void()> next)
{
    if (std::any_of (editing.begin(), editing.end(), [] (const SynthEditing& e) { return e.open; }))
    {
        whenSoundsKept ([this, next = std::move (next)] {
            closeSynthEditors();
            whenSongSaved (next);
        });
        return;
    }
    if (store.version() == savedVersion)
    {
        next();
        return;
    }
    if (askingAboutUnsaved)
        return;
    askingAboutUnsaved = true;
    auto options = juce::MessageBoxOptions()
                       .withIconType (juce::MessageBoxIconType::QuestionIcon)
                       .withTitle ("Save the changes to this song?")
                       .withMessage ("\"" + juce::String (store.present().title) + "\" has unsaved changes.")
                       .withButton ("Save", 1)
                       .withButton ("Discard", 2)
                       .withButton ("Cancel", 0);
    juce::AlertWindow::showAsync (options, [this, next = std::move (next)] (int result) {
        askingAboutUnsaved = false;
        if (result == 0)
            return;  // Cancel
        if (result == 1)
        {
            if (songFile == juce::File())
            {
                saveSong (true);  // a new song: choose where; the next song waits for another press
                return;
            }
            writeSong (songFile);
            if (store.version() != savedVersion)
                return;  // couldn't save: the error is showing
        }
        next();
    });
}

void MainComponent::openSetlistSong (int index)
{
    if (index < 0 || index >= static_cast<int> (setlist.songs.size()))
        return;
    whenSongSaved ([this, index] {
        const auto file = juce::File (setlist::resolveEntry (pathOf (setlistFile.getParentDirectory()), setlist.songs[static_cast<std::size_t> (index)]).string());
        if (! file.existsAsFile())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Couldn't open the song",
                                                    file.getFullPathName() + " isn't there any more. Remove it from the setlist, or put it back.");
            return;
        }
        if (take != nullptr)
            endTake (false);
        engine.stop();
        nextSongArmed = false;
        engine.stopAtSectionEnd (false);
        openSongFile (file);
        if (songFile == file)
        {
            setlistPos = index;
            settings->setValue ("setlistPos", setlistPos);
            settings->saveIfNeeded();
        }
        refreshSetlistControls();
    });
}

void MainComponent::nextSong()
{
    const int next = setlistPos + 1;
    if (setlistFile == juce::File() || next >= static_cast<int> (setlist.songs.size()))
        return;
    if (! engine.isPlaying())
    {
        openSetlistSong (next);
        return;
    }
    if (nextSongArmed)  // pressed again: call it off
    {
        nextSongArmed = false;
        engine.stopAtSectionEnd (false);
        refreshSetlistControls();
        return;
    }
    // Ask about unsaved changes now, while the song plays, not when the section ends.
    whenSongSaved ([this] {
        if (! engine.isPlaying())
        {
            openSetlistSong (setlistPos + 1);
            return;
        }
        nextSongArmed = true;
        sectionEndStopsSeen = engine.sectionEndStops();
        engine.stopAtSectionEnd (true);
        refreshSetlistControls();
    });
}

void MainComponent::tickSetlist()
{
    if (nextSongArmed && ! engine.isPlaying())
    {
        nextSongArmed = false;
        if (engine.sectionEndStops() != sectionEndStopsSeen)
            openSetlistSong (setlistPos + 1);  // already saved or discarded when armed
        refreshSetlistControls();            // a manual Stop calls it off
    }
    // Decode the next song's audio while this one plays, so it's ready when it opens.
    const int next = setlistPos + 1;
    juce::String nextPath;
    if (setlistFile != juce::File() && next < static_cast<int> (setlist.songs.size()))
        nextPath = juce::String (setlist::resolveEntry (pathOf (setlistFile.getParentDirectory()), setlist.songs[static_cast<std::size_t> (next)]).string());
    if (nextPath != prefetchedPath)
    {
        prefetchedPath = nextPath;
        if (nextPath.isNotEmpty())
            if (const auto loaded = commands::loadSongFile (nextPath.toStdString()); loaded.song)
                clipLoader.prefetch (pathOf (juce::File (nextPath).getParentDirectory()), songMediaFiles (*loaded.song));
    }
    if (setlistWindow != nullptr && setlistWindow->isVisible())
        setlistWindow->editor().show (setlist, setlistFile.getFileName(), setlistPos);
}

void MainComponent::refreshSetlistControls()
{
    const int next = setlistPos + 1;
    const bool hasNext = setlistFile != juce::File() && next < static_cast<int> (setlist.songs.size());
    nextSongButton.setEnabled (hasNext);
    juce::String text;
    if (setlistFile == juce::File())
        text = "Next song  (no setlist)";
    else if (! hasNext)
        text = "Next song  (end of setlist)";
    else if (nextSongArmed)
        text = "Next song: after this section";
    else
        text = "Next song: " + juce::String (setlist::displayName (setlist.songs[static_cast<std::size_t> (next)]));
    nextSongButton.setButtonText (text);
    nextSongButton.setColour (juce::TextButton::buttonColourId, nextSongArmed ? juce::Colour (0xffe8a33d) : getLookAndFeel().findColour (juce::TextButton::buttonColourId));
    nextSongButton.setColour (juce::TextButton::textColourOffId, nextSongArmed ? juce::Colours::black : juce::Colours::white);
    if (setlistWindow != nullptr)
        setlistWindow->editor().show (setlist, setlistFile.getFileName(), setlistPos);
}

// --- Performance macros and MIDI clock (docs/phase17c-clock-and-macros.md) ---------------------

void MainComponent::showRepeatMenu()
{
    juce::PopupMenu menu;
    menu.addSectionHeader ("Repeat length");
    const int now = engine.repeatLengthNow();
    for (const auto& [name, v] : { std::pair { "1/4", 8 }, { "1/8", 4 }, { "1/16", 2 }, { "1/32", 1 } })
        menu.addItem (name, true, now == v, [this, v = v] {
            engine.setRepeatLength (v);
            settings->setValue ("repeatLength", v);
            settings->saveIfNeeded();
        });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (repeatButton));
}

void MainComponent::showClockMenu()
{
    const auto current = settings->getValue ("clockOutput");
    juce::PopupMenu menu;
    menu.addSectionHeader ("MIDI clock out");
    menu.addItem ("Off", true, current.isEmpty(), [this] { openClockOutput ({}); });
    const auto devices = juce::MidiOutput::getAvailableDevices();
    if (devices.isEmpty())
        menu.addItem ("(no MIDI outputs found)", false, false, [] {});
    for (const auto& d : devices)
        menu.addItem (d.name, true, d.identifier == current, [this, id = d.identifier] { openClockOutput (id); });
    menu.addSeparator();
    menu.addItem ("24 clocks a beat at the song's tempo, Start on bar 1, Stop on stop; delayed to match what's heard.", false, false, [] {});
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (clockButton));
}

void MainComponent::openClockOutput (const juce::String& identifier)
{
    engine.setClockOut (false);
    clockSender->stop();
    clockOutput.reset();
    {
        Engine::ClockEvent stale;
        while (engine.popClockEvent (stale)) {}
    }
    settings->setValue ("clockOutput", identifier);
    settings->saveIfNeeded();
    if (identifier.isEmpty())
    {
        clockButton.setButtonText ("Clock: off");
        return;
    }
    juce::String name = identifier;
    for (const auto& d : juce::MidiOutput::getAvailableDevices())
        if (d.identifier == identifier)
            name = d.name;
    clockOutput = juce::MidiOutput::openDevice (identifier);
    if (clockOutput == nullptr)
    {
        clockButton.setButtonText ("Clock: " + name + " (not found)");
        return;
    }
    clockSender->start();
    engine.setClockOut (true);
    clockButton.setButtonText ("Clock: " + name);
}

void MainComponent::tickMacros()
{
    repeatButton.setButtonText ([this] {
        switch (engine.repeatLengthNow())
        {
            case 8: return "Repeat 1/4";
            case 2: return "Repeat 1/16";
            case 1: return "Repeat 1/32";
            default: return "Repeat 1/8";
        }
    }());
    repeatButton.showOn (engine.beatRepeatHeld());
    throwButton.showOn (engine.echoThrowing());
    // The clock goes out when the audience hears its beat: after the interface's output latency.
    if (auto* device = deviceManager.getCurrentAudioDevice(); device != nullptr && device->getCurrentSampleRate() > 0.0)
    {
        const double samples = device->getOutputLatencyInSamples() + device->getCurrentBufferSizeSamples();
        clockSender->setDelayNanos (static_cast<std::int64_t> (samples / device->getCurrentSampleRate() * 1.0e9));
    }
}

// --- The cue output and recording the show (docs/phase17b-cue-and-recording.md) -----------------

void MainComponent::showInputMenu()
{
    // The input side can be another device than the output (Windows' own drivers), or the same one (ASIO).
    juce::StringArray names;
    if (auto* device = deviceManager.getCurrentAudioDevice())
        names = device->getInputChannelNames();
    const int first = settings->getIntValue ("inputFirst", 0), count = inputsWanted();
    juce::PopupMenu menu;
    menu.addSectionHeader ("Microphone or instrument");
    menu.addItem ("Off", true, count == 0, [this] { openInput (0, 0); });
    for (int i = 0; i < std::clamp (names.size(), 1, 16); ++i)
        menu.addItem ("Input " + juce::String (i + 1) + (i < names.size() ? "  (" + names[i] + ")" : juce::String()), true, count == 1 && first == i, [this, i] { openInput (i, 1); });
    juce::PopupMenu pairs;
    for (int i = 0; i + 1 < std::min (names.size(), 16); i += 2)
        pairs.addItem ("Inputs " + juce::String (i + 1) + "+" + juce::String (i + 2), true, count == 2 && first == i, [this, i] { openInput (i, 2); });
    if (pairs.getNumItems() > 0)
        menu.addSubMenu ("Stereo, such as a keyboard", pairs);
    menu.addSeparator();
    const auto levels = [&] (const char* title, const char* key, double fallback, std::initializer_list<std::pair<const char*, double>> values) {
        juce::PopupMenu sub;
        const double now = settings->getDoubleValue (key, fallback);
        for (const auto& [name, v] : values)
            sub.addItem (name, true, std::abs (now - v) < 0.01, [this, key, v = v] {
                settings->setValue (key, v);
                applyInput();
            });
        menu.addSubMenu (title, sub, count > 0);
    };
    levels ("Level", "inputLevel", 1.0, { { "-12 dB", 0.25 }, { "-6 dB", 0.5 }, { "As it comes in", 1.0 }, { "+6 dB", 2.0 } });
    levels ("Reverb", "inputReverb", 0.2, { { "None", 0.0 }, { "A little", 0.2 }, { "Medium", 0.4 }, { "A lot", 0.7 } });
    menu.addSeparator();
    menu.addItem ("Switch it on with the Mic button on the Play screen. Use headphones or face the speakers away.", false, false, [] {});
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (inputButton));
}

void MainComponent::openInput (int first, int channels)
{
    setMicOn (false);
    auto setup = deviceManager.getAudioDeviceSetup();
    setup.useDefaultInputChannels = false;
    setup.inputChannels.clear();
    if (channels > 0)
    {
        setup.inputChannels.setRange (first, channels, true);
        if (auto* type = deviceManager.getCurrentDeviceTypeObject(); type != nullptr && setup.inputDeviceName.isEmpty())
            setup.inputDeviceName = type->hasSeparateInputsAndOutputs() ? type->getDeviceNames (true)[type->getDefaultDeviceIndex (true)] : setup.outputDeviceName;
    }
    settings->setValue ("inputFirst", first);
    settings->setValue ("inputCount", channels);
    auto error = deviceManager.setAudioDeviceSetup (setup, true);
    auto* device = deviceManager.getCurrentAudioDevice();
    if (error.isEmpty() && channels > 0 && (device == nullptr || device->getActiveInputChannels().countNumberOfSetBits() < channels))
        error = "The audio device has no such input.";
    if (error.isNotEmpty() && channels > 0)
    {
        openInput (0, 0);  // the show's output matters more than the input
        tellUser ("Couldn't open that input", error);
        return;
    }
    saveAudioSettings();
    applyInput();
}

void MainComponent::applyInput()
{
    engine.setInput (static_cast<float> (settings->getDoubleValue ("inputLevel", 1.0)), static_cast<float> (settings->getDoubleValue ("inputReverb", 0.2)));
    const int first = settings->getIntValue ("inputFirst", 0) + 1, count = inputsWanted();
    inputButton.setButtonText (count == 0 ? juce::String ("Input: off") : "Input: " + juce::String (first) + (count > 1 ? "+" + juce::String (first + 1) : juce::String()));
    updatePageVisibility();
    resized();
}

void MainComponent::setMicOn (bool on)
{
    engine.setInputOn (on && inputsWanted() > 0);
    micButton.setToggleState (engine.isInputOn(), juce::dontSendNotification);
    micButton.setButtonText (engine.isInputOn() ? "Mic ON" : "Mic off");
}

void MainComponent::showCueMenu()
{
    const int outputs = [this] {
        if (auto* device = deviceManager.getCurrentAudioDevice())
            return device->getOutputChannelNames().size();
        return 0;
    }();
    const int cue = settings->getIntValue ("cueChannel", -1);
    const float song = static_cast<float> (settings->getDoubleValue ("cueSong", 0.5));
    const float click = static_cast<float> (settings->getDoubleValue ("cueClick", 1.0));

    juce::PopupMenu menu;
    menu.addSectionHeader ("Cue output (in-ear monitors)");
    menu.addItem ("Off: the click on the main outputs", true, cue < 0, [this] { setCueOutput (-1); });
    for (int first = 2; first + 1 < std::max (outputs, 8); first += 2)
    {
        const bool has = first + 1 < outputs;
        menu.addItem ("Outputs " + juce::String (first + 1) + "+" + juce::String (first + 2) + (has ? juce::String() : juce::String ("  (not on this interface)")),
                      has, cue == first, [this, first] { setCueOutput (first); });
    }
    menu.addSeparator();
    juce::PopupMenu songLevels;
    for (const auto& [name, v] : { std::pair { "Off", 0.0 }, { "25%", 0.25 }, { "50%", 0.5 }, { "75%", 0.75 }, { "Full", 1.0 } })
        songLevels.addItem (name, true, std::abs (song - static_cast<float> (v)) < 0.01f, [this, v = v] {
            settings->setValue ("cueSong", v);
            applyCue();
        });
    menu.addSubMenu ("Song in the cue", songLevels, cue >= 0);
    juce::PopupMenu clickLevels;
    for (const auto& [name, v] : { std::pair { "Quiet", 0.5 }, { "Normal", 1.0 }, { "Loud", 2.0 } })
        clickLevels.addItem (name, true, std::abs (click - static_cast<float> (v)) < 0.01f, [this, v = v] {
            settings->setValue ("cueClick", v);
            applyCue();
        });
    menu.addSubMenu ("Click in the cue", clickLevels, cue >= 0);
    menu.addSeparator();
    menu.addItem ("The click plays when the metronome is on and in the count-in. With a cue it plays there only.", false, false, [] {});
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (cueButton));
}

void MainComponent::setCueOutput (int firstChannel)
{
    settings->setValue ("cueChannel", firstChannel);
    if (firstChannel >= 2)
        if (auto* device = deviceManager.getCurrentAudioDevice(); device != nullptr && firstChannel + 1 < device->getOutputChannelNames().size())
        {
            // Make sure the interface sends audio to the pair (and the ones before it, which carry the main mix).
            auto setup = deviceManager.getAudioDeviceSetup();
            if (setup.outputChannels.countNumberOfSetBits() < firstChannel + 2 || ! setup.outputChannels[firstChannel + 1])
            {
                setup.useDefaultOutputChannels = false;
                setup.outputChannels.setRange (0, firstChannel + 2, true);
                if (const auto error = deviceManager.setAudioDeviceSetup (setup, true); error.isNotEmpty())
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Couldn't turn on the cue outputs", error);
                saveAudioSettings();
            }
        }
    applyCue();
}

void MainComponent::applyCue()
{
    const int cue = settings->getIntValue ("cueChannel", -1);
    engine.setCue (cue, static_cast<float> (settings->getDoubleValue ("cueSong", 0.5)), static_cast<float> (settings->getDoubleValue ("cueClick", 1.0)));
    settings->saveIfNeeded();
    cueButton.setButtonText (cue < 0 ? juce::String ("Cue: off") : "Cue: outputs " + juce::String (cue + 1) + "+" + juce::String (cue + 2));
}

juce::File MainComponent::recordingsFolder() const
{
    const juce::File chosen (settings->getValue ("recordingsFolder"));
    if (chosen.getFullPathName().isNotEmpty())
        return chosen;
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Live DAW recordings");
}

void MainComponent::showRecordingMenu()
{
    juce::PopupMenu menu;
    menu.addItem ("Recordings go to: " + recordingsFolder().getFullPathName(), false, false, [] {});
    menu.addItem ("Change the recordings folder...", ! showRecordingWanted, false, [this] {
        setlistChooser = std::make_unique<juce::FileChooser> ("Where show recordings go", recordingsFolder());
        setlistChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                     [this] (const juce::FileChooser& fc) {
                                         if (const auto f = fc.getResult(); f != juce::File())
                                         {
                                             settings->setValue ("recordingsFolder", f.getFullPathName());
                                             settings->saveIfNeeded();
                                         }
                                     });
    });
    menu.addItem ("Show the recordings folder", true, false, [this] {
        recordingsFolder().createDirectory();
        recordingsFolder().startAsProcess();
    });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (recordShowButton));
}

void MainComponent::toggleShowRecording()
{
    if (showRecordingWanted)
    {
        showRecordingWanted = false;
        showRecorder.stop();
        tickShowRecording();
        return;
    }
    auto* device = deviceManager.getCurrentAudioDevice();
    const double rate = device != nullptr ? device->getCurrentSampleRate() : 0.0;
    const auto title = setlistFile != juce::File() ? juce::String (setlist.title) : juce::String (store.present().title);
    const auto name = juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S ") + juce::File::createLegalFileName (title.substring (0, 60)) + ".wav";
    const auto file = recordingsFolder().getChildFile (name);
    if (const auto error = showRecorder.start (std::filesystem::path (file.getFullPathName().toStdString()), rate); ! error.empty())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Couldn't start recording", juce::String (error));
        return;
    }
    showRecordingWanted = true;
    showRecordingError.clear();
    tickShowRecording();
}

void MainComponent::tickShowRecording()
{
    const auto s = showRecorder.status();
    if (showRecordingWanted && ! s.recording)
    {
        // Stopped by itself: a write error (disk full, folder gone).
        showRecordingWanted = false;
        if (! s.error.empty() && s.error != showRecordingError)
        {
            showRecordingError = s.error;
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "The show recording stopped", juce::String (s.error));
        }
    }
    if (showRecordingWanted)
        if (auto* device = deviceManager.getCurrentAudioDevice(); device != nullptr && device->isPlaying()
            && std::abs (device->getCurrentSampleRate() - s.sampleRate) > 0.5)
        {
            // The interface's rate changed: one file can't hold two rates, so carry on in a new one.
            showRecordingWanted = false;
            showRecorder.stop();
            toggleShowRecording();
            return;
        }
    const auto seconds = s.sampleRate > 0.0 ? static_cast<int> (static_cast<double> (s.frames) / s.sampleRate) : 0;
    const auto clock = juce::String (seconds / 3600) + ":" + juce::String ((seconds / 60) % 60).paddedLeft ('0', 2) + ":"
                     + juce::String (seconds % 60).paddedLeft ('0', 2);
    recordShowButton.setButtonText (showRecordingWanted ? "REC " + clock : juce::String ("Record show"));
    recordShowButton.setColour (juce::TextButton::buttonColourId,
                                showRecordingWanted ? juce::Colour (0xffc0392b) : getLookAndFeel().findColour (juce::TextButton::buttonColourId));
}

void MainComponent::saveSong (bool chooseFile)
{
    if (! chooseFile && songFile != juce::File())
    {
        whenSoundsKept ([this] { writeSong (songFile); });  // what an open synth window has changed goes in too
        return;
    }
    const auto suggested = songFolder().getChildFile (juce::File::createLegalFileName (juce::String (store.present().title)) + ".json");
    chooser = std::make_unique<juce::FileChooser> ("Save the song", suggested, "*.json");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this] (const juce::FileChooser& fc) {
                              if (auto file = fc.getResult(); file != juce::File())
                                  whenSoundsKept ([this, file] { writeSong (file.withFileExtension ("json")); });
                          });
}

void MainComponent::writeSong (const juce::File& file)
{
    if (const auto error = commands::saveSongFile (file.getFullPathName().toStdString(), store.present()); ! error.empty())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Couldn't save the song", juce::String (error));
        return;
    }
    if (songFile != juce::File() && file.getParentDirectory() != songFile.getParentDirectory())
        copyClipsTo (file.getParentDirectory());
    songFile = file;
    savedVersion = store.version();
    settings->setValue ("songFile", file.getFullPathName());
    settings->setValue ("songFolder", file.getParentDirectory().getFullPathName());
    settings->saveIfNeeded();
    refreshSongControls();
}

// --- Audio clips --------------------------------------------------------------------------------

void MainComponent::updateWantedClips()
{
    // Load what's playing and what's queued for the next bar, so a queued clip is ready in time.
    auto files = songMediaFiles (store.present());
    for (auto& f : songMediaFiles (store.projected()))
        if (std::find (files.begin(), files.end(), f) == files.end())
            files.push_back (std::move (f));
    const auto folder = songFile == juce::File() ? std::filesystem::path()
                                                 : std::filesystem::path (songFile.getParentDirectory().getFullPathName().toStdString());
    clipLoader.want (folder, files);
}

std::vector<std::string> MainComponent::songMediaFiles (const commands::Song& song)
{
    std::vector<std::string> files;
    for (const auto& t : song.tracks)
        for (const auto& p : t.parts)  // every section's, so launching one needs no loading
            for (const auto& c : p.clips)
            {
                const auto render = commands::clipRender (c, song);
                const auto key = clipRenderKey (c.file, render.speed, render.semitones);
                if (std::find (files.begin(), files.end(), key) == files.end())
                    files.push_back (key);
            }
    for (const auto& t : song.tracks)  // drum samples load the same way
        if (! t.sample.empty() && std::find (files.begin(), files.end(), t.sample) == files.end())
            files.push_back (t.sample);
    return files;
}

void MainComponent::sendClipBank()
{
    if (auto* device = deviceManager.getCurrentAudioDevice())
        clipLoader.setSampleRate (device->getCurrentSampleRate());
    if (clipLoader.poll())
        bankUnsent = true;
    if (bankUnsent)
        bankUnsent = engine.clipBanks().publishNow (clipLoader.bank()) == 0;  // queue full: retry next tick
    engine.clipBanks().collect();
}

TrackRow::ClipState MainComponent::clipStateFor (const commands::Clip& clip) const
{
    const auto render = commands::clipRender (clip, store.projected());
    const auto status = clipLoader.status (clipRenderKey (clip.file, render.speed, render.semitones));
    if (! status)
        return {};
    switch (status->state)
    {
        case ClipLoader::State::loading: return { TrackRow::ClipState::Kind::loading, {} };
        case ClipLoader::State::failed:  return { TrackRow::ClipState::Kind::failed, juce::String (status->error) };
        case ClipLoader::State::ready:
            return { TrackRow::ClipState::Kind::ready, juce::String (static_cast<double> (status->bytes) / 1.0e6, 1) + " MB in memory", status->seconds * render.speed };
    }
    return {};
}

std::string MainComponent::importAudio (const juce::File& file, juce::String& error)
{
    return importInto (file, "audio", error);
}

std::string MainComponent::importInto (const juce::File& file, const juce::String& subfolder, juce::String& error)
{
    // Clip and sample files live in the song's folder; files from elsewhere are copied in.
    const auto folder = songFile.getParentDirectory();
    auto target = file;
    if (! file.isAChildOf (folder))
    {
        target = folder.getChildFile (subfolder).getChildFile (file.getFileName());
        if (target.existsAsFile() && target.getSize() != file.getSize())
            target = target.getNonexistentSibling();
        if (! target.existsAsFile())
        {
            target.getParentDirectory().createDirectory();
            if (! file.copyFileTo (target))
            {
                error = "Couldn't copy " + file.getFileName() + " into " + target.getParentDirectory().getFullPathName();
                return {};
            }
        }
    }
    const auto relative = target.getRelativePathFrom (folder).replaceCharacter ('\\', '/').toStdString();
    if (! commands::isSafeClipPath (relative))
    {
        error = "Can't use \"" + juce::String (relative) + "\" as a clip path";
        return {};
    }
    return relative;
}

void MainComponent::chooseAudio (std::function<void (const std::string&)> then)
{
    if (songFile == juce::File())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Save the song first",
                                                "Audio files are kept next to the song file, so the song needs a folder. Save it, then add audio.");
        return;
    }
    chooser = std::make_unique<juce::FileChooser> ("Choose an audio file", songFile.getParentDirectory(), "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this, then = std::move (then)] (const juce::FileChooser& fc) {
                              const auto file = fc.getResult();
                              if (file == juce::File())
                                  return;
                              juce::String error;
                              const auto relative = importAudio (file, error);
                              if (relative.empty())
                                  juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Couldn't add the audio", error);
                              else
                                  then (relative);
                          });
}

void MainComponent::addAudioTrack()
{
    chooseAudio ([this] (const std::string& relative) {
        commands::Track t;
        t.type = commands::TrackType::audio;
        t.name = juce::File::createFileWithoutCheckingPath (relative).getFileNameWithoutExtension().toStdString();
        const auto projected = store.projected();
        t.id = commands::uniqueTrackId (projected, t.name);
        t.volume = 0.8f;
        t.parts.assign (projected.sections.size(), commands::Part {});
        t.parts[static_cast<std::size_t> (editIndex (projected))].clips = { { relative, 1, 0 } };
        edit (commands::AddTrack { t }, "Add audio track " + juce::String (t.name));
    });
}

void MainComponent::addSynthTrack()
{
    const auto projected = store.projected();
    const auto count = static_cast<int> (projected.synthTracks().size());
    if (count >= commands::maxSynthTracks)
        return;
    commands::Track t;
    t.type = commands::TrackType::synth;
    t.name = count == 0 ? "Synth" : "Synth " + std::to_string (count + 1);
    t.id = commands::uniqueTrackId (projected, "synth");
    t.volume = 0.8f;
    edit (commands::AddTrack { t }, "Add synth track " + juce::String (t.name), std::nullopt);
    selectKeysTrack (t.id);  // the keys play the new track
    openNotes (t.id);
}

void MainComponent::openNotes (const std::string& trackId)
{
    if (noteWindow == nullptr)
        noteWindow = std::make_unique<NoteEditorWindow> (
            [this] (const commands::Command& c, const juce::String& label, const std::optional<std::string>& key) { edit (c, label, key); });
    noteTrackId = trackId;
    selectKeysTrack (trackId);  // editing a synth track's notes: the keys play it too
    noteWindow->setVisible (true);
    refreshNoteEditor (store.projected());
    noteWindow->toFront (true);
}

void MainComponent::refreshNoteEditor (const commands::Song& projected)
{
    if (noteWindow == nullptr || ! noteWindow->isVisible())
        return;
    const auto* track = projected.findTrack (noteTrackId);
    if (track == nullptr || track->type != commands::TrackType::synth)
    {
        noteWindow->setVisible (false);  // the track was removed (or undone away)
        return;
    }
    const int shown = editIndex (projected);
    const auto& section = projected.sections[static_cast<std::size_t> (shown)];
    noteTrackBars = std::max (1, track->parts[static_cast<std::size_t> (shown)].bars);
    noteWindow->setName (juce::String (track->name) + " notes" + (projected.sections.size() > 1 ? " - " + juce::String (section.name) : juce::String()));
    noteWindow->editor().show (*track, section, shown);
}

void MainComponent::addClip (const std::string& trackId, int bar)
{
    chooseAudio ([this, trackId, bar] (const std::string& relative) {
        const auto projected = store.projected();
        const auto* track = projected.findTrack (trackId);
        if (track == nullptr)
            return;
        const int shown = editIndex (projected);
        auto clips = track->parts[static_cast<std::size_t> (shown)].clips;
        clips.push_back ({ relative, bar, 0 });
        edit (commands::SetClips { trackId, clips, projected.sections[static_cast<std::size_t> (shown)].id },
              juce::String (track->name) + " clip " + juce::String (relative) + " at bar " + juce::String (bar));
    });
}

void MainComponent::copyClipsTo (const juce::File& newFolder)
{
    // Save As to another folder: take the song's audio and sounds along, so it still plays from there.
    const auto oldFolder = songFile.getParentDirectory();
    const auto& song = store.present();
    std::vector<std::string> files { song.synthSound };
    for (const auto& t : song.tracks)
    {
        files.push_back (t.sample);
        files.push_back (t.sound);
        for (const auto& p : t.parts)
            for (const auto& c : p.clips)
                files.push_back (c.file);
    }
    for (const auto& file : files)
    {
        if (file.empty())
            continue;
        const auto from = oldFolder.getChildFile (juce::String::fromUTF8 (file.c_str()));
        const auto to = newFolder.getChildFile (juce::String::fromUTF8 (file.c_str()));
        if (from.existsAsFile() && ! to.exists())
        {
            to.getParentDirectory().createDirectory();
            from.copyFileTo (to);
        }
    }
}

void MainComponent::togglePlay()
{
    if (engine.isPlaying())
        engine.stop();
    else
        engine.play();
}

void MainComponent::watchAudioDevice()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (now - deviceWatchAt < 100.0)
        return;
    deviceWatchAt = now;

    // A device is wanted if one is saved, and the user isn't changing it right now.
    bool saved = false;
    if (auto xml = settings->getXmlValue ("audioDevice"))
        saved = xml->getStringAttribute ("audioOutputDeviceName").isNotEmpty();
    auto* device = deviceManager.getCurrentAudioDevice();
    DeviceWatch::Input in;
    in.nowMs = now;
    in.deviceWanted = saved && audioSettingsWindow == nullptr;
    in.deviceOpen = device != nullptr && device->isPlaying();
    in.blocks = engine.stats().blocks;
    in.driverError = audioHost.takeDriverError();
    const auto actions = deviceWatch.update (in);

    if (actions.stopTransport)
    {
        endTake (false);  // a recording take ends with what it has
        engine.releaseAll();
        note ("Audio interface lost: stopped, reconnecting");
    }
    if (actions.tryReopen)
        reopenAudioDevice();

    const auto state = deviceWatch.state();
    if (const bool offer = deviceWatch.offerPlanB (now); offer != otherDeviceButton.isVisible())
    {
        otherDeviceButton.setVisible (offer);
        if (offer)
            otherDeviceButton.toFront (false);  // over the status panels' bottom edge
    }
    if (state != deviceStateShown || state == DeviceWatch::State::lost)
    {
        if (state == DeviceWatch::State::back && deviceStateShown == DeviceWatch::State::lost)
        {
            note ("Audio back after " + juce::String (deviceWatch.lastOutageMs() / 1000.0, 1) + " s");
            refreshStatus();
        }
        deviceStateShown = state;
        repaint();  // the banner
    }
}

bool MainComponent::reopenAudioDevice()
{
    auto xml = settings->getXmlValue ("audioDevice");
    if (xml == nullptr)
        return false;
    // The device may have left the driver's list and come back: look again first.
    const auto typeName = xml->getStringAttribute ("deviceType");
    for (auto* type : deviceManager.getAvailableDeviceTypes())
        if (type->getTypeName() == typeName)
            type->scanForDevices();
    const auto error = deviceManager.initialise (inputsWanted(), 2, xml.get(), false);
    auto* device = deviceManager.getCurrentAudioDevice();
    return error.isEmpty() && device != nullptr && device->isPlaying();
}

void MainComponent::toggleRecord()
{
    if (take != nullptr)
        endTake (false);
    else
        startTake();
}

void MainComponent::startTake()
{
    store.beginTake();
    auto projected = store.projected();
    keysCopy (projected);  // a take records into the synth track the keys play
    const auto* track = projected.findTrack (keysTrackId);
    if (track == nullptr)
    {
        commands::Track t;
        t.type = commands::TrackType::synth;
        t.name = "Synth";
        t.id = commands::uniqueTrackId (projected, "synth");
        t.volume = 0.8f;
        store.dispatchInTake (commands::AddTrack { t }, "Record take (0 notes)");
        syncSong();
        projected = store.projected();
        track = projected.synthTrack();
        if (track != nullptr)
            selectKeysTrack (track->id);
        if (track == nullptr)
        {
            store.endTake();
            return;
        }
    }
    takeTrackId = track->id;
    // A take records into the section playing (or where Play will start).
    const int playing = playingIndex (projected);
    const int takeIndex = playing >= 0 ? playing : editIndex (projected);
    takeSection = projected.sections[static_cast<std::size_t> (takeIndex)].id;
    takeKey = sectionKey (takeSection);
    const auto& takePart = track->parts[static_cast<std::size_t> (takeIndex)];
    take = std::make_unique<commands::NoteRecorder> (takePart.notes, takePart.bars);
    take->setSectionBars (projected.sections[static_cast<std::size_t> (takeIndex)].bars);
    takeVersion = store.version();
    takeSawPlaying = false;
    takeLastPosition = 0.0;

    // What the musician hears is late by the output latency, and the plugin's own block.
    int latency = 0;
    if (auto* device = deviceManager.getCurrentAudioDevice())
        latency = device->getOutputLatencyInSamples() + 2 * device->getCurrentBufferSizeSamples();
    engine.setRecordLatency (latency);
    commands::KeyStamp stale;
    while (engine.popKeyStamp (stale)) {}
    engine.setRecording (true);
    if (! engine.isPlaying())
        engine.playWithCountIn();
}

void MainComponent::endTake (bool dropHeld)
{
    if (take == nullptr)
        return;
    pollTake();  // keys already played
    if (take == nullptr)
        return;
    if (dropHeld)
        take->dropHeld();
    else if (take->finish (engine.isPlaying() ? engine.recordPosition() : takeLastPosition))
        applyTake();
    engine.setRecording (false);
    store.endTake();
    take.reset();
    syncSong();
}

void MainComponent::applyTake()
{
    const int n = take->recorded();
    store.dispatchInTake (commands::SetNotes { takeTrackId, take->bars(), take->notes(), takeSection },
                          "Record take (" + std::to_string (n) + (n == 1 ? " note)" : " notes)"));
    takeVersion = store.version();
    syncSong();
}

void MainComponent::pollTake()
{
    if (take == nullptr)
        return;
    // Another edit changed the pattern (the editor, Claude, an undo): record on top of it.
    if (store.version() != takeVersion)
    {
        takeVersion = store.version();
        const auto& present = store.present();
        const auto* track = present.findTrack (takeTrackId);
        const int takeIndex = present.sectionIndex (takeSection);
        if (track == nullptr || track->type != commands::TrackType::synth || takeIndex < 0)
        {
            engine.setRecording (false);  // the track went: the take ends, keeping what it recorded
            store.endTake();
            take.reset();
            return;
        }
        const auto& part = track->parts[static_cast<std::size_t> (takeIndex)];
        if (part.notes != take->notes() || part.bars != take->bars())
            take->setPattern (part.notes, part.bars);
        take->setSectionBars (present.sections[static_cast<std::size_t> (takeIndex)].bars);
    }
    commands::KeyStamp k;
    bool changed = false;
    bool sectionChanged = engine.isPlaying() && engine.playingSectionKey() != takeKey;
    while (engine.popKeyStamp (k))
    {
        if (k.section != takeKey)
        {
            sectionChanged = true;  // keys played in the next section aren't this take's
            continue;
        }
        changed = take->add (k) || changed;
        takeLastPosition = k.position;
    }
    if (sectionChanged)
    {
        // Another section started: the take ends there, keys still held end with it.
        take->finish (takeLastPosition);
        applyTake();
        engine.setRecording (false);
        store.endTake();
        take.reset();
        note ("Take ended: another section started");
        syncSong();
        return;
    }
    if (changed)
        applyTake();
    if (engine.isPlaying())
    {
        takeSawPlaying = true;
        takeLastPosition = engine.recordPosition();
    }
}

int MainComponent::playingIndex (const commands::Song& song) const
{
    return findSection (song, engine.playingSectionKey());
}

// --- Sections (phase 12) ------------------------------------------------------------------------

void MainComponent::launchSection (int index)
{
    const auto song = store.projected();
    if (index < 0 || index >= static_cast<int> (song.sections.size()))
        return;
    const auto& sec = song.sections[static_cast<std::size_t> (index)];
    const bool nextBar = switchAtBox.getSelectedId() == 2;
    engine.launch (sec.id, nextBar);
    showGuard.release (sec.id);  // launched: the musician's now
    note ("Launch " + juce::String (sec.name) + (engine.isPlaying() ? (nextBar ? " at the next bar" : " at the section end") : " (Play starts there)"));
}

void MainComponent::launchNextSection()
{
    // The section after the one launched (if one is waiting) or playing, wrapping.
    const auto song = store.projected();
    int from = findSection (song, engine.launchedSectionKey());
    if (from < 0)
        from = playingIndex (song);
    const int next = (std::max (from, -1) + 1) % static_cast<int> (song.sections.size());
    launchSection (next);
    showSection (next);
}

void MainComponent::showSection (int index)
{
    const auto song = store.projected();
    if (index < 0 || index >= static_cast<int> (song.sections.size()))
        return;
    editSection = song.sections[static_cast<std::size_t> (index)].id;
    refreshSongControls();
}

void MainComponent::refreshSectionStrip()
{
    const auto song = store.projected();
    SectionStrip::State s;
    s.sections = song.sections;
    s.playing = playingIndex (song);
    s.launched = findSection (song, engine.launchedSectionKey());
    s.edited = editIndex (song);
    s.isPlaying = engine.isPlaying();
    s.bar = engine.sectionBar();
    showGuard.keepOnly (song);
    for (const auto& sec : song.sections)
        s.byClaude.push_back (showGuard.sections().count (sec.id) != 0);
    sectionStrip.show (s);
    stagePads.show (s);
    if (orderWindow != nullptr && orderWindow->isVisible())
        orderWindow->editor().show (song, s.isPlaying && followToggle.getToggleState() ? engine.orderPosition() : -1);
    if (effectsWindow != nullptr && effectsWindow->isVisible())
        effectsWindow->editor().show (song);
    refreshGrid (song);
}

// --- The session grid (phase 18) ----------------------------------------------------------------

void MainComponent::showGrid()
{
    if (gridWindow == nullptr)
    {
        gridWindow = std::make_unique<SessionGridWindow>();
        auto& grid = gridWindow->grid();
        const auto nextBar = [this] { return switchAtBox.getSelectedId() == 2; };
        grid.onSection = [this] (int index) { launchSection (index); showSection (index); };
        grid.onCell = [this, nextBar] (int track, int section) {
            const auto song = store.projected();
            if (track >= static_cast<int> (song.tracks.size()) || section >= static_cast<int> (song.sections.size()))
                return;
            const auto& t = song.tracks[static_cast<std::size_t> (track)];
            const auto& sec = song.sections[static_cast<std::size_t> (section)];
            engine.launchCell (t.id, sec.id, nextBar());
            showGuard.release (sec.id);
            note (juce::String (t.name) + ": launch " + juce::String (sec.name) + "'s part"
                              + (engine.isPlaying() ? (nextBar() ? " at the next bar" : " when its section starts over") : " (from Play)"));
        };
        grid.onStop = [this, nextBar] (int track) {
            const auto song = store.projected();
            if (track >= static_cast<int> (song.tracks.size()))
                return;
            const auto& t = song.tracks[static_cast<std::size_t> (track)];
            engine.stopCell (t.id, nextBar());
            note (juce::String (t.name) + ": stop");
        };
        grid.onFollow = [this, nextBar] (int track) {
            const auto song = store.projected();
            if (track >= static_cast<int> (song.tracks.size()))
                return;
            const auto& t = song.tracks[static_cast<std::size_t> (track)];
            engine.launchCell (t.id, {}, nextBar());
            note (juce::String (t.name) + ": back to the song");
        };
    }
    refreshGrid (store.projected());
    gridWindow->fit();
    gridWindow->setVisible (true);
    gridWindow->toFront (true);
}

void MainComponent::refreshGrid (const commands::Song& song)
{
    if (gridWindow == nullptr || ! gridWindow->isVisible())
        return;
    SessionGridView::State s;
    s.song = song;
    for (int i = 0; i < static_cast<int> (song.tracks.size()); ++i)
    {
        const auto v = engine.cellView (i);
        s.columns.push_back ({ v.playing, v.stopped, v.pinned, v.waiting, v.waitingStop, v.waitingKey });
    }
    s.playingSection = playingIndex (song);
    s.launchedSection = findSection (song, engine.launchedSectionKey());
    s.isPlaying = engine.isPlaying();
    auto& grid = gridWindow->grid();
    grid.show (s);
    grid.tick();
}

void MainComponent::setViewBar (int bar)
{
    viewBar = std::clamp (bar, 0, commands::maxPatternBars - 1);
    for (int i = 0; i < commands::maxPatternBars; ++i)
        barViewButtons[static_cast<std::size_t> (i)].setToggleState (i == viewBar, juce::dontSendNotification);
    refreshSongControls();
}

void MainComponent::addSection()
{
    const auto song = store.projected();
    commands::Section sec;
    sec.name = "Section " + std::to_string (song.sections.size() + 1);
    sec.id = commands::uniqueSectionId (song, sec.name);
    sec.bars = 4;
    edit (commands::AddSection { sec, editSectionId (song) }, "Add section " + juce::String (sec.name));
    editSection = sec.id;
    refreshSongControls();
}

void MainComponent::renameSection (const std::string& id)
{
    const auto song = store.projected();
    const int index = song.sectionIndex (id);
    if (index < 0)
        return;
    auto* window = new juce::AlertWindow ("Rename section", "", juce::MessageBoxIconType::NoIcon, this);
    window->addTextEditor ("name", juce::String (song.sections[static_cast<std::size_t> (index)].name));
    window->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    window->enterModalState (true, juce::ModalCallbackFunction::create ([this, id, window] (int result) {
        const auto name = window->getTextEditorContents ("name").trim().substring (0, static_cast<int> (commands::maxSectionNameLength));
        if (result == 1 && name.isNotEmpty())
            edit (commands::UpdateSection { id, name.toStdString(), std::nullopt }, "Rename section to " + name);
    }), true);
}

void MainComponent::editWords (const std::string& id)
{
    const auto song = store.projected();
    const int index = song.sectionIndex (id);
    if (index < 0)
        return;
    const auto& sec = song.sections[static_cast<std::size_t> (index)];
    const juce::String name (sec.name);
    juce::DialogWindow::LaunchOptions options;
    options.dialogTitle = "Words for " + name;
    options.dialogBackgroundColour = style::background;
    options.componentToCentreAround = this;
    options.content.setOwned (new WordsEditor (juce::String::fromUTF8 (sec.words.c_str()), static_cast<int> (commands::maxWordsLength),
                                               [this, id, name] (const juce::String& text) { edit (commands::SetWords { id, text.toStdString() }, "Words for " + name); }));
    options.launchAsync();
}

void MainComponent::showFeelMenu()
{
    const auto song = store.projected();
    juce::PopupMenu menu;
    menu.addSectionHeader ("Swing: the offbeats play a little late");
    for (int percent : { 0, 20, 35, 50, 75, 100 })
        menu.addItem (percent == 0 ? juce::String ("Straight") : juce::String (percent) + "%" + (percent == 100 ? " (triplets)" : ""), true,
                      std::abs (song.swing * 100.0f - static_cast<float> (percent)) < 0.5f,
                      [this, percent] { edit (commands::SetSwing { static_cast<float> (percent) / 100.0f }, "Swing " + juce::String (percent) + "%"); });
    juce::PopupMenu key;
    for (int n = commands::maxTranspose; n >= -commands::maxTranspose; --n)
        key.addItem (n == 0 ? juce::String ("As written") : (n > 0 ? "+" : "") + juce::String (n) + (std::abs (n) == 1 ? " semitone" : " semitones"), true, n == song.transpose,
                     [this, n] { edit (commands::SetTranspose { n }, n == 0 ? juce::String ("Key as written") : "Key " + juce::String (n > 0 ? "+" : "") + juce::String (n)); });
    menu.addSeparator();
    menu.addSubMenu ("Move the whole song's key", key);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&feelButton));
}

void MainComponent::showSectionMenu (int index)
{
    const auto song = store.projected();
    if (index < 0 || index >= static_cast<int> (song.sections.size()))
        return;
    const auto sec = song.sections[static_cast<std::size_t> (index)];
    const juce::String name (sec.name);
    juce::PopupMenu menu;
    menu.addSectionHeader (name);
    menu.addItem ("Launch", [this, index] { launchSection (index); showSection (index); });
    menu.addItem ("Edit without launching", [this, index] { showSection (index); });
    menu.addSeparator();
    menu.addItem ("Rename...", [this, id = sec.id] { renameSection (id); });
    menu.addItem (sec.words.empty() ? "Add words for the stage..." : "Words for the stage...", [this, id = sec.id] { editWords (id); });
    juce::PopupMenu length;
    for (int bars : { 1, 2, 3, 4, 6, 8, 12, 16 })
        length.addItem (juce::String (bars) + (bars == 1 ? " bar" : " bars"), true, bars == sec.bars, [this, id = sec.id, name, bars] {
            edit (commands::UpdateSection { id, std::nullopt, bars }, name + " " + juce::String (bars) + (bars == 1 ? " bar" : " bars"));
        });
    menu.addSubMenu ("Length", length);
    const bool full = song.sections.size() >= static_cast<std::size_t> (commands::maxSections);
    menu.addItem ("Duplicate", ! full, false, [this, sec] {
        const auto now = store.projected();
        const auto copyName = sec.name + " 2";
        const auto newId = commands::uniqueSectionId (now, copyName);
        edit (commands::DuplicateSection { sec.id, newId, copyName }, "Duplicate section " + juce::String (sec.name));
        editSection = newId;
        refreshSongControls();
    });
    menu.addItem ("Move left", index > 0, false, [this, id = sec.id, name, index] {
        edit (commands::MoveSection { id, index - 1 }, "Move section " + name + " left");
    });
    menu.addItem ("Move right", index + 1 < static_cast<int> (song.sections.size()), false, [this, id = sec.id, name, index] {
        edit (commands::MoveSection { id, index + 1 }, "Move section " + name + " right");
    });
    menu.addSeparator();
    menu.addItem ("Delete", song.sections.size() > 1, false, [this, id = sec.id, name] {
        edit (commands::RemoveSection { id }, "Remove section " + name);
    });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&sectionStrip).withMousePosition());
}

// --- Samples (phase 13) -------------------------------------------------------------------------

juce::File MainComponent::sampleIndexFile() const
{
    return settings->getFile().getParentDirectory().getChildFile ("sample-index.json");
}

juce::StringArray MainComponent::sampleFolders() const
{
    juce::StringArray folders;
    folders.addLines (settings->getValue ("sampleFolders"));
    folders.removeEmptyStrings();
    return folders;
}

void MainComponent::setSampleFolders (const juce::StringArray& folders)
{
    settings->setValue ("sampleFolders", folders.joinIntoString ("\n"));
    refreshSampleBrowser();
}

void MainComponent::loadSampleIndex()
{
    const auto file = sampleIndexFile();
    if (! file.existsAsFile())
        return;
    std::string error;
    auto index = samples::parseIndex (file.loadFileAsString().toStdString(), error);
    if (! index)
    {
        sampleStatus = "The sample index can't be read (" + juce::String (error) + "): scan again";
        return;
    }
    sampleIndex = std::move (index);
    ++sampleIndexGeneration;
    if (sampleStatus.isEmpty())
        sampleStatus = juce::String (static_cast<int> (sampleIndex->samples.size())) + " samples, scanned " + juce::String (sampleIndex->scanned).replaceCharacter ('T', ' ');
}

void MainComponent::openSampleBrowser (const std::string& trackId)
{
    browseForTrack = trackId;
    if (sampleWindow == nullptr)
    {
        sampleWindow = std::make_unique<SoundFinderWindow>();
        auto& f = sampleWindow->finder();
        f.onAddFolder = [this] {
            chooser = std::make_unique<juce::FileChooser> ("Choose a folder of samples", juce::File::getSpecialLocation (juce::File::userMusicDirectory));
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& fc) {
                const auto dir = fc.getResult();
                if (dir == juce::File())
                    return;
                auto folders = sampleFolders();
                folders.addIfNotAlreadyThere (dir.getFullPathName().replaceCharacter ('\\', '/'));
                setSampleFolders (folders);
                scanSamples();
            });
        };
        f.onRemoveFolder = [this] (int i) {
            auto folders = sampleFolders();
            folders.remove (i);
            setSampleFolders (folders);
            scanSamples();
        };
        f.onScan = [this] { scanSamples(); };
        f.onEnterKey = [this] { enterFreesoundKey(); };
        f.onSearchOnline = [this] (const juce::String& query, bool nonCommercial) {
            if (startOnline ("freesound-search", { { "query", query.toStdString() }, { "count", 12 }, { "nonCommercial", nonCommercial } }) != 0)
                onlineStatus = "Searching Freesound and checking each sound...";
            refreshSampleBrowser();
        };
        f.onPreview = [this] (const juce::String& sound) { previewSound (sound); };
        f.onUse = [this] (const juce::String& sound, const std::string& track) { useSound (sound, track); };
        listPresets();
        // Over the right of the window, so the tracks' names stay in view to drop onto.
        const auto area = getScreenBounds();
        sampleWindow->setTopRightPosition (area.getRight() - 12, area.getY() + 80);
    }
    refreshSampleBrowser();
    sampleWindow->setVisible (true);
    sampleWindow->toFront (true);
}

void MainComponent::enterFreesoundKey()
{
    auto* w = new juce::AlertWindow ("Your Freesound key", "It's free: sign up at freesound.org, then apply at freesound.org/apiv2/apply. It's kept on this computer only.",
                                     juce::MessageBoxIconType::NoIcon, sampleWindow.get());
    w->addTextEditor ("key", {}, "Paste it here (leave empty to remove it)", true);
    w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->setAlwaysOnTop (true);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w] (int result) {
        if (result != 1)
            return;
        const auto key = w->getTextEditorContents ("key").trim();
        settings->setValue ("freesoundKey", key);
        settings->saveIfNeeded();
        onlineStatus = key.isEmpty() ? juce::String ("Key removed.") : juce::String ("Key saved. Type what you want and press Enter.");
        refreshSampleBrowser();
    }), true);
}

void MainComponent::listPresets()
{
    // Thousands of files: read the folder off the message thread.
    juce::Thread::launch ([folder = patchesFolder(), safe = juce::Component::SafePointer<MainComponent> (this)] {
        juce::StringArray ids;
        for (const auto& entry : juce::RangedDirectoryIterator (folder, true, "*.fxp", juce::File::findFiles))
            ids.add (entry.getFile().getRelativePathFrom (folder).replaceCharacter ('\\', '/'));
        ids.sort (true);
        juce::MessageManager::callAsync ([safe, ids] {
            if (safe == nullptr)
                return;
            safe->presetIds = ids;
            safe->refreshSampleBrowser();
        });
    });
}

const nlohmann::json* MainComponent::onlineResult (const juce::String& sound) const
{
    const auto id = sound.fromFirstOccurrenceOf (":", false, false).getLargeIntValue();
    for (const auto& r : onlineResults)
        if (r.is_object() && r.value ("id", std::int64_t { 0 }) == id)
            return &r;
    return nullptr;
}

void MainComponent::previewSound (const juce::String& sound)
{
    const auto what = sound.fromFirstOccurrenceOf (":", false, false);
    if (sound.startsWith (SoundFinder::filePrefix))
        previewSample (juce::File (what));
    else if (sound.startsWith (SoundFinder::onlinePrefix))
    {
        if (const auto* r = onlineResult (sound); r != nullptr && r->contains ("previewFile") && (*r)["previewFile"].is_string())
            previewSample (juce::File (juce::String::fromUTF8 ((*r)["previewFile"].get<std::string>().c_str())));
    }
    else if (onlineStatus != "Use a synth sound on a synth track, then play it from the keys.")
    {
        onlineStatus = "Use a synth sound on a synth track, then play it from the keys.";
        refreshSampleBrowser();
    }
}

void MainComponent::tellUser (const juce::String& title, const juce::String& text)
{
    juce::AlertWindow::showAsync (juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::InfoIcon).withTitle (title).withMessage (text).withButton ("OK", 0)
                                      .withAssociatedComponent (sampleWindow != nullptr && sampleWindow->isVisible() ? static_cast<juce::Component*> (sampleWindow.get()) : this),
                                  nullptr);
}

void MainComponent::useSound (const juce::String& sound, const std::string& trackId)
{
    if (lockedOnStage ("adding sounds"))
        return;
    const auto what = sound.fromFirstOccurrenceOf (":", false, false);
    const auto song = store.projected();
    const auto* track = song.findTrack (trackId);
    if (sound.startsWith (SoundFinder::presetPrefix))
    {
        const auto id = what.toStdString();
        const auto name = juce::String::fromUTF8 (commands::presetName (id).c_str());
        if (track != nullptr && track->type == commands::TrackType::synth)
        {
            edit (commands::SetSynthPreset { id, trackId }, juce::String (track->name) + ": " + name);
            selectKeysTrack (trackId);
            return;
        }
        if (track != nullptr)
            return tellUser ("That's a synth sound", juce::String (track->name) + " can't play it. Use it on a synth track, or on a new one.");
        if (static_cast<int> (song.synthTracks().size()) >= commands::maxSynthTracks)
            return tellUser ("No room for another synth", "A song can have " + juce::String (commands::maxSynthTracks) + " synth tracks. Use the sound on one of them.");
        commands::Track t;
        t.type = commands::TrackType::synth;
        t.name = name.substring (0, 40).toStdString();
        t.id = commands::uniqueTrackId (song, "synth");
        t.volume = 0.8f;
        applyMine ({ commands::AddTrack { t }, commands::SetSynthPreset { id, t.id } }, "Add synth track " + t.name);
        selectKeysTrack (t.id);
        return;
    }
    if (songFile == juce::File())
        return tellUser ("Save the song first", "Sounds are kept next to the song file, so the song needs a folder. Save it with Song > Save, then add the sound.");

    if (sound.startsWith (SoundFinder::onlinePrefix))
    {
        const auto* r = onlineResult (sound);
        if (r == nullptr)
            return;
        if (track != nullptr && track->type == commands::TrackType::synth)
            return tellUser ("That track plays notes", "Use the sound on a drum or audio track, or on a new one.");
        const int soundId = r->value ("id", 0);
        if (const auto id = startOnline ("freesound-use", { { "soundId", soundId } }); id != 0)
        {
            onlineJobs[id].use = true;
            onlineJobs[id].soundId = soundId;
            onlineJobs[id].input = { { "track_id", trackId } };
            onlineStatus = "Downloading " + juce::String::fromUTF8 (r->value ("name", std::string()).c_str()) + "...";
        }
        refreshSampleBrowser();
        return;
    }

    const juce::File file (what);
    samples::Sound s;
    s.name = file.getFileNameWithoutExtension().toStdString();
    const auto path = file.getFullPathName().replaceCharacter ('\\', '/').toStdString();
    const samples::Sample* known = nullptr;
    if (sampleIndex)
        for (const auto& candidate : sampleIndex->samples)
            if (candidate.path == path)
                known = &candidate;
    if (known != nullptr)
    {
        s.role = known->role;
        s.loop = known->loop;
        s.seconds = known->seconds;
        s.bpm = known->bpm.value_or (0.0);
        s.key = known->key;
    }
    else
        s.seconds = audioFileSeconds (file.getFullPathName().toStdString());
    if (track != nullptr && track->type == commands::TrackType::synth)
        return tellUser ("That track plays notes", "Drop the sound on a drum or audio track, or below the tracks for a new one.");
    juce::String error;
    s.file = importInto (file, s.loop || s.seconds > 4.0 ? "audio" : "samples", error);
    if (s.file.empty())
        return tellUser ("Couldn't use the sound", error);
    const auto plan = samples::planSound (s, trackId, song, editSectionId (song));
    if (plan.kind != commands::ToolOutcome::Kind::edit)
        return tellUser ("Couldn't use the sound", juce::String::fromUTF8 (plan.message.c_str()));
    applyMine (plan.commands, plan.label);
    onlineStatus = "Added: " + juce::String::fromUTF8 (plan.label.c_str());
    refreshSampleBrowser();
}

void MainComponent::applyMine (const std::vector<commands::Command>& commands, const std::string& label)
{
    logLine ("Edit: " + juce::String::fromUTF8 (label.c_str()));
    if (waitForBarToggle.getToggleState() && engine.isPlaying())
        store.enqueue (commands, label);
    else
        store.commit (commands, label);
    syncSong();
    refreshSongControls();
}

// --- Dragging onto the tracks: files from the computer, or sounds from the finder.

std::optional<std::string> MainComponent::dropTargetAt (juce::Point<int> position) const
{
    if (page != Page::make || ! trackViewport.getBounds().contains (position))
        return std::nullopt;
    const auto inList = trackList.getLocalPoint (this, position);
    const auto row = inList.y < 0 ? -1 : inList.y / TrackRow::height;
    return row >= 0 && row < static_cast<int> (shownTrackIds.size()) ? shownTrackIds[static_cast<std::size_t> (row)] : std::string();
}

void MainComponent::showDropTarget (std::optional<std::string> target)
{
    if (target != dropTarget)
    {
        dropTarget = std::move (target);
        repaint();
    }
}

bool MainComponent::isInterestedInFileDrag (const juce::StringArray& files)
{
    return page == Page::make && std::any_of (files.begin(), files.end(), [] (const juce::String& f) { return juce::File (f).hasFileExtension (audioFileExtensions); });
}
void MainComponent::fileDragMove (const juce::StringArray&, int x, int y) { showDropTarget (dropTargetAt ({ x, y })); }
void MainComponent::fileDragExit (const juce::StringArray&) { showDropTarget (std::nullopt); }
void MainComponent::filesDropped (const juce::StringArray& files, int x, int y)
{
    const auto target = dropTargetAt ({ x, y });
    showDropTarget (std::nullopt);
    if (! target)
        return;
    for (const auto& f : files)
        if (juce::File (f).hasFileExtension (audioFileExtensions))
            useSound (SoundFinder::filePrefix + f, *target);
}
bool MainComponent::isInterestedInDragSource (const SourceDetails& d) { return page == Page::make && SoundFinder::isSound (d.description); }
void MainComponent::itemDragMove (const SourceDetails& d) { showDropTarget (dropTargetAt (d.localPosition)); }
void MainComponent::itemDragExit (const SourceDetails&) { showDropTarget (std::nullopt); }
void MainComponent::itemDropped (const SourceDetails& d)
{
    const auto target = dropTargetAt (d.localPosition);
    showDropTarget (std::nullopt);
    if (target)
        useSound (d.description.toString(), *target);
}

void MainComponent::paintOverChildren (juce::Graphics& g)
{
    if (! dropTarget)
        return;
    auto area = trackViewport.getBounds();
    juce::String text = "Drop here for a new track";
    const int rows = static_cast<int> (trackRows.size());
    if (const auto it = std::find (shownTrackIds.begin(), shownTrackIds.end(), *dropTarget); ! dropTarget->empty() && it != shownTrackIds.end())
    {
        area = getLocalArea (&trackList, trackRows[static_cast<std::size_t> (it - shownTrackIds.begin())]->getBounds());
        text.clear();
    }
    else
        area.removeFromTop (std::min (area.getHeight() - 60, getLocalPoint (&trackList, juce::Point<int> (0, rows * TrackRow::height)).y - area.getY()));
    g.setColour (style::accent.withAlpha (0.18f));
    g.fillRoundedRectangle (area.toFloat(), 8.0f);
    g.setColour (style::accent);
    g.drawRoundedRectangle (area.toFloat().reduced (1.0f), 8.0f, 2.0f);
    g.setFont (juce::FontOptions (18.0f));
    g.drawText (text, area, juce::Justification::centred);
}

void MainComponent::refreshSampleBrowser()
{
    if (sampleWindow == nullptr)
        return;
    SoundFinder::State s;
    s.index = sampleIndex ? &*sampleIndex : nullptr;
    s.indexGeneration = sampleIndexGeneration;
    s.folders = sampleFolders();
    s.scanning = scanningSamples;
    s.status = scanningSamples ? juce::String ("Listening to your samples: the first time can take a few minutes...")
             : soundMatcher->problem().isNotEmpty() ? soundMatcher->problem() : sampleStatus;
    s.hasKey = freesoundKey().isNotEmpty();
    s.busy = std::any_of (onlineJobs.begin(), onlineJobs.end(), [] (const auto& j) { return ! j.second.claude; });
    s.onlineStatus = onlineStatus;
    s.online = onlineResults;
    s.onlineGeneration = onlineGeneration;
    s.presets = presetIds;
    const auto song = store.projected();
    for (const auto& t : song.tracks)
        s.tracks.emplace_back (t.id, t.name);
    s.selectedTrack = browseForTrack;
    for (const auto& c : song.credits)
        s.credits.add (juce::String::fromUTF8 ((c.title + " by " + c.author + " (" + c.licence + ")  " + c.url).c_str()));
    sampleWindow->finder().show (s);
}

void MainComponent::scanSamples()
{
    const auto folders = sampleFolders();
    if (folders.isEmpty() || scanningSamples)
        return;
    scanningSamples = soundMatcher->scan (folders, sampleIndexFile());
    refreshSampleBrowser();
}

void MainComponent::previewSample (const juce::File& file)
{
    // Decoded on the preview loader's thread at the device rate, then handed to the engine.
    if (auto* device = deviceManager.getCurrentAudioDevice())
        previewLoader.setSampleRate (device->getCurrentSampleRate());
    previewName = file.getFileName().toStdString();
    previewLoader.want (std::filesystem::path (file.getParentDirectory().getFullPathName().toStdString()), { previewName });
}

void MainComponent::pollPreview()
{
    engine.previews().collect();
    if (! previewLoader.poll() || previewName.empty())
        return;
    const auto bank = previewLoader.bank();
    for (const auto& [hash, audio] : bank->entries)
        if (hash == clipFileHash (previewName) && audio != nullptr)
        {
            engine.previews().publishNow (audio);
            previewName.clear();
            return;
        }
}

void MainComponent::useSample (const juce::File& file, const std::string& trackId)
{
    if (songFile == juce::File())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Save the song first",
                                                "Samples are copied next to the song file, so the song needs a folder. Save it, then choose a sample.");
        return;
    }
    const auto song = store.projected();
    const auto* track = song.findTrack (trackId);
    if (track == nullptr || track->type != commands::TrackType::drum)
        return;
    juce::String error;
    const auto relative = importInto (file, "samples", error);
    if (relative.empty())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Couldn't use the sample", error);
        return;
    }
    edit (commands::SetDrumSample { trackId, relative }, juce::String (track->name) + ": sample " + file.getFileName());
}

// --- Recreate (phase 14) ------------------------------------------------------------------------

void MainComponent::openRecreate()
{
    if (recreateWindow == nullptr)
    {
        recreateWindow = std::make_unique<RecreateWindow>();
        auto& p = recreateWindow->panel();
        p.onChooseSong = [this] (bool stems) {
            chooser = std::make_unique<juce::FileChooser> ("Choose a song to take apart", juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                           "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this, stems] (const juce::FileChooser& fc) {
                if (const auto file = fc.getResult(); file.existsAsFile())
                    startRecreate (file, stems);
            });
        };
        p.onBuild = [this] (const recreate::BuildOptions& options) {
            if (const auto problem = buildFromAnalysis (options); ! problem.empty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Can't build the song yet", juce::String::fromUTF8 (problem.c_str()));
        };
    }
    refreshRecreate();
    recreateWindow->setVisible (true);
    recreateWindow->toFront (true);
}

void MainComponent::refreshRecreate()
{
    if (recreateWindow == nullptr)
        return;
    RecreatePanel::State s;
    s.analysis = songAnalysis ? &*songAnalysis : nullptr;
    s.generation = analysisGeneration;
    s.busy = analysing;
    s.songSaved = songFile != juce::File();
    s.stemsInstalled = ! stemsMissing;
    if (analysing)
        s.status = "Taking the song apart... " + juce::String (static_cast<int> ((juce::Time::getMillisecondCounterHiRes() - analysisStarted) / 1000.0)) + " s";
    else if (soundMatcher->problem().isNotEmpty())
        s.status = "Can't take songs apart: " + soundMatcher->problem();
    else
        s.status = recreateStatus;
    recreateWindow->panel().show (s);
}

void MainComponent::startRecreate (const juce::File& song, bool stems)
{
    if (analysing)
        return;
    // One folder per file version, so the same song isn't analysed twice.
    const auto key = song.getFullPathName() + "|" + juce::String (song.getSize()) + "|" + juce::String (song.getLastModificationTime().toMilliseconds());
    const auto name = juce::File::createLegalFileName (song.getFileNameWithoutExtension()).replaceCharacter (' ', '-').toLowerCase().substring (0, 40);
    analysisFolder = settings->getFile().getParentDirectory().getChildFile ("analyses")
                         .getChildFile (name + "-" + juce::String::toHexString (key.hashCode64()).substring (0, 8));
    analysing = soundMatcher->recreate (song, analysisFolder, stems);
    analysisStarted = juce::Time::getMillisecondCounterHiRes();
    recreateStatus = analysing ? juce::String() : "Can't take songs apart: " + soundMatcher->problem();
    refreshRecreate();
}

void MainComponent::finishRecreate (const SoundMatcher::Reply& reply)
{
    analysing = false;
    if (reply.error.isNotEmpty())
        recreateStatus = "Couldn't take " + reply.file.getFileName() + " apart: " + reply.error;
    else
    {
        auto parsed = recreate::parseAnalysis (reply.summary);
        if (! parsed.analysis)
            recreateStatus = juce::String::fromUTF8 (parsed.error.c_str());
        else
        {
            songAnalysis = std::move (parsed.analysis);
            ++analysisGeneration;
            stemsMissing = std::any_of (songAnalysis->notes.begin(), songAnalysis->notes.end(),
                                        [] (const std::string& n) { return n.find ("Demucs isn't installed") != std::string::npos; });
            recreateStatus = "Took " + reply.file.getFileName() + " apart in " + juce::String (static_cast<int> ((juce::Time::getMillisecondCounterHiRes() - analysisStarted) / 1000.0)) + " s";
        }
    }
    refreshRecreate();
}

std::string MainComponent::buildFromAnalysis (const recreate::BuildOptions& chosen)
{
    std::string error;
    const auto built = songFromAnalysis (chosen, error);
    if (! built)
        return error;
    edit (commands::ReplaceSong { *built }, "Recreate " + juce::String::fromUTF8 (songAnalysis->source.c_str()));
    return {};
}

commands::ToolOutcome MainComponent::planWithHost (const std::string& name, const nlohmann::json& input)
{
    if (name != "build_from_analysis")
        return SessionHost::planWithHost (name, input);
    recreate::BuildOptions options;
    options.drums = input.value ("drums", true);
    const auto synth = input.value ("synth", std::string ("automatic"));
    options.synth = synth == "bass" ? recreate::SynthPart::bass : synth == "riff" ? recreate::SynthPart::riff
                  : synth == "none" ? recreate::SynthPart::none : recreate::SynthPart::automatic;
    const auto audio = input.value ("audio", std::string ("none"));
    options.audio = audio == "original" ? recreate::AudioParts::original : audio == "stems" ? recreate::AudioParts::stems : recreate::AudioParts::none;
    std::string error;
    const auto built = songFromAnalysis (options, error);
    if (! built)
        return { commands::ToolOutcome::Kind::error, {}, {}, error };
    return { commands::ToolOutcome::Kind::edit, { commands::ReplaceSong { *built } }, "Recreate " + songAnalysis->source, {} };
}

std::optional<commands::Song> MainComponent::songFromAnalysis (const recreate::BuildOptions& chosen, std::string& error)
{
    const auto fail = [&error] (std::string why) { error = std::move (why); return std::optional<commands::Song> {}; };
    if (! songAnalysis)
        return fail ("No song has been taken apart yet: the musician chooses one with Song > Recreate a recording...");
    auto options = chosen;
    const auto slices = recreate::slicesUsed (*songAnalysis, options);
    if (! slices.empty())
    {
        if (songFile == juce::File())
            return fail ("The audio tracks are copied next to the song file, so the song has to be saved first (Save As), or build without audio.");
        // Copy the slices into the song's folder: recreate/<analysis folder name>/.
        options.audioFolder = "recreate/" + analysisFolder.getFileName().toStdString();
        const auto target = songFolder().getChildFile (juce::String::fromUTF8 (options.audioFolder.c_str()));
        target.createDirectory();
        for (const auto& slice : slices)
        {
            const auto from = analysisFolder.getChildFile (juce::String::fromUTF8 (slice.c_str()));
            const auto to = target.getChildFile (from.getFileName());
            if (! to.existsAsFile() && ! from.copyFileTo (to))
                return fail ("Couldn't copy " + from.getFullPathName().toStdString() + " into the song's folder.");
        }
    }
    return recreate::buildSong (*songAnalysis, options, store.projected());
}

std::string MainComponent::answerQuery (const std::string& name, const nlohmann::json& input)
{
    if (name == "get_song_analysis")
        return songAnalysis ? recreate::describe (*songAnalysis)
                            : std::string ("No song has been taken apart yet: the musician chooses one with Song > Recreate a recording... (an audio file they own).");
    if (name != "search_samples")
        return SessionHost::answerQuery (name, input);
    if (! sampleIndex)
        return "There's no sample index yet: the musician adds sample folders with + Add a sound, then My folders...";
    samples::Query q;
    q.text = input.value ("query", std::string());
    q.role = input.value ("role", std::string());
    if (input.contains ("kind"))
        q.loop = input["kind"] == "loop";
    if (input.contains ("bpm"))
        q.bpm = input["bpm"].get<double>();
    q.key = input.value ("key", std::string());
    q.limit = static_cast<std::size_t> (input.value ("limit", 8));
    return samples::resultsForClaude (samples::search (*sampleIndex, q)).dump();
}

static std::string onlineKeyProblem (const juce::String& key, const SoundMatcher& matcher)
{
    if (key.isEmpty())
        return "There's no Freesound key yet: ask the musician to add one: + Add a sound, then Freesound... > Add my key (free, from freesound.org/apiv2/apply).";
    if (matcher.problem().isNotEmpty())
        return "The analysis sidecar can't run, so Freesound can't be searched: " + matcher.problem().toStdString();
    return {};
}

std::string MainComponent::prepareInput (const std::string& name, nlohmann::json& input)
{
    if (name == "search_online_sounds" || name == "use_online_sound")
    {
        if (auto problem = onlineKeyProblem (freesoundKey(), *soundMatcher); ! problem.empty())
            return problem;
        if (name == "use_online_sound" && songFile == juce::File())
            return "The song hasn't been saved yet, and the sound goes in the song's folder: ask the musician to save it first.";
        return {};
    }
    // set_drum_sample takes a path from search_samples: copy that sample into the song's folder
    // and give the song's path for it. Only samples in the index are taken, so Claude can't
    // reach other files on the machine.
    if (name != "set_drum_sample" || ! input.is_object() || ! input.contains ("file") || ! input["file"].is_string()
        || ! input.contains ("track_id") || ! input["track_id"].is_string())
        return {};  // the tool's own checks explain what's wrong
    const auto path = input["file"].get<std::string>();
    const auto* track = store.projected().findTrack (input["track_id"].get<std::string>());
    if (path.empty() || track == nullptr || track->type != commands::TrackType::drum)
        return {};
    if (songFile == juce::File())
        return "The song hasn't been saved yet, and samples are copied next to the song file: ask the musician to save it first.";
    if (commands::isSafeClipPath (path) && songFolder().getChildFile (juce::String::fromUTF8 (path.c_str())).existsAsFile())
        return {};  // already in the song's folder
    const bool indexed = sampleIndex && std::any_of (sampleIndex->samples.begin(), sampleIndex->samples.end(),
                                                     [&path] (const samples::Sample& s) { return s.path == path; });
    if (! indexed)
        return "\"" + path + "\" isn't in the sample index: use a path from search_samples.";
    const juce::File file (juce::String::fromUTF8 (path.c_str()));
    if (! file.existsAsFile())
        return "The sample " + path + " isn't there any more (the musician may need to scan again).";
    juce::String error;
    const auto relative = importInto (file, "samples", error);
    if (relative.empty())
        return error.toStdString();
    input["file"] = relative;
    return {};
}

// --- Freesound (phase 15) -----------------------------------------------------------------------

juce::String MainComponent::freesoundKey() const { return settings->getValue ("freesoundKey").trim(); }

juce::File MainComponent::freesoundCache() const
{
    return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("LiveDAW-freesound");
}

int MainComponent::startOnline (const std::string& op, nlohmann::json body)
{
    if (freesoundKey().isEmpty())
    {
        onlineStatus = "Add your Freesound key first.";
        return 0;
    }
    if (soundMatcher->problem().isNotEmpty())
    {
        onlineStatus = "Can't reach Freesound: " + soundMatcher->problem();
        return 0;
    }
    const auto song = store.projected();
    body["op"] = op;
    body["key"] = freesoundKey().toStdString();
    body["cache"] = freesoundCache().getFullPathName().toStdString();
    body["bpm"] = song.bpm;
    if (songAnalysis && ! songAnalysis->key.empty() && ! body.contains ("songKey"))
        body["songKey"] = songAnalysis->key;
    if (songFile != juce::File())
        body["songFolder"] = songFolder().getFullPathName().toStdString();
    const auto id = soundMatcher->freesound (body);
    if (id == 0)
        onlineStatus = "Can't reach Freesound: " + soundMatcher->problem();
    else
        onlineJobs[id] = {};
    return id;
}

bool MainComponent::startLater (int ticket, const std::string& name, const nlohmann::json& input)
{
    nlohmann::json body;
    if (name == "search_online_sounds")
    {
        body = { { "query", input.value ("query", std::string()) }, { "count", input.value ("count", 8) },
                 { "nonCommercial", input.value ("non_commercial", false) } };
        if (input.contains ("key"))
            body["songKey"] = input["key"];
    }
    else if (name == "use_online_sound")
        body = { { "soundId", input.value ("sound_id", 0) } };  // not "id": the sidecar link uses that for requests
    else
        return false;
    const auto id = startOnline (name == "use_online_sound" ? "freesound-use" : "freesound-search", body);
    if (id == 0)
        return false;
    onlineJobs[id] = { true, name == "use_online_sound", ticket, input.value ("sound_id", 0), input };
    refreshSampleBrowser();
    return true;
}

void MainComponent::cancelLater (int ticket)
{
    // The sidecar finishes the job; its reply is then dropped. A sound already downloaded stays
    // in the song's folder, unused.
    std::erase_if (onlineJobs, [ticket] (const auto& j) { return j.second.claude && j.second.ticket == ticket; });
    refreshSampleBrowser();
}

void MainComponent::finishOnline (const SoundMatcher::Reply& reply)
{
    const auto it = onlineJobs.find (reply.id);
    if (it == onlineJobs.end())
        return;  // stopped
    const auto job = it->second;
    onlineJobs.erase (it);
    const bool failed = reply.error.isNotEmpty();
    const auto problem = samples::errorText (reply.errorKind, reply.error.toStdString());
    auto summary = reply.summary;
    if (job.use && ! failed && summary.is_object())
        for (const auto& r : onlineResults)  // what the search measured: tempo, key, loop or not
            if (r.is_object() && r.value ("id", 0) == job.soundId)
                for (const auto* key : { "kind", "bpm", "key", "seconds" })
                    if (r.contains (key) && ! summary.contains (key))
                        summary[key] = r[key];

    if (job.claude)
    {
        commands::ToolOutcome outcome;
        if (failed)
            outcome = { commands::ToolOutcome::Kind::error, {}, {}, problem };
        else if (! job.use)
        {
            outcome.kind = commands::ToolOutcome::Kind::query;
            outcome.message = samples::resultsForClaude (reply.summary).dump();
            outcome.label = samples::resultsLine (reply.summary);
            onlineResults = reply.summary.value ("results", nlohmann::json::array());  // the Online tab shows them too
            ++onlineGeneration;
        }
        else
            outcome = samples::planUse (job.input, summary, store.projected(), editedSection());
        claudePanel->finishLater (job.ticket, std::move (outcome));
    }
    else if (failed)
        onlineStatus = juce::String::fromUTF8 (problem.c_str());
    else if (! job.use)
    {
        onlineResults = reply.summary.value ("results", nlohmann::json::array());
        ++onlineGeneration;
        onlineStatus = juce::String::fromUTF8 (samples::resultsLine (reply.summary).c_str())
                     + (onlineResults.empty() ? juce::String() : juce::String ("  Click one to hear it."));
    }
    else
    {
        samples::Sound sound;
        sound.file = summary.value ("file", std::string());
        sound.loop = summary.value ("kind", std::string()) == "loop";
        if (const auto* r = onlineResult ("online:" + juce::String (job.soundId)))
        {
            sound.name = juce::File::createFileWithoutCheckingPath (juce::String::fromUTF8 (r->value ("name", std::string ("Sound")).c_str())).getFileNameWithoutExtension().toStdString();
            for (const auto& [key, to] : { std::pair { "seconds", &sound.seconds }, std::pair { "bpm", &sound.bpm } })
                if (r->contains (key) && (*r)[key].is_number())
                    *to = (*r)[key].get<double>();
            for (const auto& [key, to] : { std::pair { "key", &sound.key }, std::pair { "role", &sound.role } })
                if (r->contains (key) && (*r)[key].is_string())
                    *to = (*r)[key].get<std::string>();
        }
        sound.credit = samples::creditFrom (summary);
        const auto now = store.projected();
        auto plan = samples::planSound (sound, job.input.value ("track_id", std::string()), now, editSectionId (now));
        if (plan.kind != commands::ToolOutcome::Kind::edit)
            onlineStatus = juce::String::fromUTF8 (plan.message.c_str());
        else
        {
            applyMine (plan.commands, plan.label);
            onlineStatus = "Added: " + juce::String::fromUTF8 (plan.label.c_str());
        }
    }
    refreshSampleBrowser();
}


void MainComponent::chooseSampleFile (const std::string& trackId)
{
    if (songFile == juce::File())
    {
        useSample ({}, trackId);  // explains why
        return;
    }
    const auto folders = sampleFolders();
    const auto start = folders.isEmpty() ? songFile.getParentDirectory() : juce::File (folders[0]);
    chooser = std::make_unique<juce::FileChooser> ("Choose a sample", start, "*.wav;*.aif;*.aiff;*.flac");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this, trackId] (const juce::FileChooser& fc) {
        if (const auto file = fc.getResult(); file != juce::File())
            useSample (file, trackId);
    });
}

void MainComponent::undo()
{
    store.undo();
    syncSong();
}

void MainComponent::redo()
{
    store.redo();
    syncSong();
}

// --- The Claude panel's host -------------------------------------------------------------------

std::vector<std::string> MainComponent::audioFilesInSongFolder() const
{
    // Clip paths are relative to the saved song's folder; an unsaved song has none to offer.
    std::vector<std::string> files;
    if (songFile == juce::File())
        return files;
    const auto folder = songFile.getParentDirectory();
    for (const auto& entry : juce::RangedDirectoryIterator (folder, true, "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3", juce::File::findFiles))
    {
        const auto relative = entry.getFile().getRelativePathFrom (folder).replaceCharacter ('\\', '/').toStdString();
        if (commands::isSafeClipPath (relative))
            files.push_back (relative);
        if (files.size() >= 200)
            break;
    }
    std::sort (files.begin(), files.end());
    return files;
}

std::string MainComponent::songState()
{
    claude::SongContext context;
    context.playing = engine.isPlaying();
    context.bar = engine.currentBar();
    context.editsWaitForBar = waitForBarToggle.getToggleState();
    context.audioFiles = audioFilesInSongFolder();
    const auto projected = store.projected();
    context.editingSection = editSectionId (projected);
    if (const int playing = playingIndex (projected); engine.isPlaying() && playing >= 0)
        context.playingSection = projected.sections[static_cast<std::size_t> (playing)].id;
    showGuard.keepOnly (projected);
    context.showMode = showGuard.on();
    context.claudeSections.assign (showGuard.sections().begin(), showGuard.sections().end());
    return claude::describeSong (projected, context);
}

std::string MainComponent::vetoTool (const commands::ToolOutcome& outcome)
{
    // Where Play starts counts as playing too: it's what the audience hears next.
    const auto song = store.projected();
    const auto idAt = [&song] (int i) { return i >= 0 ? song.sections[static_cast<std::size_t> (i)].id : std::string(); };
    return showGuard.veto (outcome, idAt (playingIndex (song)), idAt (findSection (song, engine.launchedSectionKey())));
}

std::string MainComponent::applyEdit (const std::vector<commands::Command>& commands, const std::string& label)
{
    showGuard.applied (commands);
    logLine ("Claude: " + juce::String (label));
    std::string note;
    if (waitForBarToggle.getToggleState() && engine.isPlaying())
    {
        store.enqueue (commands, label);
        note = "Queued for the next bar.";
    }
    else
    {
        note = store.commit (commands, label) ? "Applied." : "No change: it was already like that.";
    }
    syncSong();
    updateWantedClips();
    return note;
}

std::string MainComponent::undoLatest()
{
    const auto label = store.undoLatest();
    syncSong();
    updateWantedClips();
    return label ? "Undid: " + *label + "." : "Nothing to undo.";
}

// --- UI -----------------------------------------------------------------------------------------

void MainComponent::panic()
{
    logLine ("PANIC");
    engine.panic();
    while (store.cancelLastPending()) {}  // nothing queued lands after a PANIC
    if (claudePanel != nullptr)
        claudePanel->panic();  // nor anything Claude was about to do
    syncSong();
    toneButton.setToggleState (false, juce::dontSendNotification);
}

bool MainComponent::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        panic();
        return true;
    }
    if (key == juce::KeyPress::spaceKey)
    {
        togglePlay();
        return true;
    }
    // The manual script's deliberate crash, only when the settings file allows it.
    if (key == juce::KeyPress (juce::KeyPress::F12Key, juce::ModifierKeys::ctrlModifier | juce::ModifierKeys::shiftModifier | juce::ModifierKeys::altModifier, 0)
        && settings->getBoolValue ("testCrashKey", false))
    {
        logLine ("Test crash (Ctrl+Alt+Shift+F12)");
        crashForTesting();
    }
    // 1-9 launch sections.
    if (const auto c = key.getKeyCode(); c >= '1' && c <= '9' && ! key.getModifiers().isAnyModifierKeyDown())
    {
        const int index = c - '1';
        if (index < static_cast<int> (store.projected().sections.size()))
        {
            launchSection (index);
            showSection (index);
        }
        return true;
    }
    if ((key == juce::KeyPress ('n') || key == juce::KeyPress ('N')) && ! key.getModifiers().isCommandDown())
    {
        nextSong();
        return true;
    }
    if (key == juce::KeyPress ('r') || key == juce::KeyPress ('R'))
    {
        if (! lockedOnStage ("Record"))
            toggleRecord();
        return true;
    }
    if (key == juce::KeyPress (juce::KeyPress::F11Key))
    {
        if (auto* window = dynamic_cast<juce::ResizableWindow*> (getTopLevelComponent()))
            window->setFullScreen (! window->isFullScreen());
        return true;
    }
    const auto cmd = juce::ModifierKeys::commandModifier;
    if (key == juce::KeyPress ('s', cmd, 0))
    {
        saveSong (false);
        return true;
    }
    if (key == juce::KeyPress ('o', cmd, 0))
    {
        openSong();
        return true;
    }
    if (key == juce::KeyPress ('z', cmd, 0))
    {
        if (! lockedOnStage ("Undo"))
            undo();
        return true;
    }
    if (key == juce::KeyPress ('z', cmd | juce::ModifierKeys::shiftModifier, 0) || key == juce::KeyPress ('y', cmd, 0))
    {
        if (! lockedOnStage ("Redo"))
            redo();
        return true;
    }
    return false;
}

void MainComponent::refreshStatus()
{
    juce::String text;
    if (auto* device = deviceManager.getCurrentAudioDevice())
    {
        const auto rate = device->getCurrentSampleRate();
        const auto buffer = device->getCurrentBufferSizeSamples();
        const auto latencyMs = 1000.0 * (buffer + device->getOutputLatencyInSamples()) / rate;
        text << device->getTypeName() << ": " << device->getName() << "\n"
             << juce::String (rate / 1000.0, 1) << " kHz, buffer " << buffer << " samples ("
             << juce::String (1000.0 * buffer / rate, 2) << " ms)\nOutput latency:  "
             << juce::String (latencyMs, 1) << " ms";
        if (buffer > preferredBufferSize)
            text << "\nBuffer is above the " << preferredBufferSize << "-sample target";
    }
    else
    {
        text << "No audio device. Choose one in Audio settings.";
    }

    juce::StringArray midiInputs;
    for (const auto& d : juce::MidiInput::getAvailableDevices())
        if (deviceManager.isMidiInputDeviceEnabled (d.identifier))
            midiInputs.add (d.name);
    text << "\nMIDI in: " << (midiInputs.isEmpty() ? juce::String ("none") : midiInputs.joinIntoString (", "));
    statusLabel.setText (text, juce::dontSendNotification);
}

void MainComponent::timerCallback()
{
    controllerHub.drain ([this] (const ControllerHub::Event& e) { handleControl (e); });
    // A PANIC from a controller went straight to the engine; do the rest of PANIC here.
    if (const auto panics = engine.stats().panics; panics != panicsSeen)
    {
        panicsSeen = panics;
        while (store.cancelLastPending()) {}
        claudePanel->panic();
        syncSong();
    }
    if (take != nullptr)
    {
        if (engine.isMuted())
            endTake (true);  // PANIC: finished notes stay, held ones go
        else if (takeSawPlaying && ! engine.isPlaying())
            endTake (false);  // stopped
        else
            pollTake();
    }
    if (page == Page::setup && juce::Time::getMillisecondCounter() - setupRefreshedAt > 500)
    {
        setupRefreshedAt = juce::Time::getMillisecondCounter();
        setupView.refresh();  // twice a second: it looks for Python on the PATH
    }
    if (engine.isPlaying() != playingLogged)
    {
        playingLogged = engine.isPlaying();
        logLine (playingLogged ? "Playing" : "Stopped");
    }
    watchAudioDevice();
    tickSetlist();
    tickShowRecording();
    tickMacros();
    refreshSectionStrip();
    sectionStrip.tick();
    stagePads.tick();
    refreshHeader();
    if (! recoveryQuestionOpen)
        autosave->tick (juce::Time::getMillisecondCounterHiRes(), store.version(), store.version() != savedVersion,
                        store.present(), songFile.getFullPathName().toStdString());
    claudePanel->tick();

    if (SoundMatcher::Reply reply; soundMatcher->poll (reply))
    {
        if (reply.scan)
        {
            scanningSamples = false;
            if (reply.error.isNotEmpty())
                sampleStatus = "Scan failed: " + reply.error;
            else
            {
                const int found = reply.summary.value ("samples", 0), skipped = reply.summary.value ("skipped", 0);
                sampleStatus = juce::String (found) + " samples indexed" + (skipped > 0 ? ", " + juce::String (skipped) + " files skipped" : juce::String());
                if (reply.summary.contains ("missingFolders") && ! reply.summary["missingFolders"].empty())
                    sampleStatus << " (" << static_cast<int> (reply.summary["missingFolders"].size()) << " folder(s) not found)";
                loadSampleIndex();
            }
            refreshSampleBrowser();
        }
        else if (reply.recreate)
            finishRecreate (reply);
        else if (reply.freesound)
            finishOnline (reply);
        else
            showMatches (reply);
    }
    pollPreview();
    if (learning && juce::Time::getMillisecondCounterHiRes() > learning->until)
    {
        note ("Learning " + learning->what + ": timed out");
        learning.reset();
    }
    if (--refreshCountdown <= 0)
    {
        refreshCountdown = 30;  // about once a second: devices plugged in or out
        if (analysing)
            refreshRecreate();  // the elapsed time
        controllerHub.refresh();
    }
    syncSong();
    syncPluginCopies();
    tickSynthEditors();
    syncSynthPreset();
    sendClipBank();
    for (auto& row : trackRows)
        row->refreshClipStates();

    juce::String song;
    if (engine.isPlaying())
    {
        const auto beat = engine.beatInBar();
        song << "Playing   bar " << juce::String (static_cast<juce::int64> (engine.barCount()))
             << "  beat " << juce::String (static_cast<int> (beat) + 1);
    }
    else
    {
        song << "Stopped";
    }
    song << "   " << juce::String (store.present().bpm, 2) << " BPM";
    const auto pending = store.pendingLabels();
    song << "\nWaiting for the next bar: ";
    if (pending.empty())
        song << "nothing";
    for (std::size_t i = 0; i < pending.size(); ++i)
        song << (i > 0 ? ", " : "") << juce::String (pending[i]);
    if (const auto bytes = clipLoader.totalBytes(); bytes > 0 || clipLoader.loadingCount() > 0)
    {
        song << "\nAudio in memory: " << juce::String (static_cast<double> (bytes) / 1.0e6, 1) << " MB";
        if (const auto loading = clipLoader.loadingCount(); loading > 0)
            song << ", loading " << loading;
    }
    if (const auto rec = showRecorder.status(); rec.recording || rec.frames > 0)
        song << "\nShow recording " << (rec.recording ? "on: " : "stopped: ") << juce::String (static_cast<double> (rec.bytes) / 1.0e6, 1)
             << " MB, dropped " << juce::String (static_cast<juce::int64> (rec.dropped));
    const bool countingIn = take != nullptr && (engine.isCountingIn() || ! takeSawPlaying);
    recordButton.setColour (juce::TextButton::buttonColourId,
                            take == nullptr ? getLookAndFeel().findColour (juce::TextButton::buttonColourId)
                            : countingIn    ? juce::Colour (0xffd08a2a)
                                            : juce::Colour (0xffc8322c));
    if (take != nullptr)
    {
        song << "\n" << (countingIn ? juce::String ("Count-in... then recording") : juce::String ("Recording take: ") + juce::String (take->recorded())
                                                                                     + (take->recorded() == 1 ? " note" : " notes"));
        if (take->dropped() > 0)
            song << ", " << take->dropped() << " didn't fit (256 notes at most)";
    }
    songLabel.setText (song, juce::dontSendNotification);
    playButton.setButtonText (engine.isPlaying() ? "Stop" : "Start");
    const int playhead = engine.isPlaying() && ! engine.isCountingIn() ? static_cast<int> (engine.beatInBar() * commands::stepsPerBeat) : -1;
    // The playhead shows in the grid when the section shown is the one playing.
    const int bar = engine.sectionBar();
    const auto& present = store.present();
    const int shownPlayhead = playingIndex (present) == editIndex (present) ? playhead : -1;
    for (auto& row : trackRows)
        row->setPlayhead (shownPlayhead, bar);
    if (noteWindow != nullptr && noteWindow->isVisible())
        noteWindow->editor().setPlayhead (shownPlayhead < 0 || bar < 1 ? -1 : ((bar - 1) % noteTrackBars) * commands::stepsPerBar + shownPlayhead);

    const auto s = engine.stats();
    juce::String text;
    juce::String dropouts = "n/a";
    if (auto* device = deviceManager.getCurrentAudioDevice())
        if (const auto xruns = device->getXRunCount(); xruns >= 0)
            dropouts = juce::String (xruns);

    text << "Driver dropouts: " << dropouts << "\n"
         << "Engine overruns: " << juce::String (static_cast<juce::int64> (s.overruns))
         << "   load " << juce::String (100.0 * s.lastLoad, 1) << "%"
         << "   peak " << juce::String (100.0 * s.peakLoad, 1) << "%\n"
         << "Device CPU:      " << juce::String (100.0 * deviceManager.getCpuUsage(), 1) << "%\n"
         << "Blocks:          " << juce::String (static_cast<juce::int64> (s.blocks))
         << "   PANICs " << juce::String (static_cast<juce::int64> (s.panics)) << "\n"
         << "Limiter (-1 dBFS): " << (s.limiterGain < 1.0f ? juce::String (juce::Decibels::gainToDecibels (s.limiterGain), 1) + " dB now" : juce::String ("idle"))
         << "   most " << juce::String (juce::Decibels::gainToDecibels (s.limiterLowestGain), 1) << " dB";
    if (s.badBlocks > 0)
        text << "\nBad audio from the plugin, silenced: " << juce::String (static_cast<juce::int64> (s.badBlocks)) << " blocks";
    if (engine.isInputOn() != micButton.getToggleState())
        setMicOn (engine.isInputOn());  // PANIC switched it off
    if (const float peak = engine.takeInputPeak(); inputsWanted() > 0)
        text << "\nInput: " << (peak > 0.0001f ? juce::String (juce::Decibels::gainToDecibels (peak), 0) + " dB" : juce::String ("silent"))
             << (peak >= 0.99f ? "  TOO LOUD: turn it down on the interface" : "") << (engine.isInputOn() ? "" : "  (Mic is off)");
    if (const int cue = engine.cueChannel(); cue >= 0)
        text << "\nCue: outputs " << juce::String (cue + 1) << "+" << juce::String (cue + 2)
             << (engine.cueActive() ? juce::String ("  (click on the cue only)") : juce::String ("  NOT ON THIS INTERFACE: the click is on the main outputs"));
    statsLabel.setText (text, juce::dontSendNotification);
    pluginLabel.setText (pluginStatusText(), juce::dontSendNotification);

    juce::String monitor ("Controllers\n");
    const auto devices = controllerHub.describe();
    monitor << (devices.isEmpty() ? juce::String ("  no MIDI inputs enabled (Audio settings...)") : "  " + devices.joinIntoString ("\n  "));
    for (const auto& p : mappingProblems)
        monitor << "\n  mapping problem: " << p;
    // CLAUDE.md: PANIC reachable from every controller on stage.
    for (const auto& name : controllerHub.devicesWithoutPanic())
        monitor << "\n  WARNING: no PANIC on " << name << " - Learn MIDI... > PANIC";
    monitor << "\n\nMIDI monitor\n";
    if (learning)
        monitor << "  LEARNING " << learning->what << ": move or press a control (15 s)\n";
    if (monitorLines.isEmpty())
        monitor << "  (move a knob or press a pad)";
    else
        monitor << "  " << monitorLines.joinIntoString ("\n  ");
    monitorLabel.setText (monitor, juce::dontSendNotification);

    const bool isMuted = engine.isMuted();
    unmuteButton.setEnabled (isMuted);
    const auto deviceState = deviceWatch.state();
    const bool banner = isMuted || deviceState == DeviceWatch::State::lost || deviceState == DeviceWatch::State::back;
    if (isMuted != mutedShown || banner != bannerShown)
    {
        mutedShown = isMuted;
        resized();
        repaint();
    }
    if (! engine.isToneEnabled() && toneButton.getToggleState())
        toneButton.setToggleState (false, juce::dontSendNotification);
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (background);
    g.setColour (panel);
    g.fillRect (getLocalBounds().removeFromTop (headerHeight));
    if (page == Page::setup)
    {
        for (const auto& bounds : { statusLabel.getBounds().getUnion (statsLabel.getBounds()), pluginLabel.getBounds(), songLabel.getBounds(), monitorLabel.getBounds() })
            g.fillRoundedRectangle (bounds.expanded (8, 4).toFloat(), 8.0f);
        g.setColour (muted);
        g.setFont (juce::FontOptions (14.0f));
        g.drawText ("Test tools", juce::Rectangle<int> (16, toneButton.getY() - 26, 200, 20), juce::Justification::centredLeft);
        g.drawText ("Live DAW " + juce::String (std::string (buildVersion())) + ", phase 21", juce::Rectangle<int> (180, toneButton.getY() - 26, 260, 20), juce::Justification::centredLeft);
    }

    // Banners last, over the panels' bottom edges.
    if (const auto state = deviceWatch.state(); state == DeviceWatch::State::lost || state == DeviceWatch::State::back)
    {
        const double now = juce::Time::getMillisecondCounterHiRes();
        auto banner = getLocalBounds().removeFromBottom (bannerHeight);
        g.setColour (state == DeviceWatch::State::lost ? danger : juce::Colour (0xff2e8b57));
        g.fillRect (banner);
        g.setColour (juce::Colours::white);
        g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
        g.drawText (state == DeviceWatch::State::lost
                        ? "Audio interface lost: reconnecting...  (" + juce::String (static_cast<int> (deviceWatch.lostForMs (now) / 1000.0)) + " s)"
                        : "Audio back after " + juce::String (deviceWatch.lastOutageMs() / 1000.0, 1) + " s - press Start to go on",
                    banner.withTrimmedLeft (otherDeviceButton.isVisible() ? 240 : 0).withTrimmedRight (mutedShown ? 130 : 0), juce::Justification::centred);
    }
    else if (mutedShown)
    {
        auto banner = getLocalBounds().removeFromBottom (44);
        g.setColour (danger);
        g.fillRect (banner);
        g.setColour (juce::Colours::white);
        g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
        g.drawText ("MUTED after PANIC - sound is off until you press Unmute", banner.withTrimmedRight (130), juce::Justification::centred);
    }
}

void MainComponent::resized()
{
    if (claudePanel == nullptr)
        return;  // still being built
    auto area = getLocalBounds();
    auto header = area.removeFromTop (headerHeight).reduced (12, 8);
    // PANIC and Start stay in the same place on every screen.
    panicButton.setBounds (header.removeFromRight (120));
    header.removeFromRight (8);
    playButton.setBounds (header.removeFromRight (84));
    header.removeFromRight (12);
    healthButton.setBounds (header.removeFromRight (getWidth() >= 1100 ? 130 : 96).reduced (0, 6));
    header.removeFromRight (8);
    positionLabel.setBounds (header.removeFromRight (getWidth() >= 1100 ? 170 : 130));
    for (auto* tab : { &makeTab, &playTab, &setupTab })
    {
        tab->setBounds (header.removeFromLeft (74));
        header.removeFromLeft (4);
    }
    header.removeFromLeft (10);
    if (page == Page::make)
    {
        songMenuButton.setBounds (header.removeFromLeft (66).reduced (0, 4));
        header.removeFromLeft (4);
    }
    songTitleLabel.setBounds (header);

    // The banner has its own strip, so it never covers a control.
    const auto deviceState = deviceWatch.state();
    bannerShown = mutedShown || deviceState == DeviceWatch::State::lost || deviceState == DeviceWatch::State::back;
    auto banner = getLocalBounds().removeFromBottom (bannerHeight);
    if (bannerShown)
        area.removeFromBottom (bannerHeight);
    otherDeviceButton.setBounds (banner.removeFromLeft (240).reduced (8, 7));
    unmuteButton.setBounds (banner.removeFromRight (130).reduced (8, 7));
    unmuteButton.setVisible (mutedShown);

    area = area.reduced (14, 12);
    if (claudeOpen())
    {
        claudePanel->setBounds (area.removeFromRight (std::clamp (area.getWidth() / 4, 270, 380)));
        area.removeFromRight (14);
    }
    switch (page)
    {
        case Page::make:  layoutMake (area); break;
        case Page::play:  layoutPlay (area); break;
        case Page::setup: layoutSetup (area); break;
    }
}

void MainComponent::layoutMake (juce::Rectangle<int> area)
{
    auto row = area.removeFromTop (36);
    claudeButton.setBounds (row.removeFromRight (76));
    row.removeFromRight (8);
    tempoLabel.setBounds (row.removeFromLeft (56));
    tempoSlider.setBounds (row.removeFromLeft (std::min (200, row.getWidth() / 3)));
    row.removeFromLeft (8);
    metronomeButton.setBounds (row.removeFromLeft (92));
    row.removeFromLeft (6);
    recordButton.setBounds (row.removeFromLeft (100));
    row.removeFromLeft (6);
    const int each = std::min (190, (row.getWidth() - 6) / 2);
    undoButton.setBounds (row.removeFromLeft (each));
    row.removeFromLeft (6);
    redoButton.setBounds (row.removeFromLeft (each));

    area.removeFromTop (10);
    sectionStrip.setBounds (area.removeFromTop (46));
    area.removeFromTop (8);
    row = area.removeFromTop (30);
    for (auto it = barViewButtons.rbegin(); it != barViewButtons.rend(); ++it)
        it->setBounds (row.removeFromRight (32).reduced (1, 0));
    barViewLabel.setBounds (row.removeFromRight (36));
    for (auto [button, width] : { std::pair<juce::Component*, int> { &sectionMenuButton, 84 }, { &orderButton, 70 }, { &gridButton, 62 }, { &effectsButton, 80 }, { &feelButton, 124 } })
    {
        button->setBounds (row.removeFromLeft (width));
        row.removeFromLeft (6);
    }

    auto bottom = area.removeFromBottom (44).withTrimmedTop (6);
    addSoundButton.setBounds (bottom.removeFromLeft (150));
    cancelQueuedButton.setBounds (bottom.removeFromRight (124));
    waitForBarToggle.setBounds (bottom.removeFromRight (210));
    area.removeFromTop (8);
    trackViewport.setBounds (area);
    const int rows = static_cast<int> (trackRows.size());
    trackList.setSize (trackViewport.getMaximumVisibleWidth(), rows * TrackRow::height);
    for (int i = 0; i < rows; ++i)
        trackRows[static_cast<std::size_t> (i)]->setBounds (0, i * TrackRow::height, trackList.getWidth(), TrackRow::height);
}

void MainComponent::layoutPlay (juce::Rectangle<int> area)
{
    auto row = area.removeFromTop (44);
    claudeButton.setBounds (row.removeFromRight (76).reduced (0, 4));
    row.removeFromRight (8);
    recordShowButton.setBounds (row.removeFromRight (120).reduced (0, 4));
    if (inputsWanted() > 0)
    {
        row.removeFromRight (8);
        micButton.setBounds (row.removeFromRight (100).reduced (0, 4));
    }
    row.removeFromRight (8);
    stageLabel.setBounds (row);

    auto performance = area.removeFromBottom (64);
    nextSongButton.setBounds (performance.removeFromRight (std::max (190, performance.getWidth() / 3)));
    performance.removeFromRight (8);
    filterLabel.setBounds (performance.removeFromLeft (46));
    filterKnob.setBounds (performance.removeFromLeft (150));
    performance.removeFromLeft (8);
    repeatButton.setBounds (performance.removeFromLeft ((performance.getWidth() - 8) / 2));
    performance.removeFromLeft (8);
    throwButton.setBounds (performance);

    area.removeFromBottom (10);
    row = area.removeFromBottom (32);
    switchAtBox.setBounds (row.removeFromLeft (190));
    row.removeFromLeft (8);
    followToggle.setBounds (row.removeFromLeft (150));
    setlistButton.setBounds (row.removeFromRight (90));
    row.removeFromRight (6);
    gridButton.setBounds (row.removeFromRight (62));
    row.removeFromRight (6);
    orderButton.setBounds (row.removeFromRight (70));

    area.removeFromBottom (10);
    if (! stageMutes.empty())
    {
        // Every track, two rows if there are many.
        const int n = static_cast<int> (stageMutes.size()), columns = n <= 8 ? n : (n + 1) / 2, rows = n <= 8 ? 1 : 2;
        const auto mutes = area.removeFromBottom (rows * 40);
        const int width = (mutes.getWidth() + 6) / columns;
        for (int i = 0; i < n; ++i)
            stageMutes[static_cast<std::size_t> (i)]->setBounds (mutes.getX() + (i % columns) * width, mutes.getY() + (i / columns) * 40 + 4, width - 6, 34);
    }
    area.removeFromBottom (6);
    area.removeFromTop (6);
    if (wordsShown)
    {
        wordsView.setBounds (area.removeFromRight (area.getWidth() * 9 / 20));
        area.removeFromRight (10);
    }
    stagePads.setBounds (area);
}

void MainComponent::layoutSetup (juce::Rectangle<int> area)
{
    auto left = area.removeFromLeft (std::min (620, area.getWidth() * 55 / 100));
    area.removeFromLeft (24);
    setupView.setBounds (left.removeFromTop (setupView.neededHeight()));
    left.removeFromTop (6);
    const auto cells = [&left] (std::initializer_list<juce::Component*> components) {
        auto row = left.removeFromTop (32);
        const int width = (row.getWidth() + 8) / static_cast<int> (components.size());
        for (auto* c : components)
            c->setBounds (row.removeFromLeft (width).withTrimmedRight (8));
        left.removeFromTop (6);
    };
    cells ({ &inputButton, &cueButton, &clockButton });
    left.removeFromTop (24);
    cells ({ &toneButton, &levelLabel, &levelSlider, &testNoteButton });
    cells ({ &testSynthButton, &killHostButton, &freezeButton });

    statusLabel.setBounds (area.removeFromTop (76).reduced (8, 0));
    statsLabel.setBounds (area.removeFromTop (110).reduced (8, 0));
    area.removeFromTop (14);
    pluginLabel.setBounds (area.removeFromTop (128).reduced (8, 0));
    area.removeFromTop (14);
    songLabel.setBounds (area.removeFromTop (66).reduced (8, 0));
    area.removeFromTop (14);
    monitorLabel.setBounds (area.reduced (8, 0).withTrimmedBottom (4));
}
}
