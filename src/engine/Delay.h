#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace livedaw
{
/**
 * The song's tempo-synced delay (docs/phase16-effects.md): stereo, with feedback. The time
 * glides to a new value (after a tempo change) over about 50 ms, reading between samples, so it
 * never clicks. Memory (maxSeconds) is allocated in prepare(); the rest is arithmetic. Returns
 * the wet signal: the first repeat at full level, each later one at feedback times the one before.
 */
class Delay
{
public:
    static constexpr double maxSeconds = 2.0;

    void prepare (double sampleRate)
    {
        const auto size = static_cast<std::size_t> (std::ceil (maxSeconds * sampleRate)) + 4;
        left.assign (size, 0.0f);
        right.assign (size, 0.0f);
        glide = 1.0 / (0.05 * sampleRate);
        clear();
    }

    void clear() noexcept
    {
        std::fill (left.begin(), left.end(), 0.0f);
        std::fill (right.begin(), right.end(), 0.0f);
        writePos = 0;
        current = target;
    }

    /** The delay time in samples, at most maxSeconds. */
    void setTime (double samples) noexcept
    {
        target = std::clamp (samples, 1.0, static_cast<double> (left.size() - 3));
        if (! started)
        {
            current = target;
            started = true;
        }
    }
    void setFeedback (float f) noexcept { feedback = std::clamp (f, 0.0f, 0.95f); }

    void process (float inLeft, float inRight, float& outLeft, float& outRight) noexcept
    {
        if (current != target)
        {
            const double step = std::max (1.0, std::abs (target - current)) * glide;
            current = current < target ? std::min (target, current + step) : std::max (target, current - step);
        }
        outLeft = read (left);
        outRight = read (right);
        left[writePos] = flush (inLeft + outLeft * feedback);
        right[writePos] = flush (inRight + outRight * feedback);
        if (++writePos >= left.size())
            writePos = 0;
    }

private:
    float read (const std::vector<float>& line) const noexcept
    {
        const double at = static_cast<double> (writePos) - current;
        const double wrapped = at < 0 ? at + static_cast<double> (line.size()) : at;
        const auto i = static_cast<std::size_t> (wrapped);
        const float frac = static_cast<float> (wrapped - static_cast<double> (i));
        const float a = line[i];
        const float b = line[i + 1 < line.size() ? i + 1 : 0];
        return frac == 0.0f ? a : a + (b - a) * frac;
    }
    static float flush (float v) noexcept { return std::abs (v) < 1.0e-15f ? 0.0f : v; }

    std::vector<float> left, right;
    std::size_t writePos = 0;
    double current = 1.0, target = 1.0, glide = 0.0;
    bool started = false;
    float feedback = 0.35f;
};
}
