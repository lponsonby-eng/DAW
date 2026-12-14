// The Claude panel's tool loop, against a scripted fake Claude that plays back replies and
// records what it was sent (as the prototype's session tests did). No sidecar, no network.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "claude/ClaudeSession.h"
#include "claude/Prompt.h"
#include "commands/CommandStore.h"
#include "commands/ShowMode.h"

#include <deque>
#include <variant>
#include <vector>

using namespace livedaw;
using namespace livedaw::claude;
using nlohmann::json;
using Catch::Matchers::ContainsSubstring;
using EntryKind = Entry::Kind;

namespace
{
json text (const std::string& t) { return { { "type", "text" }, { "text", t } }; }
json toolUse (const std::string& id, const std::string& name, json input)
{
    return { { "type", "tool_use" }, { "id", id }, { "name", name }, { "input", std::move (input) } };
}
// A list of blocks, not json: with one block, `json x = { block }` is an array on GCC and Clang
// but a copy of the block on MSVC.
json reply (std::vector<json> content, const std::string& stop, json usage = { { "input_tokens", 100 }, { "output_tokens", 20 } })
{
    return { { "content", json (std::move (content)) }, { "stop_reason", stop }, { "usage", std::move (usage) } };
}
SidecarEvent failure (const std::string& kind, const std::string& message, bool retryable)
{
    SidecarEvent e;
    e.kind = SidecarEvent::Kind::error;
    e.errorKind = kind;
    e.text = message;
    e.retryable = retryable;
    return e;
}

/** A fake Claude: each request gets the next scripted reply when pump() is called. */
struct ScriptedClaude final : Transport
{
    std::deque<std::variant<json, SidecarEvent>> replies;
    std::vector<json> seen;  // the messages of each request
    std::vector<int> cancelled;
    int lastId = 0;
    int pendingId = 0;

    int request (const json& messages) override
    {
        seen.push_back (messages);
        pendingId = ++lastId;
        return pendingId;
    }
    void cancel (int id) override { cancelled.push_back (id); }

    /** Delivers replies until the session stops asking (or the script runs out). */
    void pump (ClaudeSession& session)
    {
        while (pendingId != 0 && ! replies.empty())
            deliverNext (session);
    }

    void deliverNext (ClaudeSession& session)
    {
        const int id = std::exchange (pendingId, 0);
        auto next = replies.front();
        replies.pop_front();
        if (auto* err = std::get_if<SidecarEvent> (&next))
        {
            err->id = id;
            session.handle (*err);
            return;
        }
        const auto& message = std::get<json> (next);
        for (const auto& block : message["content"])
            if (block["type"] == "text")
            {
                SidecarEvent t;
                t.kind = SidecarEvent::Kind::text;
                t.id = id;
                t.text = block["text"];
                session.handle (t);
            }
        SidecarEvent m;
        m.kind = SidecarEvent::Kind::message;
        m.id = id;
        m.message = message;
        session.handle (m);
    }
};

/** The app's side, as MainComponent does it: queue while playing, apply when stopped. */
struct Host final : SessionHost
{
    commands::CommandStore store { commands::defaultSong(), [] { return 0.0; } };
    bool playing = false;
    commands::ShowGuard show;

    std::string songState() override
    {
        SongContext c;
        c.playing = playing;
        c.bar = playing ? 3 : 0;
        c.showMode = show.on();
        c.claudeSections.assign (show.sections().begin(), show.sections().end());
        return describeSong (store.projected(), c);
    }
    commands::Song projectedSong() override { return store.projected(); }
    std::string vetoTool (const commands::ToolOutcome& o) override { return show.veto (o, store.projected().sections.front().id, ""); }
    std::string applyEdit (const std::vector<commands::Command>& cmds, const std::string& label) override
    {
        show.applied (cmds);
        if (playing)
        {
            store.enqueue (cmds, label);
            return "Queued for the next bar.";
        }
        return store.commit (cmds, label) ? "Applied." : "No change: it was already like that.";
    }
    std::string undoLatest() override
    {
        const auto label = store.undoLatest();
        return label ? "Undid: " + *label : "Nothing to undo.";
    }
};

struct Rig
{
    ScriptedClaude claude;
    Host host;
    ClaudeSession session { claude, host };

    void script (std::initializer_list<std::variant<json, SidecarEvent>> r) { claude.replies.insert (claude.replies.end(), r); }
    void say (const std::string& t)
    {
        REQUIRE (session.send (t));
        claude.pump (session);
    }
    std::vector<EntryKind> kinds() const
    {
        std::vector<EntryKind> k;
        for (const auto& e : session.transcript())
            k.push_back (e.kind);
        return k;
    }
};

std::vector<int> hits (const commands::Pattern& p)
{
    std::vector<int> out;
    for (std::size_t i = 0; i < p.size(); ++i)
        if (p[i])
            out.push_back (static_cast<int> (i) + 1);
    return out;
}

/** Roles alternate user/assistant, starting with user: what the API needs. */
bool alternates (const json& history)
{
    for (std::size_t i = 0; i < history.size(); ++i)
        if (history[i]["role"] != (i % 2 == 0 ? "user" : "assistant"))
            return false;
    return true;
}
}

TEST_CASE ("tool calls run, their results go back, and Claude's reply ends the turn", "[claude-session]")
{
    Rig rig;
    rig.script ({ reply ({ text ("On it."), toolUse ("t1", "set_pattern", { { "track_id", "kick" }, { "steps", { 13 } }, { "mode", "replace" } } ),
                           toolUse ("t2", "set_tempo", { { "bpm", 124 } }) },
                         "tool_use"),
                  reply ({ text ("Kick on beat 4 only, tempo 124.") }, "end_turn") });
    rig.say ("kick on every 4th beat, and speed up a bit");

    CHECK_FALSE (rig.session.busy());
    CHECK (rig.host.store.present().bpm == 124.0);
    CHECK (hits (rig.host.store.present().findTrack ("kick")->parts[0].steps) == std::vector<int> { 13 });

    REQUIRE (rig.claude.seen.size() == 2);
    const auto& first = rig.claude.seen[0];
    REQUIRE (first.size() == 1);
    const std::string sent = first[0]["content"][0]["text"];
    CHECK_THAT (sent, ContainsSubstring ("<song_state>\nSong: \"New song\""));
    CHECK_THAT (sent, ContainsSubstring ("</song_state>\n\nkick on every 4th beat, and speed up a bit"));

    const auto& results = rig.claude.seen[1].back();
    CHECK (results["role"] == "user");
    REQUIRE (results["content"].size() == 2);
    CHECK (results["content"][0] == json { { "type", "tool_result" }, { "tool_use_id", "t1" }, { "content", "Applied." } });
    CHECK (results["content"][1]["tool_use_id"] == "t2");

    CHECK (rig.kinds() == std::vector { EntryKind::user, EntryKind::claude, EntryKind::change, EntryKind::change, EntryKind::claude });
    CHECK (rig.session.transcript()[1].text == "On it.");
    CHECK (rig.session.transcript()[4].text == "Kick on beat 4 only, tempo 124.");
    CHECK (rig.session.messages().size() == 4);
    CHECK (alternates (rig.session.messages()));
    CHECK (rig.session.inputTokens() == 200);
    CHECK (rig.session.outputTokens() == 40);
}

TEST_CASE ("during playback a change lands on the next bar, and one undo reverts it", "[claude-session]")
{
    Rig rig;
    rig.host.playing = true;
    const auto before = rig.host.store.present();
    rig.script ({ reply ({ toolUse ("a", "set_pattern", { { "track_id", "hat" }, { "steps", json::array() }, { "mode", "replace" } }),
                           toolUse ("b", "set_track_mix", { { "track_id", "snare" }, { "volume", 0.3 } }) },
                         "tool_use"),
                  reply ({ text ("Hats out, snare down.") }, "end_turn") });
    rig.say ("drop the hats and bring the snare down");

    CHECK (rig.host.store.present() == before);  // nothing yet: waiting for the bar line
    CHECK (rig.host.store.pendingLabels().size() == 2);
    CHECK (rig.claude.seen[1].back()["content"][0]["content"] == "Queued for the next bar.");
    CHECK_THAT (rig.session.transcript()[1].note, ContainsSubstring ("next bar"));

    REQUIRE (rig.host.store.flushPending());  // the bar line
    CHECK (hits (rig.host.store.present().findTrack ("hat")->parts[0].steps).empty());
    CHECK (rig.host.store.present().findTrack ("snare")->volume == 0.3f);

    REQUIRE (rig.host.store.undo());  // one press
    CHECK (rig.host.store.present() == before);
}

TEST_CASE ("invalid tool input goes back as an error, changes nothing, and Claude can fix it", "[claude-session]")
{
    Rig rig;
    rig.script ({ reply ({ toolUse ("t1", "set_tempo", { { "bpm", 900 } }), toolUse ("t2", "set_pattern", { { "track_id", "bongos" }, { "steps", { 1 } }, { "mode", "add" } }) }, "tool_use"),
                  reply ({ toolUse ("t3", "set_tempo", { { "bpm", 140 } }) }, "tool_use"),
                  reply ({ text ("Tempo 140; there's no bongo track.") }, "end_turn") });
    rig.say ("900 bpm with bongos");

    const auto& results = rig.claude.seen[1].back()["content"];
    CHECK (results[0]["is_error"] == true);
    CHECK_THAT (results[0]["content"].get<std::string>(), ContainsSubstring ("bpm"));
    CHECK (results[1]["is_error"] == true);
    CHECK_THAT (results[1]["content"].get<std::string>(), ContainsSubstring ("Track ids: kick, snare, hat"));
    CHECK_FALSE (rig.session.transcript()[1].ok);
    CHECK (rig.host.store.present().bpm == 140.0);
    CHECK (rig.host.store.undoLabel().has_value());
    rig.host.store.undo();
    CHECK (rig.host.store.present() == commands::defaultSong());  // the bad calls left no trace
}

TEST_CASE ("Claude's undo cancels its newest queued edit", "[claude-session]")
{
    Rig rig;
    rig.host.playing = true;
    rig.script ({ reply ({ toolUse ("a", "set_tempo", { { "bpm", 90 } }) }, "tool_use"),
                  reply ({ toolUse ("b", "undo", json::object()) }, "tool_use"),
                  reply ({ text ("Left the tempo alone.") }, "end_turn") });
    rig.say ("actually never mind");
    CHECK_FALSE (rig.host.store.hasPending());
    CHECK_THAT (rig.claude.seen[2].back()["content"][0]["content"].get<std::string>(), ContainsSubstring ("Undid"));
}

TEST_CASE ("a refusal with nothing changed leaves no trace in the conversation", "[claude-session]")
{
    Rig rig;
    rig.script ({ reply ({ text ("I can't") }, "refusal"), reply ({ text ("Sure.") }, "end_turn") });
    rig.say ("something");
    CHECK (rig.session.messages().empty());
    CHECK (rig.session.transcript().back().kind == EntryKind::error);
    CHECK_THAT (rig.session.transcript().back().text, ContainsSubstring ("declined"));

    rig.say ("something else");
    CHECK (rig.session.messages().size() == 2);
    CHECK (alternates (rig.session.messages()));
}

TEST_CASE ("a cut-off reply after changes keeps them, and the next message still alternates", "[claude-session]")
{
    Rig rig;
    rig.script ({ reply ({ toolUse ("t1", "set_tempo", { { "bpm", 100 } }) }, "tool_use"),
                  reply ({ toolUse ("t2", "set_tem", json::object()) }, "max_tokens"),
                  reply ({ text ("Done.") }, "end_turn") });
    rig.say ("slower");
    CHECK (rig.host.store.present().bpm == 100.0);
    CHECK_THAT (rig.session.transcript().back().text, ContainsSubstring ("cut off"));
    // The cut-off reply isn't kept; the tool results are, so Claude knows the tempo changed.
    REQUIRE (rig.session.messages().size() == 3);
    CHECK (rig.session.messages().back()["content"][0]["type"] == "tool_result");

    rig.say ("thanks");
    const auto& sent = rig.claude.seen.back();
    CHECK (alternates (sent));
    CHECK (sent[2]["content"].size() == 2);  // the tool result, then the new message
    CHECK_THAT (sent[2]["content"][1]["text"].get<std::string>(), ContainsSubstring ("thanks"));
}

TEST_CASE ("a turn that fails with nothing changed after a cut-off one restores the conversation", "[claude-session]")
{
    Rig rig;
    rig.script ({ reply ({ toolUse ("t1", "set_tempo", { { "bpm", 100 } }) }, "tool_use"), reply ({}, "max_tokens"),
                  failure ("auth", "Claude can't sign in.", false) });
    rig.say ("slower");
    const auto kept = rig.session.messages();
    rig.say ("and louder");
    CHECK (rig.session.messages() == kept);
    CHECK (rig.session.transcript().back().text == "Claude can't sign in.");
}

TEST_CASE ("retryable errors are retried twice, then reported", "[claude-session]")
{
    Rig rig;
    rig.script ({ failure ("bad-tool-input", "couldn't read", true), reply ({ text ("Done.") }, "end_turn") });
    rig.say ("go");
    CHECK (rig.claude.seen.size() == 2);
    CHECK (rig.claude.seen[0] == rig.claude.seen[1]);  // the same request again
    CHECK (rig.kinds() == std::vector { EntryKind::user, EntryKind::claude });

    rig.script ({ failure ("connection", "Lost the connection to Claude.", true), failure ("connection", "Lost the connection to Claude.", true),
                  failure ("connection", "Lost the connection to Claude.", true) });
    rig.say ("again");
    CHECK (rig.claude.seen.size() == 5);
    CHECK (rig.session.transcript().back().text == "Lost the connection to Claude.");
    CHECK (rig.session.messages().size() == 2);  // the failed turn is gone
}

TEST_CASE ("the text of a failed attempt is replaced by the retry's", "[claude-session]")
{
    Rig rig;
    rig.session.send ("go");
    SidecarEvent t;
    t.kind = SidecarEvent::Kind::text;
    t.id = rig.claude.pendingId;
    t.text = "Half a rep";
    rig.session.handle (t);
    rig.claude.replies.push_back (failure ("connection", "lost", true));
    rig.claude.replies.push_back (reply ({ text ("Full reply.") }, "end_turn"));
    rig.claude.pump (rig.session);
    REQUIRE (rig.kinds() == std::vector { EntryKind::user, EntryKind::claude });
    CHECK (rig.session.transcript()[1].text == "Full reply.");
}

TEST_CASE ("cancel stops the turn at once: a late reply changes nothing", "[claude-session][panic]")
{
    Rig rig;
    REQUIRE (rig.session.send ("make it faster"));
    const int id = rig.claude.pendingId;
    rig.session.cancel ("PANIC: stopped Claude.");
    CHECK_FALSE (rig.session.busy());
    CHECK (rig.claude.cancelled == std::vector { id });

    // The reply arrives anyway: ignored, so nothing lands after a PANIC.
    rig.script ({ reply ({ toolUse ("t1", "set_tempo", { { "bpm", 200 } }) }, "tool_use") });
    rig.claude.deliverNext (rig.session);
    CHECK (rig.host.store.present().bpm == 110.0);
    CHECK (rig.session.transcript().back().text == "PANIC: stopped Claude.");
    CHECK (rig.session.messages().empty());
}

TEST_CASE ("a cancelled error from the sidecar ends the turn quietly", "[claude-session]")
{
    Rig rig;
    rig.script ({ failure ("cancelled", "Stopped.", false) });
    rig.say ("go");
    CHECK (rig.session.transcript().back().kind == EntryKind::notice);
}

TEST_CASE ("a confused Claude is stopped after 8 round trips", "[claude-session]")
{
    Rig rig;
    for (int i = 0; i < 20; ++i)
        rig.claude.replies.push_back (reply ({ toolUse ("t" + std::to_string (i), "set_metronome", { { "on", i % 2 == 0 } }) }, "tool_use"));
    rig.say ("metronome");
    CHECK (rig.claude.seen.size() == ClaudeSession::maxRounds);
    CHECK_THAT (rig.session.transcript().back().text, ContainsSubstring ("too many steps"));
    CHECK_FALSE (rig.session.busy());
    CHECK (alternates (rig.session.messages()));
}

TEST_CASE ("pause_turn is continued without running anything", "[claude-session]")
{
    Rig rig;
    rig.script ({ reply ({ text ("Thinking...") }, "pause_turn"), reply ({ text ("Done.") }, "end_turn") });
    rig.say ("go");
    REQUIRE (rig.claude.seen.size() == 2);
    CHECK (rig.claude.seen[1].back()["role"] == "assistant");
    CHECK_FALSE (rig.session.busy());
}

TEST_CASE ("thinking and other blocks go back exactly as they came", "[claude-session]")
{
    Rig rig;
    const json thinking = { { "type", "thinking" }, { "thinking", "" }, { "signature", "abc==" } };
    const json fallback = { { "type", "fallback" }, { "from", { { "model", "claude-opus-5-5" } } }, { "to", { { "model", "claude-opus-4-8" } } } };
    rig.script ({ reply ({ thinking, fallback, toolUse ("t1", "set_tempo", { { "bpm", 95 } }) }, "tool_use"), reply ({ text ("95.") }, "end_turn") });
    rig.say ("95");
    const auto& assistant = rig.claude.seen[1][1];
    CHECK (assistant["content"][0] == thinking);
    CHECK (assistant["content"][1] == fallback);
}

TEST_CASE ("one turn at a time; empty messages aren't sent; reset forgets the conversation", "[claude-session]")
{
    Rig rig;
    CHECK_FALSE (rig.session.send ("   "));
    REQUIRE (rig.session.send ("one"));
    CHECK_FALSE (rig.session.send ("two"));
    rig.session.reset();  // ignored while busy
    CHECK (rig.session.messages().size() == 1);
    rig.script ({ reply ({ text ("Hi.") }, "end_turn") });
    rig.claude.pump (rig.session);
    rig.session.reset();
    CHECK (rig.session.messages().empty());
    CHECK (rig.session.transcript().empty());
    CHECK (rig.host.store.present() == commands::defaultSong());
}

TEST_CASE ("events for other requests are ignored", "[claude-session]")
{
    Rig rig;
    REQUIRE (rig.session.send ("go"));
    SidecarEvent stray;
    stray.kind = SidecarEvent::Kind::message;
    stray.id = 999;
    stray.message = reply ({ toolUse ("x", "set_tempo", { { "bpm", 60 } }) }, "tool_use");
    rig.session.handle (stray);
    CHECK (rig.session.busy());
    CHECK (rig.host.store.present().bpm == 110.0);
}

TEST_CASE ("Claude writes a bassline on a new synth track, and one undo takes it out", "[claude-session][synth]")
{
    Rig rig;
    const auto before = rig.host.store.present();
    rig.script ({ reply ({ toolUse ("s1", "add_synth_track",
                                    { { "name", "Bass" }, { "bars", 2 },
                                      { "notes", { { { "step", 1 }, { "key", "A1" }, { "length", 3 } }, { { "step", 4 }, { "key", "A2" } },
                                                   { { "step", 17 }, { "key", "G1" }, { "length", 3 } }, { { "step", 20 }, { "key", "G2" } } } } }) },
                         "tool_use"),
                  reply ({ text ("Added a two-bar A to G bassline.") }, "end_turn") });
    rig.say ("give me a simple bassline in A minor");

    const auto* bass = rig.host.store.present().synthTrack();
    REQUIRE (bass != nullptr);
    CHECK (bass->parts[0].bars == 2);
    CHECK (bass->parts[0].notes.size() == 4);
    CHECK (rig.claude.seen[1].back()["content"][0]["content"] == "Applied.");

    // The next request shows Claude its own notes.
    rig.script ({ reply ({ text ("Here it is.") }, "end_turn") });
    rig.say ("what's the bass playing?");
    const std::string sent = rig.claude.seen.back().back()["content"][0]["text"];
    CHECK_THAT (sent, ContainsSubstring ("notes A1@1+3 A2@4+1 G1@17+3 G2@20+1"));

    REQUIRE (rig.host.store.undo());
    CHECK (rig.host.store.present() == before);
}

// --- Tools that read, and inputs the app rewrites (phase 13) ------------------------------------

namespace
{
struct SampleHost final : SessionHost
{
    commands::CommandStore store { commands::defaultSong(), [] { return 0.0; } };
    std::vector<json> queries;
    std::string songState() override { return describeSong (store.projected(), {}); }
    commands::Song projectedSong() override { return store.projected(); }
    std::string applyEdit (const std::vector<commands::Command>& cmds, const std::string& label) override
    {
        return store.commit (cmds, label) ? "Applied." : "No change.";
    }
    std::string undoLatest() override { return "Nothing to undo."; }
    std::string answerQuery (const std::string& name, const json& input) override
    {
        queries.push_back (input);
        return name == "search_samples" ? json::array ({ { { "path", "D:/Samples/909/BD 01.wav" }, { "role", "kick" } } }).dump() : "?";
    }
    std::string prepareInput (const std::string& name, json& input) override
    {
        if (name != "set_drum_sample" || ! input.contains ("file") || ! input["file"].is_string())
            return {};
        if (input["file"] != "D:/Samples/909/BD 01.wav")
            return "isn't in the sample index";
        input["file"] = "samples/BD 01.wav";  // as if copied into the song's folder
        return {};
    }
};
}

TEST_CASE ("Claude searches samples (changing nothing) and puts one on a track", "[claude-session][samples]")
{
    ScriptedClaude claude;
    SampleHost host;
    ClaudeSession session { claude, host };
    const auto before = host.store.present();
    claude.replies = {
        reply ({ toolUse ("s1", "search_samples", { { "query", "909 kick" }, { "kind", "one-shot" } }) }, "tool_use"),
        reply ({ toolUse ("s2", "set_drum_sample", { { "track_id", "kick" }, { "file", "D:/Samples/909/BD 01.wav" } }),
                 toolUse ("s3", "set_drum_sample", { { "track_id", "snare" }, { "file", "C:/Windows/evil.wav" } }) },
               "tool_use"),
        reply ({ text ("The kick now plays the 909 BD.") }, "end_turn"),
    };
    REQUIRE (session.send ("use a 909 kick"));
    claude.pump (session);

    REQUIRE (host.queries.size() == 1);
    CHECK (host.queries[0]["query"] == "909 kick");
    // The search's answer went back to Claude as it was; the panel shows a count.
    const auto& firstResults = claude.seen[1].back()["content"];
    CHECK_THAT (firstResults[0]["content"].get<std::string>(), ContainsSubstring ("D:/Samples/909/BD 01.wav"));
    CHECK (session.transcript()[1].note == "1 found.");

    // The library path was rewritten to the song's copy; a path outside the index was refused.
    CHECK (host.store.present().findTrack ("kick")->sample == "samples/BD 01.wav");
    CHECK (host.store.present().findTrack ("snare")->sample.empty());
    const auto& second = claude.seen[2].back()["content"];
    CHECK (second[1]["is_error"] == true);
    CHECK_THAT (second[1]["content"].get<std::string>(), ContainsSubstring ("isn't in the sample index"));

    // Apart from the kick's sample, nothing changed.
    auto expected = before;
    expected.findTrack ("kick");
    for (auto& t : expected.tracks)
        if (t.id == "kick")
            t.sample = "samples/BD 01.wav";
    CHECK (host.store.present() == expected);
}

TEST_CASE ("bad search input is an error, and no query reaches the app", "[claude-session][samples]")
{
    ScriptedClaude claude;
    SampleHost host;
    ClaudeSession session { claude, host };
    claude.replies = {
        reply ({ toolUse ("s1", "search_samples", { { "kind", "chord" } }) }, "tool_use"),
        reply ({ text ("Sorry.") }, "end_turn"),
    };
    REQUIRE (session.send ("find something"));
    claude.pump (session);
    CHECK (host.queries.empty());
    CHECK (claude.seen[1].back()["content"][0]["is_error"] == true);
}

// --- Tools the app plans itself (phase 14) ---------------------------------------------------------

namespace
{
struct RecreateHost final : SessionHost
{
    commands::CommandStore store { commands::defaultSong(), [] { return 0.0; } };
    json lastBuild;
    bool analysed = true;
    std::string songState() override { return describeSong (store.projected(), {}); }
    commands::Song projectedSong() override { return store.projected(); }
    std::string applyEdit (const std::vector<commands::Command>& cmds, const std::string& label) override
    {
        return store.commit (cmds, label) ? "Applied." : "No change.";
    }
    std::string undoLatest() override { return store.undo() ? "Undone." : "Nothing to undo."; }
    std::string answerQuery (const std::string& name, const json&) override
    {
        return name == "get_song_analysis" ? "Song.wav: 124 BPM, A minor, 32 bars.\nSong order: Intro Verse" : "?";
    }
    commands::ToolOutcome planWithHost (const std::string& name, const json& input) override
    {
        lastBuild = input;
        if (! analysed)
            return { commands::ToolOutcome::Kind::error, {}, {}, "No song has been taken apart yet." };
        auto song = commands::defaultSong();
        song.title = "Song (recreated)";
        song.bpm = 124.0;
        return { commands::ToolOutcome::Kind::edit, { commands::ReplaceSong { song } }, "Recreate Song.wav", {} };
    }
};
}

TEST_CASE ("Claude reads the song analysis and builds from it, as one undo", "[claude-session][recreate]")
{
    ScriptedClaude claude;
    RecreateHost host;
    ClaudeSession session { claude, host };
    const auto before = host.store.present();
    claude.replies = {
        reply ({ toolUse ("r1", "get_song_analysis", json::object()) }, "tool_use"),
        reply ({ toolUse ("r2", "build_from_analysis", { { "synth", "bass" }, { "audio", "none" } }) }, "tool_use"),
        reply ({ text ("Built it at 124 BPM.") }, "end_turn"),
    };
    REQUIRE (session.send ("recreate that song"));
    claude.pump (session);

    CHECK_THAT (claude.seen[1].back()["content"][0]["content"].get<std::string>(), ContainsSubstring ("Song order: Intro Verse"));
    CHECK (session.transcript()[1].note == "Song.wav: 124 BPM, A minor, 32 bars.");  // the panel shows the first line
    CHECK (host.lastBuild["synth"] == "bass");
    CHECK (host.store.present().title == "Song (recreated)");
    CHECK (host.store.present().bpm == 124.0);
    REQUIRE (host.store.undo());
    CHECK (host.store.present() == before);
}

TEST_CASE ("building with no analysis, or with bad choices, is an error for Claude", "[claude-session][recreate]")
{
    ScriptedClaude claude;
    RecreateHost host;
    host.analysed = false;
    ClaudeSession session { claude, host };
    claude.replies = {
        reply ({ toolUse ("r1", "build_from_analysis", json::object()), toolUse ("r2", "build_from_analysis", { { "audio", "vinyl" } }) }, "tool_use"),
        reply ({ text ("Take a song apart first.") }, "end_turn"),
    };
    REQUIRE (session.send ("recreate it"));
    claude.pump (session);
    const auto& results = claude.seen[1].back()["content"];
    CHECK (results[0]["is_error"] == true);
    CHECK_THAT (results[0]["content"].get<std::string>(), ContainsSubstring ("taken apart"));
    CHECK (results[1]["is_error"] == true);  // checked before the app sees it
    CHECK (host.lastBuild.empty());
    CHECK (host.store.present() == commands::defaultSong());
}

// --- Show mode (phase 19) --------------------------------------------------------------------------

TEST_CASE ("in show mode, a change the audience would hear goes back as an error and changes nothing", "[claude-session][show-mode]")
{
    Rig rig;
    rig.host.show.setOn (true);
    const auto before = rig.host.store.present();
    rig.script ({ reply ({ toolUse ("t1", "set_tempo", { { "bpm", 140 } }), toolUse ("t2", "undo", json::object()) }, "tool_use"),
                  reply ({ text ("Show mode is on, so I can't change the tempo.") }, "end_turn") });
    rig.say ("faster");
    CHECK (rig.host.store.present() == before);
    const auto& results = rig.claude.seen[1].back()["content"];
    REQUIRE (results.size() == 2);
    CHECK (results[0]["is_error"] == true);
    CHECK_THAT (results[0]["content"].get<std::string>(), ContainsSubstring ("Show mode"));
    CHECK (results[1]["is_error"] == true);
    CHECK_THAT (rig.claude.seen[0].back()["content"].dump(), ContainsSubstring ("SHOW MODE is on"));
}

TEST_CASE ("in show mode, Claude prepares a variation as a new section and fills it in", "[claude-session][show-mode]")
{
    Rig rig;
    rig.host.show.setOn (true);
    const auto playing = rig.host.store.present().sections.front().id;
    rig.script ({ reply ({ toolUse ("t1", "duplicate_section", { { "section", playing }, { "name", "Drop" } }) }, "tool_use"),
                  reply ({ toolUse ("t2", "set_pattern", { { "track_id", "hat" }, { "steps", json::array() }, { "mode", "replace" }, { "section", "drop" } }) },
                         "tool_use"),
                  reply ({ text ("Drop is ready, with the hats out.") }, "end_turn") });
    rig.say ("make a drop with no hats");
    const auto song = rig.host.store.present();
    REQUIRE (song.sectionIndex ("drop") >= 0);
    CHECK_THAT (rig.claude.seen[1].back()["content"][0]["content"].get<std::string>(), ContainsSubstring ("New section id: drop."));
    const auto& hat = *song.findTrack ("hat");
    CHECK (hits (hat.parts[static_cast<std::size_t> (song.sectionIndex ("drop"))].steps).empty());
    CHECK_FALSE (hits (hat.parts[static_cast<std::size_t> (song.sectionIndex (playing))].steps).empty());  // the playing one is untouched
    CHECK (rig.host.show.sections() == std::set<std::string> { "drop" });

    // Its own section only: the playing one is refused.
    rig.script ({ reply ({ toolUse ("t3", "set_pattern", { { "track_id", "hat" }, { "steps", json::array() }, { "mode", "replace" }, { "section", playing } }) },
                         "tool_use"),
                  reply ({ text ("I can't change what's playing.") }, "end_turn") });
    rig.say ("and take the hats out now");
    CHECK_FALSE (hits (rig.host.store.present().findTrack ("hat")->parts[static_cast<std::size_t> (song.sectionIndex (playing))].steps).empty());
}

namespace
{
/** A host that answers Freesound tools later, as the app does once the sidecar replies. */
struct LaterHost final : SessionHost
{
    commands::CommandStore store { commands::defaultSong(), [] { return 0.0; } };
    commands::ShowGuard show;
    struct Started { int ticket; std::string name; json input; };
    std::vector<Started> started;
    std::vector<int> cancelled;
    bool canStart = true;

    std::string songState() override { return describeSong (store.projected(), {}); }
    commands::Song projectedSong() override { return store.projected(); }
    std::string vetoTool (const commands::ToolOutcome& o) override { return show.veto (o, store.projected().sections.front().id, ""); }
    std::string applyEdit (const std::vector<commands::Command>& cmds, const std::string& label) override
    {
        return store.commit (cmds, label) ? "Applied." : "No change.";
    }
    std::string undoLatest() override { return "Nothing to undo."; }
    bool startLater (int ticket, const std::string& name, const json& input) override
    {
        if (! canStart)
            return false;
        started.push_back ({ ticket, name, input });
        return true;
    }
    void cancelLater (int ticket) override { cancelled.push_back (ticket); }
};

commands::ToolOutcome answer (const std::string& forClaude, const std::string& shown)
{
    commands::ToolOutcome o;
    o.kind = commands::ToolOutcome::Kind::query;
    o.message = forClaude;
    o.label = shown;
    return o;
}
}

TEST_CASE ("an online search waits for the app, then the turn goes on", "[claude-session][freesound]")
{
    ScriptedClaude claude;
    LaterHost host;
    ClaudeSession session { claude, host };
    claude.replies = { reply ({ toolUse ("f1", "search_online_sounds", { { "query", "vinyl crackle" } }),
                                toolUse ("f2", "set_tempo", { { "bpm", 100 } }) },
                              "tool_use"),
                       reply ({ text ("Found a crackle.") }, "end_turn") };
    REQUIRE (session.send ("find some vinyl crackle"));
    claude.pump (session);

    // Waiting: nothing has gone back to Claude yet, and the panel says it's working.
    REQUIRE (host.started.size() == 1);
    CHECK (host.started[0].name == "search_online_sounds");
    CHECK (claude.seen.size() == 1);
    CHECK (session.busy());
    CHECK (session.waiting());
    CHECK (session.transcript()[1].text == "Search Freesound: vinyl crackle");
    CHECK (session.transcript()[1].note == "Working...");
    CHECK (host.store.present().bpm == 100);  // the other tool in the round ran at once

    session.finishLater (host.started[0].ticket + 99, answer ("wrong", "wrong"));  // not ours: ignored
    CHECK (claude.seen.size() == 1);

    session.finishLater (host.started[0].ticket, answer ("[{\"id\": 123}]", "1 found."));
    CHECK_FALSE (session.waiting());
    REQUIRE (claude.seen.size() == 2);
    const auto& results = claude.seen[1].back()["content"];
    REQUIRE (results.size() == 2);  // in the order Claude asked
    CHECK (results[0]["tool_use_id"] == "f1");
    CHECK (results[0]["content"] == "[{\"id\": 123}]");
    CHECK (results[1]["tool_use_id"] == "f2");
    CHECK (session.transcript()[1].note == "1 found.");
    claude.pump (session);
    CHECK_FALSE (session.busy());
    CHECK (alternates (session.messages()));
}

TEST_CASE ("a downloaded sound is checked like any edit, and errors go back to Claude", "[claude-session][freesound]")
{
    ScriptedClaude claude;
    LaterHost host;
    ClaudeSession session { claude, host };
    claude.replies = { reply ({ toolUse ("u1", "use_online_sound", { { "sound_id", 42 }, { "track_id", "kick" } }),
                                toolUse ("u2", "use_online_sound", { { "sound_id", 43 }, { "track_id", "nope" } }) },
                              "tool_use"),
                       reply ({ text ("Done.") }, "end_turn") };
    REQUIRE (session.send ("use it"));
    claude.pump (session);
    REQUIRE (host.started.size() == 1);  // the unknown track was refused before any download
    CHECK (host.started[0].input["sound_id"] == 42);

    auto plan = commands::planToolCall ("set_drum_sample", { { "track_id", "kick" }, { "file", "samples/freesound/42 kick.wav" } },
                                        host.store.projected(), "");
    REQUIRE (plan.kind == commands::ToolOutcome::Kind::edit);
    session.finishLater (host.started[0].ticket, plan);
    CHECK (host.store.present().findTrack ("kick")->sample == "samples/freesound/42 kick.wav");
    const auto& results = claude.seen[1].back()["content"];
    CHECK (results[0]["content"] == "Applied.");
    CHECK (results[1]["is_error"] == true);
    claude.pump (session);

    // A host that can't do it: an error at once, no waiting.
    host.canStart = false;
    claude.replies = { reply ({ toolUse ("u3", "search_online_sounds", { { "query", "rain" } }) }, "tool_use"),
                       reply ({ text ("No luck.") }, "end_turn") };
    REQUIRE (session.send ("find rain"));
    claude.pump (session);
    CHECK_FALSE (session.busy());
    CHECK (claude.seen[3].back()["content"][0]["is_error"] == true);
}

TEST_CASE ("PANIC while a sound downloads: nothing more reaches the song, and the conversation stays valid", "[claude-session][freesound][panic]")
{
    ScriptedClaude claude;
    LaterHost host;
    ClaudeSession session { claude, host };
    claude.replies = { reply ({ toolUse ("t1", "set_tempo", { { "bpm", 90 } }) }, "tool_use"),
                       reply ({ toolUse ("u1", "use_online_sound", { { "sound_id", 42 }, { "track_id", "kick" } }) }, "tool_use") };
    REQUIRE (session.send ("slower, and use that kick"));
    claude.pump (session);
    REQUIRE (session.waiting());
    const auto ticket = host.started.at (0).ticket;

    session.cancel ("PANIC");
    CHECK_FALSE (session.busy());
    CHECK (host.cancelled == std::vector<int> { ticket });
    auto plan = commands::planToolCall ("set_drum_sample", { { "track_id", "kick" }, { "file", "samples/x.wav" } }, host.store.projected(), "");
    session.finishLater (ticket, plan);  // too late: ignored
    CHECK (host.store.present().findTrack ("kick")->sample.empty());
    CHECK (host.store.present().bpm == 90);  // what was done stays

    // The tool call got a result, so the next message is a valid conversation.
    const auto& history = session.messages();
    CHECK (history.back()["role"] == "user");
    CHECK (history.back()["content"][0]["tool_use_id"] == "u1");
    claude.replies = { reply ({ text ("ok") }, "end_turn") };
    REQUIRE (session.send ("never mind"));
    claude.pump (session);
    CHECK (alternates (session.messages()));
}

TEST_CASE ("in show mode, a downloaded sound for the playing section is refused when it lands", "[claude-session][freesound][show-mode]")
{
    ScriptedClaude claude;
    LaterHost host;
    host.show.setOn (true);
    ClaudeSession session { claude, host };
    claude.replies = { reply ({ toolUse ("u1", "use_online_sound", { { "sound_id", 42 }, { "track_id", "kick" } }) }, "tool_use"),
                       reply ({ text ("Can't, show mode.") }, "end_turn") };
    REQUIRE (session.send ("swap the kick"));
    claude.pump (session);
    auto plan = commands::planToolCall ("set_drum_sample", { { "track_id", "kick" }, { "file", "samples/x.wav" } }, host.store.projected(), "");
    session.finishLater (host.started.at (0).ticket, plan);
    CHECK (host.store.present().findTrack ("kick")->sample.empty());
    CHECK (claude.seen[1].back()["content"][0]["is_error"] == true);
}
