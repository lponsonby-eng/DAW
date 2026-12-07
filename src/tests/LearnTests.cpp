#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "controllers/Learn.h"
#include "controllers/Router.h"

using namespace livedaw::controllers;
using Catch::Matchers::ContainsSubstring;

namespace
{
Mapping base()
{
    auto m = mappingForDevice ("Pad Box");
    m.bindings = {
        { ControlKind::cc, 70, 0, Action::trackVolume, 1, KnobMode::absolute, std::nullopt },
        { ControlKind::cc, 116, 0, Action::stop, 0, KnobMode::absolute, Action::panic },
    };
    return m;
}
}

TEST_CASE ("learning binds the control on its own channel and replaces what it did", "[learn]")
{
    auto r = learn (base(), ControlKind::note, 10, 40, Action::trackMute, 3);
    REQUIRE (r.mapping.has_value());
    CHECK (r.mapping->bindings.back() == Binding { ControlKind::note, 40, 10, Action::trackMute, 3, KnobMode::absolute, std::nullopt });
    CHECK (r.description == "note 40 ch10 -> track-mute track 3");

    // CC 70 on channel 2 was covered by the any-channel binding: it's replaced.
    r = learn (base(), ControlKind::cc, 2, 70, Action::masterVolume, 0);
    REQUIRE (r.mapping.has_value());
    CHECK (r.mapping->bindings.size() == 2);
    CHECK (r.mapping->bindings.back().action == Action::masterVolume);

    // The result is a valid mapping file.
    const auto saved = mappingFromJson (mappingToJson (*r.mapping));
    INFO (saved.error);
    CHECK (saved.mapping == r.mapping);
}

TEST_CASE ("learning refuses what can't work and never loses PANIC", "[learn]")
{
    CHECK_THAT (learn (base(), ControlKind::note, 1, 60, Action::tempo, 0).problem, ContainsSubstring ("needs a knob"));
    CHECK_THAT (learn (base(), ControlKind::cc, 1, 116, Action::undo, 0).problem, ContainsSubstring ("PANIC's control"));
    CHECK (learn (base(), ControlKind::cc, 1, 116, Action::panic, 0).mapping.has_value());
    const auto mmc = learn (base(), ControlKind::mmc, 5, static_cast<int> (Mmc::record), Action::metronome, 0);
    REQUIRE (mmc.mapping.has_value());
    CHECK (mmc.mapping->bindings.back().channel == 0);
}

TEST_CASE ("identify reads the control from a raw message", "[learn][router]")
{
    ControlEvent e;
    const std::uint8_t cc[] { 0xB3, 21, 5 };
    REQUIRE (Router::identify (cc, 3, e));
    CHECK ((e.control == ControlKind::cc && e.channel == 4 && e.number == 21));
    const std::uint8_t mmc[] { 0xF0, 0x7F, 0x7F, 0x06, 0x06, 0xF7 };
    REQUIRE (Router::identify (mmc, 6, e));
    CHECK ((e.control == ControlKind::mmc && e.number == 6 && e.channel == 0));
    const std::uint8_t bend[] { 0xE0, 0, 64 };
    CHECK_FALSE (Router::identify (bend, 3, e));
}
