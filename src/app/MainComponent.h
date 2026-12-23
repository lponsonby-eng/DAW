#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "app/WordsView.h"
#include "app/AudioHost.h"
#include "common/DeviceWatch.h"
#include "app/KeepAwake.h"
#include "app/SectionStrip.h"
#include "app/SongOrder.h"
#include "app/SessionGrid.h"
#include "app/SetupWindow.h"
#include "app/EffectsWindow.h"
#include "app/SetlistWindow.h"
#include "app/HoldButton.h"
#include "sync/ClockSender.h"
#include "record/ShowRecorder.h"
#include "app/SoundFinder.h"
#include "app/RecreateWindow.h"
#include "recreate/Recreate.h"
#include "samples/SampleIndex.h"
#include "commands/Autosave.h"
#include "app/ClaudePanel.h"
#include "app/ControllerHub.h"
#include "app/NoteEditor.h"
#include "app/SoundMatcher.h"
#include "app/TrackRow.h"
#include "clips/AudioFileDecoder.h"
#include "clips/ClipLoader.h"
#include "commands/CommandStore.h"
#include "commands/ShowMode.h"
#include "logs/SessionLog.h"
#include "commands/NoteRecorder.h"
#include "commands/SongSync.h"
#include "engine/Engine.h"
#include "plugins/HostSupervisor.h"
#include "plugins/PluginSlot.h"

namespace livedaw
{
/** Main view: audio device, test tone, one out-of-process plugin, transport, song edits with
    undo and the next-bar queue, PANIC and live stats. Every song edit goes through the
    command store (/src/commands). */
class MainComponent final : public juce::Component,
                            private juce::Timer,
                            private juce::ChangeListener,
                            private claude::SessionHost,
                            public juce::FileDragAndDropTarget,
                            public juce::DragAndDropTarget
{
public:
    MainComponent();
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    void paintOverChildren (juce::Graphics&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragMove (const juce::StringArray&, int x, int y) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int x, int y) override;
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragMove (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;

    /** PANIC from anywhere in the UI (button, Escape key; controllers in phase 5). */
    void panic();

private:
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void handleControl (const ControllerHub::Event&);
    void showLearnMenu();
    void startLearning (controllers::Action, int track, const juce::String& what);
    void loadControllerMappings();

    // The three screens (docs/phase21-redesign.md): Make builds songs, Play performs them, Setup
    // holds everything technical. A component is visible only on its screens.
    enum class Page { make, play, setup };
    Page page = Page::make;
    bool showModeByPlay = false;  // the Play screen turned Claude's show mode on
    bool claudeOpenMake = true, claudeOpenPlay = false;
    bool claudeOpen() const { return page == Page::make ? claudeOpenMake : page == Page::play && claudeOpenPlay; }
    void setPage (Page);
    void updatePageVisibility();
    void layoutMake (juce::Rectangle<int>);
    void layoutPlay (juce::Rectangle<int>);
    void layoutSetup (juce::Rectangle<int>);
    /** True (with a line in the monitor) if the Play screen locks this: nothing on stage edits by accident. */
    bool lockedOnStage (const juce::String& what);
    void showSongMenu();
    void showAddSoundMenu();
    void refreshHeader();
    juce::TextButton makeTab { "Make" }, playTab { "Play" }, setupTab { "Setup" };
    juce::TextButton songMenuButton { "Song" }, addSoundButton { "+ Add a sound" }, sectionMenuButton { "Section..." }, claudeButton { "Claude" };
    juce::TextButton healthButton { "Audio" };  // one light: green when ready to play, else what's wrong
    juce::Label positionLabel, stageLabel;
    WordsView wordsView;  // the playing section's lyrics or notes, if the song has any
    bool wordsShown = false;
    void editWords (const std::string& sectionId);
    juce::TextButton feelButton { "Swing and key" };
    void showFeelMenu();
    std::vector<std::unique_ptr<juce::TextButton>> stageMutes;  // the Play screen's track buttons
    bool bannerShown = false;

    void openAudioSettings();
    void initialiseAudio();
    void saveAudioSettings();
    void refreshStatus();
    void startPluginHost();
    void choosePlugin();
    void usePlugin (const juce::String& path);
    void sendTestNote (bool on);
    juce::String pluginStatusText();

    // Sound match (phase 7): find presets like an audio file, and keep the synth on the song's preset.
    void matchSound (const juce::File& audio);
    void showMatches (const SoundMatcher::Reply&);
    juce::File patchesFolder() const;
    void syncSynthPreset();
    juce::String presetStatusText (int copy);
    // The synth's own window (phase 21): opened by the host process; closing it saves the sound with the song.
    struct SynthEditing
    {
        bool open = false;
        std::string trackId;            // "" for the keys' synth in a song with no synth track
        std::uint64_t saveRequest = 0;  // waiting for the host to save it
        std::string file;               // where, relative to the song
        double saveBy = 0.0;
    };
    std::array<SynthEditing, commands::maxSynthTracks> editing;
    std::function<void()> afterSoundsKept;
    void editSynthSound (const std::string& trackId);
    void keepSound (int copy);
    void tickSynthEditors();
    void closeSynthEditors();
    /** Saves what open synth windows have changed, then runs next. */
    void whenSoundsKept (std::function<void()> next);

    /** Sends a song edit through the command store: now, or queued for the next bar. */
    void edit (const commands::Command&, const juce::String& label, const std::optional<std::string>& coalesceKey = {});
    void syncSong();
    void refreshSongControls();
    void togglePlay();
    // Recording takes from the keys (phase 10).
    void toggleRecord();
    void startTake();
    void endTake (bool dropHeld);
    void pollTake();
    void applyTake();
    void rebuildTrackRows (const commands::Song&);
    void newSong();
    void openSong();
    void openSongFile (const juce::File&);

    // The setlist (docs/phase17a-setlist.md).
    void showSetlist();
    void newSetlist();
    void openSetlist();
    void openSetlistFile (const juce::File&);
    void addSetlistSongs();
    void changeSetlist (setlist::Setlist);
    void nextSong();
    /** Opens the setlist's song at index, asking about unsaved changes first. */
    void openSetlistSong (int index);
    void tickSetlist();
    void refreshSetlistControls();
    /** Asks Save / Discard / Cancel if the song has unsaved changes; then runs next (not on Cancel). */
    void whenSongSaved (std::function<void()> next);
    static std::vector<std::string> songMediaFiles (const commands::Song&);

    // The cue output and recording the show (docs/phase17b-cue-and-recording.md).
    void showCueMenu();
    // A microphone or instrument (settings: inputFirst, inputCount, inputLevel, inputReverb).
    void showInputMenu();
    void openInput (int firstChannel, int channels);  // channels 0: none
    void applyInput();
    int inputsWanted() const { return settings->getIntValue ("inputCount", 0); }
    void setMicOn (bool);
    void setCueOutput (int firstChannel);
    void applyCue();
    void toggleShowRecording();
    void showRecordingMenu();
    juce::File recordingsFolder() const;
    void tickShowRecording();
    void saveSong (bool chooseFile);
    void writeSong (const juce::File&);
    juce::File songFolder() const;
    void updateWantedClips();
    void sendClipBank();
    TrackRow::ClipState clipStateFor (const commands::Clip&) const;
    void chooseAudio (std::function<void (const std::string& relativePath)> then);
    std::string importAudio (const juce::File& file, juce::String& error);
    void addAudioTrack();
    void addSynthTrack();
    void openNotes (const std::string& trackId);
    void refreshNoteEditor (const commands::Song& projected);
    void addClip (const std::string& trackId, int bar);
    void copyClipsTo (const juce::File& newFolder);
    void undo();
    void redo();

    // What the Claude panel's tool loop needs: the same edit path as the UI.
    std::string songState() override;
    commands::Song projectedSong() override { return store.projected(); }
    std::string editedSection() override { return editSectionId (store.projected()); }
    std::string applyEdit (const std::vector<commands::Command>&, const std::string& label) override;
    std::string vetoTool (const commands::ToolOutcome&) override;
    commands::ShowGuard showGuard;  // show mode (phase 19)
    std::string undoLatest() override;
    std::string answerQuery (const std::string& name, const nlohmann::json& input) override;
    std::string prepareInput (const std::string& name, nlohmann::json& input) override;
    bool startLater (int ticket, const std::string& name, const nlohmann::json& input) override;
    void cancelLater (int ticket) override;
    std::vector<std::string> audioFilesInSongFolder() const;

    std::unique_ptr<juce::PropertiesFile> settings;
    // One slot and watchdog per plugin copy (docs/phase16b-synths.md): copy n plays the n-th synth
    // track. Slots are made up front (null if shared memory couldn't be set up); copies after the
    // first get a running host only while the song has that many synth tracks.
    std::array<std::unique_ptr<PluginSlot>, commands::maxSynthTracks> slots;
    // Declared before the engine so it outlives it: the engine pushes into its ring.
    record::ShowRecorder showRecorder;
    Engine engine;
    commands::CommandStore store { commands::defaultSong() };
    commands::SongSync songSync { store, engine.songs() };
    ClipLoader clipLoader { decodeAudioFile };
    bool bankUnsent = false;
    AudioHost audioHost { engine };
    std::array<std::unique_ptr<HostSupervisor>, commands::maxSynthTracks> supervisors;
    /** Starts the hosts of copies the song needs and stops the others. */
    void syncPluginCopies();
    /** The synth track the keys play and Record records into ("" for none): its copy goes to the engine. */
    std::string keysTrackId;
    void selectKeysTrack (const std::string& trackId);
    /** The selected synth track's copy, after making sure the selection names a synth track. */
    int keysCopy (const commands::Song&);
    juce::AudioDeviceManager deviceManager;
    ControllerHub controllerHub { deviceManager, engine };
    juce::StringArray monitorLines;
    // The session log and crash reports (phase 20).
    logs::SessionLog sessionLog;
    std::filesystem::path logFolder;
    void note (const juce::String& line);  // to the MIDI monitor and the session log
    void logLine (const juce::String& line);
    void startLogging();
    void offerCrashReport (const std::filesystem::path& report);
    bool playingLogged = false;
    // First-run setup (phase 20).
    SetupView setupView;
    juce::uint32 setupRefreshedAt = 0;
    std::vector<SetupView::Step> setupSteps();
    juce::StringArray mappingProblems;
    int refreshCountdown = 0;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String slotError;

    juce::TextButton audioSettingsButton { "Audio settings..." };
    juce::TextButton toneButton { "Test tone" };
    juce::Slider levelSlider;
    juce::Label levelLabel { {}, "Tone level" };
    juce::TextButton panicButton { "PANIC" };
    juce::TextButton unmuteButton { "Unmute" };
    juce::TextButton loadPluginButton { "Load plugin..." };
    juce::TextButton testSynthButton { "Use test synth" };
    juce::TextButton testNoteButton { "Hold: a note" };
    juce::TextButton killHostButton { "Crash the plugin" };
    juce::TextButton matchButton { "Match a sound..." };
    juce::TextButton playButton { "Start" };
    juce::Slider tempoSlider;
    juce::Label tempoLabel { {}, "Tempo" };
    juce::TextButton metronomeButton { "Metronome" };
    juce::ToggleButton waitForBarToggle { "Edits wait for the next bar" };
    juce::TextButton cancelQueuedButton { "Cancel queued" };
    juce::TextButton undoButton { "Undo" };
    juce::TextButton redoButton { "Redo" };
    juce::Label songLabel;
    juce::TextButton newButton { "New" }, openButton { "Open..." }, saveButton { "Save" }, saveAsButton { "Save as..." };
    juce::Label songTitleLabel;
    juce::TextButton addAudioButton { "Add audio track..." };
    juce::TextButton addSynthButton { "Add synth track" };
    juce::TextButton effectsButton { "Effects..." };
    std::unique_ptr<EffectsWindow> effectsWindow;
    juce::TextButton setlistButton { "Setlist..." };
    juce::TextButton cueButton { "Cue: off" }, inputButton { "Input: off" }, micButton { "Mic off" };
    juce::TextButton recordShowButton { "Record show" };
    bool showRecordingWanted = false;  // the button is on (a new file follows a sample rate change)
    std::string showRecordingError;    // shown once
    juce::TextButton nextSongButton { "Next song  (N)" };
    std::unique_ptr<SetlistWindow> setlistWindow;
    std::unique_ptr<juce::FileChooser> setlistChooser;
    setlist::Setlist setlist;
    juce::File setlistFile;
    int setlistPos = -1;          // the song open now, in the setlist (-1: not from it)
    bool nextSongArmed = false;   // opening the next song when the playing section ends
    std::uint64_t sectionEndStopsSeen = 0;
    juce::String prefetchedPath;  // the next song whose files are prefetching
    bool askingAboutUnsaved = false;
    juce::Slider filterKnob;  // the master filter (phase 16): a performance control, not saved
    juce::Label filterLabel;
    // Performance macros and MIDI clock (docs/phase17c-clock-and-macros.md).
    HoldButton repeatButton { "Repeat 1/8" }, throwButton { "Throw" };
    juce::TextButton clockButton { "Clock: off" };
    std::unique_ptr<juce::MidiOutput> clockOutput;
    std::unique_ptr<sync::ClockSender> clockSender;
    void showRepeatMenu();
    void showClockMenu();
    void openClockOutput (const juce::String& identifier);
    void tickMacros();
    juce::TextButton recordButton { "Record keys" };
    // The audio interface dropping out (phase 11).
    DeviceWatch deviceWatch;
    KeepAwake keepAwake;  // no sleep or screen saver while the app runs
    double deviceWatchAt = 0.0;
    DeviceWatch::State deviceStateShown = DeviceWatch::State::idle;
    juce::Component::SafePointer<juce::DialogWindow> audioSettingsWindow;
    juce::TextButton otherDeviceButton { "Use another device..." };
    void watchAudioDevice();
    bool reopenAudioDevice();
    std::unique_ptr<commands::NoteRecorder> take;  // while recording
    std::string takeTrackId;
    std::string takeSection;  // the section a take records into: the one playing
    std::uint64_t takeKey = 0;  // its sectionKey; a take ends when another section starts
    /** The section the engine is playing (or will start from), in this song; -1 if unknown. */
    int playingIndex (const commands::Song&) const;
    bool takeSawPlaying = false;
    double takeLastPosition = 0.0;
    std::uint64_t takeVersion = 0;  // the store's version when the take last looked
    std::unique_ptr<NoteEditorWindow> noteWindow;
    std::string noteTrackId;  // the synth track the note editor shows
    int noteTrackBars = 1;
    // Sections (phase 12): the one the grid and note editor show and edit ("" until chosen: the first).
    std::string editSection;
    int editIndex (const commands::Song& song) const { return std::max (0, song.sectionIndex (editSection)); }
    const std::string& editSectionId (const commands::Song& song) const { return song.sections[static_cast<std::size_t> (editIndex (song))].id; }
    juce::Component trackList;
    juce::Viewport trackViewport;
    // Sections (phase 12).
    SectionStrip sectionStrip;
    SectionStrip stagePads { true };
    juce::ComboBox switchAtBox;
    juce::ToggleButton followToggle { "Follow song order" };
    juce::TextButton orderButton { "Order..." };
    std::unique_ptr<SongOrderWindow> orderWindow;
    // The session grid (phase 18).
    juce::TextButton gridButton { "Grid..." };
    std::unique_ptr<SessionGridWindow> gridWindow;
    void showGrid();
    void refreshGrid (const commands::Song&);
    void launchNextSection();
    juce::Label barViewLabel;
    std::array<juce::TextButton, commands::maxPatternBars> barViewButtons;
    int viewBar = 0;  // which bar of the drum patterns the grid shows
    void launchSection (int index);
    void showSection (int index);
    void showSectionMenu (int index);
    void addSection();
    void renameSection (const std::string& id);
    void refreshSectionStrip();
    void setViewBar (int bar);
    std::vector<std::unique_ptr<TrackRow>> trackRows;
    std::vector<std::string> shownTrackIds;
    juce::File songFile;
    std::uint64_t savedVersion = 0;
    juce::Label statusLabel;
    juce::Label statsLabel;
    juce::Label pluginLabel;
    juce::Label monitorLabel;
    juce::TextButton freezeButton { "Freeze screen 5 s" };
    juce::TextButton learnButton { "Learn MIDI..." };
    struct Learning
    {
        controllers::Action action;
        int track;
        juce::String what;
        double until;  // ms counter
    };
    std::optional<Learning> learning;

    std::unique_ptr<ClaudePanel> claudePanel;  // after the store and settings it uses
    std::unique_ptr<SoundMatcher> soundMatcher;

    // Samples (phase 13).
    juce::TextButton samplesButton { "Samples..." };
    std::unique_ptr<SoundFinderWindow> sampleWindow;
    juce::StringArray presetIds;                // the synth's presets, once listed
    std::optional<std::string> dropTarget;      // while dragging: the track under the pointer, "" for a new one
    std::optional<std::string> dropTargetAt (juce::Point<int>) const;
    void showDropTarget (std::optional<std::string>);
    void enterFreesoundKey();
    void listPresets();
    const nlohmann::json* onlineResult (const juce::String& sound) const;
    void previewSound (const juce::String& sound);
    /** A sound from the finder or a dropped file, onto a track ("" for a new one). */
    void useSound (const juce::String& sound, const std::string& trackId);
    void tellUser (const juce::String& title, const juce::String& text);
    /** Several commands as one undo step of the musician's own. */
    void applyMine (const std::vector<commands::Command>&, const std::string& label);
    std::optional<samples::Index> sampleIndex;
    int sampleIndexGeneration = 0;
    juce::String sampleStatus;
    bool scanningSamples = false;
    std::string browseForTrack;          // the drum track the browser was opened for
    ClipLoader previewLoader { decodeAudioFile };
    std::string previewName;             // the file being decoded for an audition, "" if none
    juce::File sampleIndexFile() const;
    juce::StringArray sampleFolders() const;
    void setSampleFolders (const juce::StringArray&);
    void loadSampleIndex();
    void openSampleBrowser (const std::string& trackId);
    void refreshSampleBrowser();
    void scanSamples();
    void previewSample (const juce::File&);
    void pollPreview();
    void useSample (const juce::File& file, const std::string& trackId);
    void chooseSampleFile (const std::string& trackId);

    // Freesound (phase 15): searches and downloads run on the analysis sidecar.
    struct OnlineJob
    {
        bool claude = false;   // Claude's tool call (ticket), or the Online tab's
        bool use = false;      // a download, or a search
        int ticket = 0;
        int soundId = 0;       // use: which
        nlohmann::json input;  // use: the tool's input (track_id, bar...)
    };
    std::map<int, OnlineJob> onlineJobs;  // by sidecar request id
    nlohmann::json onlineResults = nlohmann::json::array();
    int onlineGeneration = 0;
    juce::String onlineStatus;
    juce::String freesoundKey() const;
    juce::File freesoundCache() const;
    /** Starts a search or download; 0 (with onlineStatus set) if it can't. */
    int startOnline (const std::string& op, nlohmann::json body);
    void finishOnline (const SoundMatcher::Reply&);
    /** Copies a file into the song's folder (subfolder audio/ or samples/) unless it's already in
        it; returns its path relative to the song, or "" with error set. */
    std::string importInto (const juce::File& file, const juce::String& subfolder, juce::String& error);
    // Recreate (phase 14): take a song apart and build a playable one from it.
    juce::TextButton recreateButton { "Recreate..." };
    std::unique_ptr<RecreateWindow> recreateWindow;
    std::optional<recreate::Analysis> songAnalysis;
    juce::File analysisFolder;  // where songAnalysis and its slices are
    int analysisGeneration = 0;
    juce::String recreateStatus;
    bool analysing = false;
    bool stemsMissing = false;
    double analysisStarted = 0.0;  // ms counter
    void openRecreate();
    void refreshRecreate();
    void startRecreate (const juce::File& song, bool stems);
    void finishRecreate (const SoundMatcher::Reply&);
    /** Builds the song from the analysis and puts it in as one edit. Returns "" or why it can't
        (for the window and for Claude). */
    std::string buildFromAnalysis (const recreate::BuildOptions&);
    /** The song built from the analysis (copying any audio slices it uses into the song's folder),
        or nothing with error set. */
    std::optional<commands::Song> songFromAnalysis (const recreate::BuildOptions&, std::string& error);
    commands::ToolOutcome planWithHost (const std::string& name, const nlohmann::json& input) override;
    // Autosave and crash recovery (phase 11). Ticks are held while the recover question is open.
    std::unique_ptr<commands::Autosave> autosave;
    bool recoveryQuestionOpen = false;
    void offerRecovery (commands::Autosave::Recovery);
    std::array<std::optional<std::string>, commands::maxSynthTracks> presetSent;  // each copy's preset it was last asked for
    std::array<std::uint64_t, commands::maxSynthTracks> presetRequest {};
    std::uint64_t panicsSeen = 0;

    bool mutedShown = false;
    bool testNoteHeld = false;
    std::uint64_t songVersionShown = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
}
