#include "clips/AudioFileDecoder.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <cmath>

namespace livedaw
{
namespace
{
    std::vector<float> resample (const float* input, std::int64_t length, double ratio, std::int64_t outLength)
    {
        // The interpolator's output lags its input by a fixed latency L (in input samples). The
        // first output step advances by `first` instead of `ratio`, chosen so that the lag is
        // exactly `drop` whole output samples, which are then dropped: output k is then input
        // position k * ratio, with no fractional offset.
        const double latency = juce::WindowedSincInterpolator::getBaseLatency();
        auto whole = static_cast<std::int64_t> (std::floor (latency / ratio));
        double first = latency - static_cast<double> (whole) * ratio;
        if (first < 1e-6)
        {
            --whole;
            first += ratio;
        }
        const auto drop = whole + 1;
        const auto produce = outLength + drop;
        std::vector<float> in (static_cast<std::size_t> (length + static_cast<std::int64_t> (std::ceil (latency + ratio)) + 1024), 0.0f);
        std::copy (input, input + length, in.begin());
        std::vector<float> out (static_cast<std::size_t> (produce));
        juce::WindowedSincInterpolator interpolator;
        const auto used = interpolator.process (first, in.data(), out.data(), 1);
        interpolator.process (ratio, in.data() + used, out.data() + 1, static_cast<int> (produce - 1));
        out.erase (out.begin(), out.begin() + drop);
        return out;
    }

    juce::File juceFile (const std::filesystem::path& file)
    {
        const auto u8 = file.u8string();
        return juce::File (juce::String::fromUTF8 (reinterpret_cast<const char*> (u8.c_str()), static_cast<int> (u8.size())));
    }
}

double audioFileSeconds (const std::filesystem::path& file)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (juceFile (file)));
    return reader != nullptr && reader->sampleRate > 0.0 ? static_cast<double> (reader->lengthInSamples) / reader->sampleRate : 0.0;
}

DecodeResult decodeAudioFile (const std::filesystem::path& file, double sampleRate)
{
    const auto f = juceFile (file);
    const auto name = file.filename().string();

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (f));
    if (reader == nullptr)
        return { nullptr, name + " isn't an audio file this app can read (WAV, AIFF, FLAC, Ogg Vorbis, MP3)" };
    if (reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0 || reader->numChannels == 0)
        return { nullptr, name + " has no audio in it" };
    if (static_cast<double> (reader->lengthInSamples) / reader->sampleRate > maxClipSeconds)
        return { nullptr, name + " is longer than 30 minutes" };
    if (sampleRate <= 0.0)
        return { nullptr, "no sample rate to load " + name + " at" };

    const auto length = static_cast<int> (reader->lengthInSamples);
    const int channels = reader->numChannels >= 2 ? 2 : 1;
    juce::AudioBuffer<float> buffer (channels, length);
    if (! reader->read (&buffer, 0, length, 0, true, channels > 1))
        return { nullptr, name + " couldn't be read to the end (damaged?)" };

    auto audio = std::make_shared<DecodedAudio>();
    const double ratio = reader->sampleRate / sampleRate;
    if (std::abs (ratio - 1.0) < 1e-9)
    {
        audio->left.assign (buffer.getReadPointer (0), buffer.getReadPointer (0) + length);
        if (channels > 1)
            audio->right.assign (buffer.getReadPointer (1), buffer.getReadPointer (1) + length);
    }
    else
    {
        const auto outLength = static_cast<std::int64_t> (std::ceil (static_cast<double> (length) / ratio));
        audio->left = resample (buffer.getReadPointer (0), length, ratio, outLength);
        if (channels > 1)
            audio->right = resample (buffer.getReadPointer (1), length, ratio, outLength);
    }
    return { std::move (audio), {} };
}
}
