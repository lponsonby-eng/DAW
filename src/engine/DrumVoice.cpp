#include "engine/DrumVoice.h"

#include <cmath>
#include <numbers>

namespace livedaw
{
namespace
{
    /** Per-sample multiplier that decays by a factor of e every `seconds`. */
    float decayPerSample (double seconds, double rate) { return static_cast<float> (std::exp (-1.0 / (seconds * rate))); }

    constexpr double kickLength = 0.40, snareLength = 0.20, hatLength = 0.06;
}

void DrumVoice::prepare (double sampleRate) noexcept
{
    rate = sampleRate > 0.0 ? sampleRate : 48000.0;
    remaining = 0;
}

void DrumVoice::trigger (commands::Instrument instrument, float level) noexcept
{
    using commands::Instrument;
    kind = instrument;
    phase = 0.0;
    previous = 0.0f;
    switch (kind)
    {
        case Instrument::kick:
            remaining = static_cast<int> (kickLength * rate);
            amplitude = 0.9f;
            decay = decayPerSample (0.12, rate);
            pitchHz = 110.0f;
            pitchDecay = decayPerSample (0.03, rate);
            break;
        case Instrument::snare:
            remaining = static_cast<int> (snareLength * rate);
            amplitude = 0.6f;
            decay = decayPerSample (0.045, rate);
            seed = 0x2545f491u;
            break;
        case Instrument::hat:
            remaining = static_cast<int> (hatLength * rate);
            amplitude = 0.35f;
            decay = decayPerSample (0.012, rate);
            seed = 0x9e3779b9u;
            break;
    }
    amplitude *= level;
}

float DrumVoice::noise() noexcept
{
    seed ^= seed << 13;  // xorshift32
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return static_cast<float> (seed) / 2147483648.0f - 1.0f;
}

float DrumVoice::next() noexcept
{
    if (remaining <= 0)
        return 0.0f;
    --remaining;

    float out = 0.0f;
    switch (kind)
    {
        case commands::Instrument::kick:
            out = static_cast<float> (std::cos (2.0 * std::numbers::pi * phase));  // starts with a click
            phase += (48.0 + pitchHz) / rate;
            pitchHz *= pitchDecay;
            break;
        case commands::Instrument::snare:
            out = 0.7f * noise() + 0.3f * static_cast<float> (std::cos (2.0 * std::numbers::pi * phase));
            phase += 185.0 / rate;
            break;
        case commands::Instrument::hat:
        {
            const float n = noise();
            out = n - previous;  // first difference: keeps the hiss, drops the body
            previous = n;
            break;
        }
    }
    phase -= std::floor (phase);
    out *= amplitude;
    amplitude *= decay;
    return out;
}
}
