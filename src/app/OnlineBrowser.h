#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <nlohmann/json.hpp>

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace livedaw
{
/** The Samples window's Online tab (docs/phase15-find-sounds-online.md): the Freesound key,
    a search, clicking a result to hear its preview, and putting it on a drum or audio track.
    It changes nothing itself: the window acts through its callbacks. */
class OnlineBrowser final : public juce::Component, private juce::ListBoxModel
{
public:
    std::function<void (const juce::String& key)> onSaveKey;
    std::function<void (const juce::String& query, bool nonCommercial)> onSearch;
    std::function<void (const juce::File& preview)> onPreview;
    std::function<void (const nlohmann::json& sound, const std::string& trackId)> onUse;

    OnlineBrowser();

    struct State
    {
        bool hasKey = false;
        bool busy = false;                   // a search or download is running
        juce::String status;                 // what happened last
        nlohmann::json results = nlohmann::json::array();  // the sidecar's search results
        int resultsGeneration = 0;           // goes up with each new set of results
        std::vector<std::pair<std::string, std::string>> tracks;  // drum and audio tracks: id, name
        std::string selectedTrack;
        juce::StringArray credits;           // the song's credits, one line each
    };
    void show (const State&);

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    int getNumRows() override;
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
    void selectedRowsChanged (int lastRowSelected) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
    std::string chosenTrack() const;
    void search();
    void use (int row);

    State state;
    int shownGeneration = -1;
    juce::Label keyLabel, statusLabel, creditsLabel;
    juce::TextEditor keyBox, searchBox;
    juce::TextButton saveKeyButton { "Save key" }, searchButton { "Search" }, useButton { "Use on track" };
    juce::ToggleButton nonCommercial { "Allow non-commercial (CC BY-NC)" };
    juce::ComboBox trackBox;
    juce::ListBox list { "Online", this };
};
}
