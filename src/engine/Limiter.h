#pragma once

#include <algorithm>
#include <cmath>

namespace livedaw
{
/**
 * The master safety limiter (docs/phase11-gig-safety.md): stereo-linked, instant attack, 100 ms
 * release, no lookahead (so no added latency). The output never exceeds the ceiling. Audio that
 * never reaches the ceiling passes through bit for bit. Audio thread only: arithmetic, nothing else.
 */
class Limiter
{
public:
    static constexpr float ceiling = 0.89125094f;  // -1 dBFS
    static constexpr double releaseSeconds = 0.1;

    void prepare (double sampleRate) noexcept
    {
        releaseCoeff = std::exp (-1.0 / (releaseSeconds * sampleRate));
        gain = 1.0f;
    }

    void process (float& left, float& right) noexcept
    {
        const float peak = std::max (std::abs (left), std::abs (right));
        const double needed = peak > ceiling ? static_cast<double> (ceiling) / peak : 1.0;
        if (needed < gain)
            gain = needed;  // instant attack
        else if (gain < 1.0)
        {
            gain = needed - (needed - gain) * releaseCoeff;  // release toward what's needed (in double: a float stalls near 1)
            if (gain > 0.99999)
                gain = 1.0;  // back to an exact pass-through
        }
        if (gain < 1.0)
        {
            left = static_cast<float> (left * gain);
            right = static_cast<float> (right * gain);
        }
        left = std::clamp (left, -ceiling, ceiling);  // float rounding can't sneak past
        right = std::clamp (right, -ceiling, ceiling);
    }

    /** The gain applied now: 1 when idle. */
    float currentGain() const noexcept { return static_cast<float> (gain); }

private:
    double gain = 1.0;
    double releaseCoeff = 0.9998;
};
}
