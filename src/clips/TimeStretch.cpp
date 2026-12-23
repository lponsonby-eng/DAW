#include "clips/TimeStretch.h"

#include <signalsmith-stretch/signalsmith-stretch.h>

#include <algorithm>
#include <cmath>

namespace livedaw
{
std::shared_ptr<const DecodedAudio> stretchAudio (const DecodedAudio& audio, double sampleRate, double speed, int semitones)
{
    const auto inLength = static_cast<int> (audio.length());
    const auto outLength = static_cast<int> (std::llround (static_cast<double> (audio.length()) / speed));
    auto out = std::make_shared<DecodedAudio>();
    if (inLength == 0 || outLength <= 0)
        return out;
    const int channels = audio.isStereo() ? 2 : 1;

    signalsmith::stretch::SignalsmithStretch<float> stretch (1);  // seeded: the same file always comes out the same
    stretch.presetDefault (channels, static_cast<float> (sampleRate));
    if (semitones != 0)
        stretch.setTransposeSemitones (static_cast<float> (semitones), static_cast<float> (8000.0 / sampleRate));

    // A clip shorter than the stretcher's window gets silence after it, then is cut to length.
    const int needed = stretch.blockSamples() * 2 + static_cast<int> (std::ceil (stretch.outputSeekLength (static_cast<float> (speed)))) + 1;
    const int padded = std::max (inLength, needed);
    const int paddedOut = static_cast<int> (std::llround (static_cast<double> (padded) / speed));
    std::vector<float> left = audio.left, right = audio.right;
    left.resize (static_cast<std::size_t> (padded));
    if (channels == 2)
        right.resize (static_cast<std::size_t> (padded));
    out->left.resize (static_cast<std::size_t> (paddedOut));
    if (channels == 2)
        out->right.resize (static_cast<std::size_t> (paddedOut));
    const float* in[] = { left.data(), right.data() };
    float* results[] = { out->left.data(), out->right.data() };
    if (! stretch.exact (in, padded, results, paddedOut))
        return nullptr;
    out->left.resize (static_cast<std::size_t> (outLength));
    if (channels == 2)
        out->right.resize (static_cast<std::size_t> (outLength));
    return out;
}
}
