#pragma once

#include "plugins/ipc/Protocol.h"

namespace livedaw
{
/** What runs inside the host process: a real plugin, or the built-in test synth. */
class Renderer
{
public:
    virtual ~Renderer() = default;
    virtual void prepare (double sampleRate, int maxSamplesPerBlock) = 0;
    /** Renders numSamples into every output channel (overwrite, not add). MIDI offsets are within the block. */
    virtual void render (const ipc::MidiEvent* midi, int numMidi, float* const* output, int numChannels, int numSamples) = 0;
};
}
