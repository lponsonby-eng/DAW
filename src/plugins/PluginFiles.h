#pragma once

#include <string>
#include <string_view>

namespace livedaw::plugins
{
enum class Format { testSynth, vst3, clap, unknown };

/** The plugin format a path names, from its extension (any case). "" is the built-in test synth. */
Format formatOf (std::string_view utf8Path);

/** How the status panel names a plugin: "Surge XT (CLAP)", "Surge XT (VST3)", "built-in test synth". */
std::string displayName (std::string_view utf8Path);
}
