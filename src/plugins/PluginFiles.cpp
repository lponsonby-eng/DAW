#include "plugins/PluginFiles.h"

#include <algorithm>
#include <cctype>

namespace livedaw::plugins
{
namespace
{
    std::string lower (std::string_view s)
    {
        std::string out (s);
        std::transform (out.begin(), out.end(), out.begin(), [] (unsigned char c) { return static_cast<char> (std::tolower (c)); });
        return out;
    }

    bool endsWith (std::string_view s, std::string_view suffix)
    {
        return s.size() >= suffix.size() && s.substr (s.size() - suffix.size()) == suffix;
    }

    /** The last path component, without a trailing separator (a VST3 bundle is a folder). */
    std::string_view lastComponent (std::string_view path)
    {
        while (! path.empty() && (path.back() == '/' || path.back() == '\\'))
            path.remove_suffix (1);
        const auto slash = path.find_last_of ("/\\");
        return slash == std::string_view::npos ? path : path.substr (slash + 1);
    }
}

Format formatOf (std::string_view utf8Path)
{
    if (utf8Path.empty())
        return Format::testSynth;
    const auto name = lower (lastComponent (utf8Path));
    if (endsWith (name, ".clap"))
        return Format::clap;
    if (endsWith (name, ".vst3"))
        return Format::vst3;
    return Format::unknown;
}

std::string displayName (std::string_view utf8Path)
{
    const auto format = formatOf (utf8Path);
    if (format == Format::testSynth)
        return "built-in test synth";
    const auto name = std::string (lastComponent (utf8Path));
    switch (format)
    {
        case Format::clap: return name.substr (0, name.size() - 5) + " (CLAP)";
        case Format::vst3: return name.substr (0, name.size() - 5) + " (VST3)";
        default:           return name;
    }
}
}
