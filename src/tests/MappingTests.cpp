#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "common/JsonFile.h"
#include "controllers/Mapping.h"

#include <filesystem>

using namespace livedaw::controllers;
using Catch::Matchers::ContainsSubstring;
namespace fs = std::filesystem;

namespace
{
std::string errorFor (const std::string& bindings)
{
    const auto r = mappingFromJson (R"({"format": "livedaw-controller", "version": 1, "name": "X", "match": ["X"], "bindings": [)" + bindings + "]}");
    CHECK_FALSE (r.mapping.has_value());
    return r.error;
}
}

TEST_CASE ("the MPK mini Plus mapping loads and round-trips byte for byte", "[mapping]")
{
    const auto file = fs::path (LIVEDAW_CONTROLLERS_DIR) / "akai-mpk-mini-plus.json";
    const auto text = livedaw::json::readTextFile (file);
    REQUIRE (text.has_value());
    const auto loaded = mappingFromJson (*text);
    INFO (loaded.error);
    REQUIRE (loaded.mapping.has_value());
    const auto& m = *loaded.mapping;
    CHECK (m.name == "Akai MPK mini Plus");
    CHECK (mappingToJson (m) == *text);

    // PANIC is on a double tap of Stop, however the device sends Stop.
    int panicStops = 0;
    for (const auto& b : m.bindings)
        if (b.action == Action::stop && b.doubleTap == Action::panic)
            ++panicStops;
    CHECK (panicStops == 3);

    // Rec records, as MMC or as CC 118 (phase 10).
    int records = 0;
    for (const auto& b : m.bindings)
        if (b.action == Action::record)
            ++records;
    CHECK (records == 2);

    // Pads in Prog Change mode launch sections 1-16; the forward button goes to the next one (phase 12).
    int launches = 0, nexts = 0;
    for (const auto& b : m.bindings)
    {
        if (b.action == Action::launchSection)
        {
            CHECK (b.kind == ControlKind::program);
            CHECK (b.track == b.number + 1);
            ++launches;
        }
        nexts += b.action == Action::nextSection ? 1 : 0;
    }
    CHECK (launches == 16);
    CHECK (nexts == 1);

    const std::vector<Mapping> all { m };
    CHECK (findMapping (all, "MPK mini Plus MIDI 1") == &all[0]);
    CHECK (findMapping (all, "mpk MINI plus") == &all[0]);
    CHECK (findMapping (all, "Some Other Keyboard") == nullptr);
}

TEST_CASE ("every kind of binding survives save and load", "[mapping]")
{
    Mapping m;
    m.name = "Everything";
    m.match = { "A", "B" };
    m.bindings = {
        { ControlKind::note, 60, 1, Action::trackMute, 3, KnobMode::absolute, std::nullopt },
        { ControlKind::cc, 7, 0, Action::masterVolume, 0, KnobMode::relativeOffset, std::nullopt },
        { ControlKind::cc, 8, 2, Action::tempo, 0, KnobMode::relative, std::nullopt },
        { ControlKind::program, 5, 16, Action::undo, 0, KnobMode::absolute, Action::redo },
        { ControlKind::mmc, static_cast<int> (Mmc::record), 0, Action::metronome, 0, KnobMode::absolute, std::nullopt },
        { ControlKind::realtime, static_cast<int> (Realtime::cont), 0, Action::playStop, 0, KnobMode::absolute, std::nullopt },
        { ControlKind::cc, 118, 0, Action::record, 0, KnobMode::absolute, std::nullopt },
        { ControlKind::program, 3, 0, Action::launchSection, 4, KnobMode::absolute, std::nullopt },
        { ControlKind::cc, 115, 0, Action::nextSection, 0, KnobMode::absolute, Action::panic },
        { ControlKind::cc, 74, 0, Action::filter, 0, KnobMode::relative, std::nullopt },
        { ControlKind::note, 50, 10, Action::nextSong, 0, KnobMode::absolute, std::nullopt },
        { ControlKind::note, 51, 10, Action::beatRepeat, 0, KnobMode::absolute, std::nullopt },
        { ControlKind::cc, 31, 0, Action::echoThrow, 0, KnobMode::absolute, std::nullopt },
    };
    const auto text = mappingToJson (m);
    const auto back = mappingFromJson (text);
    INFO (back.error);
    REQUIRE (back.mapping.has_value());
    CHECK (*back.mapping == m);
    CHECK (mappingToJson (*back.mapping) == text);
}

TEST_CASE ("bad mappings are refused with the place and the problem", "[mapping]")
{
    CHECK_THAT (errorFor (R"({"cc": 1, "action": "beat-repeat", "doubleTap": "panic"})"), ContainsSubstring ("doesn't apply to held actions"));
    CHECK_THAT (errorFor (R"({"action": "panic"})"), ContainsSubstring ("bindings[0] must have exactly one control"));
    CHECK_THAT (errorFor (R"({"cc": 1, "note": 2, "action": "panic"})"), ContainsSubstring ("exactly one control"));
    CHECK_THAT (errorFor (R"({"cc": 128, "action": "panic"})"), ContainsSubstring ("bindings[0].cc must be a whole number from 0 to 127"));
    CHECK_THAT (errorFor (R"({"cc": 1, "channel": 0, "action": "panic"})"), ContainsSubstring ("bindings[0].channel must be a whole number from 1 to 16"));
    CHECK_THAT (errorFor (R"({"mmc": "eject", "action": "stop"})"), ContainsSubstring ("bindings[0].mmc must be one of: stop, play"));
    CHECK_THAT (errorFor (R"({"mmc": "stop", "channel": 1, "action": "stop"})"), ContainsSubstring ("channel doesn't apply to mmc"));
    CHECK_THAT (errorFor (R"({"cc": 1, "action": "explode"})"), ContainsSubstring ("bindings[0].action must be one of: panic"));
    CHECK_THAT (errorFor (R"({"cc": 1, "action": "track-mute"})"), ContainsSubstring ("bindings[0].track is missing"));
    CHECK_THAT (errorFor (R"({"cc": 1, "action": "track-mute", "track": 65})"), ContainsSubstring ("track must be a whole number from 1 to 64"));
    CHECK_THAT (errorFor (R"({"cc": 1, "action": "panic", "track": 1})"), ContainsSubstring ("track doesn't apply to panic"));
    CHECK_THAT (errorFor (R"({"note": 1, "action": "track-volume", "track": 1})"), ContainsSubstring ("needs a knob: bind it to a cc"));
    CHECK_THAT (errorFor (R"({"cc": 1, "action": "tempo", "knob": "spin"})"), ContainsSubstring ("knob must be one of: absolute, relative, relative-offset"));
    CHECK_THAT (errorFor (R"({"cc": 1, "action": "panic", "knob": "absolute"})"), ContainsSubstring ("knob only applies to knob actions"));
    CHECK_THAT (errorFor (R"({"cc": 1, "action": "stop", "doubleTap": "track-mute"})"), ContainsSubstring ("doubleTap must be a button action"));
    CHECK_THAT (errorFor (R"({"cc": 1, "action": "tempo", "doubleTap": "panic"})"), ContainsSubstring ("doubleTap only applies to buttons"));
    CHECK_THAT (errorFor (R"({"cc": 1, "action": "stop", "colour": "red"})"), ContainsSubstring ("unknown key \"colour\""));
    CHECK_THAT (errorFor (R"({"cc": 1, "action": "launch-section"})"), ContainsSubstring ("bindings[0].section is missing"));
    CHECK_THAT (errorFor (R"({"cc": 1, "action": "launch-section", "section": 17})"), ContainsSubstring ("section must be a whole number from 1 to 16"));
    CHECK_THAT (errorFor (R"({"cc": 1, "action": "play", "section": 1})"), ContainsSubstring ("section doesn't apply to play"));
    CHECK_THAT (errorFor (R"({"cc": 1, "action": "stop", "doubleTap": "launch-section"})"), ContainsSubstring ("doubleTap must be a button action"));
    CHECK_THAT (errorFor (R"({"cc": 1, "channel": 3, "action": "stop"}, {"cc": 1, "action": "play"})"),
                ContainsSubstring ("bindings[1] uses the same control as bindings[0]"));
    CHECK (mappingFromJson (R"({"format": "livedaw-controller", "version": 1, "name": "X", "match": ["X"], "bindings": [{"cc": 1, "channel": 3, "action": "stop"}, {"cc": 1, "channel": 4, "action": "play"}]})")
               .mapping.has_value());
    CHECK_THAT (mappingFromJson (R"({"format": "livedaw-controller", "version": 2, "name": "X", "match": ["X"], "bindings": []})").error,
                ContainsSubstring ("newer Live DAW"));
    CHECK_THAT (mappingFromJson (R"({"format": "livedaw-controller", "version": 1, "name": "X", "match": [], "bindings": []})").error,
                ContainsSubstring ("match must be a list"));
}

TEST_CASE ("every bundled mapping has PANIC; one without is spotted", "[mapping][panic]")
{
    int checked = 0;
    for (const auto& entry : fs::directory_iterator (fs::path (LIVEDAW_CONTROLLERS_DIR)))
    {
        if (entry.path().extension() != ".json")
            continue;
        const auto loaded = loadMappingFile (entry.path());
        REQUIRE (loaded.mapping.has_value());
        INFO (entry.path().filename().string());
        CHECK (hasPanic (*loaded.mapping));
        ++checked;
    }
    CHECK (checked >= 1);

    Mapping m;
    m.bindings.push_back ({ .kind = ControlKind::cc, .number = 20, .action = Action::play });
    CHECK_FALSE (hasPanic (m));
    m.bindings.back().doubleTap = Action::panic;  // PANIC on a double-tap counts
    CHECK (hasPanic (m));
}

TEST_CASE ("the Keystation Mini 32 mapping: PANIC on a double tap of the modulation button, keys to the synth", "[mapping][panic]")
{
    const auto file = fs::path (LIVEDAW_CONTROLLERS_DIR) / "m-audio-keystation-mini-32.json";
    const auto text = livedaw::json::readTextFile (file);
    REQUIRE (text.has_value());
    const auto loaded = mappingFromJson (*text);
    INFO (loaded.error);
    REQUIRE (loaded.mapping.has_value());
    const auto& m = *loaded.mapping;
    CHECK (mappingToJson (m) == *text);
    REQUIRE (m.bindings.size() == 1);
    CHECK (m.bindings[0].kind == ControlKind::cc);
    CHECK (m.bindings[0].number == 1);
    CHECK (m.bindings[0].action == Action::none);
    CHECK (m.bindings[0].doubleTap == Action::panic);
    CHECK (hasPanic (m));
}
