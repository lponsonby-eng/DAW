#pragma once

#include <algorithm>
#include <cmath>
#include <numbers>

namespace livedaw
{
/**
 * The master filter (docs/phase16-effects.md): one knob, -1 to 1. Below 0 a low-pass closes from
 * 20 kHz down to 150 Hz; above 0 a high-pass opens from 20 Hz up to 6 kHz; at 0 the sound passes
 * through untouched (bit for bit, once the knob has settled). A state-variable filter (Simper's
 * trapezoidal form), stable however fast the cutoff moves. Arithmetic only.
 */
class MasterFilter
{
public:
    void prepare (double newSampleRate) noexcept
    {
        sampleRate = newSampleRate;
        smoothing = static_cast<float> (1.0 - std::exp (-1.0 / (0.02 * sampleRate)));
        reset();
    }

    void reset() noexcept
    {
        for (auto& s : state)
            s[0] = s[1] = 0.0f;
    }

    void setAmount (float a) noexcept { target = std::isfinite (a) ? std::clamp (a, -1.0f, 1.0f) : 0.0f; }

    /** True when the knob is at centre and settled: process() would change nothing. */
    bool idle() const noexcept { return amount == 0.0f && target == 0.0f; }

    void process (float& left, float& right) noexcept
    {
        if (idle())
            return;
        amount += (target - amount) * smoothing;
        if (std::abs (amount - target) < 1.0e-4f)
            amount = target;
        if (amount == 0.0f)
        {
            reset();  // back to an exact pass-through
            return;
        }
        const bool lowPass = amount < 0.0f;
        const float depth = std::abs (amount);
        const double cutoff = lowPass ? 20000.0 * std::pow (150.0 / 20000.0, depth) : 20.0 * std::pow (6000.0 / 20.0, depth);
        const double g = std::tan (std::numbers::pi * std::min (cutoff, 0.45 * sampleRate) / sampleRate);
        const double k = 1.0 / 0.8;  // a little resonance (Q 0.8)
        const double a1 = 1.0 / (1.0 + g * (g + k)), a2 = g * a1, a3 = g * a2;
        float* channels[] = { &left, &right };
        for (int ch = 0; ch < 2; ++ch)
        {
            const double v0 = *channels[ch];
            auto& s = state[ch];
            const double v3 = v0 - s[1];
            const double v1 = a1 * s[0] + a2 * v3;
            const double v2 = s[1] + a2 * s[0] + a3 * v3;
            s[0] = static_cast<float> (2.0 * v1 - s[0]);
            s[1] = static_cast<float> (2.0 * v2 - s[1]);
            const double low = v2;
            const double high = v0 - k * v1 - v2;
            *channels[ch] = static_cast<float> (lowPass ? low : high);
        }
    }

private:
    double sampleRate = 48000.0;
    float smoothing = 0.001f;
    float amount = 0.0f, target = 0.0f;
    float state[2][2] {};
};
}
