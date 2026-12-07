#include <catch2/catch_test_macros.hpp>

#include "plugins/PluginFiles.h"

using namespace livedaw::plugins;

TEST_CASE ("plugin files are named by format", "[plugins][clap]")
{
    CHECK (formatOf ("") == Format::testSynth);
    CHECK (formatOf ("C:\\Program Files\\Common Files\\CLAP\\Surge Synth Team\\Surge XT.clap") == Format::clap);
    CHECK (formatOf ("C:\\Program Files\\Common Files\\VST3\\Surge Synth Team\\Surge XT.vst3\\") == Format::vst3);
    CHECK (formatOf ("/home/me/.clap/Surge XT.CLAP") == Format::clap);
    CHECK (formatOf ("/home/me/plugin.so") == Format::unknown);

    CHECK (displayName ("") == "built-in test synth");
    CHECK (displayName ("C:\\Program Files\\Common Files\\CLAP\\Surge XT.clap") == "Surge XT (CLAP)");
    CHECK (displayName ("C:/Program Files/Common Files/VST3/Surge XT.vst3/") == "Surge XT (VST3)");
    CHECK (displayName ("/plugins/Über Synth.clap") == "Über Synth (CLAP)");
    CHECK (displayName ("/plugins/odd.so") == "odd.so");
}
