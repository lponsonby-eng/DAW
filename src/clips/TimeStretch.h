#pragma once

#include "engine/ClipBank.h"

#include <memory>

namespace livedaw
{
/** The audio played at speed (1.1: 10% faster) without changing its pitch, then moved by semitones
    without changing its length. The result's length is the original's divided by speed, rounded.
    Takes a second or so per few minutes of audio: never call it on the audio thread. */
std::shared_ptr<const DecodedAudio> stretchAudio (const DecodedAudio& audio, double sampleRate, double speed, int semitones);
}
