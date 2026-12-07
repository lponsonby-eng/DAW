#pragma once

#include "plugins/ipc/Protocol.h"

#include <string>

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
    /** Host main thread, while render() may run on the real-time thread. path "": back to the
        sound it had when it loaded. Returns false with `error` set if it can't, leaving the sound as it was. */
    virtual bool loadPreset (const std::string& path, std::string& error) = 0;
    /** Host main thread, every 20 ms or so: for plugins that need main-thread work (CLAP's callbacks). */
    virtual void idle() {}
    /** The real-time thread, once, just before it stops for good; render() isn't called after this. */
    virtual void audioThreadEnding() noexcept {}
};
}
