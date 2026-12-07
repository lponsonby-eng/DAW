#include "engine/Realtime.h"

namespace livedaw::rt
{
namespace
{
    thread_local bool audioThread = false;
}

bool isAudioThread() noexcept { return audioThread; }

ScopedAudioThread::ScopedAudioThread() noexcept : previous (audioThread) { audioThread = true; }

ScopedAudioThread::~ScopedAudioThread() noexcept { audioThread = previous; }
}
