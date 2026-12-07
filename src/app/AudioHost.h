#pragma once

#include <juce_audio_devices/juce_audio_devices.h>

#include "engine/Engine.h"

namespace livedaw
{
/** Connects the engine to the audio device. Its callbacks run on the audio thread. */
class AudioHost final : public juce::AudioIODeviceCallback
{
public:
    explicit AudioHost (Engine& e) : engine (e) {}

    void audioDeviceIOCallbackWithContext (const float* const*, int,
                                           float* const* outputs, int numOutputs, int numSamples,
                                           const juce::AudioIODeviceCallbackContext&) override
    {
        engine.process (outputs, numOutputs, numSamples);
    }

    void audioDeviceAboutToStart (juce::AudioIODevice* device) override
    {
        engine.prepare (device->getCurrentSampleRate(), device->getCurrentBufferSizeSamples());
    }

    void audioDeviceStopped() override {}

private:
    Engine& engine;
};
}
