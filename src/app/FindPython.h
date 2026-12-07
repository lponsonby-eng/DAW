#pragma once

#include <juce_core/juce_core.h>

namespace livedaw
{
/** A Python from the settings, else the first of `names` on the PATH (default: python3.11,
    python3, python). Empty if none. */
inline juce::String findPython (const juce::String& configured)
{
    if (configured.isNotEmpty())
        return configured;
#if JUCE_WINDOWS
    const juce::StringArray names { "python3.11.exe", "python.exe", "python3.exe" };
    const auto separator = ";";
#else
    const juce::StringArray names { "python3.11", "python3", "python" };
    const auto separator = ":";
#endif
    const auto path = juce::SystemStats::getEnvironmentVariable ("PATH", {});
    for (const auto& name : names)
        for (const auto& dir : juce::StringArray::fromTokens (path, separator, {}))
            if (const auto f = juce::File::isAbsolutePath (dir) ? juce::File (dir).getChildFile (name) : juce::File(); f.existsAsFile())
                return f.getFullPathName();
    return {};
}
}
