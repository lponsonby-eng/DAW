#pragma once

#include "commands/Song.h"

#include <cstdint>

namespace livedaw
{
/** A built-in drum sound: kick, snare or hi-hat, synthesized. Deterministic (the noise is seeded
    per hit), so renders can be compared sample by sample. Retriggering restarts the sound.
    No allocation; safe on the audio thread. */
class DrumVoice
{
public:
    void prepare (double sampleRate) noexcept;
    void trigger (commands::Instrument, float level = 1.0f) noexcept;
    void stop() noexcept { remaining = 0; }
    bool isActive() const noexcept { return remaining > 0; }
    /** The next mono sample; exactly 0 once the hit has finished. */
    float next() noexcept;

private:
    float noise() noexcept;

    double rate = 48000.0;
    commands::Instrument kind = commands::Instrument::kick;
    int remaining = 0;
    double phase = 0.0;
    float amplitude = 0.0f, decay = 0.0f;
    float pitchHz = 0.0f, pitchDecay = 0.0f;  // kick: pitch sweep above its base note
    float previous = 0.0f;                    // hi-hat: one-pole high-pass memory
    std::uint32_t seed = 1;
};
}
