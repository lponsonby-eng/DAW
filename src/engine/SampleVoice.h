#pragma once

#include "engine/ClipBank.h"

namespace livedaw
{
/** A drum track's sample hits (docs/phase13-samples.md): the hit playing, and the one it cut off
    fading out over fadeSamples so a retrigger never clicks. Plays decoded audio from a ClipBank,
    which outlives it on the audio thread. No allocation; safe on the audio thread. */
class SampleVoice
{
public:
    static constexpr int fadeSamples = 64;

    /** Starts a hit at a level (1 is the sample as it is); the one playing fades out. */
    void trigger (const DecodedAudio* audio, float level = 1.0f) noexcept
    {
        cutOff();
        hit = { audio, 0, level, 0.0f };
    }
    /** The hit playing fades out (the track went back to its built-in sound, or was retriggered). */
    void cutOff() noexcept
    {
        if (hit.audio != nullptr)
            fading = { hit.audio, hit.pos, hit.level, hit.level / static_cast<float> (fadeSamples) };
        hit = {};
    }
    void stop() noexcept { hit = {}; fading = {}; }
    bool isActive() const noexcept { return hit.audio != nullptr || fading.audio != nullptr; }

    /** Adds the next sample of both hits to l and r. */
    void next (float& l, float& r) noexcept
    {
        play (hit, l, r);
        play (fading, l, r);
    }

private:
    struct Hit
    {
        const DecodedAudio* audio = nullptr;
        std::int64_t pos = 0;
        float level = 1.0f, fadeStep = 0.0f;
    };

    static void play (Hit& h, float& l, float& r) noexcept
    {
        if (h.audio == nullptr)
            return;
        if (h.pos >= h.audio->length() || h.level <= 0.0f)
        {
            h = {};
            return;
        }
        const auto i = static_cast<std::size_t> (h.pos++);
        const float left = h.audio->left[i] * h.level;
        l += left;
        r += h.audio->isStereo() ? h.audio->right[i] * h.level : left;
        h.level -= h.fadeStep;
    }

    Hit hit, fading;
};
}
