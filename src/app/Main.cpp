#include <juce_gui_basics/juce_gui_basics.h>

#include "app/MainComponent.h"
#include "app/Style.h"

namespace livedaw
{
class MainWindow final : public juce::DocumentWindow
{
public:
    explicit MainWindow (const juce::String& name)
        : DocumentWindow (name,
                          juce::Colour (0xff1f1927),
                          DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new MainComponent(), true);
        setResizable (true, true);
        // Never larger than the display (a 1366x768 laptop, or a scaled one).
        const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
        const auto area = display != nullptr ? display->userArea : juce::Rectangle<int> (0, 0, 1280, 720);
        const int width = std::min (1440, area.getWidth() - 16), height = std::min (860, area.getHeight() - 48);
        setResizeLimits (std::min (960, width), std::min (600, height), 10000, 10000);
        centreWithSize (width, height);
        setVisible (true);
        // Focus the content so Escape reaches PANIC without a click first.
        getContentComponent()->grabKeyboardFocus();
    }

    void closeButtonPressed() override
    {
        juce::JUCEApplication::getInstance()->systemRequestedQuit();
    }

private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
};

class Application final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override { return false; }

    void initialise (const juce::String&) override
    {
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
        mainWindow = std::make_unique<MainWindow> (getApplicationName());
    }

    void shutdown() override
    {
        mainWindow = nullptr;
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }
    void systemRequestedQuit() override { quit(); }

private:
    style::LookAndFeel lookAndFeel;  // outlives the window
    std::unique_ptr<MainWindow> mainWindow;
};
}

START_JUCE_APPLICATION (livedaw::Application)
