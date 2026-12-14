#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

namespace livedaw
{
/** First-run setup (docs/phase20-ready-for-real-use.md): a few steps, each showing whether it's
    done and a button that does it. The app supplies the steps; nothing here is required. */
class SetupView final : public juce::Component
{
public:
    struct Step
    {
        juce::String title;
        juce::String status;  // what's set up now, or what's missing
        bool done = false;
        juce::String buttonText;
        std::function<void()> action;
    };

    std::function<std::vector<Step>()> steps;
    std::function<void()> onClose;

    SetupView();
    /** Reads the steps again (the app calls this while the window is open). */
    void refresh();

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr int rowHeight = 92;

private:
    std::vector<Step> shown;
    std::vector<std::unique_ptr<juce::TextButton>> buttons;
    juce::Label intro;
    juce::TextButton closeButton { "Done" };
};

class SetupWindow final : public juce::DocumentWindow
{
public:
    SetupWindow();
    SetupView& view() noexcept { return setup; }
    void closeButtonPressed() override { setVisible (false); }

private:
    SetupView setup;
};
}
