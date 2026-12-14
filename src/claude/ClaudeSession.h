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
    /** A tool the app answers after a while (Kind::later: a Freesound search or download).
        Start it and return true; call ClaudeSession::finishLater with the ticket when it's done,
        on the message thread. False: the app can't do it (sent to Claude as an error). */
    virtual bool startLater (int ticket, const std::string& name, const nlohmann::json& input)
    {
        (void) ticket;
        (void) name;
        (void) input;
        return false;
    }
    /** The turn stopped while a later tool ran: its result is no longer wanted. */
    virtual void cancelLater (int ticket) { (void) ticket; }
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
    /** Finishes a tool the host started with startLater: an edit (checked by vetoTool, then
        applied), an error, or a query (message: the answer for Claude; label: the panel's line).
        Tickets of a stopped turn are ignored. When the round's last tool is done, the turn goes on. */
    void finishLater (int ticket, commands::ToolOutcome outcome);
    /** Tools the host is still working on. */
    bool waiting() const noexcept { return ! pending.empty(); }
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
    nlohmann::json carryOut (const std::string& id, const std::string& name, const nlohmann::json& input,
                             commands::ToolOutcome outcome, std::size_t entry);
    void continueRound();
    void dropPending (const std::string& why);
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

    struct Pending
    {
        int ticket = 0;
        std::string id, name;
        nlohmann::json input;
        std::size_t slot = 0;   // in heldResults
        std::size_t entry = 0;  // the transcript line that says it's working
    };
    std::vector<Pending> pending;
    nlohmann::json heldResults = nlohmann::json::array();  // this round's results, while some wait
    std::size_t runningSlot = 0;                           // runTool's slot in this round
    int nextTicket = 1;
};
}
