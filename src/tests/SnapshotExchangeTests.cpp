#include <catch2/catch_test_macros.hpp>

#include "RealtimeGuard.h"
#include "engine/Realtime.h"
#include "engine/SnapshotExchange.h"

#include <memory>
#include <string>

using namespace livedaw;

namespace
{
using Exchange = SnapshotExchange<std::string>;
std::shared_ptr<const std::string> snap (const char* s) { return std::make_shared<const std::string> (s); }

void audioBlock (Exchange& ex, bool barLine = false)
{
    rt::ScopedAudioThread audio;
    ex.receive();
    if (barLine)
        ex.applyPendingBar();
}
}

TEST_CASE ("a snapshot published now is picked up at the next block", "[exchange]")
{
    Exchange ex;
    CHECK (ex.get() == nullptr);
    const auto seq = ex.publishNow (snap ("a"));
    CHECK (ex.get() == nullptr);  // not until the audio thread runs
    audioBlock (ex);
    REQUIRE (ex.get() != nullptr);
    CHECK (*ex.get() == "a");
    CHECK (ex.currentSeq() == seq);
}

TEST_CASE ("a bar publication waits for the bar line; a newer one replaces it", "[exchange]")
{
    Exchange ex;
    ex.publishNow (snap ("now"));
    ex.publishAtBar (snap ("bar 1"));
    const auto second = ex.publishAtBar (snap ("bar 2"));
    audioBlock (ex);
    CHECK (*ex.get() == "now");
    CHECK (ex.hasPendingBar());
    audioBlock (ex, true);
    CHECK (*ex.get() == "bar 2");
    CHECK (ex.appliedBarSeq() == second);
    CHECK_FALSE (ex.hasPendingBar());
}

TEST_CASE ("a cancelled bar publication never plays", "[exchange]")
{
    Exchange ex;
    ex.publishNow (snap ("now"));
    ex.publishAtBar (snap ("bar"));
    ex.cancelAtBar();
    audioBlock (ex, true);
    CHECK (*ex.get() == "now");
    CHECK (ex.appliedBarSeq() == 0);
}

TEST_CASE ("snapshots are freed on the message thread, never the audio thread", "[exchange][realtime]")
{
    Exchange ex;
    auto first = snap ("first");
    std::weak_ptr<const std::string> watch = first;
    ex.publishNow (std::move (first));
    audioBlock (ex);

    test::resetRealtimeViolations();
    ex.publishNow (snap ("second"));
    audioBlock (ex);  // "first" is retired here...
    CHECK_FALSE (test::realtimeViolations().any());
    CHECK_FALSE (watch.expired());  // ...but still alive until the message thread collects
    ex.collect();
    CHECK (watch.expired());
    CHECK (ex.liveCount() == 1);
}

TEST_CASE ("the same snapshot can be published twice", "[exchange]")
{
    Exchange ex;
    const auto a = snap ("a");
    ex.publishNow (a);
    ex.publishNow (snap ("b"));
    ex.publishNow (a);  // e.g. undo handing back an earlier song
    audioBlock (ex);
    CHECK (*ex.get() == "a");
    ex.collect();
    CHECK (ex.liveCount() == 1);
}

TEST_CASE ("a full queue refuses instead of blocking, and recovers", "[exchange]")
{
    Exchange ex;
    int accepted = 0;
    for (int i = 0; i < 100; ++i)
        accepted += ex.publishNow (snap ("x")) != 0;
    CHECK (accepted == static_cast<int> (Exchange::capacity));
    audioBlock (ex);
    CHECK (ex.publishNow (snap ("y")) != 0);
    audioBlock (ex);
    ex.collect();
    CHECK (*ex.get() == "y");
    CHECK (ex.liveCount() == 1);
}

TEST_CASE ("many publications and bar switches stay real-time safe and leak nothing", "[exchange][realtime]")
{
    Exchange ex;
    test::resetRealtimeViolations();
    for (int i = 0; i < 1000; ++i)
    {
        if (i % 3 == 0) ex.publishNow (snap ("now"));
        if (i % 5 == 0) ex.publishAtBar (snap ("bar"));
        if (i % 7 == 0) ex.cancelAtBar();
        audioBlock (ex, i % 4 == 0);
    }
    CHECK_FALSE (test::realtimeViolations().any());
    ex.collect();
    CHECK (ex.liveCount() <= 2);  // what's playing, and at most one waiting for a bar
}
