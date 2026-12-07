#include <catch2/catch_test_macros.hpp>

#include "RealtimeGuard.h"
#include "engine/DrumVoice.h"
#include "engine/Realtime.h"

#include <cmath>
#include <vector>

using namespace livedaw;
using commands::Instrument;

namespace
{
std::vector<float> hit (Instrument i, int samples = 48000)
{
    DrumVoice v;
    v.prepare (48000.0);
    v.trigger (i);
    std::vector<float> out;
    for (int n = 0; n < samples; ++n)
        out.push_back (v.next());
    return out;
}

int length (const std::vector<float>& x)
{
    int last = -1;
    for (int i = 0; i < static_cast<int> (x.size()); ++i)
        if (x[static_cast<std::size_t> (i)] != 0.0f)
            last = i;
    return last + 1;
}
}

TEST_CASE ("drum hits start at once, end in exact silence, and fit between steps", "[drums]")
{
    for (auto [instrument, maxSeconds] : { std::pair { Instrument::kick, 0.40 }, { Instrument::snare, 0.20 }, { Instrument::hat, 0.06 } })
    {
        const auto x = hit (instrument);
        CHECK (x[0] != 0.0f);  // sound on the trigger sample itself
        CHECK (length (x) <= static_cast<int> (maxSeconds * 48000));
        float peak = 0.0f;
        for (auto s : x)
            peak = std::max (peak, std::abs (s));
        CHECK (peak > 0.1f);
        CHECK (peak <= 1.0f);
    }
}

TEST_CASE ("drum hits are identical every time", "[drums]")
{
    CHECK (hit (Instrument::snare) == hit (Instrument::snare));
    CHECK (hit (Instrument::hat) == hit (Instrument::hat));
    CHECK (hit (Instrument::kick) != hit (Instrument::snare));
}

TEST_CASE ("retriggering restarts the sound", "[drums]")
{
    DrumVoice v;
    v.prepare (48000.0);
    v.trigger (Instrument::kick);
    for (int i = 0; i < 1000; ++i)
        v.next();
    v.trigger (Instrument::kick);
    CHECK (v.next() == hit (Instrument::kick)[0]);
}

TEST_CASE ("drum voices are real-time safe", "[drums][realtime]")
{
    DrumVoice v;
    v.prepare (48000.0);
    test::resetRealtimeViolations();
    {
        rt::ScopedAudioThread audio;
        for (int i = 0; i < 100000; ++i)
        {
            if (i % 3000 == 0)
                v.trigger (static_cast<Instrument> ((i / 3000) % 3));
            v.next();
        }
    }
    CHECK_FALSE (test::realtimeViolations().any());
}
