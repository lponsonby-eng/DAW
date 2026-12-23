#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "commands/Command.h"

#include <array>
#include <functional>
#include <optional>

namespace livedaw
{
/** A synth track's pattern drawn small, in its row: notes as blocks across its bars. A click opens
    the note editor. */
class NoteStrip final : public juce::Component, public juce::SettableTooltipClient
{
public:
    std::function<void()> onClick;
    void show (const commands::Part&);
    void setPlayhead (int patternStep);  // -1 for none
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override
    {
        if (onClick)
            onClick();
    }

private:
    std::vector<commands::Note> notes;
    int bars = 1;
    int playhead = -1;
};

/** A drum step: lit when it's on, with its height showing how hard it hits. Right-click for soft,
    normal or accented. */
class StepButton final : public juce::TextButton
{
public:
    std::function<void()> onMenu;
    void setLevel (int newLevel)
    {
        if (newLevel != level)
        {
            level = newLevel;
            repaint();
        }
    }
    void paintButton (juce::Graphics&, bool over, bool down) override;
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
            juce::TextButton::mouseDown (e);
        else if (onMenu)
            onMenu();
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
            juce::TextButton::mouseUp (e);
    }

private:
    int level = commands::normalLevel;
};

/** One track: name, then 16 step buttons (drum tracks), its clips (audio tracks) or its notes
    (the synth track), then volume,
    pan, mute and solo. It shows a song and reports edits as commands; it never changes the song
    itself. */
class TrackRow final : public juce::Component
{
public:
    using EditFn = std::function<void (const commands::Command&, const juce::String& label, const std::optional<std::string>& coalesceKey)>;

    /** How a clip's file is doing: shown on its chip. */
    struct ClipState
    {
        enum class Kind { loading, ready, failed } kind = Kind::loading;
        juce::String detail;  // the error, or the size
        double originalSeconds = 0.0;  // the file's own length, once ready
    };
    using ClipStateFn = std::function<ClipState (const commands::Clip&)>;
    using AddClipFn = std::function<void (const std::string& trackId, int bar)>;
    using MatchClipFn = std::function<void (const std::string& file)>;  // a clip's file, relative to the song
    using OpenNotesFn = std::function<void (const std::string& trackId)>;

    TrackRow (EditFn onEdit, ClipStateFn clipState, AddClipFn onAddClip, MatchClipFn onMatchClip, OpenNotesFn onOpenNotes);

    /** Shows the track's part in one section (sectionIndex into the song's sections). */
    void show (const commands::Track&, const std::string& sectionId, int sectionIndex, double bpm);
    /** The step in the bar (-1 for none) and the bar within the playing section, counted from 1;
        pass -1 for the step when the section shown isn't playing. */
    void setPlayhead (int step, int bar);
    /** Which bar of the drum patterns to show, from 0; a shorter pattern shows it modulo its length. */
    void setViewBar (int bar) { wantedBar = bar; }
    /** Drum tracks' sample menu (phase 13): choose a file, open the browser for this track. */
    std::function<void (const std::string& trackId)> onChooseSample, onBrowseSamples;
    /** Synth tracks (phase 16b): a click on the name selects the track for the keys. */
    std::function<void (const std::string& trackId)> onSelectSynth, onEditSound;
    /** Whether this synth track is the one the keys play: it shows a KEYS badge. */
    void setKeys (bool);
    /** Updates the clips' loading status (cheap; call from a timer). */
    void refreshClipStates();

    void resized() override;
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;  // right-click on the name: the track menu

    static constexpr int height = 40;

private:
    EditFn edit;
    void showClipMenu (std::size_t index);
    void layoutClips();

    ClipStateFn clipState;
    AddClipFn addClip;
    MatchClipFn matchClip;
    OpenNotesFn openNotes;
    std::string id;
    std::string sectionId;  // the section shown and edited
    int wantedBar = 0;      // the bar the window asks for
    commands::Pattern partSteps {};
    commands::Levels partLevels = commands::normalLevels();
    juce::String sampleName;  // drum tracks playing a sample: its file name, else empty
    commands::Instrument instrument = commands::Instrument::kick;
    void showLengthMenu();
    void addEffectsMenu (juce::PopupMenu&);
    float reverbSend = 0.0f, delaySend = 0.0f, duckAmount = 0.0f;
    int viewBar = 0;        // drum tracks: which bar of the pattern the step buttons show, from 0
    juce::String name;
    bool audio = false, synth = false, keys = false;
    int patternBars = 1;
    NoteStrip noteStrip;
    juce::TextButton soundButton { "Sound" };
    std::vector<commands::Clip> clips;
    juce::Label nameLabel;
    std::array<StepButton, commands::stepsPerBar> steps;
    void showStepMenu (int button);
    double songBpm = 120.0;
    std::vector<std::unique_ptr<juce::TextButton>> clipButtons;
    juce::TextButton addClipButton { "+ clip" };
    juce::Rectangle<int> clipArea;
    juce::Slider volume, pan;
    juce::TextButton menuButton { "..." };  // what a right-click on the name opens
    juce::TextButton muteButton { "M" }, soloButton { "S" };
    int playhead = -1;
};
}
