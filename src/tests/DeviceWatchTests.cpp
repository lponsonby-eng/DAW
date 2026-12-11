// Noticing a lost audio interface, and pacing the reconnect (docs/phase11-gig-safety.md).

#include <catch2/catch_test_macros.hpp>

#include "common/DeviceWatch.h"

using namespace livedaw;
using State = DeviceWatch::State;

namespace
{
/** Steps a DeviceWatch in 100 ms ticks, as the app's timer does. */
struct Rig
{
    DeviceWatch watch;
    double now = 0.0;
    std::uint64_t blocks = 0;
    bool wanted = true, open = true, flowing = true, error = false;
    int stops = 0, reopens = 0;

    void tick (int n = 1)
    {
        for (int i = 0; i < n; ++i)
        {
            now += 100.0;
            if (flowing)
                blocks += 37;  // about 100 ms of 128-sample blocks
            const auto a = watch.update ({ now, wanted, open, blocks, error });
            error = false;
            stops += a.stopTransport ? 1 : 0;
            reopens += a.tryReopen ? 1 : 0;
        }
    }
};
}

TEST_CASE ("blocks flowing: running, with no alarms", "[devicewatch]")
{
    Rig rig;
    rig.tick (600);  // a minute
    CHECK (rig.watch.state() == State::running);
    CHECK (rig.stops == 0);
    CHECK (rig.reopens == 0);
}

TEST_CASE ("lost after 500 ms without blocks, not before", "[devicewatch]")
{
    Rig rig;
    rig.tick (10);
    rig.flowing = false;
    rig.tick (4);
    CHECK (rig.watch.state() == State::running);  // 400 ms: a long block or a busy moment
    rig.tick (1);
    CHECK (rig.watch.state() == State::lost);
    CHECK (rig.stops == 1);
}

TEST_CASE ("a driver error, or the device closing, is lost at once", "[devicewatch]")
{
    Rig rig;
    rig.tick (5);
    rig.error = true;
    rig.tick();
    CHECK (rig.watch.state() == State::lost);

    Rig closed;
    closed.tick (5);
    closed.open = false;
    closed.tick();
    CHECK (closed.watch.state() == State::lost);
}

TEST_CASE ("while lost: a reconnect once a second, and plan B after 10 s", "[devicewatch]")
{
    Rig rig;
    rig.tick (5);
    rig.flowing = false;
    rig.open = false;
    rig.tick();
    REQUIRE (rig.watch.state() == State::lost);
    const double lostAt = rig.now;
    rig.tick (35);
    CHECK (rig.reopens == 3);  // at 1, 2 and 3 s
    CHECK (rig.stops == 1);    // stopped once, not on every tick
    CHECK (rig.watch.lostForMs (rig.now) == rig.now - lostAt);
    CHECK_FALSE (rig.watch.offerPlanB (rig.now));
    rig.tick (65);
    CHECK (rig.watch.offerPlanB (rig.now));
}

TEST_CASE ("back when blocks flow again, saying how long it was out, then running", "[devicewatch]")
{
    Rig rig;
    rig.tick (5);
    rig.flowing = false;
    rig.tick (5);
    REQUIRE (rig.watch.state() == State::lost);
    rig.tick (37);  // 3.7 s out
    rig.flowing = true;
    rig.tick();
    CHECK (rig.watch.state() == State::back);
    CHECK (rig.watch.lastOutageMs() == 3800.0);
    CHECK (rig.watch.outages() == 1);
    rig.tick (49);
    CHECK (rig.watch.state() == State::back);  // "Audio back after 3.8 s" for 5 s
    rig.tick (1);
    CHECK (rig.watch.state() == State::running);
}

TEST_CASE ("losing it again while 'back' is showing is noticed", "[devicewatch]")
{
    Rig rig;
    rig.tick (5);
    rig.flowing = false;
    rig.tick (5);
    rig.flowing = true;
    rig.tick();
    REQUIRE (rig.watch.state() == State::back);
    rig.flowing = false;
    rig.tick (5);
    CHECK (rig.watch.state() == State::lost);
    CHECK (rig.stops == 2);
}

TEST_CASE ("no alarm with no device chosen, or while it's being changed in Audio settings", "[devicewatch]")
{
    Rig none;
    none.wanted = false;
    none.open = false;
    none.flowing = false;
    none.tick (100);
    CHECK (none.watch.state() == State::idle);
    CHECK (none.stops == 0);

    Rig changing;
    changing.tick (5);
    changing.wanted = false;  // the dialog is open: the device closes and reopens
    changing.flowing = false;
    changing.open = false;
    changing.tick (30);
    changing.wanted = true;
    changing.open = true;
    changing.flowing = true;
    changing.tick (10);
    CHECK (changing.watch.state() == State::running);
    CHECK (changing.stops == 0);
}

TEST_CASE ("lost, then another device chosen in Audio settings: back", "[devicewatch]")
{
    Rig rig;
    rig.tick (5);
    rig.flowing = false;
    rig.open = false;
    rig.tick (120);
    REQUIRE (rig.watch.offerPlanB (rig.now));
    rig.wanted = false;  // Use another device...
    rig.tick (20);
    CHECK (rig.watch.state() == State::lost);  // still lost until a device plays
    rig.wanted = true;
    rig.open = true;
    rig.flowing = true;
    rig.tick();
    CHECK (rig.watch.state() == State::back);
}
