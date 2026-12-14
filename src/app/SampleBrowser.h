#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "app/OnlineBrowser.h"
#include "samples/SampleIndex.h"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace livedaw
{
/** The sample browser (docs/phase13-samples.md): the folders to index, a search over the index,
    clicking a result to hear it, and putting it on a drum track. It changes nothing itself: the
    window acts through its callbacks. */
class SampleBrowser final : public juce::Component, private juce::ListBoxModel
{
public:
    std::function<void()> onAddFolder, onScan;
    std::function<void (int)> onRemoveFolder;
    std::function<void (const samples::Sample&)> onPreview;
    std::function<void (const samples::Sample&, const std::string& trackId)> onUse;

    SampleBrowser();

    struct State
    {
        const samples::Index* index = nullptr;  // null before the first scan
        int indexGeneration = 0;                // goes up when the index is replaced
        juce::StringArray folders;
        juce::String status;                    // "Scanning..." or the last scan's summary
        bool scanning = false;
        std::vector<std::pair<std::string, std::string>> drumTracks;  // id, name
        std::string selectedTrack;              // preselect this drum track if present
    };
    void show (const State&);

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    int getNumRows() override;
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
    void selectedRowsChanged (int lastRowSelected) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
    void runSearch();
    std::string chosenTrack() const;

    State state;
    int shownGeneration = -1;
    std::vector<const samples::Sample*> results;
    juce::Label foldersLabel, statusLabel, countLabel;
    juce::TextButton addFolderButton { "Add folder..." }, removeFolderButton { "Remove folder" }, scanButton { "Scan" };
    juce::TextEditor searchBox;
    juce::ComboBox roleBox, kindBox, trackBox;
    juce::ListBox list { "Samples", this };
    juce::TextButton useButton { "Use on track" };
};

/** A window holding the browser (Library tab) and Freesound (Online tab). Closing it only hides it. */
class SampleBrowserWindow final : public juce::DocumentWindow
{
public:
    SampleBrowserWindow();
    SampleBrowser& browser() noexcept { return sampleBrowser; }
    OnlineBrowser& online() noexcept { return onlineBrowser; }
    void showOnline() { tabs.setCurrentTabIndex (1); }
    void closeButtonPressed() override { setVisible (false); }

private:
    SampleBrowser sampleBrowser;
    OnlineBrowser onlineBrowser;
    juce::TabbedComponent tabs { juce::TabbedButtonBar::TabsAtTop };
};
}
