#pragma once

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
}
