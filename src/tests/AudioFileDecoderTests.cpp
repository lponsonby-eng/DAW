// Decoding real files with JUCE: lengths, resampling, alignment and errors.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "clips/AudioFileDecoder.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <numbers>

using namespace livedaw;
using Catch::Matchers::ContainsSubstring;
namespace fs = std::filesystem;

namespace
{
fs::path tempFile (const std::string& name)
{
    return fs::temp_directory_path() / ("livedaw-decoder-" + name);
}

/** Writes a 32-bit float WAV, so samples come back exactly. */
void writeWav (const fs::path& file, double rate, const std::vector<std::vector<float>>& channels)
{
    fs::remove (file);
    auto stream = std::make_unique<juce::FileOutputStream> (juce::File (file.string()));
    REQUIRE (stream->openedOk());
    juce::WavAudioFormat wav;
    const auto options = juce::AudioFormatWriterOptions {}
                             .withSampleRate (rate)
                             .withNumChannels (static_cast<int> (channels.size()))
                             .withBitsPerSample (32)
                             .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
    std::unique_ptr<juce::OutputStream> out (stream.release());
    auto writer = wav.createWriterFor (out, options);
    REQUIRE (writer != nullptr);
    std::vector<const float*> ptrs;
    for (const auto& c : channels)
        ptrs.push_back (c.data());
    REQUIRE (writer->writeFromFloatArrays (ptrs.data(), static_cast<int> (ptrs.size()), static_cast<int> (channels[0].size())));
}
}

TEST_CASE ("a file at the device rate decodes exactly, stereo kept", "[decoder]")
{
    std::vector<float> l, r;
    for (int i = 0; i < 1000; ++i)
    {
        l.push_back (static_cast<float> (i) / 1000.0f);
        r.push_back (-static_cast<float> (i) / 2000.0f);
    }
    const auto file = tempFile ("same-rate.wav");
    writeWav (file, 48000, { l, r });
    const auto result = decodeAudioFile (file, 48000);
    INFO (result.error);
    REQUIRE (result.audio != nullptr);
    CHECK (result.audio->left == l);
    CHECK (result.audio->right == r);
    fs::remove (file);
}

TEST_CASE ("44.1 kHz resamples to 48 kHz: right length, in tune, starting in place", "[decoder]")
{
    std::vector<float> x (44100, 0.0f);
    for (std::size_t i = 0; i < x.size(); ++i)
        x[i] = 0.5f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 1000.0 * static_cast<double> (i) / 44100.0));
    const auto file = tempFile ("resample.wav");
    writeWav (file, 44100, { x });
    const auto result = decodeAudioFile (file, 48000);
    INFO (result.error);
    REQUIRE (result.audio != nullptr);
    CHECK_FALSE (result.audio->isStereo());
    REQUIRE (result.audio->length() == 48000);

    // Away from the edges, fit a 1 kHz sine at 48 kHz: it must be in place (no sub-sample shift),
    // at the same level (windowed sinc droops about 0.1 dB here), with nothing else left over.
    const double w = 2.0 * std::numbers::pi * 1000.0 / 48000.0;
    double inPhase = 0.0, quadrature = 0.0;
    const int from = 1200, to = 46800;  // whole cycles: 48 samples each
    for (int i = from; i < to; ++i)
    {
        inPhase += result.audio->left[static_cast<std::size_t> (i)] * std::sin (w * i);
        quadrature += result.audio->left[static_cast<std::size_t> (i)] * std::cos (w * i);
    }
    const double n = to - from;
    const double amplitude = 2.0 * std::sqrt (inPhase * inPhase + quadrature * quadrature) / n;
    const double shift = std::atan2 (quadrature, inPhase) / w;  // in output samples
    CHECK (std::abs (shift) < 0.01);
    CHECK (std::abs (20.0 * std::log10 (amplitude / 0.5)) < 0.2);
    double residual = 0.0;
    for (int i = from; i < to; ++i)
    {
        const double fitted = 2.0 / n * (inPhase * std::sin (w * i) + quadrature * std::cos (w * i));
        residual += std::pow (result.audio->left[static_cast<std::size_t> (i)] - fitted, 2.0);
    }
    CHECK (std::sqrt (residual / n) < 1e-3);
    fs::remove (file);

    // An impulse a tenth of a second in comes out a tenth of a second in.
    std::vector<float> click (44100, 0.0f);
    click[4410] = 1.0f;
    writeWav (file, 44100, { click });
    const auto clicked = decodeAudioFile (file, 48000);
    REQUIRE (clicked.audio != nullptr);
    const auto& y = clicked.audio->left;
    const auto peakAt = std::distance (y.begin(), std::max_element (y.begin(), y.end()));
    CHECK (std::abs (peakAt - 4800) <= 1);
    fs::remove (file);
}

TEST_CASE ("files that aren't audio are reported", "[decoder]")
{
    const auto file = tempFile ("not-audio.wav");
    std::ofstream (file) << "this is not a wave file";
    const auto result = decodeAudioFile (file, 48000);
    CHECK (result.audio == nullptr);
    CHECK_THAT (result.error, ContainsSubstring ("isn't an audio file"));
    fs::remove (file);
}

TEST_CASE ("the example song's bass loop decodes to just under a bar at 48 kHz", "[decoder]")
{
    const auto result = decodeAudioFile (fs::path (LIVEDAW_SONGS_DIR) / "audio" / "bass-loop.wav", 48000);
    INFO (result.error);
    REQUIRE (result.audio != nullptr);
    const double bar = 4 * 60.0 / 124.0 * 48000.0;
    CHECK (result.audio->length() < bar);
    CHECK (result.audio->length() > bar - 1000);
}
