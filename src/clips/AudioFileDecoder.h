#pragma once

#include "clips/ClipLoader.h"

namespace livedaw
{
inline constexpr double maxClipSeconds = 30.0 * 60.0;

/** How long an audio file lasts, from its header; 0 if it can't be read. */
double audioFileSeconds (const std::filesystem::path& file);

/** Decodes WAV, AIFF, FLAC, Ogg Vorbis or MP3 (first two channels) with JUCE and resamples it
    to sampleRate with a windowed-sinc interpolator, compensating its latency so the clip starts
    where the file starts (to within a fraction of a sample). Safe to call from any thread. */
DecodeResult decodeAudioFile (const std::filesystem::path& file, double sampleRate);
}
