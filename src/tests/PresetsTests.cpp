#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "plugins/HostConnection.h"
#include "plugins/PluginSlot.h"
#include "plugins/Presets.h"
#include "plugins/TestSynth.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace livedaw;
using namespace livedaw::presets;
using Catch::Matchers::ContainsSubstring;

namespace
{
std::vector<std::uint8_t> fxp (const std::string& id, const std::string& chunk, std::uint32_t claimedSize)
{
    std::vector<std::uint8_t> b (60, 0);
    std::copy_n ("CcnK", 4, b.begin());
    std::copy_n ("FPCh", 4, b.begin() + 8);
    std::copy_n (id.c_str(), 4, b.begin() + 16);
    for (int i = 0; i < 4; ++i)
        b[static_cast<std::size_t> (56 + i)] = static_cast<std::uint8_t> (claimedSize >> (24 - 8 * i));
    b.insert (b.end(), chunk.begin(), chunk.end());
    return b;
}

std::filesystem::path writeTemp (const std::string& name, const std::string& text)
{
    const auto dir = std::filesystem::temp_directory_path() / "livedaw-preset-tests";
    std::filesystem::create_directories (dir);
    std::ofstream (dir / name, std::ios::binary | std::ios::trunc) << text;
    return dir / name;
}

/** Peak and RMS of a held note on the test synth, after its attack. */
std::pair<float, float> holdNote (TestSynth& synth)
{
    synth.prepare (48000.0, 512);
    std::vector<float> l (4800), r (4800);
    std::array<float*, 2> out { l.data(), r.data() };
    const ipc::MidiEvent on { 0, 3, { 0x90, 57, 100 } };
    synth.render (&on, 1, out.data(), 2, 4800);
    float peak = 0.0f, sum = 0.0f;
    for (std::size_t i = 960; i < l.size(); ++i)
    {
        peak = std::max (peak, std::abs (l[i]));
        sum += l[i] * l[i];
    }
    return { peak, std::sqrt (sum / static_cast<float> (l.size() - 960)) };
}
}

TEST_CASE ("a Surge .fxp gives the patch data after its header", "[presets]")
{
    std::string error;
    const auto chunk = surgeFxpChunk (fxp ("cjs3", "sub3patchdata", 13), error);
    REQUIRE (chunk);
    CHECK (std::string (chunk->begin(), chunk->end()) == "sub3patchdata");
    CHECK (surgeFxpChunk (fxp ("cjs3", "sub3patchdata--trailing", 13), error)->size() == 13);

    CHECK_FALSE (surgeFxpChunk (fxp ("abcd", "x", 1), error));
    CHECK (error == "This .fxp patch isn't for Surge XT.");
    CHECK_FALSE (surgeFxpChunk (fxp ("cjs3", "short", 100), error));
    CHECK (error == "This .fxp patch is cut short.");
    CHECK_FALSE (surgeFxpChunk (std::vector<std::uint8_t> (30, 'x'), error));
    CHECK (error == "This isn't an .fxp patch file.");
}

TEST_CASE ("the test synth's preset format", "[presets]")
{
    std::string error;
    CHECK (parseTestSynthPreset ("wave=square\n", error) == TestWave::square);
    CHECK (parseTestSynthPreset ("# a comment\r\n\n  wave=sine  \r\n", error) == TestWave::sine);
    CHECK (parseTestSynthPreset ("", error) == TestWave::sine);
    CHECK_FALSE (parseTestSynthPreset ("wave=saw", error));
    CHECK (error == "line 1: wave must be sine or square");
    CHECK_FALSE (parseTestSynthPreset ("\nfilter=low", error));
    CHECK (error == "line 2: unknown key \"filter\" (known: wave)");
    CHECK_FALSE (parseTestSynthPreset ("square", error));
    CHECK (error == "line 1: expected key=value");
}

TEST_CASE ("the test synth loads presets, and \"\" brings back its sine", "[presets]")
{
    TestSynth synth;
    const auto [sinePeak, sineRms] = holdNote (synth);
    CHECK (sineRms / sinePeak < 0.75f);

    std::string error;
    REQUIRE (synth.loadPreset (writeTemp ("square.txt", "wave=square\n").string(), error));
    const auto [squarePeak, squareRms] = holdNote (synth);
    CHECK (squareRms / squarePeak > 0.95f);

    CHECK_FALSE (synth.loadPreset (writeTemp ("bad.txt", "wave=saw\n").string(), error));
    CHECK (error == "line 1: wave must be sine or square");
    CHECK (holdNote (synth).second / holdNote (synth).first > 0.95f);  // a bad preset changes nothing
    CHECK_FALSE (synth.loadPreset ((std::filesystem::temp_directory_path() / "livedaw-no-such-preset.txt").string(), error));
    CHECK_THAT (error, ContainsSubstring ("Can't open"));

    const auto patch = fxp ("cjs3", "sub3", 4);
    CHECK_FALSE (synth.loadPreset (writeTemp ("bass.fxp", std::string (patch.begin(), patch.end())).string(), error));
    CHECK_THAT (error, ContainsSubstring ("can't play Surge patches"));

    REQUIRE (synth.loadPreset ("", error));
    CHECK (holdNote (synth).second / holdNote (synth).first < 0.75f);
}

TEST_CASE ("paths are read as UTF-8", "[presets]")
{
    const auto path = pathFromUtf8 ("Pads/Über Pad.fxp");
    CHECK (path.filename().u8string() == u8"Über Pad.fxp");
}

TEST_CASE ("a saved sound goes back into the plugin it was made with, and no other", "[presets]")
{
    TestSynth synth;
    synth.setSquare (true);
    std::string error;
    std::vector<std::uint8_t> bytes;
    REQUIRE (synth.saveSound (bytes, error));
    const auto path = std::filesystem::temp_directory_path() / "livedaw-sound-test" / "a.livedaw-sound";
    REQUIRE (presets::writeFile (path, presets::wrapSound (synth.soundId(), bytes), error));  // makes the folder
    synth.setSquare (false);
    CHECK (synth.loadPreset (path.string(), error));
    CHECK (synth.isSquare());
    CHECK_FALSE (presets::unwrapSound (presets::wrapSound ("VST3 Surge XT", bytes), "Test synth", error));
    CHECK (error == "This sound was made with VST3 Surge XT, but Test synth is loaded.");
    CHECK_FALSE (presets::unwrapSound ({ 1, 2, 3 }, "Test synth", error));
    std::filesystem::remove_all (path.parent_path());
}

TEST_CASE ("the plugin's window opens and closes on request, and its sound is saved only if it changed", "[presets]")
{
    struct FakeEditor final : HostConnection::Editor
    {
        bool open (const std::string& t, std::string&) override { title = t; shown = true; return true; }
        void close() override { shown = false; }
        bool isOpen() const override { return shown; }
        bool shown = false;
        std::string title;
    } editor;
    TestSynth synth;
    PluginSlot slot;
    HostConnection host (slot.name());
    slot.requestEditor (true, "Bass");
    CHECK_FALSE (slot.editorStatus().settled);
    host.serviceEditor (synth, &editor);
    CHECK (slot.editorStatus().settled);
    CHECK (slot.editorStatus().open);
    CHECK (editor.title == "Bass");

    const auto path = std::filesystem::temp_directory_path() / "livedaw-sound-test2" / "b.livedaw-sound";
    auto request = slot.requestSave (path.string());
    host.serviceEditor (synth, &editor);
    CHECK (slot.saveStatus().done == request);
    CHECK (slot.saveStatus().result == ipc::SaveResult::unchanged);
    CHECK_FALSE (std::filesystem::exists (path));

    synth.setSquare (true);
    editor.shown = false;  // the musician closes it
    request = slot.requestSave (path.string());
    host.serviceEditor (synth, &editor);
    CHECK_FALSE (slot.editorStatus().open);
    CHECK (slot.saveStatus().result == ipc::SaveResult::saved);

    // The app now names the file as the sound: the plugin already has it, so it isn't loaded again.
    synth.setSquare (false);
    slot.requestPreset (path.string());
    CHECK (host.servicePreset (synth));
    CHECK_FALSE (synth.isSquare());
    slot.requestPreset ("");
    host.servicePreset (synth);
    slot.requestPreset (path.string());
    host.servicePreset (synth);
    CHECK (synth.isSquare());

    // A host that restarts doesn't reopen the window, and says a waiting save failed.
    slot.requestEditor (true, "Bass");
    request = slot.requestSave (path.string());
    HostConnection again (slot.name());
    CHECK (slot.editorStatus().settled);
    CHECK_FALSE (slot.editorStatus().open);
    CHECK (slot.saveStatus().done == request);
    CHECK (slot.saveStatus().result == ipc::SaveResult::failed);
    std::filesystem::remove_all (path.parent_path());
}
