#pragma once

#include "claude/SidecarClient.h"
#include "commands/Command.h"
#include "commands/Tools.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace livedaw::claude
{
/** Where requests go: the sidecar in the app, a scripted fake in tests. */
class Transport
{
public:
    virtual ~Transport() = default;
    /** Sends the conversation; the reply comes back later as events with the returned id. */
    virtual int request (const nlohmann::json& messages) = 0;
    virtual void cancel (int id) = 0;
};

/** What the session needs from the app. Called on the message thread. */
class SessionHost
{
public:
    virtual ~SessionHost() = default;
    /** The song state sent with each message (describeSong). */
    virtual std::string songState() = 0;
    /** The song as it will be once queued edits land: tool calls are checked against it. */
    virtual commands::Song projectedSong() = 0;
    /** The section the musician is editing: content tools work on it unless Claude names another. */
    virtual std::string editedSection() { return {}; }
    /** Carries out one tool call's commands, now or at the next bar, as the UI would.
        Returns what happened, for Claude: "Queued for the next bar.", "Applied." ... */
    virtual std::string applyEdit (const std::vector<commands::Command>&, const std::string& label) = 0;
    /** Claude's undo tool. Returns what happened, for Claude. */
    virtual std::string undoLatest() = 0;
    /** A tool that only reads (search_samples): its answer, for Claude. The input is valid. */
    virtual std::string answerQuery (const std::string& name, const nlohmann::json& input)
    {
        (void) input;
        return "The app can't answer " + name + ".";
    }
    /** Before a tool call is checked: a chance to turn it into what the song needs, e.g. copy a
        sample from the library into the song's folder and give its song path. Returns "" or why
        the call can't go ahead (sent to Claude as an error). The input may be malformed: leave
        that to the tool's own checks. */
    /** A tool only the app can plan (build_from_analysis): an edit (applied as usual) or an error.
        The input is valid. */
    virtual commands::ToolOutcome planWithHost (const std::string& name, const nlohmann::json& input)
    {
        (void) input;
        return { commands::ToolOutcome::Kind::error, {}, {}, "The app can't do " + name + "." };
    }
    /** Last word on a planned edit or undo, before it's carried out: "" to go ahead, or why not
        (sent to Claude as an error). Show mode (docs/phase19-show-mode.md) refuses here. */
    virtual std::string vetoTool (const commands::ToolOutcome& outcome)
    {
        (void) outcome;
        return {};
    }
    virtual std::string prepareInput (const std::string& name, nlohmann::json& input)
    {
        (void) name;
        (void) input;
        return {};
    }
};

/** One line of the panel's conversation. */
struct Entry
{
    enum class Kind { user, claude, change, error, notice };
    Kind kind = Kind::notice;
    std::string text;   // change: the label
    std::string note;   // change: what happened ("Queued for the next bar.", or what was wrong)
    bool ok = true;     // change
};

/**
 * One conversation with Claude: the tool loop (docs/phase6-claude-panel.md).
 *
 * Message thread only, and it never waits: send() starts a request, and handle() takes the
 * transport's events as they arrive. Every tool call is checked by planToolCall and carried out
 * through the host, i.e. the command store, so the panel can't change the song any other way.
 */
class ClaudeSession
{
public:
    static constexpr int maxRounds = 8;   // round trips for one message
    static constexpr int maxRetries = 2;  // for retryable errors, per round

    ClaudeSession (Transport&, SessionHost&);

    /** Starts a turn. False if the text is empty or a turn is already running. */
    bool send (const std::string& text);
    /** An event from the transport. Events for other requests are ignored. */
    void handle (const SidecarEvent&);
    /** Stops the turn now: nothing more from it reaches the song. Changes made stay (Undo takes them back). */
    void cancel (const std::string& why = "Stopped.");
    /** Forgets the conversation (not the song). Ignored while busy. */
    void reset();

    bool busy() const noexcept { return requestId != 0; }
    const std::vector<Entry>& transcript() const noexcept { return entries; }
    const nlohmann::json& messages() const noexcept { return history; }
    /** Goes up whenever the transcript or busy state changes. */
    std::uint64_t version() const noexcept { return changeCount; }
    /** Tokens used so far: input (including cache reads and writes) and output. */
    std::uint64_t inputTokens() const noexcept { return tokensIn; }
    std::uint64_t outputTokens() const noexcept { return tokensOut; }

private:
    void sendRequest();
    void onMessage (const nlohmann::json& message);
    void onError (const SidecarEvent&);
    nlohmann::json runTool (const nlohmann::json& toolUse);
    void finish();
    void fail (const std::string& why, Entry::Kind kind = Entry::Kind::error);
    void add (Entry);
    void addUsage (const nlohmann::json& message);
    void changed() noexcept { ++changeCount; }

    Transport& transport;
    SessionHost& host;
    nlohmann::json history = nlohmann::json::array();
    std::vector<Entry> entries;
    int requestId = 0;
    std::size_t startLength = 0;  // history size before this turn
    bool toolsRan = false;
    bool appendedToLast = false;  // this turn's text went into the last (user) message
    int rounds = 0;
    int retries = 0;
    std::size_t roundTextStart = 0;  // transcript size when this round's text began
    std::uint64_t changeCount = 0;
    std::uint64_t tokensIn = 0, tokensOut = 0;
};
}
