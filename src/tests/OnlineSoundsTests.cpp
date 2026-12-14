// Freesound in the app (docs/phase15-find-sounds-online.md): turning the analysis sidecar's
// replies into what Claude reads and the song's edits. No network.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "commands/Command.h"
#include "samples/OnlineSounds.h"

using namespace livedaw;
using nlohmann::json;
using Catch::Matchers::ContainsSubstring;

namespace
{
commands::Song withAudioTrack()
{
    auto song = commands::defaultSong();
    commands::Track t;
    t.id = "fx";
    t.name = "FX";
    t.type = commands::TrackType::audio;
    return commands::apply (song, commands::AddTrack { t });
}

const json reply = { { "file", "samples/freesound/42 crackle.wav" },
                     { "credit", { { "file", "samples/freesound/42 crackle.wav" }, { "title", "crackle" }, { "author", "ann" },
                                   { "licence", "CC BY" }, { "url", "https://freesound.org/s/42/" } } } };
}

TEST_CASE ("search results reach Claude without local paths", "[freesound]")
{
    const json r = { { "results", { { { "id", 1 }, { "name", "a" }, { "previewFile", "C:/Temp/1.mp3" }, { "tempoFit", "fits" } },
                                    { { "id", 2 }, { "name", "b" }, { "problem", "couldn't check the preview" } } } } };
    const auto out = samples::resultsForClaude (r);
    REQUIRE (out.size() == 2);
    CHECK_FALSE (out[0].contains ("previewFile"));
    CHECK (out[0]["tempoFit"] == "fits");
    CHECK (samples::resultsLine (r) == "2 found.");
    CHECK (samples::resultsLine (json::object()) == "Nothing found.");
}

TEST_CASE ("a sound used on a drum track becomes its sample, with the credit, as one edit", "[freesound]")
{
    const auto song = commands::defaultSong();
    const auto plan = samples::planUse ({ { "sound_id", 42 }, { "track_id", "kick" } }, reply, song, "");
    REQUIRE (plan.kind == commands::ToolOutcome::Kind::edit);
    CHECK_THAT (plan.label, ContainsSubstring ("crackle by ann"));
    auto after = song;
    for (const auto& c : plan.commands)
        after = commands::apply (after, c);
    CHECK (after.findTrack ("kick")->sample == "samples/freesound/42 crackle.wav");
    REQUIRE (after.credits.size() == 1);
    CHECK (after.credits[0].licence == "CC BY");
    CHECK (after.credits[0].url == "https://freesound.org/s/42/");
}

TEST_CASE ("a sound used on an audio track becomes a clip on the bar asked for", "[freesound]")
{
    const auto song = withAudioTrack();
    const auto plan = samples::planUse ({ { "sound_id", 42 }, { "track_id", "fx" }, { "bar", 2 }, { "loop_bars", 1 } }, reply, song, "");
    REQUIRE (plan.kind == commands::ToolOutcome::Kind::edit);
    auto after = song;
    for (const auto& c : plan.commands)
        after = commands::apply (after, c);
    const auto& clips = after.findTrack ("fx")->parts.front().clips;
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].bar == 2);
    CHECK (clips[0].file == "samples/freesound/42 crackle.wav");
    CHECK (after.credits.size() == 1);
}

TEST_CASE ("a use that can't go ahead is an error, and changes nothing", "[freesound]")
{
    const auto song = commands::defaultSong();
    CHECK (samples::planUse ({ { "track_id", "gone" } }, reply, song, "").kind == commands::ToolOutcome::Kind::error);
    CHECK (samples::planUse ({ { "track_id", "kick" } }, json::object(), song, "").kind == commands::ToolOutcome::Kind::error);
    CHECK_THAT (samples::errorText ("freesound-key", "401"), ContainsSubstring ("Samples... > Online"));
    CHECK (samples::errorText ("freesound-server", "Freesound had a problem (500).") == "Freesound had a problem (500).");
}
