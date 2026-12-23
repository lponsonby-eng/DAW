#pragma once

#include "plugins/Renderer.h"

#include <array>
#include <atomic>

namespace livedaw
{
/** The built-in instrument the host runs when no plugin is given: one sine (or square) voice per
    note, a 2 ms attack and 20 ms release. Simple and deterministic, so tests can check the whole
    path. Its presets are text files: "wave=square" (see presets::parseTestSynthPreset). */
class TestSynth final : public Renderer
{
public:
    static constexpr int maxVoices = 16;
    static constexpr float maxLevel = 0.2f;

    void prepare (double sampleRate, int maxSamplesPerBlock) override;
    void render (const ipc::MidiEvent* midi, int numMidi, float* const* output, int numChannels, int numSamples) override;
    bool loadPreset (const std::string& path, std::string& error) override;

    bool saveSound (std::vector<std::uint8_t>& bytes, std::string& error) override;
    std::string soundId() const override { return "Test synth"; }
    bool isSquare() const noexcept { return wave.load() != 0; }
    void setSquare (bool square) noexcept { wave.store (square ? 1 : 0); }

    int activeVoices() const noexcept;

private:
    struct Voice
    {
        int note = -1;
        double phase = 0.0, increment = 0.0;
        float level = 0.0f, target = 0.0f;
        bool releasing = false;
    };

    void handle (const ipc::MidiEvent&);
    void noteOn (int note, int velocity);
    void noteOff (int note);
    void allOff (bool immediate);

    std::array<Voice, maxVoices> voices {};
    double rate = 48000.0;
    float attackStep = 0.0f, releaseStep = 0.0f;
    std::atomic<int> wave { 0 };  // presets::TestWave
};
}
