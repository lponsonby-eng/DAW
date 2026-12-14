// MIDI -> actions on the MIDI thread: lookup, knob modes, double taps, direct PANIC.

#include <catch2/catch_test_macros.hpp>

#include "RealtimeGuard.h"
#include "controllers/Router.h"
#include "engine/Engine.h"
#include "engine/Realtime.h"

#include <array>
#include <vector>

using namespace livedaw;
using namespace livedaw::controllers;

namespace
{
Mapping testMapping()
{
    Mapping m;
    m.name = "Test";
    m.match = { "Test" };
    m.bindings = {
        { ControlKind::cc, 70, 0, Action::trackVolume, 1, KnobMode::absolute, std::nullopt },
        { ControlKind::cc, 71, 0, Action::trackPan, 2, KnobMode::relative, std::nullopt },
        { ControlKind::cc, 72, 0, Action::masterVolume, 0, KnobMode::relativeOffset, std::nullopt },
        { ControlKind::note, 36, 10, Action::trackMute, 1, KnobMode::absolute, std::nullopt },
        { ControlKind::cc, 116, 0, Action::stop, 0, KnobMode::absolute, Action::panic },
        { ControlKind::mmc, static_cast<int> (Mmc::play), 0, Action::play, 0, KnobMode::absolute, std::nullopt },
        { ControlKind::realtime, static_cast<int> (Realtime::stop), 0, Action::stop, 0, KnobMode::absolute, Action::panic },
        { ControlKind::program, 3, 1, Action::playStop, 0, KnobMode::absolute, std::nullopt },
        { ControlKind::cc, 20, 0, Action::undo, 0, KnobMode::absolute, std::nullopt },
        { ControlKind::mmc, static_cast<int> (Mmc::record), 0, Action::record, 0, KnobMode::absolute, std::nullopt },
        { ControlKind::note, 40, 10, Action::beatRepeat, 0, KnobMode::absolute, std::nullopt },
        { ControlKind::cc, 30, 0, Action::echoThrow, 0, KnobMode::absolute, std::nullopt },
    };
    return m;
}

struct Rig
{
    Engine engine;
    RouteTable table { testMapping() };
    Router router { engine };

    Rig()
    {
        engine.prepare (48000, 128);
        router.setTable (&table);
    }

    bool send (std::vector<std::uint8_t> bytes, double t = 0.0)
    {
        return router.handle (bytes.data(), static_cast<int> (bytes.size()), t);
    }

    std::vector<ControlEvent> drain()
    {
        std::vector<ControlEvent> out;
        ControlEvent e;
        while (router.pop (e))
            out.push_back (e);
        return out;
    }

    float renderPeak()
    {
        std::array<float, 128> l {}, r {};
        std::array<float*, 2> ch { l.data(), r.data() };
        engine.process (ch.data(), 2, 128);
        float p = 0.0f;
        for (auto s : l)
            p = std::max (p, std::abs (s));
        return p;
    }
};
}

TEST_CASE ("knobs: absolute, relative and relative-offset values", "[router]")
{
    Rig rig;
    CHECK (rig.send ({ 0xB0, 70, 100 }));
    CHECK (rig.send ({ 0xB5, 71, 1 }));    // any channel
    CHECK (rig.send ({ 0xB0, 71, 126 }));  // -2 in two's complement
    CHECK (rig.send ({ 0xB0, 72, 67 }));   // +3 around 64
    CHECK (rig.send ({ 0xB0, 72, 60 }));   // -4
    const auto e = rig.drain();
    REQUIRE (e.size() == 5);
    CHECK ((e[0].kind == ControlEvent::Kind::absolute && e[0].value == 100 && e[0].action == Action::trackVolume && e[0].track == 1));
    CHECK ((e[1].kind == ControlEvent::Kind::delta && e[1].value == 1 && e[1].track == 2));
    CHECK (e[2].value == -2);
    CHECK (e[3].value == 3);
    CHECK (e[4].value == -4);
}

TEST_CASE ("channel rules, and unmapped messages left for the plugin", "[router]")
{
    Rig rig;
    CHECK (rig.send ({ 0x99, 36, 100 }));        // note 36 on channel 10
    CHECK_FALSE (rig.send ({ 0x90, 36, 100 }));  // the same note on channel 1: a key, for the plugin
    CHECK_FALSE (rig.send ({ 0xB0, 1, 64 }));    // mod wheel
    CHECK_FALSE (rig.send ({ 0xE0, 0, 64 }));    // pitch bend
    CHECK_FALSE (rig.send ({ 0xF8 }));           // clock
    CHECK (rig.send ({ 0x89, 36, 0 }));          // its note-off is claimed too, and does nothing
    CHECK (rig.send ({ 0x99, 36, 0 }));          // so is note-on velocity 0
    const auto e = rig.drain();
    REQUIRE (e.size() == 3);
    CHECK ((e[0].kind == ControlEvent::Kind::press && e[0].action == Action::trackMute && e[0].channel == 10));
    CHECK (e[1].kind == ControlEvent::Kind::ignored);
    CHECK (e[2].kind == ControlEvent::Kind::ignored);
}

TEST_CASE ("transport from MMC, MIDI realtime, CC and program change, carried out at once", "[router]")
{
    Rig rig;
    CHECK (rig.send ({ 0xF0, 0x7F, 0x7F, 0x06, 0x02, 0xF7 }));  // MMC play
    CHECK (rig.engine.isPlaying() == false);  // the engine takes the request at its next block
    rig.renderPeak();
    CHECK (rig.engine.isPlaying());
    CHECK (rig.send ({ 0xC0, 3 }));  // play-stop toggles
    rig.renderPeak();
    CHECK_FALSE (rig.engine.isPlaying());
    CHECK_FALSE (rig.send ({ 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7 }));  // not MMC
    const auto e = rig.drain();
    REQUIRE (e.size() == 2);
    CHECK ((e[0].direct && e[0].control == ControlKind::mmc && e[0].action == Action::play));
    CHECK ((e[1].direct && e[1].action == Action::playStop));
}

TEST_CASE ("double tap: a second press within 400 ms does the other action", "[router]")
{
    Rig rig;
    rig.send ({ 0xB0, 116, 127 }, 10.0);
    rig.send ({ 0xB0, 116, 0 }, 10.1);      // release: ignored, and not a tap
    rig.send ({ 0xB0, 116, 127 }, 10.399);  // double tap
    rig.send ({ 0xB0, 116, 127 }, 10.5);    // a third tap starts over
    rig.send ({ 0xB0, 116, 127 }, 11.0);    // 500 ms later: a single tap again
    auto e = rig.drain();
    REQUIRE (e.size() == 5);
    CHECK (e[0].action == Action::stop);
    CHECK (e[2].action == Action::panic);
    CHECK (e[3].action == Action::stop);
    CHECK (e[4].action == Action::stop);

    rig.send ({ 0xFC }, 20.0);
    rig.send ({ 0xFC }, 20.401);
    e = rig.drain();
    CHECK (e[1].action == Action::stop);  // 401 ms: too slow
}

TEST_CASE ("PANIC from the controller silences the engine with nothing on the message thread", "[router][panic]")
{
    Rig rig;
    rig.engine.setToneEnabled (true);
    rig.engine.play();
    for (int i = 0; i < 10; ++i)
        rig.renderPeak();
    REQUIRE (rig.renderPeak() > 0.0f);

    // Two taps of Stop, straight from the MIDI thread; nobody pops the event queue.
    rig.send ({ 0xFC }, 5.0);
    rig.send ({ 0xFC }, 5.2);
    rig.renderPeak();  // PANIC lands in this block and fades to silence within it
    CHECK (rig.renderPeak() == 0.0f);
    CHECK (rig.engine.isMuted());
    CHECK_FALSE (rig.engine.isPlaying());
    CHECK (rig.engine.stats().panics == 1);
}

TEST_CASE ("a full event queue drops events but still carries out PANIC", "[router][panic]")
{
    Rig rig;
    for (int i = 0; i < 600; ++i)
        rig.send ({ 0xB0, 70, static_cast<std::uint8_t> (i % 128) });
    CHECK (rig.router.dropped() > 0);
    rig.send ({ 0xFC }, 1.0);
    rig.send ({ 0xFC }, 1.1);
    rig.renderPeak();
    CHECK (rig.engine.stats().panics == 1);
}

TEST_CASE ("no table: everything goes to the plugin", "[router]")
{
    Engine engine;
    Router router (engine);
    const std::array<std::uint8_t, 3> cc { 0xB0, 70, 1 };
    CHECK_FALSE (router.handle (cc.data(), 3, 0.0));
}

TEST_CASE ("the router never allocates or locks", "[router][realtime]")
{
    Rig rig;
    test::resetRealtimeViolations();
    {
        const rt::ScopedAudioThread guard;
        std::uint32_t seed = 1;
        for (int i = 0; i < 20000; ++i)
        {
            seed = seed * 1664525u + 1013904223u;
            const std::array<std::uint8_t, 6> msg { static_cast<std::uint8_t> (0x80 | ((seed >> 8) & 0x7F)), static_cast<std::uint8_t> ((seed >> 16) & 0x7F),
                                                    static_cast<std::uint8_t> ((seed >> 24) & 0x7F), 0x06, 0x02, 0xF7 };
            rig.router.handle (msg.data(), 1 + static_cast<int> (seed % 6), i * 0.01);
            ControlEvent e;
            while (rig.router.pop (e)) {}
        }
    }
    CHECK_FALSE (test::realtimeViolations().any());
}

TEST_CASE ("MMC Record reaches the record action, for the message thread", "[router][recording]")
{
    Rig rig;
    CHECK (rig.send ({ 0xF0, 0x7F, 0x7F, 0x06, 0x06, 0xF7 }));  // MMC record
    rig.renderPeak();
    CHECK_FALSE (rig.engine.isPlaying());  // not a transport action: the app starts the count-in
    const auto e = rig.drain();
    REQUIRE (e.size() == 1);
    CHECK ((e[0].kind == ControlEvent::Kind::press && e[0].action == Action::record && ! e[0].direct));
}

TEST_CASE ("held macros turn on with the button and off when it comes up, on the MIDI thread", "[router][macros]")
{
    Rig rig;
    CHECK (rig.send ({ 0x99, 40, 100 }));  // pad down
    CHECK (rig.engine.beatRepeatHeld());
    CHECK_FALSE (rig.engine.echoThrowing());
    auto events = rig.drain();
    REQUIRE (events.size() == 1);
    CHECK (events[0].direct);
    CHECK (events[0].kind == ControlEvent::Kind::press);
    CHECK (rig.send ({ 0x89, 40, 0 }));  // pad up
    CHECK_FALSE (rig.engine.beatRepeatHeld());
    events = rig.drain();
    REQUIRE (events.size() == 1);
    CHECK (events[0].kind == ControlEvent::Kind::ignored);

    CHECK (rig.send ({ 0xB0, 30, 127 }));
    CHECK (rig.engine.echoThrowing());
    CHECK (rig.send ({ 0xB0, 30, 0 }));
    CHECK_FALSE (rig.engine.echoThrowing());
    // Held twice quickly: still just on and off, no double tap.
    CHECK (rig.send ({ 0xB0, 30, 127 }, 1.0));
    CHECK (rig.send ({ 0xB0, 30, 0 }, 1.05));
    CHECK (rig.send ({ 0xB0, 30, 127 }, 1.1));
    CHECK (rig.engine.echoThrowing());
}

TEST_CASE ("a none binding does nothing on one tap and its double tap on two", "[router][panic]")
{
    Mapping m;
    m.name = "Keys";
    Binding b;
    b.kind = ControlKind::cc;
    b.number = 1;
    b.action = Action::none;
    b.doubleTap = Action::panic;
    m.bindings = { b };
    Rig rig;
    RouteTable table { m };
    rig.router.setTable (&table);
    rig.engine.setToneEnabled (true);
    CHECK (rig.send ({ 0xB0, 1, 127 }, 5.0));  // claimed: it doesn't reach the plugin
    CHECK_FALSE (rig.engine.isMuted());
    rig.send ({ 0xB0, 1, 0 }, 5.1);
    rig.send ({ 0xB0, 1, 127 }, 5.3);
    rig.renderPeak();  // the audio thread takes the PANIC at its next block
    CHECK (rig.engine.isMuted());
    const auto e = rig.drain();
    REQUIRE (e.size() == 3);
    CHECK (e[0].action == Action::none);
    CHECK (e[2].action == Action::panic);
}
