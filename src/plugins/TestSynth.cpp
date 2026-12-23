#include "plugins/TestSynth.h"

#include "plugins/Presets.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace livedaw
{
void TestSynth::prepare (double sampleRate, int)
{
    rate = sampleRate;
    attackStep = static_cast<float> (1.0 / (0.002 * rate));
    releaseStep = static_cast<float> (1.0 / (0.020 * rate));
    voices = {};
}

int TestSynth::activeVoices() const noexcept
{
    return static_cast<int> (std::count_if (voices.begin(), voices.end(), [] (const Voice& v) { return v.note >= 0; }));
}

void TestSynth::noteOn (int note, int velocity)
{
    auto it = std::find_if (voices.begin(), voices.end(), [] (const Voice& v) { return v.note < 0; });
    if (it == voices.end())
        it = voices.begin();  // steal the oldest slot; fine for a test instrument
    it->note = note;
    it->phase = 0.0;
    it->increment = 440.0 * std::pow (2.0, (note - 69) / 12.0) / rate;
    it->level = 0.0f;
    it->target = maxLevel * static_cast<float> (velocity) / 127.0f;
    it->releasing = false;
}

void TestSynth::noteOff (int note)
{
    for (auto& v : voices)
        if (v.note == note)
            v.releasing = true;
}

void TestSynth::allOff (bool immediate)
{
    for (auto& v : voices)
    {
        if (immediate)
            v = {};
        else if (v.note >= 0)
            v.releasing = true;
    }
}

void TestSynth::handle (const ipc::MidiEvent& e)
{
    if (e.size < 1)
        return;
    const int status = e.bytes[0] & 0xf0;
    const int d1 = e.size > 1 ? e.bytes[1] : 0;
    const int d2 = e.size > 2 ? e.bytes[2] : 0;
    if (status == 0x90 && d2 > 0)
        noteOn (d1, d2);
    else if (status == 0x80 || status == 0x90)
        noteOff (d1);
    else if (status == 0xb0 && d1 == 120)
        allOff (true);   // all sound off
    else if (status == 0xb0 && d1 == 123)
        allOff (false);  // all notes off
}

void TestSynth::render (const ipc::MidiEvent* midi, int numMidi, float* const* output, int numChannels, int numSamples)
{
    const bool square = wave.load (std::memory_order_relaxed) == static_cast<int> (presets::TestWave::square);
    int next = 0;
    for (int i = 0; i < numSamples; ++i)
    {
        while (next < numMidi && static_cast<int> (midi[next].sampleOffset) <= i)
            handle (midi[next++]);

        float sample = 0.0f;
        for (auto& v : voices)
        {
            if (v.note < 0)
                continue;
            if (v.releasing)
            {
                v.level -= releaseStep * maxLevel;
                if (v.level <= 0.0f)
                {
                    v = {};
                    continue;
                }
            }
            else if (v.level < v.target)
            {
                v.level = std::min (v.target, v.level + attackStep * maxLevel);
            }
            const auto s = static_cast<float> (std::sin (2.0 * std::numbers::pi * v.phase));
            sample += v.level * (square ? (s >= 0.0f ? 1.0f : -1.0f) : s);
            v.phase += v.increment;
            v.phase -= std::floor (v.phase);
        }
        for (int ch = 0; ch < numChannels; ++ch)
            output[ch][i] = sample;
    }
    while (next < numMidi)
        handle (midi[next++]);
}

bool TestSynth::loadPreset (const std::string& path, std::string& error)
{
    if (path.empty())
    {
        wave.store (static_cast<int> (presets::TestWave::sine));
        return true;
    }
    auto bytes = presets::readFile (presets::pathFromUtf8 (path), error);
    if (bytes && presets::isSoundFile (*bytes))
        bytes = presets::unwrapSound (*bytes, soundId(), error);
    if (! bytes)
        return false;
    if (bytes->size() >= 4 && std::equal (bytes->begin(), bytes->begin() + 4, "CcnK"))
    {
        error = "The built-in test synth can't play Surge patches. Load Surge XT with Load plugin..., and the preset follows.";
        return false;
    }
    const auto parsed = presets::parseTestSynthPreset (std::string_view (reinterpret_cast<const char*> (bytes->data()), bytes->size()), error);
    if (! parsed)
        return false;
    wave.store (static_cast<int> (*parsed));
    return true;
}

bool TestSynth::saveSound (std::vector<std::uint8_t>& bytes, std::string&)
{
    const std::string_view text = isSquare() ? "wave=square\n" : "wave=sine\n";
    bytes.assign (text.begin(), text.end());
    return true;
}
}
