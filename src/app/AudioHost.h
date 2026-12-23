#pragma once

#include <juce_audio_devices/juce_audio_devices.h>

#include "engine/Engine.h"

#include <atomic>

namespace livedaw
{
/** Connects the engine to the audio device. Its callbacks run on the audio thread. */
class AudioHost final : public juce::AudioIODeviceCallback
{
public:
    explicit AudioHost (Engine& e) : engine (e) {}

    void audioDeviceIOCallbackWithContext (const float* const* inputs, int numInputs,
                                           float* const* outputs, int numOutputs, int numSamples,
                                           const juce::AudioIODeviceCallbackContext&) override
    {
        engine.process (inputs, numInputs, outputs, numOutputs, numSamples);
    }

    void audioDeviceAboutToStart (juce::AudioIODevice* device) override
    {
        engine.prepare (device->getCurrentSampleRate(), device->getCurrentBufferSizeSamples());
    }

    void audioDeviceStopped() override {}

    /** The driver reported an error (any thread); the device watch reads it, once. */
    void audioDeviceError (const juce::String&) override { driverError.store (true); }
    bool takeDriverError() noexcept { return driverError.exchange (false); }

private:
    std::atomic<bool> driverError { false };
    Engine& engine;
};
}
