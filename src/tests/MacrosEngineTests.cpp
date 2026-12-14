// MIDI clock out and the performance macros (docs/phase17c-clock-and-macros.md).

#include <catch2/catch_test_macros.hpp>

#include "RealtimeGuard.h"
#include "commands/Command.h"
#include "engine/Engine.h"
#include "sync/ClockSender.h"

#include <array>
#include <chrono>
#include <cmath>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

using namespace livedaw;
using namespace livedaw::commands;

namespace
{
constexpr double rate = 48000.0;
constexpr int stepSamples = 6000;  // a 16th at 120 BPM
constexpr int beatSamples = 4 * stepSamples;
constexpr int barSamples = 16 * stepSamples;

struct Stereo
{
    std::vector<float> left, right;
};

struct Rig : Engine
{
    Rig() { prepare (rate, 1024); }

    void publishNow (Song s) { conform (s); songs().publishNow (std::make_shared<const Song> (std::move (s))); }

    Stereo render (int total, int blockSize = 128, const std::function<void (int)>& before = {})
    {
        Stereo out;
        std::vector<float> l (static_cast<std::size_t> (blockSize)), r (l);
        for (int start = 0; start < total; start += blockSize)
        {
            if (before)
                before (start);
            const int n = std::min (blockSize, total - start);
            std::array<float*, 2> ch { l.data(), r.data() };
            process (ch.data(), 2, n);
            out.left.insert (out.left.end(), l.begin(), l.begin() + n);
            out.right.insert (out.right.end(), r.begin(), r.begin() + n);
            songs().collect();
        }
        return out;
    }

    std::vector<ClockEvent> clocks()
    {
        std::vector<ClockEvent> all;
        ClockEvent e;
        while (popClockEvent (e))
            all.push_back (e);
        return all;
    }
};

Track drum (std::string id, Instrument instrument, std::vector<int> steps, float volume = 0.4f)
{
    Track t;
    t.id = id;
    t.name = id;
    t.instrument = instrument;
    t.volume = volume;
    t.parts[0].steps = patternFromSteps (steps);
    return t;
}

Song groove()
{
    Song s;
    s.bpm = 120;
    s.masterVolume = 1.0f;
    s.tracks = { drum ("kick", Instrument::kick, { 0, 4, 8, 12 }), drum ("snare", Instrument::snare, { 4, 12 }, 0.3f),
                 drum ("hat", Instrument::hat, { 2, 6, 10, 14 }, 0.2f) };
    return s;
}

std::vector<std::int64_t> samplesOf (const std::vector<Engine::ClockEvent>& events, std::uint8_t status)
{
    std::vector<std::int64_t> out;
    for (const auto& e : events)
        if (e.status == status)
            out.push_back (e.sample);
    return out;
}
} // namespace

TEST_CASE ("MIDI clock: 24 a beat locked to the song, Start on bar 1, Stop on stop", "[macros]")
{
    Rig rig;
    rig.publishNow (groove());
    rig.setClockOut (true);
    rig.play();
    rig.render (barSamples);
    rig.stop();
    rig.render (256);
    const auto events = rig.clocks();
    REQUIRE_FALSE (events.empty());
    CHECK (events.front().status == 0xFA);  // Start first, on bar 1's first sample...
    CHECK (events.front().sample == 0);
    const auto clocks = samplesOf (events, 0xF8);
    REQUIRE (clocks.size() >= 96);
    CHECK (clocks[0] == 0);  // ...with the first clock on the same sample
    for (std::size_t i = 0; i < 96; ++i)
        REQUIRE (clocks[i] == static_cast<std::int64_t> (i) * 1000);  // 24000 / 24, exactly
    const auto stops = samplesOf (events, 0xFC);
    REQUIRE (stops.size() == 1);
    CHECK (stops[0] >= barSamples);
    CHECK (samplesOf (events, 0xFA).size() == 1);
    for (std::size_t i = 1; i < events.size(); ++i)
        CHECK (events[i].nanos >= events[i - 1].nanos);
}

TEST_CASE ("MIDI clock keeps time while stopped and through a count-in", "[macros]")
{
    Rig rig;
    rig.publishNow (groove());
    rig.setClockOut (true);
    rig.render (10 * 1000);  // stopped
    auto stopped = samplesOf (rig.clocks(), 0xF8);
    REQUIRE (stopped.size() == 10);
    for (std::size_t i = 1; i < stopped.size(); ++i)
        CHECK (stopped[i] - stopped[i - 1] == 1000);

    Rig counted;
    counted.publishNow (groove());
    counted.setClockOut (true);
    counted.playWithCountIn();
    counted.render (barSamples + beatSamples);
    const auto events = counted.clocks();
    const auto starts = samplesOf (events, 0xFA);
    REQUIRE (starts.size() == 1);
    CHECK (starts[0] == barSamples);  // after the count-in bar
    const auto clocks = samplesOf (events, 0xF8);
    CHECK (clocks.front() == 0);  // clocks through the count-in, so gear locks before Start
    CHECK (std::find (clocks.begin(), clocks.end(), barSamples) != clocks.end());
}

TEST_CASE ("MIDI clock off sends nothing", "[macros]")
{
    Rig rig;
    rig.publishNow (groove());
    rig.play();
    rig.render (barSamples);
    CHECK (rig.clocks().empty());
}

TEST_CASE ("the clock sender sends in order, when due, after the delay", "[macros]")
{
    struct Item
    {
        std::uint8_t status;
        std::int64_t nanos;
    };
    std::mutex lock;
    std::vector<Item> queue;
    std::vector<std::pair<std::uint8_t, std::int64_t>> sent;
    const auto now = [] { return std::chrono::duration_cast<std::chrono::nanoseconds> (std::chrono::steady_clock::now().time_since_epoch()).count(); };
    sync::ClockSender sender (
        [&] (std::uint8_t& status, std::int64_t& nanos) {
            const std::lock_guard g (lock);
            if (queue.empty())
                return false;
            status = queue.front().status;
            nanos = queue.front().nanos;
            queue.erase (queue.begin());
            return true;
        },
        [&] (std::uint8_t status) {
            const std::lock_guard g (lock);
            sent.emplace_back (status, now());
        });
    sender.setDelayNanos (20'000'000);  // 20 ms of output latency
    const auto t0 = now();
    {
        const std::lock_guard g (lock);
        queue.push_back ({ 0xFA, t0 - 5'000'000 });  // already late: goes at once (after the delay)
        for (int i = 0; i < 5; ++i)
            queue.push_back ({ 0xF8, t0 + i * 10'000'000LL });
    }
    sender.start();
    for (int i = 0; i < 200 && sender.sent() < 6; ++i)
        std::this_thread::sleep_for (std::chrono::milliseconds (5));
    sender.stop();
    const std::lock_guard g (lock);
    REQUIRE (sent.size() == 6);
    CHECK (sent[0].first == 0xFA);
    for (int i = 0; i < 5; ++i)
    {
        CHECK (sent[static_cast<std::size_t> (i + 1)].first == 0xF8);
        const auto due = t0 + i * 10'000'000LL + 20'000'000;
        CHECK (sent[static_cast<std::size_t> (i + 1)].second >= due);  // never early
    }
}

TEST_CASE ("beat repeat starts on the grid and loops what just played", "[macros]")
{
    const auto song = groove();
    Rig plain, repeated;
    for (auto* r : { &plain, &repeated })
    {
        r->publishNow (song);
        r->play();
    }
    const int pressAt = beatSamples + 1000;  // just after beat 2: the repeat starts on the next 1/8 line
    const auto live = plain.render (barSamples);
    const auto out = repeated.render (barSamples, 128, [&] (int start) { repeated.setBeatRepeat (start >= pressAt); });
    const int line = beatSamples + beatSamples / 2;  // the next 1/8 line after the press
    const int slice = beatSamples / 2;
    // Before the line: exactly live.
    for (int i = 0; i < line; ++i)
        REQUIRE (out.left[static_cast<std::size_t> (i)] == live.left[static_cast<std::size_t> (i)]);
    CHECK (repeated.beatRepeating());
    // After the fade in: the last 1/8 before the line, again and again (away from the seams).
    const int fade = 96;
    for (int k = 0; k < 3; ++k)
        for (int j = 2 * fade; j < slice - 2 * fade; j += 7)
        {
            const auto at = static_cast<std::size_t> (line + k * slice + j);
            REQUIRE (std::abs (out.left[at] - live.left[static_cast<std::size_t> (line - slice + j)]) < 1e-6f);
        }
}

TEST_CASE ("letting go of beat repeat finds the song where it would have been", "[macros]")
{
    const auto song = groove();
    Rig plain, repeated;
    for (auto* r : { &plain, &repeated })
    {
        r->publishNow (song);
        r->play();
    }
    const auto live = plain.render (2 * barSamples);
    const auto out = repeated.render (2 * barSamples, 128, [&] (int start) { repeated.setBeatRepeat (start >= beatSamples && start < barSamples); });
    // A quarter of a second after letting go (well past the fade): the song exactly as without it.
    bool same = true;
    for (int i = barSamples + 12000; i < 2 * barSamples; ++i)
        same = same && out.left[static_cast<std::size_t> (i)] == live.left[static_cast<std::size_t> (i)];
    CHECK (same);
    CHECK_FALSE (repeated.beatRepeating());
}

TEST_CASE ("beat repeat's loop has no jumps at its seams", "[macros]")
{
    Rig rig;
    auto song = groove();
    song.tracks = { drum ("hat", Instrument::hat, { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 }, 0.3f) };
    rig.publishNow (song);
    rig.setRepeatLength (1);  // 1/32: many seams
    rig.play();
    const auto out = rig.render (barSamples, 128, [&] (int start) { rig.setBeatRepeat (start >= beatSamples); });
    // The largest step between neighbouring samples while repeating is no bigger than the hats' own.
    float biggestLive = 0.0f, biggestRepeat = 0.0f;
    for (int i = 1; i < beatSamples; ++i)
        biggestLive = std::max (biggestLive, std::abs (out.left[static_cast<std::size_t> (i)] - out.left[static_cast<std::size_t> (i - 1)]));
    for (int i = beatSamples + 4000; i < barSamples; ++i)
        biggestRepeat = std::max (biggestRepeat, std::abs (out.left[static_cast<std::size_t> (i)] - out.left[static_cast<std::size_t> (i - 1)]));
    CHECK (biggestRepeat <= biggestLive * 1.01f);
}

TEST_CASE ("beat repeat does nothing while stopped", "[macros]")
{
    Rig rig;
    rig.publishNow (groove());
    rig.setBeatRepeat (true);
    const auto out = rig.render (beatSamples);
    CHECK_FALSE (rig.beatRepeating());
    for (float v : out.left)
        REQUIRE (v == 0.0f);
}

TEST_CASE ("echo throw sends the mix into the delay; the echoes ring on after", "[macros]")
{
    auto song = groove();
    song.tracks = { drum ("kick", Instrument::kick, { 0 }, 0.5f) };  // one kick a bar, no sends
    song.effects.delaySteps = 3;
    song.effects.delayFeedback = 0.4f;
    Rig plain, thrown;
    for (auto* r : { &plain, &thrown })
    {
        r->publishNow (song);
        r->play();
    }
    const auto dry = plain.render (barSamples);
    const auto out = thrown.render (barSamples, 128, [&] (int start) { thrown.setEchoThrow (start < 2 * stepSamples); });
    // Where the first echo of the kick lands (3 steps later): the throw adds it; the kick itself is untouched.
    const int echo = 3 * stepSamples;
    float wet = 0.0f, none = 0.0f;
    for (int i = echo; i < echo + 2000; ++i)
    {
        wet = std::max (wet, std::abs (out.left[static_cast<std::size_t> (i)] - dry.left[static_cast<std::size_t> (i)]));
        none = std::max (none, std::abs (out.left[static_cast<std::size_t> (i - echo)] - dry.left[static_cast<std::size_t> (i - echo)]));  // the kick itself: the delay hasn't answered yet
    }
    CHECK (none < 1e-4f);
    CHECK (wet > 0.02f);
    CHECK (thrown.effectsRunning());
}

TEST_CASE ("PANIC ends beat repeat and echo throw", "[macros]")
{
    Rig rig;
    rig.publishNow (groove());
    rig.play();
    rig.setBeatRepeat (true);
    rig.setEchoThrow (true);
    rig.render (barSamples / 2);
    CHECK (rig.beatRepeating());
    rig.panic();
    rig.render (256);
    CHECK_FALSE (rig.beatRepeating());
    CHECK_FALSE (rig.echoThrowing());
}

TEST_CASE ("the clock and macros are real-time safe", "[macros][realtime]")
{
    Rig rig;
    auto song = groove();
    rig.publishNow (song);
    rig.setClockOut (true);
    rig.play();
    rig.render (512);
    test::resetRealtimeViolations();
    rig.render (2 * barSamples, 128, [&] (int start) {
        rig.setBeatRepeat (start > beatSamples && start < barSamples);
        rig.setEchoThrow (start > barSamples && start < barSamples + beatSamples);
        if (start == barSamples)
            rig.clocks();  // a sender taking them
    });
    CHECK_FALSE (test::realtimeViolations().any());
}
