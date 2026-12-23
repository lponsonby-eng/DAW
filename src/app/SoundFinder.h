#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "samples/SampleIndex.h"

#include <nlohmann/json.hpp>

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace livedaw
{
/** One search over every sound there is (docs/phase21-redesign.md): the musician's own samples and
    synth sounds as they type, and Freesound when they press Enter. Click a result to hear it; drag it
    onto a track, or choose a track and press Use. It changes nothing itself: the window acts through
    its callbacks.

    A result is named by a string, which is also what a drag carries: "file:" and a path, "online:" and
    a Freesound id, or "preset:" and a synth preset's id. */
class SoundFinder final : public juce::Component, private juce::ListBoxModel
{
public:
    std::function<void()> onAddFolder, onScan, onEnterKey;
    std::function<void (int)> onRemoveFolder;
    std::function<void (const juce::String& query, bool nonCommercial)> onSearchOnline;
    std::function<void (const juce::String& sound)> onPreview;
    /** trackId "": a new track. */
    std::function<void (const juce::String& sound, const std::string& trackId)> onUse;

    static constexpr const char* filePrefix = "file:";
    static constexpr const char* onlinePrefix = "online:";
    static constexpr const char* presetPrefix = "preset:";
    static bool isSound (const juce::var& dragged);

    SoundFinder();

    struct State
    {
        const samples::Index* index = nullptr;  // null before the first scan
        int indexGeneration = 0;                // goes up when the index is replaced
        juce::StringArray folders;
        bool scanning = false;
        juce::String status;                    // the folders' and the last scan's
        bool hasKey = false;
        bool busy = false;                      // a Freesound search or download is running
        juce::String onlineStatus;
        nlohmann::json online = nlohmann::json::array();  // the sidecar's results
        int onlineGeneration = 0;
        juce::StringArray presets;              // the synth's preset ids
        std::vector<std::pair<std::string, std::string>> tracks;  // id, name
        std::string selectedTrack;              // choose this one when it changes
        juce::StringArray credits;
    };
    void show (const State&);

    void resized() override;
    void paint (juce::Graphics&) override;
    void visibilityChanged() override;

private:
    struct Row
    {
        juce::String id;  // "" for a heading
        juce::String title, detail, right;
    };

    int getNumRows() override { return static_cast<int> (rows.size()); }
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
    void selectedRowsChanged (int lastRowSelected) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
    juce::var getDragSourceDescription (const juce::SparseSet<int>& rowsToDescribe) override;
    void rebuild();
    void searchOnline();
    void use (int row);
    void showFoldersMenu();
    void showFreesoundMenu();
    std::string chosenTrack() const;

    State state;
    bool nonCommercial = false;
    std::vector<Row> rows;
    juce::TextEditor searchBox;
    juce::TextButton searchButton { "Search Freesound" }, foldersButton { "My folders..." }, freesoundButton { "Freesound..." }, useButton { "Use" };
    juce::ComboBox sourceBox, kindBox, trackBox;
    juce::Label statusLabel, dragLabel;
    juce::ListBox list { "Sounds", this };
};

/** Closing it only hides it. */
class SoundFinderWindow final : public juce::DocumentWindow, public juce::DragAndDropContainer
{
public:
    SoundFinderWindow();
    SoundFinder& finder() noexcept { return soundFinder; }
    void closeButtonPressed() override { setVisible (false); }

private:
    SoundFinder soundFinder;
};
}
