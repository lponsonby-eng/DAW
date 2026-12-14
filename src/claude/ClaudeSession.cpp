#include "claude/ClaudeSession.h"

#include "commands/ShowMode.h"

#include "commands/Tools.h"

#include <algorithm>

namespace livedaw::claude
{
using nlohmann::json;

ClaudeSession::ClaudeSession (Transport& t, SessionHost& h) : transport (t), host (h) {}

namespace
{
    std::string trim (const std::string& s)
    {
        const auto a = s.find_first_not_of (" \t\r\n");
        if (a == std::string::npos)
            return {};
        return s.substr (a, s.find_last_not_of (" \t\r\n") - a + 1);
    }
}

bool ClaudeSession::send (const std::string& rawText)
{
    const auto text = trim (rawText);
    if (text.empty() || busy())
        return false;

    startLength = history.size();
    toolsRan = false;
    rounds = 0;
    retries = 0;
    add ({ Entry::Kind::user, text, {}, true });

    const json block = { { "type", "text" }, { "text", "<song_state>\n" + host.songState() + "\n</song_state>\n\n" + text } };
    // After a turn that ended early with tool results last, add to that user message, so
    // user and assistant turns still alternate.
    appendedToLast = ! history.empty() && history.back()["role"] == "user";
    if (appendedToLast)
        history.back()["content"].push_back (block);
    else
        history.push_back ({ { "role", "user" }, { "content", json::array ({ block }) } });

    sendRequest();
    return true;
}

void ClaudeSession::sendRequest()
{
    roundTextStart = entries.size();
    requestId = transport.request (history);
    changed();
}

void ClaudeSession::handle (const SidecarEvent& e)
{
    if (! busy() || e.id != requestId)
        return;
    switch (e.kind)
    {
        case SidecarEvent::Kind::text:
            if (entries.empty() || entries.back().kind != Entry::Kind::claude)
                entries.push_back ({ Entry::Kind::claude, {}, {}, true });
            entries.back().text += e.text;
            changed();
            break;
        case SidecarEvent::Kind::message: onMessage (e.message); break;
        case SidecarEvent::Kind::error: onError (e); break;
        case SidecarEvent::Kind::state: break;
    }
}

void ClaudeSession::onError (const SidecarEvent& e)
{
    if (e.retryable && retries < maxRetries)
    {
        ++retries;
        // The failed attempt's partial text goes; the retry streams it again.
        if (entries.size() > roundTextStart)
            entries.resize (roundTextStart);
        sendRequest();
        return;
    }
    if (e.errorKind == "cancelled")
        fail ("Stopped.", Entry::Kind::notice);
    else
        fail (e.text.empty() ? std::string ("Something went wrong talking to Claude.") : e.text);
}

void ClaudeSession::onMessage (const json& message)
{
    retries = 0;
    addUsage (message);
    const auto stop = message.value ("stop_reason", std::string());
    if (stop == "refusal")
        return fail ("Claude declined that request.");
    if (stop == "max_tokens")
        return fail ("Claude's reply was cut off. Try asking for less at once.");

    const json content = message.contains ("content") && message["content"].is_array() ? message["content"] : json::array();
    history.push_back ({ { "role", "assistant" }, { "content", content } });

    heldResults = json::array();
    if (stop != "pause_turn")
        for (const auto& block : content)
            if (block.is_object() && block.value ("type", std::string()) == "tool_use")
            {
                runningSlot = heldResults.size();
                heldResults.push_back (runTool (block));
            }

    if (stop != "pause_turn" && heldResults.empty())
        return finish();
    if (pending.empty())
        continueRound();
    changed();  // else: finishLater goes on when the last one is done
}

void ClaudeSession::continueRound()
{
    if (! heldResults.empty())
    {
        toolsRan = true;
        history.push_back ({ { "role", "user" }, { "content", heldResults } });
        heldResults = json::array();
    }
    if (++rounds >= maxRounds)
        return fail ("Claude took too many steps on that one; stopped.");
    sendRequest();
}

void ClaudeSession::finishLater (int ticket, commands::ToolOutcome outcome)
{
    const auto it = std::find_if (pending.begin(), pending.end(), [ticket] (const Pending& p) { return p.ticket == ticket; });
    if (it == pending.end())
        return;  // a stopped turn's, or finished already
    const auto p = *it;
    pending.erase (it);
    if (outcome.kind == commands::ToolOutcome::Kind::later || outcome.kind == commands::ToolOutcome::Kind::host
        || outcome.kind == commands::ToolOutcome::Kind::undo)
        outcome = { commands::ToolOutcome::Kind::error, {}, {}, "The app couldn't finish " + p.name + "." };
    heldResults[p.slot] = carryOut (p.id, p.name, p.input, std::move (outcome), p.entry);
    if (pending.empty())
        continueRound();
    else
        changed();
}

void ClaudeSession::dropPending (const std::string& why)
{
    if (pending.empty())
        return;
    for (const auto& p : pending)
    {
        host.cancelLater (p.ticket);
        heldResults[p.slot] = { { "type", "tool_result" }, { "tool_use_id", p.id }, { "content", why }, { "is_error", true } };
        if (p.entry < entries.size())
        {
            entries[p.entry].note = why;
            entries[p.entry].ok = false;
        }
    }
    pending.clear();
    // The assistant's tool calls need their results, or the next turn is refused.
    history.push_back ({ { "role", "user" }, { "content", heldResults } });
    heldResults = json::array();
}

json ClaudeSession::runTool (const json& call)
{
    const auto id = call.value ("id", std::string());
    const auto name = call.value ("name", std::string());
    json input = call.contains ("input") ? call["input"] : json::object();

    // The host may first rewrite the input (a library sample becomes a file in the song's
    // folder); the rewritten call is then checked like any other.
    commands::ToolOutcome outcome;
    if (const auto problem = host.prepareInput (name, input); ! problem.empty())
        outcome = { commands::ToolOutcome::Kind::error, {}, {}, problem };
    else
        outcome = commands::planToolCall (name, input, host.projectedSong(), host.editedSection());
    if (outcome.kind == commands::ToolOutcome::Kind::host)
    {
        outcome = host.planWithHost (name, input);
        if (outcome.kind == commands::ToolOutcome::Kind::host || outcome.kind == commands::ToolOutcome::Kind::query)
            outcome = { commands::ToolOutcome::Kind::error, {}, {}, "The app couldn't plan " + name + "." };  // a host can't hand back these
    }
    if (outcome.kind == commands::ToolOutcome::Kind::later)
    {
        const auto ticket = nextTicket++;
        if (host.startLater (ticket, name, input))
        {
            pending.push_back ({ ticket, id, name, input, runningSlot, entries.size() });
            add ({ Entry::Kind::change, outcome.message, "Working...", true });
            return { { "type", "tool_result" }, { "tool_use_id", id }, { "content", "" } };  // filled in by finishLater
        }
        outcome = { commands::ToolOutcome::Kind::error, {}, {}, "The app can't do " + name + "." };
    }
    return carryOut (id, name, input, std::move (outcome), entries.size());
}

json ClaudeSession::carryOut (const std::string& id, const std::string& name, const json& input,
                              commands::ToolOutcome outcome, std::size_t entry)
{
    if (outcome.kind == commands::ToolOutcome::Kind::edit || outcome.kind == commands::ToolOutcome::Kind::undo)
        if (auto why = host.vetoTool (outcome); ! why.empty())
            outcome = { commands::ToolOutcome::Kind::error, {}, {}, std::move (why) };
    const bool late = entry < entries.size();  // finishing a later tool: its line is there already
    std::string note, shown;  // what Claude gets, and what the panel shows if different
    std::string label = late ? entries[entry].text : name;
    bool ok = true;
    switch (outcome.kind)
    {
        case commands::ToolOutcome::Kind::query:
            if (late)
            {
                note = outcome.message;
                shown = outcome.label;
                break;
            }
            [[fallthrough]];
        {
            label = outcome.message;
            note = host.answerQuery (name, input);
            const auto results = json::parse (note, nullptr, false);
            if (results.is_array())
                shown = results.empty() ? std::string ("Nothing found.") : std::to_string (results.size()) + " found.";
            else if (const auto line = note.find ('\n'); line != std::string::npos)
                shown = note.substr (0, line);  // a long answer: its first line
            break;
        }
        case commands::ToolOutcome::Kind::host:   // turned into one of the others before here
        case commands::ToolOutcome::Kind::later:  // likewise
        case commands::ToolOutcome::Kind::error:
            note = outcome.message;
            ok = false;
            break;
        case commands::ToolOutcome::Kind::undo:
            label = "Undo";
            note = host.undoLatest();
            break;
        case commands::ToolOutcome::Kind::edit:
            if (! late)
                label = outcome.label;
            note = host.applyEdit (outcome.commands, outcome.label);
            for (const auto& made : commands::sectionsMade (outcome.commands))
                note += " New section id: " + made + ".";  // so Claude can fill it in, in the same turn
            break;
    }
    if (late)
    {
        entries[entry] = { Entry::Kind::change, label, shown.empty() ? note : shown, ok };
        changed();
    }
    else
        add ({ Entry::Kind::change, label, shown.empty() ? note : shown, ok });
    json result = { { "type", "tool_result" }, { "tool_use_id", id }, { "content", note } };
    if (! ok)
        result["is_error"] = true;
    return result;
}

void ClaudeSession::cancel (const std::string& why)
{
    if (! busy())
        return;
    transport.cancel (requestId);
    dropPending ("Stopped before it finished.");
    fail (why, Entry::Kind::notice);
}

void ClaudeSession::fail (const std::string& why, Entry::Kind kind)
{
    // A turn that changed nothing never happened, as far as Claude is concerned: drop it so the
    // conversation stays valid (a cut-off reply may hold half a tool call). With changes made,
    // keep it, so Claude knows about them.
    if (! toolsRan)
    {
        history.erase (history.begin() + static_cast<std::ptrdiff_t> (std::min (startLength, history.size())), history.end());
        if (appendedToLast && ! history.empty())
        {
            auto& content = history.back()["content"];
            content.erase (content.end() - 1);
        }
    }
    add ({ kind, why, {}, kind != Entry::Kind::error });
    finish();
}

void ClaudeSession::finish()
{
    requestId = 0;
    std::erase_if (entries, [] (const Entry& e) { return e.kind == Entry::Kind::claude && trim (e.text).empty(); });
    changed();
}

void ClaudeSession::reset()
{
    if (busy())
        return;
    history = json::array();
    entries.clear();
    changed();
}

void ClaudeSession::add (Entry e)
{
    entries.push_back (std::move (e));
    changed();
}

void ClaudeSession::addUsage (const json& message)
{
    if (! message.contains ("usage") || ! message["usage"].is_object())
        return;
    const auto& u = message["usage"];
    const auto get = [&u] (const char* key) -> std::uint64_t {
        if (! u.contains (key) || ! u[key].is_number_integer() || u[key].get<std::int64_t>() < 0)
            return 0;
        return u[key].get<std::uint64_t>();
    };
    tokensIn += get ("input_tokens") + get ("cache_read_input_tokens") + get ("cache_creation_input_tokens");
    tokensOut += get ("output_tokens");
}
}
