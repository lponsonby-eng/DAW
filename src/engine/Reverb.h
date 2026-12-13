#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace livedaw
{
/**
 * The song's reverb (docs/phase16-effects.md): Freeverb's design (8 parallel damped combs into
 * 4 series allpasses per channel, the right channel's delays slightly longer for width). Memory
 * is allocated in prepare(); process() and clear() only do arithmetic. Returns the wet signal.
 */
class Reverb
{
public:
    void prepare (double sampleRate)
    {
        const double scale = sampleRate / 44100.0;
        static constexpr std::array<int, 8> combTuning { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
        static constexpr std::array<int, 4> allpassTuning { 556, 441, 341, 225 };
        static constexpr int spread = 23;
        for (int ch = 0; ch < 2; ++ch)
        {
            for (std::size_t i = 0; i < combs[ch].size(); ++i)
                combs[ch][i].buffer.assign (static_cast<std::size_t> (std::max (1.0, (combTuning[i] + ch * spread) * scale)), 0.0f);
            for (std::size_t i = 0; i < allpasses[ch].size(); ++i)
                allpasses[ch][i].buffer.assign (static_cast<std::size_t> (std::max (1.0, (allpassTuning[i] + ch * spread) * scale)), 0.0f);
        }
        clear();
    }

    /** 0 (small room) to 1 (hall). */
    void setSize (float size) noexcept { feedback = 0.7f + 0.28f * std::clamp (size, 0.0f, 1.0f); }

    void clear() noexcept
    {
        for (auto& side : combs)
            for (auto& c : side)
            {
                std::fill (c.buffer.begin(), c.buffer.end(), 0.0f);
                c.pos = 0;
                c.store = 0.0f;
            }
        for (auto& side : allpasses)
            for (auto& a : side)
            {
                std::fill (a.buffer.begin(), a.buffer.end(), 0.0f);
                a.pos = 0;
            }
    }

    void process (float inLeft, float inRight, float& outLeft, float& outRight) noexcept
    {
        const float input = (inLeft + inRight) * inputGain;
        float out[2] = { 0.0f, 0.0f };
        for (int ch = 0; ch < 2; ++ch)
        {
            for (auto& c : combs[ch])
            {
                const float y = c.buffer[c.pos];
                c.store = y * (1.0f - damping) + c.store * damping;
                c.buffer[c.pos] = input + c.store * feedback;
                if (++c.pos >= c.buffer.size())
                    c.pos = 0;
                out[ch] += y;
            }
            for (auto& a : allpasses[ch])
            {
                const float buffered = a.buffer[a.pos];
                a.buffer[a.pos] = out[ch] + buffered * 0.5f;
                if (++a.pos >= a.buffer.size())
                    a.pos = 0;
                out[ch] = buffered - out[ch];
            }
        }
        outLeft = flush (out[0]) * wetGain;
        outRight = flush (out[1]) * wetGain;
    }

private:
    static float flush (float v) noexcept { return std::abs (v) < 1.0e-15f ? 0.0f : v; }

    struct Comb
    {
        std::vector<float> buffer;
        std::size_t pos = 0;
        float store = 0.0f;
    };
    struct Allpass
    {
        std::vector<float> buffer;
        std::size_t pos = 0;
    };
    std::array<std::array<Comb, 8>, 2> combs;
    std::array<std::array<Allpass, 4>, 2> allpasses;
    float feedback = 0.84f;
    static constexpr float damping = 0.4f;
    static constexpr float inputGain = 0.015f;
    static constexpr float wetGain = 3.0f;
};
}
