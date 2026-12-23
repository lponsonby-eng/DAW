#include "app/ClaudePanel.h"

#include "app/FindPython.h"

#include "claude/Prompt.h"
#include "commands/Tools.h"

namespace livedaw
{
namespace
{
    const juce::Colour panelColour (0xff2a2135);
    const juce::Colour muted (0xffb3a8bf);
    const juce::Colour good (0xff3fb950);
    const juce::Colour bad (0xffe5483f);
    const juce::Colour you (0xff9ecbff);

    std::string tokensText (std::uint64_t in, std::uint64_t out)
    {
        const auto k = [] (std::uint64_t n) { return n >= 10000 ? std::to_string (n / 1000) + "k" : std::to_string (n); };
        return k (in) + " in / " + k (out) + " out";
    }
}

struct ClaudePanel::Link final : claude::Transport
{
    std::unique_ptr<claude::SidecarClient> client;
    int request (const nlohmann::json& messages) override { return client->request (messages); }
    void cancel (int id) override { client->cancel (id); }
};

ClaudePanel::ClaudePanel (claude::SessionHost& h, juce::PropertiesFile& s) : host (h), settings (s), link (std::make_unique<Link>())
{
    const auto python = findPython (settings.getValue ("claudePython"), "sidecar");
    const auto runPy = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile ("sidecar").getChildFile ("run.py");
    std::vector<std::string> command { python.toStdString(), runPy.getFullPathName().toStdString() };
    if (const auto script = settings.getValue ("claudeScript"); script.isNotEmpty())
        command.insert (command.end(), { "--script", script.toStdString() });  // canned replies, no API calls
    if (python.isEmpty())
        sidecarProblem = "Python is missing. Install the app with its installer, which includes it (or set claudePython in the settings file).";
    else if (! runPy.existsAsFile())
        sidecarProblem = "The sidecar isn't next to the app (" + runPy.getFullPathName() + ").";

    const nlohmann::json configure = {
        { "type", "configure" },
        { "model", settings.getValue ("claudeModel", "claude-opus-5-5").toStdString() },
        // Live use favours quick answers; raise it for harder arranging requests.
        { "effort", settings.getValue ("claudeEffort", "low").toStdString() },
        { "system", claude::systemPrompt() },
        { "tools", commands::toolsForApi() },
    };
    const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory).getFullPathName().toStdString();
    link->client = std::make_unique<claude::SidecarClient> (std::make_unique<claude::ProcessLauncher> (command), configure, temp);
    session = std::make_unique<claude::ClaudeSession> (*link, host);

    addAndMakeVisible (showToggle);
    showToggle.setToggleState (settings.getBoolValue ("showMode", false), juce::dontSendNotification);
    showToggle.setColour (juce::ToggleButton::textColourId, juce::Colours::white);
    showToggle.setWantsKeyboardFocus (false);
    showToggle.setTooltip ("On stage: Claude can't change anything the audience hears. It prepares new sections, greyed in the strip until you launch them.");
    showToggle.onClick = [this] {
        settings.setValue ("showMode", showToggle.getToggleState());
        if (onShowMode)
            onShowMode (showToggle.getToggleState());
        refresh();
    };
    addAndMakeVisible (title);
    title.setFont (juce::FontOptions (18.0f, juce::Font::bold));
    title.setColour (juce::Label::textColourId, juce::Colours::white);
    addAndMakeVisible (status);
    status.setColour (juce::Label::textColourId, muted);
    status.setFont (juce::FontOptions (13.0f));
    status.setJustificationType (juce::Justification::topLeft);

    addAndMakeVisible (conversation);
    conversation.setMultiLine (true, true);
    conversation.setReadOnly (true);
    conversation.setCaretVisible (false);
    conversation.setScrollbarsShown (true);
    conversation.setWantsKeyboardFocus (false);
    conversation.setMouseClickGrabsKeyboardFocus (false);
    conversation.setColour (juce::TextEditor::backgroundColourId, panelColour);
    conversation.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    conversation.setFont (juce::FontOptions (14.0f));

    addAndMakeVisible (input);
    input.setTextToShowWhenEmpty ("Ask Claude to change the song...", muted);
    input.setFont (juce::FontOptions (15.0f));
    input.onReturnKey = [this] { send(); };
    // Esc is PANIC everywhere, including while typing here: let the main window handle it.
    input.onEscapeKey = [this] {
        if (auto* parent = getParentComponent())
            parent->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
    };

    addAndMakeVisible (sendButton);
    sendButton.onClick = [this] {
        if (session->busy())
            session->cancel();
        else
            send();
    };
    addAndMakeVisible (newButton);
    newButton.onClick = [this] { session->reset(); };
    for (auto* b : { &sendButton, &newButton })
    {
        b->setWantsKeyboardFocus (false);
        b->setMouseClickGrabsKeyboardFocus (false);
    }
    refresh();
}

ClaudePanel::~ClaudePanel()
{
    link->client->stop();
}

bool ClaudePanel::isTyping() const { return input.hasKeyboardFocus (false); }

void ClaudePanel::send()
{
    if (sidecarProblem.isNotEmpty())
    {
        refresh();
        return;
    }
    if (session->send (input.getText().toStdString()))
        input.clear();
    refresh();
}

void ClaudePanel::panic()
{
    session->cancel ("PANIC: stopped Claude. Changes it already made stay; Undo takes them back.");
    refresh();
}

void ClaudePanel::tick()
{
    claude::SidecarEvent e;
    while (link->client->poll (e))
    {
        if (e.kind == claude::SidecarEvent::Kind::state)
            shownState = e.state;
        else
            session->handle (e);
    }
    refresh();
}

juce::String ClaudePanel::statusText() const
{
    if (sidecarProblem.isNotEmpty())
        return sidecarProblem;
    juce::String s;
    if (session->busy())
        s = shownState == claude::SidecarState::starting ? "Starting the Claude sidecar..." : "Claude is working...";
    else
        switch (shownState)
        {
            case claude::SidecarState::stopped: s = "Type a request and press Enter."; break;
            case claude::SidecarState::starting: s = "Starting..."; break;
            case claude::SidecarState::ready: s = "Ready."; break;
            case claude::SidecarState::failed: s = "The sidecar couldn't start; sending again retries."; break;
        }
    if (showToggle.getToggleState())
        s << "\nShow mode: Claude only prepares new sections.";
    else if (session->inputTokens() + session->outputTokens() > 0)
        s << "   Tokens this session: " << tokensText (session->inputTokens(), session->outputTokens());
    return s;
}

void ClaudePanel::refresh()
{
    status.setText (statusText(), juce::dontSendNotification);
    sendButton.setButtonText (session->busy() ? "Stop" : "Send");
    newButton.setEnabled (! session->busy());

    if (session->version() == shownVersion)
        return;
    shownVersion = session->version();
    conversation.clear();
    const auto addText = [this] (const juce::String& text, juce::Colour colour, bool bold = false) {
        conversation.setFont (juce::FontOptions (14.0f, bold ? juce::Font::bold : juce::Font::plain));
        conversation.setColour (juce::TextEditor::textColourId, colour);
        conversation.insertTextAtCaret (text);
    };
    for (const auto& entry : session->transcript())
    {
        using K = claude::Entry::Kind;
        switch (entry.kind)
        {
            case K::user:   addText ("You: ", you, true); addText (juce::String (entry.text) + "\n\n", juce::Colours::white); break;
            case K::claude: addText ("Claude: ", juce::Colours::white, true); addText (juce::String (entry.text) + "\n\n", juce::Colours::white); break;
            case K::change:
                addText ((entry.ok ? juce::String (juce::CharPointer_UTF8 ("\xe2\x9c\x93 ")) : juce::String (juce::CharPointer_UTF8 ("\xe2\x9c\x97 "))) + juce::String (entry.text) + ": ",
                         entry.ok ? good : bad, true);
                addText (juce::String (entry.note) + "\n\n", muted);
                break;
            case K::error:  addText (juce::String (entry.text) + "\n\n", bad); break;
            case K::notice: addText (juce::String (entry.text) + "\n\n", muted); break;
        }
    }
    if (session->busy() && (session->transcript().empty() || session->transcript().back().kind != claude::Entry::Kind::claude))
        addText ("Claude is thinking...\n", muted);
    conversation.moveCaretToEnd();
}

void ClaudePanel::setShowMode (bool on)
{
    if (on == showToggle.getToggleState())
        return;
    showToggle.setToggleState (on, juce::dontSendNotification);
    if (onShowMode)
        onShowMode (on);
    refresh();
}

void ClaudePanel::paint (juce::Graphics& g)
{
    g.setColour (panelColour);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);
}

void ClaudePanel::resized()
{
    auto area = getLocalBounds().reduced (12);
    auto top = area.removeFromTop (28);
    newButton.setBounds (top.removeFromRight (96).reduced (0, 2));
    top.removeFromRight (6);
    showToggle.setBounds (top.removeFromRight (105).reduced (0, 2));
    title.setBounds (top);
    status.setBounds (area.removeFromTop (36));
    auto bottom = area.removeFromBottom (40);
    sendButton.setBounds (bottom.removeFromRight (80).reduced (0, 4));
    bottom.removeFromRight (8);
    input.setBounds (bottom.reduced (0, 4));
    area.removeFromBottom (8);
    conversation.setBounds (area);
}
}
