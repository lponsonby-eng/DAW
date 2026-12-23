#pragma once

#include <cstdint>

namespace livedaw
{
/** While one exists, the computer doesn't sleep and the screen saver doesn't start (phase 11):
    a laptop going to sleep mid-set stops the audio. On Windows it asks the system directly, which
    works even when another window is in front; elsewhere it uses JUCE's screen saver switch. */
class KeepAwake
{
public:
    KeepAwake();
    ~KeepAwake();
    KeepAwake (const KeepAwake&) = delete;
    KeepAwake& operator= (const KeepAwake&) = delete;
};

/** Windows only lets the program in front put a window in front: this passes that on to one of our
    plugin hosts, just before it opens a plugin's window. Does nothing elsewhere. */
void letProcessComeToFront (std::int64_t processId);
}
