#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

#include "claude/ClaudeSession.h"
#include "claude/SidecarClient.h"

#include <memory>

namespace livedaw
{
/** The Claude panel (docs/phase6-claude-panel.md): the conversation, a text box, Stop and
    New conversation. Every change goes through the host, i.e. the command store. Message thread. */
class ClaudePanel final : public juce::Component
{
public:
    /** settings: where claudePython, claudeModel, claudeEffort and claudeScript are read from. */
    ClaudePanel (claude::SessionHost&, juce::PropertiesFile& settings);
    ~ClaudePanel() override;

    /** Call often (the main window's timer): takes the sidecar's events. */
    void tick();
    /** PANIC: stop any request in progress, so nothing Claude was doing lands afterwards. */
    void panic();
    /** A tool the app finished later (a Freesound search or download): see ClaudeSession::finishLater. */
    void finishLater (int ticket, commands::ToolOutcome outcome) { session->finishLater (ticket, std::move (outcome)); }
    /** Whether the text box has the keyboard (so Space types instead of playing). */
    bool isTyping() const;
    /** Show mode (docs/phase19-show-mode.md): the switch's state, and a call when it's flipped. */
    bool showMode() const { return showToggle.getToggleState(); }
    /** The Play screen turns show mode on by itself; that isn't remembered as the user's choice. */
    void setShowMode (bool);
    std::function<void (bool)> onShowMode;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    struct Link;  // the sidecar client and the session's transport
    void send();
    void refresh();
    juce::String statusText() const;

    claude::SessionHost& host;
    juce::PropertiesFile& settings;
    std::unique_ptr<Link> link;
    std::unique_ptr<claude::ClaudeSession> session;
    claude::SidecarState shownState = claude::SidecarState::stopped;
    juce::String sidecarProblem;
    std::uint64_t shownVersion = ~std::uint64_t {};

    juce::Label title { {}, "Claude" };
    juce::Label status;
    juce::TextEditor conversation;
    juce::TextEditor input;
    juce::TextButton sendButton { "Send" };
    juce::TextButton newButton { "New chat" };
    juce::ToggleButton showToggle { "Show mode" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ClaudePanel)
};
}
