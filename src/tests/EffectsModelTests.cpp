#include "commands/Command.h"
#include "commands/CommandStore.h"
#include "commands/SongFile.h"
#include "commands/Tools.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

using namespace livedaw::commands;
using Catch::Matchers::ContainsSubstring;

TEST_CASE ("track sends, duck and song effects are kept in range", "[effects]")
{
    auto song = defaultSong();
    song = apply (song, UpdateTrack { "kick", { .reverb = 0.3f, .delay = 2.0f, .duck = -1.0f } });
    CHECK (song.findTrack ("kick")->reverb == 0.3f);
    CHECK (song.findTrack ("kick")->delay == 1.0f);
    CHECK (song.findTrack ("kick")->duck == 0.0f);
    song = apply (song, SetEffects { .reverbSize = 5.0f, .delayFeedback = 0.99f, .delaySteps = 40, .duckSteps = 0 });
    CHECK (song.effects.reverbSize == 1.0f);
    CHECK (song.effects.delayFeedback == maxDelayFeedback);
    CHECK (song.effects.delaySteps == maxDelaySteps);
    CHECK (song.effects.duckSteps == 1);
}

TEST_CASE ("effects are saved only when used, as version 5", "[effects]")
{
    const auto plain = defaultSong();
    CHECK (songToJson (plain).find ("\"version\": 5") == std::string::npos);
    CHECK (songToJson (plain).find ("reverb") == std::string::npos);

    auto song = plain;
    song.tracks[0].duck = 0.75f;
    song.tracks[2].delay = 0.5f;
    song.effects.delaySteps = 4;
    song.effects.reverbSize = 0.8f;
    const auto text = songToJson (song);
    CHECK_THAT (text, ContainsSubstring ("\"version\": 5"));
    CHECK_THAT (text, ContainsSubstring ("\"duck\": 0.75"));
    CHECK_THAT (text, ContainsSubstring ("\"delaySteps\": 4"));
    const auto loaded = songFromJson (text);
    REQUIRE (loaded.song);
    CHECK (*loaded.song == song);

    CHECK_THAT (songFromJson (R"({"format": "livedaw-song", "version": 5, "bpm": 120, "sections": [{"id": "a", "bars": 1}],
        "effects": {"delaySteps": 99}, "tracks": []})").error, ContainsSubstring ("delaySteps"));
    CHECK_THAT (songFromJson (R"({"format": "livedaw-song", "version": 5, "bpm": 120, "sections": [{"id": "a", "bars": 1}],
        "tracks": [{"id": "k", "type": "drum", "instrument": "kick", "reverb": 2}]})").error, ContainsSubstring ("reverb"));
}

TEST_CASE ("Claude's effect tools", "[effects]")
{
    const auto song = defaultSong();
    auto o = planToolCall ("set_track_mix", { { "track_id", "hat" }, { "reverb", 0.3 }, { "duck", 0.6 } }, song);
    REQUIRE (o.kind == ToolOutcome::Kind::edit);
    CHECK (o.label == "Hi-hat reverb 0.30, duck 0.60");
    const auto after = applyAll (song, o.commands);
    CHECK (after.findTrack ("hat")->reverb == 0.3f);
    CHECK (after.findTrack ("hat")->duck == 0.6f);

    o = planToolCall ("set_effects", { { "delay_steps", 4 }, { "delay_feedback", 0.5 } }, song);
    REQUIRE (o.kind == ToolOutcome::Kind::edit);
    CHECK (applyAll (song, o.commands).effects.delaySteps == 4);
    CHECK (planToolCall ("set_effects", nlohmann::json::object(), song).kind == ToolOutcome::Kind::error);
    CHECK (planToolCall ("set_effects", { { "delay_steps", 0 } }, song).kind == ToolOutcome::Kind::error);
    CHECK (planToolCall ("set_track_mix", { { "track_id", "hat" }, { "delay", 1.5 } }, song).kind == ToolOutcome::Kind::error);

    CommandStore store { song, [] { return 0.0; } };
    REQUIRE (store.commit (o.commands, o.label));
    REQUIRE (store.undo());
    CHECK (store.present() == song);
}
