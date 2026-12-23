// Live DAW plugin host: one plugin per process, so a crashing plugin can't take the show down.
//
//   LiveDAWPluginHost --slot NAME [--plugin PATH]     PATH: a .vst3 (through JUCE) or a .clap
//
// Opens the slot the app created, loads the plugin (or the built-in test synth when no
// --plugin is given) and the preset the app last chose, reports ready, then renders blocks on a
// real-time thread whenever the app asks. Presets the app asks for later are loaded on the main
// thread, as is any main-thread work a CLAP plugin asks for. Exits by itself if the app's
// heartbeat stops for 2 s, so no orphans are left behind.
//
// Test hooks: --test-hang-after-blocks N, --test-crash-after-blocks N.

#include <juce_audio_processors/juce_audio_processors.h>

#include "plugins/ClapRenderer.h"
#include "plugins/HostConnection.h"
#include "plugins/Presets.h"
#include "plugins/TestSynth.h"

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>

#if JUCE_WINDOWS
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <crtdbg.h>
  #include <windows.h>
#endif

namespace livedaw
{
namespace
{
    /** A crashing plugin must take its host down at once, with no dialog: Windows Error Reporting
        would otherwise keep the dead process alive (and could put a window on stage) while it
        collects a report. The watchdog then sees the exit immediately and restarts the host. */
    void dieQuietlyOnCrash()
    {
#if JUCE_WINDOWS
        SetErrorMode (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
        _set_abort_behavior (0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
        _CrtSetReportMode (_CRT_ASSERT, _CRTDBG_MODE_DEBUG);
        SetUnhandledExceptionFilter ([] (EXCEPTION_POINTERS*) -> LONG {
            TerminateProcess (GetCurrentProcess(), 0xdead);
            return EXCEPTION_EXECUTE_HANDLER;
        });
        std::signal (SIGABRT, [] (int) { TerminateProcess (GetCurrentProcess(), 0xdead); });
#endif
    }

    /** Runs a hosted plugin as a Renderer. Buffers are sized in prepare(), so render() doesn't allocate. */
    class PluginRenderer final : public Renderer
    {
    public:
        explicit PluginRenderer (std::unique_ptr<juce::AudioPluginInstance> p) : plugin (std::move (p))
        {
            plugin->getStateInformation (initialState);  // for loadPreset (""): the sound it came with
        }

        void prepare (double sampleRate, int maxSamplesPerBlock) override
        {
            plugin->releaseResources();
            plugin->setRateAndBufferSizeDetails (sampleRate, maxSamplesPerBlock);
            plugin->prepareToPlay (sampleRate, maxSamplesPerBlock);
            const int channels = std::max ({ plugin->getTotalNumInputChannels(), plugin->getTotalNumOutputChannels(), ipc::maxChannels });
            scratch.setSize (channels, maxSamplesPerBlock, false, true, false);
            midi.ensureSize (static_cast<std::size_t> (ipc::maxMidiEvents) * 16);
        }

        void render (const ipc::MidiEvent* events, int numMidi, float* const* output, int numChannels, int numSamples) override
        {
            midi.clear();
            for (int i = 0; i < numMidi; ++i)
                midi.addEvent (events[i].bytes, events[i].size, static_cast<int> (events[i].sampleOffset));

            juce::AudioBuffer<float> block (scratch.getArrayOfWritePointers(), scratch.getNumChannels(), numSamples);
            block.clear();
            plugin->processBlock (block, midi);

            const int pluginOutputs = plugin->getTotalNumOutputChannels();
            for (int ch = 0; ch < numChannels; ++ch)
            {
                if (pluginOutputs == 0)
                    std::fill (output[ch], output[ch] + numSamples, 0.0f);
                else  // a mono plugin feeds both channels
                    std::copy (block.getReadPointer (std::min (ch, pluginOutputs - 1)),
                               block.getReadPointer (std::min (ch, pluginOutputs - 1)) + numSamples, output[ch]);
            }
        }

        /** Message thread, as VST3 requires for state. A Surge XT .fxp becomes the plugin's state:
            the patch data after the file's header, which is what Surge's own loader uses. A VST3
            plugin's state, as JUCE hosts it, is XML holding the component state in base64. */
        bool loadPreset (const std::string& path, std::string& error) override
        {
            if (path.empty())
            {
                plugin->setStateInformation (initialState.getData(), static_cast<int> (initialState.getSize()));
                return true;
            }
            const auto bytes = presets::readFile (presets::pathFromUtf8 (path), error);
            if (! bytes)
                return false;
            if (presets::isSoundFile (*bytes))
            {
                const auto sound = presets::unwrapSound (*bytes, soundId(), error);
                if (sound)
                    plugin->setStateInformation (sound->data(), static_cast<int> (sound->size()));
                return sound.has_value();
            }
            const auto chunk = presets::surgeFxpChunk (*bytes, error);
            if (! chunk)
                return false;
            juce::MemoryBlock state;
            if (plugin->getPluginDescription().pluginFormatName == "VST3")
            {
                juce::XmlElement xml ("VST3PluginState");
                xml.createNewChildElement ("IComponent")->addTextElement (juce::MemoryBlock (chunk->data(), chunk->size()).toBase64Encoding());
                juce::AudioProcessor::copyXmlToBinary (xml, state);
            }
            else
            {
                state.append (chunk->data(), chunk->size());
            }
            plugin->setStateInformation (state.getData(), static_cast<int> (state.getSize()));
            return true;
        }

        bool saveSound (std::vector<std::uint8_t>& bytes, std::string& error) override
        {
            juce::MemoryBlock state;
            plugin->getStateInformation (state);
            const auto* from = static_cast<const std::uint8_t*> (state.getData());
            bytes.assign (from, from + state.getSize());
            if (bytes.empty())
                error = "The plugin didn't give its sound to save.";
            return ! bytes.empty();
        }
        std::string soundId() const override
        {
            const auto d = plugin->getPluginDescription();
            return (d.pluginFormatName + " " + d.name).toStdString();
        }
        juce::AudioProcessorEditor* createEditor() { return plugin->createEditorIfNeeded(); }

    private:
        std::unique_ptr<juce::AudioPluginInstance> plugin;
        juce::MemoryBlock initialState;
        juce::AudioBuffer<float> scratch;
        juce::MidiBuffer midi;
    };

    std::unique_ptr<Renderer> loadPlugin (const juce::String& path, double sampleRate, int blockSize, juce::String& error)
    {
        if (path.endsWithIgnoreCase (".clap"))  // JUCE doesn't host CLAP: the CLAP SDK does (docs/phase8-clap.md)
        {
            std::string why;
            auto clap = ClapRenderer::load (path.toStdString(), sampleRate, blockSize, why);
            error = juce::String::fromUTF8 (why.c_str());
            return clap;
        }
        juce::AudioPluginFormatManager formats;
        juce::addDefaultFormatsToManager (formats);
        for (auto* format : formats.getFormats())
        {
            if (! format->fileMightContainThisPluginType (path))
                continue;
            juce::OwnedArray<juce::PluginDescription> types;
            format->findAllTypesForFile (types, path);
            for (auto* type : types)
            {
                if (! type->isInstrument && types.size() > 1)
                    continue;
                if (auto instance = formats.createPluginInstance (*type, sampleRate, blockSize, error))
                {
                    instance->enableAllBuses();
                    return std::make_unique<PluginRenderer> (std::move (instance));
                }
            }
        }
        if (error.isEmpty())
            error = "no plugin found in " + path;
        return {};
    }

    /** The test synth's window: enough to try editing a sound without a plugin. */
    class TestSynthEditor final : public juce::Component
    {
    public:
        explicit TestSynthEditor (TestSynth& s)
        {
            setSize (320, 120);
            addAndMakeVisible (square);
            square.setToggleState (s.isSquare(), juce::dontSendNotification);
            square.setBounds (20, 40, 280, 40);
            square.onClick = [this, &s] { s.setSquare (square.getToggleState()); };
        }
        void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff1f1927)); }

    private:
        juce::ToggleButton square { "Square wave (off: sine)" };
    };

    /** A CLAP plugin's window, embedded in ours: the plugin draws in a native window it puts inside. */
    class ClapEditor final : public juce::Component
    {
    public:
#if JUCE_WINDOWS
        static constexpr const char* api = CLAP_WINDOW_API_WIN32;
#elif JUCE_MAC
        static constexpr const char* api = CLAP_WINDOW_API_COCOA;
#else
        static constexpr const char* api = CLAP_WINDOW_API_X11;
#endif
        explicit ClapEditor (ClapRenderer& r) : renderer (r), gui (r.gui()), plugin (r.plugin())
        {
            created = gui != nullptr && gui->is_api_supported (plugin, api, false) && gui->create (plugin, api, false);
            if (! created)
                return;
            std::uint32_t w = 0, h = 0;
            if (gui->get_size (plugin, &w, &h) && w > 0 && h > 0)
                setPhysicalSize (w, h);
            else
                setSize (900, 560);
            renderer.onGuiResize = [safe = juce::Component::SafePointer<ClapEditor> (this)] (std::uint32_t width, std::uint32_t height) {
                juce::MessageManager::callAsync ([safe, width, height] {
                    if (safe != nullptr)
                        safe->setPhysicalSize (width, height);
                });
                return true;
            };
        }
        ~ClapEditor() override
        {
            renderer.onGuiResize = nullptr;
            if (created)
                gui->destroy (plugin);
        }
        bool isCreated() const noexcept { return created; }
        /** Once our window is on screen: the plugin's goes inside it. */
        bool attach()
        {
            auto* peer = getPeer();
            if (peer == nullptr)
                return false;
            clap_window_t window {};
            window.api = api;
#if JUCE_WINDOWS
            window.win32 = peer->getNativeHandle();
#elif JUCE_MAC
            window.cocoa = peer->getNativeHandle();
#else
            window.x11 = static_cast<clap_xwnd> (reinterpret_cast<std::uintptr_t> (peer->getNativeHandle()));
#endif
            return gui->set_parent (plugin, &window) && gui->show (plugin);
        }

    private:
        void setPhysicalSize (std::uint32_t w, std::uint32_t h)
        {
#if JUCE_MAC
            const double scale = 1.0;
#else
            const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
            const double scale = getPeer() != nullptr ? getPeer()->getPlatformScaleFactor() : display != nullptr ? display->scale : 1.0;
#endif
            setSize (juce::roundToInt (w / scale), juce::roundToInt (h / scale));
        }

        ClapRenderer& renderer;
        const clap_plugin_gui_t* gui;
        const clap_plugin_t* plugin;
        bool created = false;
    };

    /** The plugin's window, in this process: if its editor crashes, only this plugin goes quiet. */
    class EditorWindow final : public HostConnection::Editor
    {
    public:
        explicit EditorWindow (Renderer& r) : renderer (r) {}

        bool open (const std::string& title, std::string& error) override
        {
            if (window != nullptr)
            {
                window->toFront (true);
                return true;
            }
            std::unique_ptr<juce::Component> content;
            ClapEditor* clapEditor = nullptr;
            if (auto* test = dynamic_cast<TestSynth*> (&renderer))
                content = std::make_unique<TestSynthEditor> (*test);
            else if (auto* clap = dynamic_cast<ClapRenderer*> (&renderer))
            {
                auto e = std::make_unique<ClapEditor> (*clap);
                clapEditor = e.get();
                if (e->isCreated())
                    content = std::move (e);
            }
            else if (auto* juceRenderer = dynamic_cast<PluginRenderer*> (&renderer))
                content.reset (juceRenderer->createEditor());
            if (content == nullptr)
            {
                error = "This plugin has no window of its own.";
                return false;
            }
            auto* editor = dynamic_cast<juce::AudioProcessorEditor*> (content.get());
            window = std::make_unique<Window> (juce::String::fromUTF8 (title.c_str()));
            window->setUsingNativeTitleBar (true);
            window->setContentOwned (content.release(), true);
            window->setResizable (editor != nullptr && editor->isResizable(), false);
            window->centreWithSize (window->getWidth(), window->getHeight());
            window->setVisible (true);
            if (clapEditor != nullptr && ! clapEditor->attach())
            {
                window.reset();
                error = "The plugin's window didn't open.";
                return false;
            }
            window->toFront (true);
            return true;
        }
        void close() override { window.reset(); }
        bool isOpen() const override { return window != nullptr && window->isVisible(); }
        /** Regularly: destroys a window the musician closed. */
        void tidy()
        {
            if (window != nullptr && ! window->isVisible())
                window.reset();
        }

    private:
        struct Window final : juce::DocumentWindow
        {
            explicit Window (const juce::String& title)
                : DocumentWindow (title, juce::Colour (0xff1f1927), DocumentWindow::closeButton | DocumentWindow::minimiseButton) {}
            void closeButtonPressed() override { setVisible (false); }
        };
        Renderer& renderer;
        std::unique_ptr<Window> window;
    };

    class ProcessingThread final : public juce::Thread
    {
    public:
        ProcessingThread (HostConnection& c, Renderer& r, juce::int64 hangAfter, juce::int64 crashAfter)
            : Thread ("Plugin processing"), connection (c), renderer (r), hangAfterBlocks (hangAfter), crashAfterBlocks (crashAfter) {}

        void run() override
        {
            using Clock = std::chrono::steady_clock;
            auto& shm = connection.shared();
            auto lastAppBeat = shm.appHeartbeat.load();
            auto lastAppBeatAt = Clock::now();
            juce::int64 blocks = 0;

            while (! threadShouldExit())
            {
                if (connection.serviceOnce (renderer, 20))
                    ++blocks;

                if (crashAfterBlocks > 0 && blocks >= crashAfterBlocks)
                    std::abort();
                if (hangAfterBlocks > 0 && blocks >= hangAfterBlocks)
                    while (! threadShouldExit())
                        sleep (10);  // no more heartbeats: the watchdog should restart us

                const auto beat = shm.appHeartbeat.load (std::memory_order_relaxed);
                if (beat != lastAppBeat)
                {
                    lastAppBeat = beat;
                    lastAppBeatAt = Clock::now();
                }
                else if (Clock::now() - lastAppBeatAt > std::chrono::seconds (2))
                {
                    break;  // the app has gone: don't linger
                }
            }
            renderer.audioThreadEnding();
            juce::MessageManager::getInstance()->stopDispatchLoop();
        }

    private:
        HostConnection& connection;
        Renderer& renderer;
        juce::int64 hangAfterBlocks, crashAfterBlocks;
    };

    int runHost (const juce::StringArray& args)
    {
        const auto argAfter = [&args] (const char* flag) {
            const int i = args.indexOf (flag);
            return i >= 0 && i + 1 < args.size() ? args[i + 1] : juce::String();
        };
        const auto slotName = argAfter ("--slot");
        if (slotName.isEmpty())
        {
            std::fprintf (stderr, "usage: LiveDAWPluginHost --slot NAME [--plugin PATH]\n");
            return 2;
        }

        dieQuietlyOnCrash();
        juce::ScopedJuceInitialiser_GUI juce;
        std::unique_ptr<HostConnection> connection;
        try
        {
            connection = std::make_unique<HostConnection> (slotName.toStdString());
        }
        catch (const std::exception& e)
        {
            std::fprintf (stderr, "plugin host: %s\n", e.what());
            return 2;
        }

        auto& shm = connection->shared();
        std::unique_ptr<Renderer> renderer;
        if (const auto pluginPath = argAfter ("--plugin"); pluginPath.isNotEmpty())
        {
            juce::String error;
            renderer = loadPlugin (pluginPath, shm.sampleRate, shm.maxSamplesPerBlock, error);
            if (renderer == nullptr)
            {
                connection->markFailed (error.toStdString());
                return 3;
            }
        }
        else
        {
            renderer = std::make_unique<TestSynth>();
        }

        connection->servicePreset (*renderer, true);  // a restarted host comes back with the same sound
        connection->markReady (*renderer);

        EditorWindow editor (*renderer);
        if (auto* clap = dynamic_cast<ClapRenderer*> (renderer.get()))
            clap->onGuiClosed = [&editor] { juce::MessageManager::callAsync ([&editor] { editor.close(); }); };

        struct PresetTimer final : juce::Timer
        {
            PresetTimer (HostConnection& c, Renderer& r, EditorWindow& e) : connection (c), renderer (r), editor (e) {}
            void timerCallback() override
            {
                renderer.idle();
                connection.servicePreset (renderer);
                editor.tidy();
                connection.serviceEditor (renderer, &editor);
            }
            HostConnection& connection;
            Renderer& renderer;
            EditorWindow& editor;
        } presetTimer (*connection, *renderer, editor);
        presetTimer.startTimer (20);

        ProcessingThread thread (*connection, *renderer,
                                 argAfter ("--test-hang-after-blocks").getLargeIntValue(),
                                 argAfter ("--test-crash-after-blocks").getLargeIntValue());
        const auto options = juce::Thread::RealtimeOptions{}.withApproximateAudioProcessingTime (shm.maxSamplesPerBlock, shm.sampleRate);
        if (! thread.startRealtimeThread (options))
            thread.startThread (juce::Thread::Priority::highest);

        juce::MessageManager::getInstance()->runDispatchLoop();
        presetTimer.stopTimer();
        editor.close();
        thread.stopThread (2000);
        return 0;
    }
}
}

int main (int argc, char* argv[])
{
    juce::StringArray args;
    for (int i = 1; i < argc; ++i)
        args.add (juce::String::fromUTF8 (argv[i]));
    return livedaw::runHost (args);
}
