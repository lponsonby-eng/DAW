#pragma once

#include <juce_core/juce_core.h>

namespace livedaw
{
/** The Python to run a helper with ("sidecar" or "analysis"): the one in the settings, if it's still
    there; the one the installer put next to the app; the helper's own .venv, next to the app or in the
    source folder a developer's build is inside; else the first on the PATH. Empty if none. */
inline juce::String findPython (const juce::String& configured, const juce::String& helper)
{
    if (configured.isNotEmpty() && (! juce::File::isAbsolutePath (configured) || juce::File (configured).existsAsFile()))
        return configured;
#if JUCE_WINDOWS
    const char* const inVenv = "Scripts/python.exe";
    const char* const bundled = "python/python.exe";
    const juce::StringArray names { "python3.11.exe", "python.exe", "python3.exe" };
    const auto separator = ";";
#else
    const char* const inVenv = "bin/python";
    const char* const bundled = "python/bin/python3";
    const juce::StringArray names { "python3.11", "python3", "python" };
    const auto separator = ":";
#endif
    auto folder = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
    if (const auto f = folder.getChildFile (bundled); f.existsAsFile())
        return f.getFullPathName();
    for (int up = 0; up < 6; ++up)  // <source>/build/src/LiveDAW_artefacts/Release
    {
        if (const auto f = folder.getChildFile (helper).getChildFile (".venv").getChildFile (inVenv); f.existsAsFile())
            return f.getFullPathName();
        folder = folder.getParentDirectory();
    }
    const auto path = juce::SystemStats::getEnvironmentVariable ("PATH", {});
    for (const auto& name : names)
        for (const auto& dir : juce::StringArray::fromTokens (path, separator, {}))
            if (const auto f = juce::File::isAbsolutePath (dir) ? juce::File (dir).getChildFile (name) : juce::File(); f.existsAsFile())
                return f.getFullPathName();
    return {};
}
}
