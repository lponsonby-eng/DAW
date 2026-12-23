#pragma once

#include "plugins/Renderer.h"

#include <clap/clap.h>

#include <array>
#include <atomic>
#include <bitset>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace livedaw
{
/**
 * A CLAP instrument, hosted through the official CLAP SDK (docs/phase8-clap.md).
 *
 * Threads, as CLAP defines them: the "main thread" is the one that called load(); it must also
 * call loadPreset(), idle() and the destructor. The "audio thread" is whichever thread calls
 * render(). prepare() may come from either: from the main thread before rendering starts, it
 * activates the plugin at once; from the audio thread (a new config from the app), render()
 * outputs silence until the next idle() has re-activated the plugin at the new settings.
 *
 * render() never allocates, locks or does I/O. What a plugin asks for from the audio thread
 * (restart, a main-thread callback, a parameter flush) is only noted there, as an atomic flag,
 * and carried out by idle().
 */
class ClapRenderer final : public Renderer
{
public:
    /** Loads the first instrument in a .clap file and activates it. Returns nullptr with `error`
        set if it can't. The calling thread becomes the plugin's main thread. */
    static std::unique_ptr<ClapRenderer> load (const std::string& utf8Path, double sampleRate, int maxSamplesPerBlock,
                                               std::string& error);
    ~ClapRenderer() override;

    void prepare (double sampleRate, int maxSamplesPerBlock) override;
    void render (const ipc::MidiEvent* midi, int numMidi, float* const* output, int numChannels, int numSamples) override;
    /** A Surge XT .fxp gives its patch data as the state; any other file is passed as it is, as a
        state the plugin saved. "" restores the state the plugin had straight after loading. */
    bool loadPreset (const std::string& path, std::string& error) override;
    bool saveSound (std::vector<std::uint8_t>& bytes, std::string& error) override;
    std::string soundId() const override { return "CLAP " + pluginName(); }
    void idle() override;
    void audioThreadEnding() noexcept override;

    std::string pluginName() const;
    /** True if notes go to the plugin as CLAP note events, false if as MIDI. */
    bool usesClapNotes() const noexcept { return clapNotes; }
    /** For tests: the plugin itself, to ask it for test-only extensions. */
    const clap_plugin_t* plugin() const noexcept { return instance; }

    /** The plugin's window (its CLAP gui extension), or null. The host program embeds it, on the main
        thread, and hears through these when the plugin resizes or closes it (from any thread). */
    const clap_plugin_gui_t* gui() const noexcept { return guiExtension; }
    std::function<bool (std::uint32_t width, std::uint32_t height)> onGuiResize;
    std::function<void()> onGuiClosed;

    ClapRenderer (const ClapRenderer&) = delete;
    ClapRenderer& operator= (const ClapRenderer&) = delete;

private:
    struct Library;
    union Event
    {
        clap_event_header_t header;
        clap_event_note_t note;
        clap_event_midi_t midi;
    };

    ClapRenderer();
    bool open (const std::string& utf8Path, double sampleRate, int maxSamplesPerBlock, std::string& error);
    bool readPorts (int maxSamplesPerBlock, std::string& error);
    bool activate (double sampleRate, int maxSamplesPerBlock, std::string& error);
    void reconfigure (std::uint64_t wantedSeq, bool force);
    void addEvents (const ipc::MidiEvent&) noexcept;
    void addNote (std::uint16_t type, int channel, int key, double velocity, std::uint32_t time) noexcept;
    void addMidi (const std::uint8_t* bytes, std::uint8_t size, std::uint32_t time) noexcept;
    void silence (float* const* output, int numChannels, int numSamples) noexcept;

    static const void* hostExtension (const clap_host_t*, const char* id);
    static ClapRenderer& of (const clap_host_t*);

    std::unique_ptr<Library> library;
    const clap_plugin_entry_t* entry = nullptr;
    bool entryInitialised = false;
    const clap_plugin_t* instance = nullptr;
    clap_host_t host {};
    const clap_plugin_audio_ports_t* audioPorts = nullptr;
    const clap_plugin_note_ports_t* notePorts = nullptr;
    const clap_plugin_state_t* stateExtension = nullptr;
    const clap_plugin_params_t* params = nullptr;
    const clap_plugin_gui_t* guiExtension = nullptr;
    std::string fileName;
    std::vector<std::uint8_t> initialState;

    std::thread::id mainThread;
    std::atomic<std::thread::id> audioThread {};

    // Activation. Main thread only, except where atomic.
    bool active = false;
    double activeRate = 0.0;
    int activeBlock = 0;
    std::atomic<bool> activated { false };       // the last activation worked
    std::atomic<std::uint64_t> wanted { 0 };      // bumped when a (re)activation is wanted
    std::atomic<std::uint64_t> activeFor { 0 };   // the wanted value the plugin was activated for
    std::atomic<std::uint64_t> audioStopped { 0 };  // the wanted value the audio thread has stopped for
    std::atomic<double> pendingRate { 0.0 };
    std::atomic<int> pendingBlock { 0 };

    // Requests from the plugin, served by idle().
    std::atomic<bool> restartRequested { false }, callbackRequested { false }, flushRequested { false };

    // Ports, read while deactivated.
    bool clapNotes = false, midiMessages = false;
    std::vector<std::vector<float>> outputData, inputData;
    std::vector<std::vector<float*>> outputChannels, inputChannels;
    std::vector<clap_audio_buffer_t> outputs, inputs;
    std::size_t mainOutput = 0;

    // Audio thread only.
    bool processing = false;
    std::atomic<bool> processingNow { false };  // read by the main thread
    std::int64_t steadyTime = 0;
    std::vector<Event> events;
    std::uint32_t numEvents = 0;
    std::array<std::bitset<128>, 16> held {};
    clap_input_events_t inputEvents {};
    clap_output_events_t outputEvents {};
};
}
