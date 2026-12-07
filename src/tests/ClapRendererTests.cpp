// ClapRenderer against the test CLAP synth (src/tests/clap-test-synth), in this process. The host
// process and crash tests are in HostProcessTests.cpp.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "RealtimeGuard.h"
#include "ScopedEnv.h"
#include "TestClapStats.h"
#include "engine/Realtime.h"
#include "plugins/ClapRenderer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <vector>

using namespace livedaw;
using Catch::Matchers::ContainsSubstring;
using test::ScopedEnv;

namespace
{
constexpr double rate = 48000.0;
constexpr int blockSize = 128;

std::unique_ptr<ClapRenderer> loadTestSynth (std::string& error)
{
    return ClapRenderer::load (LIVEDAW_TEST_CLAP, rate, blockSize, error);
}

TestClapStats& statsOf (const ClapRenderer& r)
{
    const auto* ext = static_cast<const TestClapStatsExtension*> (r.plugin()->get_extension (r.plugin(), testClapStatsExtensionId));
    REQUIRE (ext != nullptr);
    return *ext->get (r.plugin());
}

ipc::MidiEvent midi (std::uint8_t b0, std::uint8_t b1, std::uint8_t b2, std::uint32_t offset = 0)
{
    ipc::MidiEvent e;
    e.sampleOffset = offset;
    e.size = 3;
    e.bytes[0] = b0;
    e.bytes[1] = b1;
    e.bytes[2] = b2;
    return e;
}

/** Renders blocks on a separate thread, as the host's real-time thread would, marked as the
    audio thread for the allocation checks. Returns the left channel. */
std::vector<float> renderOnAudioThread (ClapRenderer& r, int blocks, std::vector<ipc::MidiEvent> firstBlockMidi = {})
{
    std::vector<float> out;
    std::thread audio ([&] {
        std::array<float, blockSize> l {}, rr {};
        std::array<float*, 2> channels { l.data(), rr.data() };
        out.reserve (static_cast<std::size_t> (blocks * blockSize));
        for (int b = 0; b < blocks; ++b)
        {
            {
                rt::ScopedAudioThread scope;
                if (b == 0)
                    r.render (firstBlockMidi.data(), static_cast<int> (firstBlockMidi.size()), channels.data(), 2, blockSize);
                else
                    r.render (nullptr, 0, channels.data(), 2, blockSize);
            }
            out.insert (out.end(), l.begin(), l.end());
        }
    });
    audio.join();
    return out;
}

float peak (const std::vector<float>& x, std::size_t from = 0)
{
    float p = 0.0f;
    for (auto i = from; i < x.size(); ++i)
        p = std::max (p, std::abs (x[i]));
    return p;
}

/** Frequency from upward zero crossings over the last half (past the attack), between the first
    and last crossing, each placed between samples by linear interpolation. */
double frequency (const std::vector<float>& x)
{
    double first = -1.0, last = -1.0;
    int crossings = 0;
    for (auto i = x.size() / 2 + 1; i < x.size(); ++i)
        if (x[i - 1] < 0.0f && x[i] >= 0.0f)
        {
            const double at = static_cast<double> (i - 1) + x[i - 1] / (x[i - 1] - x[i]);
            if (first < 0.0)
                first = at;
            last = at;
            ++crossings;
        }
    return crossings > 1 ? (crossings - 1) * rate / (last - first) : 0.0;
}

/** RMS over peak of the last block: about 1 for a square, about 0.7 for a sine. */
float shape (const std::vector<float>& x)
{
    const auto from = x.size() - blockSize;
    float p = 0.0f, sum = 0.0f;
    for (auto i = from; i < x.size(); ++i)
    {
        p = std::max (p, std::abs (x[i]));
        sum += x[i] * x[i];
    }
    return p > 0.0f ? std::sqrt (sum / blockSize) / p : 0.0f;
}

std::string writeTemp (const std::string& name, const std::string& text)
{
    const auto path = std::filesystem::temp_directory_path() / ("livedaw-clap-" + name);
    std::ofstream (path, std::ios::binary | std::ios::trunc) << text;
    return path.string();
}

void checkThreads (const TestClapStats& s)
{
    CHECK (s.processOffAudioThread == 0);
    CHECK (s.activationsOffMainThread == 0);
    CHECK (s.stateLoadsOffMainThread == 0);
    CHECK (s.flushesOffMainThread == 0);
    CHECK (s.callbacksOffMainThread == 0);
}
}

TEST_CASE ("a CLAP instrument loads and plays a note at the right pitch", "[clap]")
{
    std::string error;
    auto synth = loadTestSynth (error);
    REQUIRE (synth != nullptr);
    CHECK (error.empty());
    CHECK (synth->pluginName() == "Live DAW Test CLAP Synth");
    CHECK (synth->usesClapNotes());  // it takes both and prefers CLAP notes

    synth->prepare (rate, blockSize);  // as the host does on startup: on the main thread
    auto out = renderOnAudioThread (*synth, 40, { midi (0x90, 69, 127) });
    CHECK (peak (out) > 0.15f);
    CHECK (std::abs (frequency (out) - 440.0) < 5.0);

    out = renderOnAudioThread (*synth, 20, { midi (0x80, 69, 0) });
    CHECK (peak (out, out.size() - blockSize) == 0.0f);  // released within 20 ms

    auto& stats = statsOf (*synth);
    CHECK (stats.clapNoteOns == 1);
    CHECK (stats.clapNoteOffs == 1);
    CHECK (stats.midiNoteOns == 0);
    CHECK (stats.activations == 1);
    CHECK (stats.sampleRate == rate);
    CHECK (stats.starts >= 1);
    checkThreads (stats);
}

TEST_CASE ("notes go as MIDI to a CLAP plugin that only takes MIDI", "[clap]")
{
    ScopedEnv dialect ("LIVEDAW_TEST_CLAP_DIALECT", "midi");
    std::string error;
    auto synth = loadTestSynth (error);
    REQUIRE (synth != nullptr);
    CHECK_FALSE (synth->usesClapNotes());

    auto out = renderOnAudioThread (*synth, 20, { midi (0x90, 57, 127) });
    CHECK (std::abs (frequency (out) - 220.0) < 5.0);
    renderOnAudioThread (*synth, 2, { midi (0x80, 57, 0) });
    auto& stats = statsOf (*synth);
    CHECK (stats.midiNoteOns == 1);
    CHECK (stats.midiNoteOffs == 1);
    CHECK (stats.wrongDialectEvents == 0);
}

TEST_CASE ("notes go as CLAP events to a CLAP plugin that only takes CLAP notes", "[clap]")
{
    ScopedEnv dialect ("LIVEDAW_TEST_CLAP_DIALECT", "clap");
    std::string error;
    auto synth = loadTestSynth (error);
    REQUIRE (synth != nullptr);
    CHECK (synth->usesClapNotes());
    // A controller message has no CLAP-note form, and this plugin takes no MIDI: it's dropped.
    auto out = renderOnAudioThread (*synth, 20, { midi (0x90, 69, 127), midi (0xb0, 1, 64) });
    CHECK (peak (out) > 0.15f);
    CHECK (statsOf (*synth).wrongDialectEvents == 0);
}

TEST_CASE ("PANIC silences a CLAP plugin's held notes within one block", "[clap]")
{
    for (const char* dialect : { "clap", "midi" })
    {
        DYNAMIC_SECTION ("dialect " << dialect)
        {
            ScopedEnv env ("LIVEDAW_TEST_CLAP_DIALECT", dialect);
            std::string error;
            auto synth = loadTestSynth (error);
            REQUIRE (synth != nullptr);
            auto out = renderOnAudioThread (*synth, 10, { midi (0x90, 60, 127), midi (0x91, 64, 127) });
            REQUIRE (peak (out, out.size() - blockSize) > 0.1f);

            // What PluginSlot::queueAllNotesOff sends: all notes off and all sound off, every channel.
            std::vector<ipc::MidiEvent> panic;
            for (std::uint8_t ch = 0; ch < 16; ++ch)
            {
                panic.push_back (midi (static_cast<std::uint8_t> (0xb0 | ch), 123, 0));
                panic.push_back (midi (static_cast<std::uint8_t> (0xb0 | ch), 120, 0));
            }
            out = renderOnAudioThread (*synth, 1, panic);
            CHECK (peak (out) == 0.0f);
            if (std::string (dialect) == "clap")
                CHECK (statsOf (*synth).clapNoteOffs + statsOf (*synth).chokes >= 2);
            else
                CHECK (statsOf (*synth).midiNoteOffs >= 2);
        }
    }
}

TEST_CASE ("CLAP presets load through the state extension", "[clap]")
{
    std::string error;
    auto synth = loadTestSynth (error);
    REQUIRE (synth != nullptr);
    auto out = renderOnAudioThread (*synth, 10, { midi (0x90, 69, 127) });
    CHECK (shape (out) < 0.8f);  // sine

    REQUIRE (synth->loadPreset (writeTemp ("square.state", "wave=square\n"), error));
    out = renderOnAudioThread (*synth, 2);
    CHECK (shape (out) > 0.95f);

    CHECK_FALSE (synth->loadPreset (writeTemp ("bad.state", "wave=saw\n"), error));
    CHECK (error == "Live DAW Test CLAP Synth didn't accept livedaw-clap-bad.state.");
    out = renderOnAudioThread (*synth, 2);
    CHECK (shape (out) > 0.95f);  // unchanged

    // A Surge patch goes in as the patch data after the .fxp header; this plugin refuses it.
    std::string fxp = "CcnK";
    fxp += std::string (4, '\0') + "FPCh" + std::string (4, '\0') + "cjs3" + std::string (36, '\0');  // chunk size at 56
    fxp += std::string ("\0\0\0\x05", 4) + "sub3!";
    error.clear();
    CHECK_FALSE (synth->loadPreset (writeTemp ("bass.fxp", fxp), error));
    CHECK_THAT (error, ContainsSubstring ("didn't accept livedaw-clap-bass.fxp"));

    CHECK_FALSE (synth->loadPreset ((std::filesystem::temp_directory_path() / "livedaw-no-such.state").string(), error));
    CHECK_THAT (error, ContainsSubstring ("Can't open"));

    REQUIRE (synth->loadPreset ("", error));  // back to how it loaded
    out = renderOnAudioThread (*synth, 2);
    CHECK (shape (out) < 0.8f);
    CHECK (statsOf (*synth).stateLoads == 2);
    checkThreads (statsOf (*synth));
}

TEST_CASE ("a new sample rate from the audio thread re-activates the plugin on the main thread", "[clap]")
{
    std::string error;
    auto synth = loadTestSynth (error);
    REQUIRE (synth != nullptr);
    auto& stats = statsOf (*synth);
    renderOnAudioThread (*synth, 4, { midi (0x90, 69, 127) });

    std::thread audio ([&] { synth->prepare (44100.0, 256); });  // as HostConnection does on a new config
    audio.join();
    auto out = renderOnAudioThread (*synth, 4);
    CHECK (peak (out) == 0.0f);  // waiting for the main thread
    CHECK (stats.activations == 1);

    synth->idle();
    CHECK (stats.activations == 2);
    CHECK (stats.sampleRate == 44100.0);
    out = renderOnAudioThread (*synth, 20, { midi (0x90, 69, 127) });
    CHECK (std::abs (frequency (out) - 440.0 * 48000.0 / 44100.0) < 5.0);  // measured at 48 kHz here
    CHECK (stats.stops >= 1);
    checkThreads (stats);
}

TEST_CASE ("a CLAP plugin's requests from the audio thread are served on the main thread", "[clap]")
{
    SECTION ("callback")
    {
        ScopedEnv request ("LIVEDAW_TEST_CLAP_REQUEST", "callback");
        std::string error;
        auto synth = loadTestSynth (error);
        REQUIRE (synth != nullptr);
        renderOnAudioThread (*synth, 12);
        CHECK (statsOf (*synth).callbacks == 0);
        synth->idle();
        CHECK (statsOf (*synth).callbacks == 1);
        checkThreads (statsOf (*synth));
    }
    SECTION ("restart")
    {
        ScopedEnv request ("LIVEDAW_TEST_CLAP_REQUEST", "restart");
        std::string error;
        auto synth = loadTestSynth (error);
        REQUIRE (synth != nullptr);
        renderOnAudioThread (*synth, 12);
        synth->idle();  // asks the audio thread to stop
        renderOnAudioThread (*synth, 1);
        synth->idle();  // re-activates
        CHECK (statsOf (*synth).activations == 2);
        auto out = renderOnAudioThread (*synth, 10, { midi (0x90, 69, 127) });
        CHECK (peak (out) > 0.15f);
        checkThreads (statsOf (*synth));
    }
    SECTION ("parameter flush")
    {
        ScopedEnv request ("LIVEDAW_TEST_CLAP_REQUEST", "flush");
        std::string error;
        auto synth = loadTestSynth (error);
        REQUIRE (synth != nullptr);
        renderOnAudioThread (*synth, 12);
        synth->idle();  // still processing: process() does the flush, so not called here
        CHECK (statsOf (*synth).flushes == 0);
        checkThreads (statsOf (*synth));
    }
}

TEST_CASE ("CLAP plugins that fail to load say why", "[clap]")
{
    std::string error;
    CHECK (ClapRenderer::load (writeTemp ("not-a-plugin.clap", "hello"), rate, blockSize, error) == nullptr);
    CHECK_THAT (error, ContainsSubstring ("Can't open livedaw-clap-not-a-plugin.clap"));

    {
        ScopedEnv fail ("LIVEDAW_TEST_CLAP_FAIL", "entry");
        CHECK (loadTestSynth (error) == nullptr);
        CHECK_THAT (error, ContainsSubstring ("its CLAP entry refused to initialise"));
    }
    {
        ScopedEnv fail ("LIVEDAW_TEST_CLAP_FAIL", "init");
        CHECK (loadTestSynth (error) == nullptr);
        CHECK (error == "Live DAW Test CLAP Synth failed to start (the plugin refused to initialise).");
    }
    {
        ScopedEnv fail ("LIVEDAW_TEST_CLAP_FAIL", "activate");
        CHECK (loadTestSynth (error) == nullptr);
        CHECK (error == "Live DAW Test CLAP Synth refused to start at 48000 Hz, 128 samples.");
    }
}

TEST_CASE ("rendering a CLAP plugin doesn't allocate or lock", "[clap][realtime]")
{
    std::string error;
    auto synth = loadTestSynth (error);
    REQUIRE (synth != nullptr);
    std::vector<ipc::MidiEvent> lots;
    for (int i = 0; i < ipc::maxMidiEvents / 2; ++i)
    {
        lots.push_back (midi (0x90, static_cast<std::uint8_t> (40 + i % 40), 100, static_cast<std::uint32_t> (blockSize - 1 - i % blockSize)));
        lots.push_back (midi (0xb0, 123, 0));
    }
    renderOnAudioThread (*synth, 2);  // the first block starts processing
    test::resetRealtimeViolations();
    renderOnAudioThread (*synth, 50, lots);
    const auto v = test::realtimeViolations();
    CHECK (v.allocations == 0);
    CHECK (v.deallocations == 0);
    CHECK (v.locks == 0);
}

TEST_CASE ("the real-time checks see allocations inside a CLAP plugin", "[clap][realtime]")
{
    // Proves the test above would catch a plugin (or our host code) allocating while rendering.
#if defined(_WIN32)
    SKIP ("on Windows a plugin DLL allocates through its own runtime, which the test allocator can't see");
#endif
    ScopedEnv allocate ("LIVEDAW_TEST_CLAP_ALLOCATE", "1");
    std::string error;
    auto synth = loadTestSynth (error);
    REQUIRE (synth != nullptr);
    renderOnAudioThread (*synth, 2);
    test::resetRealtimeViolations();
    renderOnAudioThread (*synth, 5);
    CHECK (test::realtimeViolations().allocations >= 5);
}
