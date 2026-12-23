#include "app/KeepAwake.h"

#include <juce_gui_basics/juce_gui_basics.h>

#if JUCE_WINDOWS
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace livedaw
{
KeepAwake::KeepAwake()
{
#if JUCE_WINDOWS
    // Lasts until cleared: no sleep, no display off, no screen saver.
    SetThreadExecutionState (ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED);
#else
    juce::Desktop::setScreenSaverEnabled (false);
#endif
}

KeepAwake::~KeepAwake()
{
#if JUCE_WINDOWS
    SetThreadExecutionState (ES_CONTINUOUS);
#else
    juce::Desktop::setScreenSaverEnabled (true);
#endif
}

void letProcessComeToFront ([[maybe_unused]] std::int64_t processId)
{
#ifdef _WIN32
    AllowSetForegroundWindow (static_cast<DWORD> (processId));
#endif
}
}
