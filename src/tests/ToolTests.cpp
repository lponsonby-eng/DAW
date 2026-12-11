#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "commands/Tools.h"

using namespace livedaw::commands;
using nlohmann::json;
using Catch::Matchers::ContainsSubstring;
using Kind = ToolOutcome::Kind;

namespace
{
const Song song = defaultSong();

Song applyOutcome (const ToolOutcome& o)
{
    INFO (o.message);
    REQUIRE (o.kind == Kind::edit);
    return applyAll (song, o.commands);
}

std::vector<int> hits (const Pattern& p)  // 1-based, as Claude sees them
{
    std::vector<int> out;
    for (std::size_t i = 0; i < p.size(); ++i)
        if (p[i])
            out.push_back (static_cast<int> (i) + 1);
    return out;
}
}

TEST_CASE ("tool schemas are JSON Schema objects with descriptions", "[tools]")
{
    const auto tools = toolsForApi();
    REQUIRE (tools.size() == toolDefinitions().size());
    for (const auto& t : tools)
    {
        CHECK (t["input_schema"]["type"] == "object");
        CHECK_FALSE (t["input_schema"].contains ("$schema"));
        CHECK (t["description"].get<std::string>().size() > 10);
        CHECK (t["eager_input_streaming"] == true);
    }
    const auto pattern = std::find_if (tools.begin(), tools.end(), [] (const json& t) { return t["name"] == "set_pattern"; });
    REQUIRE (pattern != tools.end());
    CHECK ((*pattern)["input_schema"]["properties"]["steps"]["items"]["maximum"] == 64);
    CHECK ((*pattern)["input_schema"]["required"] == json ({ "track_id", "steps", "mode" }));
    CHECK ((*pattern)["input_schema"]["properties"]["mode"]["enum"] == json ({ "replace", "add", "remove" }));
}

TEST_CASE ("set_pattern replaces, adds and removes steps", "[tools]")
{
    CHECK (hits (applyOutcome (planToolCall ("set_pattern", { { "track_id", "kick" }, { "steps", { 13 } }, { "mode", "replace" } }, song)).tracks[0].parts[0].steps)
           == std::vector<int> { 13 });
    CHECK (hits (applyOutcome (planToolCall ("set_pattern", { { "track_id", "snare" }, { "steps", { 16 } }, { "mode", "add" } }, song)).tracks[1].parts[0].steps)
           == std::vector<int> { 5, 13, 16 });
    CHECK (hits (applyOutcome (planToolCall ("set_pattern", { { "track_id", "hat" }, { "steps", { 1, 9 } }, { "mode", "remove" } }, song)).tracks[2].parts[0].steps)
           == std::vector<int> { 3, 5, 7, 11, 13, 15 });
    CHECK (planToolCall ("set_pattern", { { "track_id", "kick" }, { "steps", { 9, 1, 1 } }, { "mode", "replace" } }, song).label == "Kick pattern 1 9");
}

TEST_CASE ("set_track_mix changes only the settings given", "[tools]")
{
    const auto outcome = planToolCall ("set_track_mix", { { "track_id", "hat" }, { "pan", -0.8 } }, song);
    const auto next = applyOutcome (outcome);
    CHECK (next.tracks[2].pan == -0.8f);
    CHECK (next.tracks[2].volume == song.tracks[2].volume);
    CHECK (outcome.label == "Hi-hat pan -0.80");
}

TEST_CASE ("add_track picks a fresh id", "[tools]")
{
    const auto outcome = planToolCall ("add_track", { { "name", "Kick" }, { "instrument", "kick" }, { "steps", { 1, 9 } } }, song);
    const auto next = applyOutcome (outcome);
    CHECK (next.tracks.back().id == "kick-2");
    CHECK (next.tracks.back().name == "Kick");
    CHECK (hits (next.tracks.back().parts[0].steps) == std::vector<int> { 1, 9 });
    CHECK (outcome.label == "Add track Kick (id kick-2)");
}

TEST_CASE ("unknown tracks are rejected with the real ids listed", "[tools]")
{
    const auto outcome = planToolCall ("set_track_mix", { { "track_id", "bass" }, { "mute", true } }, song);
    CHECK (outcome.kind == Kind::error);
    CHECK_THAT (outcome.message, ContainsSubstring ("kick, snare, hat"));
}

TEST_CASE ("invalid input is rejected, never guessed at", "[tools]")
{
    const auto message = [] (std::string_view tool, const json& input) {
        const auto o = planToolCall (tool, input, song);
        CHECK (o.kind == Kind::error);
        return o.message;
    };
    CHECK_THAT (message ("set_pattern", { { "track_id", "kick" }, { "steps", { 0, 17 } }, { "mode", "replace" } }), ContainsSubstring ("1 to 64"));
    CHECK_THAT (message ("set_tempo", { { "bpm", "120" } }), ContainsSubstring ("bpm must be a number from 40 to 240"));
    CHECK_THAT (message ("set_tempo", { { "bpm", 300 } }), ContainsSubstring ("40 to 240"));
    CHECK_THAT (message ("set_tempo", json::object()), ContainsSubstring ("bpm is required"));
    CHECK_THAT (message ("set_tempo", { { "bpm", 120 }, { "swing", 0.2 } }), ContainsSubstring ("unknown field \"swing\""));
    CHECK_THAT (message ("set_track_mix", { { "track_id", "kick" } }), ContainsSubstring ("Nothing to change"));
    CHECK_THAT (message ("set_pattern", { { "track_id", "kick" }, { "steps", { 1 } }, { "mode", "invert" } }), ContainsSubstring ("replace, add, remove"));
    CHECK_THAT (message ("add_track", { { "name", "" }, { "instrument", "kick" } }), ContainsSubstring ("name must be text"));
    CHECK_THAT (message ("launch_rocket", json::object()), ContainsSubstring ("Unknown tool"));
    CHECK_THAT (message ("set_tempo", json::array()), ContainsSubstring ("JSON object"));
}

TEST_CASE ("simple tools produce readable labels", "[tools]")
{
    CHECK (planToolCall ("set_tempo", { { "bpm", 127.6 } }, song).label == "Tempo 127.60");
    CHECK (planToolCall ("set_tempo", { { "bpm", 128 } }, song).label == "Tempo 128");
    CHECK (planToolCall ("set_metronome", { { "on", true } }, song).label == "Metronome on");
    CHECK (planToolCall ("set_master_volume", { { "volume", 0.5 } }, song).label == "Master volume 0.50");
    CHECK (planToolCall ("remove_track", { { "track_id", "snare" } }, song).label == "Remove track Snare");
}

TEST_CASE ("undo is passed through to the caller", "[tools]")
{
    CHECK (planToolCall ("undo", json::object(), song).kind == Kind::undo);
}

TEST_CASE ("audio tracks and clips through tools", "[tools]")
{
    const auto added = planToolCall ("add_audio_track", json { { "name", "Bass" }, { "file", "audio/bass.wav" }, { "loop_bars", 2 } }, song);
    CHECK (added.label == "Add audio track Bass (id bass): audio/bass.wav at bar 1, looping every 2 bars");
    const auto withBass = applyOutcome (added);
    const auto* bass = withBass.findTrack ("bass");
    REQUIRE (bass != nullptr);
    CHECK (bass->type == TrackType::audio);
    CHECK (bass->parts[0].clips == std::vector<Clip> { { "audio/bass.wav", 1, 2 } });

    const auto clip = planToolCall ("add_clip", json { { "track_id", "bass" }, { "file", "audio/fill.wav" }, { "bar", 8 } }, withBass);
    REQUIRE (clip.kind == Kind::edit);
    CHECK (clip.label == "Bass clip audio/fill.wav at bar 8");
    const auto withFill = applyAll (withBass, clip.commands);
    CHECK (withFill.findTrack ("bass")->parts[0].clips.size() == 2);

    const auto removed = planToolCall ("remove_clip", json { { "track_id", "bass" }, { "bar", 1 } }, withFill);
    REQUIRE (removed.kind == Kind::edit);
    CHECK (applyAll (withFill, removed.commands).findTrack ("bass")->parts[0].clips == std::vector<Clip> { { "audio/fill.wav", 8, 0 } });

    CHECK_THAT (planToolCall ("remove_clip", json { { "track_id", "bass" }, { "bar", 3 } }, withFill).message,
                ContainsSubstring ("Clips start at bars: 1, 8"));
    CHECK_THAT (planToolCall ("add_clip", json { { "track_id", "kick" }, { "file", "a.wav" }, { "bar", 1 } }, withFill).message,
                ContainsSubstring ("is a drum track"));
    CHECK_THAT (planToolCall ("set_pattern", json { { "track_id", "bass" }, { "steps", { 1 } }, { "mode", "replace" } }, withFill).message,
                ContainsSubstring ("is an audio track"));
    CHECK_THAT (planToolCall ("add_audio_track", json { { "name", "X" }, { "file", "../../x.wav" } }, song).message,
                ContainsSubstring ("inside the song's folder"));
    CHECK_THAT (planToolCall ("add_clip", json { { "track_id", "bass" }, { "file", "a.wav" }, { "bar", 0 } }, withFill).message,
                ContainsSubstring ("bar must be a whole number from 1 to 16"));
}
