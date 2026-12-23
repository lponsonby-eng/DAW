#include "plugins/ClapRenderer.h"

#include "plugins/Presets.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>

#if defined(_WIN32)
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <windows.h>
#else
  #include <dlfcn.h>
#endif

namespace livedaw
{
// --- The shared library a .clap file is.

struct ClapRenderer::Library
{
#if defined(_WIN32)
    HMODULE handle = nullptr;
    ~Library()
    {
        if (handle != nullptr)
            FreeLibrary (handle);
    }
    bool open (const std::string& utf8Path, std::string& error)
    {
        // Without this, a file that isn't a valid DLL makes Windows show a "Bad Image" box and wait
        // for a click: a stalled host on stage, and a hung test on CI.
        DWORD previousMode = 0;
        SetThreadErrorMode (SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &previousMode);
        handle = LoadLibraryW (presets::pathFromUtf8 (utf8Path).wstring().c_str());
        const auto loadError = GetLastError();
        SetThreadErrorMode (previousMode, nullptr);
        if (handle == nullptr)
            error = "Windows error " + std::to_string (loadError);
        return handle != nullptr;
    }
    void* symbol (const char* name) const { return reinterpret_cast<void*> (GetProcAddress (handle, name)); }
#else
    void* handle = nullptr;
    ~Library()
    {
        if (handle != nullptr)
            dlclose (handle);
    }
    bool open (const std::string& utf8Path, std::string& error)
    {
        handle = dlopen (utf8Path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (handle == nullptr)
        {
            const char* why = dlerror();
            error = why != nullptr ? why : "dlopen failed";
        }
        return handle != nullptr;
    }
    void* symbol (const char* name) const { return dlsym (handle, name); }
#endif
};

namespace
{
    constexpr int maxPorts = 16;
    constexpr std::uint32_t maxChannelsPerPort = 32;

    // Room for every MIDI event the app can send, plus a note off or choke for every key
    // on every channel (PANIC with everything held).
    constexpr std::size_t eventCapacity = static_cast<std::size_t> (ipc::maxMidiEvents) + 16 * 128 + 64;

    struct ByteReader
    {
        const std::vector<std::uint8_t>* bytes;
        std::size_t position = 0;
    };

    /** A file's name as UTF-8 (path::string() can throw on Windows for names outside the code page). */
    std::string fileNameOf (const std::string& utf8Path)
    {
        const auto u = presets::pathFromUtf8 (utf8Path).filename().u8string();
        return std::string (u.begin(), u.end());
    }

    bool hasFeature (const clap_plugin_descriptor_t* d, const char* feature)
    {
        if (d == nullptr || d->features == nullptr)
            return false;
        for (auto* f = d->features; *f != nullptr; ++f)
            if (std::strcmp (*f, feature) == 0)
                return true;
        return false;
    }
}

ClapRenderer& ClapRenderer::of (const clap_host_t* h) { return *static_cast<ClapRenderer*> (h->host_data); }

const void* ClapRenderer::hostExtension (const clap_host_t*, const char* id)
{
    static const clap_host_thread_check_t threadCheck = {
        [] (const clap_host_t* h) { return std::this_thread::get_id() == of (h).mainThread; },
        [] (const clap_host_t* h) { return std::this_thread::get_id() == of (h).audioThread.load (std::memory_order_relaxed); },
    };
    static const clap_host_log_t log = {
        [] (const clap_host_t* h, clap_log_severity severity, const char* message) {
            // Printing could block, so messages from any thread but the main one are dropped.
            if (std::this_thread::get_id() == of (h).mainThread && message != nullptr && severity >= CLAP_LOG_WARNING)
                std::fprintf (stderr, "plugin: %s\n", message);
        },
    };
    static const clap_host_params_t params = {
        [] (const clap_host_t*, clap_param_rescan_flags) {},
        [] (const clap_host_t*, clap_id, clap_param_clear_flags) {},
        [] (const clap_host_t* h) { of (h).flushRequested.store (true); },
    };
    static const clap_host_state_t state = { [] (const clap_host_t*) {} };  // the app owns the song
    static const clap_host_latency_t latency = { [] (const clap_host_t* h) { of (h).restartRequested.store (true); } };
    static const clap_host_tail_t tail = { [] (const clap_host_t*) {} };
    static const clap_host_audio_ports_t audioPorts = {
        [] (const clap_host_t*, std::uint32_t) { return true; },
        [] (const clap_host_t* h, std::uint32_t) { of (h).restartRequested.store (true); },
    };
    static const clap_host_note_ports_t notePorts = {
        [] (const clap_host_t*) -> std::uint32_t { return CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI; },
        [] (const clap_host_t* h, std::uint32_t) { of (h).restartRequested.store (true); },
    };

    static const clap_host_gui_t gui = {
        [] (const clap_host_t*) {},
        [] (const clap_host_t* h, std::uint32_t width, std::uint32_t height) { return of (h).onGuiResize && of (h).onGuiResize (width, height); },
        [] (const clap_host_t*) { return false; },
        [] (const clap_host_t*) { return false; },
        [] (const clap_host_t* h, bool) {
            if (of (h).onGuiClosed)
                of (h).onGuiClosed();
        },
    };
    if (std::strcmp (id, CLAP_EXT_GUI) == 0) return &gui;
    if (std::strcmp (id, CLAP_EXT_THREAD_CHECK) == 0) return &threadCheck;
    if (std::strcmp (id, CLAP_EXT_LOG) == 0) return &log;
    if (std::strcmp (id, CLAP_EXT_PARAMS) == 0) return &params;
    if (std::strcmp (id, CLAP_EXT_STATE) == 0) return &state;
    if (std::strcmp (id, CLAP_EXT_LATENCY) == 0) return &latency;
    if (std::strcmp (id, CLAP_EXT_TAIL) == 0) return &tail;
    if (std::strcmp (id, CLAP_EXT_AUDIO_PORTS) == 0) return &audioPorts;
    if (std::strcmp (id, CLAP_EXT_NOTE_PORTS) == 0) return &notePorts;
    return nullptr;
}

ClapRenderer::ClapRenderer() : mainThread (std::this_thread::get_id())
{
    host.clap_version = CLAP_VERSION;
    host.host_data = this;
    host.name = "Live DAW";
    host.vendor = "Live DAW";
    host.url = "";
    host.version = "1.0";
    host.get_extension = hostExtension;
    host.request_restart = [] (const clap_host_t* h) { of (h).restartRequested.store (true); };
    host.request_process = [] (const clap_host_t*) {};  // we process every block anyway
    host.request_callback = [] (const clap_host_t* h) { of (h).callbackRequested.store (true); };

    events.resize (eventCapacity);
    inputEvents.ctx = this;
    inputEvents.size = [] (const clap_input_events_t* list) { return static_cast<const ClapRenderer*> (list->ctx)->numEvents; };
    inputEvents.get = [] (const clap_input_events_t* list, std::uint32_t index) -> const clap_event_header_t* {
        const auto* self = static_cast<const ClapRenderer*> (list->ctx);
        return index < self->numEvents ? &self->events[index].header : nullptr;
    };
    outputEvents.ctx = this;
    outputEvents.try_push = [] (const clap_output_events_t*, const clap_event_header_t*) { return true; };  // not recorded
}

std::unique_ptr<ClapRenderer> ClapRenderer::load (const std::string& utf8Path, double sampleRate, int maxSamplesPerBlock,
                                                  std::string& error)
{
    std::unique_ptr<ClapRenderer> renderer (new ClapRenderer());
    if (! renderer->open (utf8Path, sampleRate, maxSamplesPerBlock, error))
        return nullptr;
    return renderer;
}

std::string ClapRenderer::pluginName() const
{
    if (instance != nullptr && instance->desc != nullptr && instance->desc->name != nullptr)
        return instance->desc->name;
    return fileName;
}

bool ClapRenderer::open (const std::string& utf8Path, double sampleRate, int maxSamplesPerBlock, std::string& error)
{
    fileName = fileNameOf (utf8Path);
    library = std::make_unique<Library>();
    std::string why;
    if (! library->open (utf8Path, why))
    {
        error = "Can't open " + fileName + ": " + why;
        return false;
    }
    entry = static_cast<const clap_plugin_entry_t*> (library->symbol ("clap_entry"));
    if (entry == nullptr)
    {
        error = fileName + " isn't a CLAP plugin (it has no clap_entry).";
        return false;
    }
    if (! clap_version_is_compatible (entry->clap_version))
    {
        error = fileName + " needs CLAP " + std::to_string (entry->clap_version.major) + "." + std::to_string (entry->clap_version.minor)
              + ", which this host doesn't support.";
        return false;
    }
    if (! entry->init (utf8Path.c_str()))
    {
        error = fileName + " failed to start (its CLAP entry refused to initialise).";
        return false;
    }
    entryInitialised = true;

    const auto* factory = static_cast<const clap_plugin_factory_t*> (entry->get_factory (CLAP_PLUGIN_FACTORY_ID));
    const std::uint32_t count = factory != nullptr ? factory->get_plugin_count (factory) : 0;
    if (count == 0)
    {
        error = fileName + " has no plugins in it.";
        return false;
    }
    const clap_plugin_descriptor_t* chosen = nullptr;
    for (std::uint32_t i = 0; i < count && chosen == nullptr; ++i)
        if (const auto* d = factory->get_plugin_descriptor (factory, i); hasFeature (d, CLAP_PLUGIN_FEATURE_INSTRUMENT))
            chosen = d;
    if (chosen == nullptr && count == 1)
        chosen = factory->get_plugin_descriptor (factory, 0);
    if (chosen == nullptr || chosen->id == nullptr)
    {
        error = fileName + " has no instrument in it.";
        return false;
    }
    const std::string name = chosen->name != nullptr ? chosen->name : fileName;

    instance = factory->create_plugin (factory, &host, chosen->id);
    if (instance == nullptr)
    {
        error = name + " failed to start (the plugin couldn't be created).";
        return false;
    }
    if (! instance->init (instance))
    {
        instance->destroy (instance);
        instance = nullptr;
        error = name + " failed to start (the plugin refused to initialise).";
        return false;
    }
    audioPorts = static_cast<const clap_plugin_audio_ports_t*> (instance->get_extension (instance, CLAP_EXT_AUDIO_PORTS));
    notePorts = static_cast<const clap_plugin_note_ports_t*> (instance->get_extension (instance, CLAP_EXT_NOTE_PORTS));
    stateExtension = static_cast<const clap_plugin_state_t*> (instance->get_extension (instance, CLAP_EXT_STATE));
    params = static_cast<const clap_plugin_params_t*> (instance->get_extension (instance, CLAP_EXT_PARAMS));
    guiExtension = static_cast<const clap_plugin_gui_t*> (instance->get_extension (instance, CLAP_EXT_GUI));

    if (! activate (sampleRate, maxSamplesPerBlock, error))
        return false;
    activated.store (true);
    pendingRate.store (sampleRate);
    pendingBlock.store (maxSamplesPerBlock);

    if (stateExtension != nullptr)
    {
        clap_ostream_t out { &initialState, [] (const clap_ostream_t* s, const void* data, std::uint64_t size) -> std::int64_t {
            auto* bytes = static_cast<std::vector<std::uint8_t>*> (s->ctx);
            const auto* p = static_cast<const std::uint8_t*> (data);
            bytes->insert (bytes->end(), p, p + size);
            return static_cast<std::int64_t> (size);
        } };
        if (! stateExtension->save (instance, &out))
            initialState.clear();
    }
    return true;
}

bool ClapRenderer::readPorts (int maxSamplesPerBlock, std::string& error)
{
    const auto name = pluginName();
    if (audioPorts == nullptr || audioPorts->count (instance, false) == 0)
    {
        error = name + " has no audio output.";
        return false;
    }
    const auto readSide = [&] (bool isInput, std::vector<std::vector<float>>& data, std::vector<std::vector<float*>>& channels,
                               std::vector<clap_audio_buffer_t>& buffers) {
        const auto ports = std::min<std::uint32_t> (audioPorts->count (instance, isInput), maxPorts);
        data.clear();
        channels.assign (ports, {});
        buffers.assign (ports, clap_audio_buffer_t {});
        for (std::uint32_t i = 0; i < ports; ++i)
        {
            clap_audio_port_info_t info {};
            std::uint32_t n = audioPorts->get (instance, i, isInput, &info) ? info.channel_count : 2;
            n = std::clamp<std::uint32_t> (n, 1, maxChannelsPerPort);
            for (std::uint32_t c = 0; c < n; ++c)
                data.emplace_back (static_cast<std::size_t> (maxSamplesPerBlock), 0.0f);
            if (! isInput && (info.flags & CLAP_AUDIO_PORT_IS_MAIN) != 0 && mainOutput == 0)
                mainOutput = i;
            buffers[i].channel_count = n;
        }
        // Pointers last: data no longer moves.
        std::size_t next = 0;
        for (std::uint32_t i = 0; i < ports; ++i)
        {
            for (std::uint32_t c = 0; c < buffers[i].channel_count; ++c)
                channels[i].push_back (data[next++].data());
            buffers[i].data32 = channels[i].data();
        }
    };
    mainOutput = 0;
    readSide (false, outputData, outputChannels, outputs);
    readSide (true, inputData, inputChannels, inputs);

    clapNotes = midiMessages = false;
    if (notePorts != nullptr && notePorts->count (instance, true) > 0)
    {
        clap_note_port_info_t info {};
        if (notePorts->get (instance, 0, true, &info))
        {
            const bool clap = (info.supported_dialects & CLAP_NOTE_DIALECT_CLAP) != 0;
            const bool midi = (info.supported_dialects & CLAP_NOTE_DIALECT_MIDI) != 0;
            clapNotes = clap && ! (midi && info.preferred_dialect == CLAP_NOTE_DIALECT_MIDI);
            midiMessages = midi;
        }
    }
    if (! clapNotes && ! midiMessages)
    {
        error = name + " takes no notes (it has no CLAP or MIDI note input).";
        return false;
    }
    return true;
}

bool ClapRenderer::activate (double sampleRate, int maxSamplesPerBlock, std::string& error)
{
    if (active)
    {
        instance->deactivate (instance);
        active = false;
    }
    maxSamplesPerBlock = std::clamp (maxSamplesPerBlock, 1, ipc::maxBlockSize);
    if (! readPorts (maxSamplesPerBlock, error))
        return false;
    if (! instance->activate (instance, sampleRate, 1, static_cast<std::uint32_t> (maxSamplesPerBlock)))
    {
        error = pluginName() + " refused to start at " + std::to_string (static_cast<int> (sampleRate)) + " Hz, "
              + std::to_string (maxSamplesPerBlock) + " samples.";
        return false;
    }
    active = true;
    activeRate = sampleRate;
    activeBlock = maxSamplesPerBlock;
    return true;
}

ClapRenderer::~ClapRenderer()
{
    if (instance != nullptr)
    {
        if (processing)  // the audio thread didn't say goodbye; stop here rather than not at all
            instance->stop_processing (instance);
        if (active)
            instance->deactivate (instance);
        instance->destroy (instance);
    }
    if (entryInitialised)
        entry->deinit();
}

// --- Activation across threads.

void ClapRenderer::prepare (double sampleRate, int maxSamplesPerBlock)
{
    pendingRate.store (sampleRate);
    pendingBlock.store (maxSamplesPerBlock);
    const auto seq = wanted.fetch_add (1) + 1;
    // On the main thread with nothing processing (the host's startup): activate now.
    if (std::this_thread::get_id() == mainThread && ! processingNow.load())
    {
        audioStopped.store (seq);
        reconfigure (seq, false);
    }
}

void ClapRenderer::reconfigure (std::uint64_t seq, bool force)
{
    const double rate = pendingRate.load();
    const int block = std::clamp (pendingBlock.load(), 1, ipc::maxBlockSize);
    if (force || ! (active && activated.load() && rate == activeRate && block == activeBlock))
    {
        std::string error;
        const bool ok = activate (rate, block, error);
        activated.store (ok);
        if (! ok)
            std::fprintf (stderr, "plugin host: %s\n", error.c_str());
    }
    activeFor.store (seq, std::memory_order_release);
}

void ClapRenderer::idle()
{
    if (instance == nullptr)
        return;
    // A restart the plugin asked for: once the audio thread has stopped, re-activate it at the
    // settings the app wants (pendingRate and pendingBlock always hold those).
    if (restartRequested.exchange (false))
        wanted.fetch_add (1);
    const auto seq = wanted.load (std::memory_order_acquire);
    if (activeFor.load() != seq && audioStopped.load (std::memory_order_acquire) == seq)
        reconfigure (seq, true);
    if (callbackRequested.exchange (false))
        instance->on_main_thread (instance);
    if (flushRequested.exchange (false) && params != nullptr && ! processingNow.load())
    {
        // Not processing: flush here. While processing, the next process() call does it.
        const clap_input_events_t none { nullptr, [] (const clap_input_events_t*) -> std::uint32_t { return 0; },
                                         [] (const clap_input_events_t*, std::uint32_t) -> const clap_event_header_t* { return nullptr; } };
        params->flush (instance, &none, &outputEvents);
    }
}

void ClapRenderer::audioThreadEnding() noexcept
{
    if (processing)
    {
        instance->stop_processing (instance);
        processing = false;
        processingNow.store (false);
    }
}

// --- Rendering.

void ClapRenderer::addNote (std::uint16_t type, int channel, int key, double velocity, std::uint32_t time) noexcept
{
    if (numEvents >= events.size())
        return;
    auto& e = events[numEvents++].note;
    e = {};
    e.header.size = sizeof (clap_event_note_t);
    e.header.time = time;
    e.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    e.header.type = type;
    e.note_id = -1;
    e.port_index = 0;
    e.channel = static_cast<std::int16_t> (channel);
    e.key = static_cast<std::int16_t> (key);
    e.velocity = velocity;
}

void ClapRenderer::addMidi (const std::uint8_t* bytes, std::uint8_t size, std::uint32_t time) noexcept
{
    if (numEvents >= events.size())
        return;
    auto& e = events[numEvents++].midi;
    e = {};
    e.header.size = sizeof (clap_event_midi_t);
    e.header.time = time;
    e.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    e.header.type = CLAP_EVENT_MIDI;
    e.port_index = 0;
    for (std::uint8_t i = 0; i < std::min<std::uint8_t> (size, 3); ++i)
        e.data[i] = bytes[i];
}

void ClapRenderer::addEvents (const ipc::MidiEvent& m) noexcept
{
    if (m.size < 1)
        return;
    const int status = m.bytes[0] & 0xf0, channel = m.bytes[0] & 0x0f;
    const int d1 = m.size > 1 ? (m.bytes[1] & 0x7f) : 0;
    const int d2 = m.size > 2 ? (m.bytes[2] & 0x7f) : 0;
    const auto time = m.sampleOffset;

    if (status == 0x90 && d2 > 0)
    {
        held[static_cast<std::size_t> (channel)].set (static_cast<std::size_t> (d1));
        if (clapNotes)
            addNote (CLAP_EVENT_NOTE_ON, channel, d1, d2 / 127.0, time);
        else
            addMidi (m.bytes, m.size, time);
        return;
    }
    if (status == 0x80 || status == 0x90)
    {
        held[static_cast<std::size_t> (channel)].reset (static_cast<std::size_t> (d1));
        if (clapNotes)
            addNote (CLAP_EVENT_NOTE_OFF, channel, d1, d2 / 127.0, time);
        else
            addMidi (m.bytes, m.size, time);
        return;
    }
    if (status == 0xb0 && (d1 == 120 || d1 == 123))
    {
        // All sound off / all notes off (PANIC). A plugin may ignore these CCs, so every held key
        // also gets its own note off (or choke, for all sound off).
        auto& keys = held[static_cast<std::size_t> (channel)];
        for (int key = 0; key < 128; ++key)
        {
            if (! keys.test (static_cast<std::size_t> (key)))
                continue;
            if (clapNotes)
                addNote (d1 == 120 ? CLAP_EVENT_NOTE_CHOKE : CLAP_EVENT_NOTE_OFF, channel, key, 0.0, time);
            else
            {
                const std::uint8_t off[] = { static_cast<std::uint8_t> (0x80 | channel), static_cast<std::uint8_t> (key), 0 };
                addMidi (off, 3, time);
            }
        }
        keys.reset();
        // All sound off also chokes keys already released but still sounding: CLAP's wildcard
        // key (-1) covers every key on the channel.
        if (clapNotes && d1 == 120)
            addNote (CLAP_EVENT_NOTE_CHOKE, channel, -1, 0.0, time);
    }
    if (midiMessages)
        addMidi (m.bytes, m.size, time);
}

void ClapRenderer::silence (float* const* output, int numChannels, int numSamples) noexcept
{
    for (int ch = 0; ch < numChannels; ++ch)
        std::fill (output[ch], output[ch] + numSamples, 0.0f);
}

void ClapRenderer::render (const ipc::MidiEvent* midi, int numMidi, float* const* output, int numChannels, int numSamples)
{
    audioThread.store (std::this_thread::get_id(), std::memory_order_relaxed);
    const auto seq = wanted.load (std::memory_order_acquire);
    if (activeFor.load (std::memory_order_acquire) != seq || ! activated.load (std::memory_order_acquire))
    {
        // Being (re)activated on the main thread, or failed to: stay out of the plugin's way.
        if (processing)
        {
            instance->stop_processing (instance);
            processing = false;
            processingNow.store (false);
        }
        for (auto& keys : held)
            keys.reset();
        audioStopped.store (seq, std::memory_order_release);
        silence (output, numChannels, numSamples);
        return;
    }
    if (! processing)
    {
        processingNow.store (true);
        if (! instance->start_processing (instance))
        {
            processingNow.store (false);
            silence (output, numChannels, numSamples);
            return;
        }
        processing = true;
    }

    numSamples = std::clamp (numSamples, 0, activeBlock);
    numEvents = 0;
    for (int i = 0; i < numMidi; ++i)
        addEvents (midi[i]);
    // CLAP wants events in time order. The app sends them in order, so this rarely moves anything;
    // an insertion sort keeps it allocation-free and stable.
    for (std::uint32_t i = 1; i < numEvents; ++i)
        for (std::uint32_t j = i; j > 0 && events[j - 1].header.time > events[j].header.time; --j)
            std::swap (events[j - 1], events[j]);
    for (auto& channel : inputData)
        std::fill (channel.begin(), channel.begin() + numSamples, 0.0f);

    clap_process_t process {};
    process.steady_time = steadyTime;
    process.frames_count = static_cast<std::uint32_t> (numSamples);
    process.transport = nullptr;
    process.audio_inputs = inputs.data();
    process.audio_inputs_count = static_cast<std::uint32_t> (inputs.size());
    process.audio_outputs = outputs.data();
    process.audio_outputs_count = static_cast<std::uint32_t> (outputs.size());
    process.in_events = &inputEvents;
    process.out_events = &outputEvents;
    const auto status = instance->process (instance, &process);
    steadyTime += numSamples;

    if (status == CLAP_PROCESS_ERROR)
    {
        silence (output, numChannels, numSamples);
        return;
    }
    const auto& out = outputs[mainOutput];
    for (int ch = 0; ch < numChannels; ++ch)
    {
        const auto* source = out.data32[std::min<std::uint32_t> (static_cast<std::uint32_t> (ch), out.channel_count - 1)];
        std::copy (source, source + numSamples, output[ch]);  // a mono plugin feeds both channels
    }
}

// --- Presets.

bool ClapRenderer::loadPreset (const std::string& path, std::string& error)
{
    if (stateExtension == nullptr)
    {
        error = pluginName() + " can't load presets (it has no CLAP state extension).";
        return false;
    }
    std::vector<std::uint8_t> state;
    if (path.empty())
    {
        if (initialState.empty())
        {
            error = pluginName() + " didn't save its starting sound, so it can't go back to it.";
            return false;
        }
        state = initialState;
    }
    else
    {
        auto bytes = presets::readFile (presets::pathFromUtf8 (path), error);
        if (! bytes)
            return false;
        if (bytes->size() >= 4 && std::equal (bytes->begin(), bytes->begin() + 4, "CcnK"))
        {
            auto chunk = presets::surgeFxpChunk (*bytes, error);
            if (! chunk)
                return false;
            state = std::move (*chunk);
        }
        else if (presets::isSoundFile (*bytes))
        {
            auto sound = presets::unwrapSound (*bytes, soundId(), error);
            if (! sound)
                return false;
            state = std::move (*sound);
        }
        else
        {
            state = std::move (*bytes);
        }
    }

    ByteReader reader { &state };
    const clap_istream_t in { &reader, [] (const clap_istream_t* s, void* buffer, std::uint64_t size) -> std::int64_t {
        auto& r = *static_cast<ByteReader*> (s->ctx);
        const auto n = std::min<std::uint64_t> (size, r.bytes->size() - r.position);
        std::memcpy (buffer, r.bytes->data() + r.position, static_cast<std::size_t> (n));
        r.position += static_cast<std::size_t> (n);
        return static_cast<std::int64_t> (n);
    } };
    if (! stateExtension->load (instance, &in))
    {
        error = pluginName() + " didn't accept "
              + (path.empty() ? std::string ("its starting sound") : fileNameOf (path)) + ".";
        return false;
    }
    return true;
}

bool ClapRenderer::saveSound (std::vector<std::uint8_t>& bytes, std::string& error)
{
    bytes.clear();
    const clap_ostream_t out { &bytes, [] (const clap_ostream_t* s, const void* buffer, std::uint64_t size) -> std::int64_t {
        const auto* from = static_cast<const std::uint8_t*> (buffer);
        auto& to = *static_cast<std::vector<std::uint8_t>*> (s->ctx);
        to.insert (to.end(), from, from + size);
        return static_cast<std::int64_t> (size);
    } };
    if (stateExtension != nullptr && stateExtension->save (instance, &out) && ! bytes.empty())
        return true;
    error = pluginName() + " didn't give its sound to save.";
    return false;
}
}
