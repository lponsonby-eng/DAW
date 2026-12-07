// A CLAP instrument for testing the plugin host without a real plugin (docs/phase8-clap.md).
//
// One sine (or square) voice per held key, like the host's built-in test synth. Its state is the
// text "wave=sine" or "wave=square". Environment variables, read when the plugin is created,
// make it misbehave on purpose:
//
//   LIVEDAW_TEST_CLAP_DIALECT   clap | midi    the only note dialect it takes (default: both, prefers clap)
//   LIVEDAW_TEST_CLAP_FAIL      init | activate
//   LIVEDAW_TEST_CLAP_CRASH_AFTER_BLOCKS  N    abort() in process()
//   LIVEDAW_TEST_CLAP_HANG_AFTER_BLOCKS   N    never return from process()
//   LIVEDAW_TEST_CLAP_REQUEST   restart | callback | flush   asked from process(), at block 10
//   LIVEDAW_TEST_CLAP_ALLOCATE  1              allocate in process() (to prove the test harness sees it)
//
// It also offers the extension "livedaw.test-stats" (TestClapStats, below) so tests can check
// what the host did, and on which thread.

#include <clap/clap.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>

#include "TestClapStats.h"

namespace
{
constexpr float maxLevel = 0.2f;
char* volatile sink = nullptr;

int envInt (const char* name)
{
    const char* v = std::getenv (name);
    return v != nullptr ? std::atoi (v) : 0;
}

std::string envString (const char* name)
{
    const char* v = std::getenv (name);
    return v != nullptr ? v : "";
}

const char* const features[] = { CLAP_PLUGIN_FEATURE_INSTRUMENT, CLAP_PLUGIN_FEATURE_SYNTHESIZER, nullptr };

const clap_plugin_descriptor_t descriptor = {
    CLAP_VERSION_INIT,
    "com.livedaw.test-clap-synth",
    "Live DAW Test CLAP Synth",
    "Live DAW",
    "",
    "",
    "",
    "1.0.0",
    "Sine or square, one voice per key; for tests",
    features,
};

struct Voice
{
    int key = -1, channel = 0;
    double phase = 0.0, increment = 0.0;
    float level = 0.0f, target = 0.0f;
    bool releasing = false;
};

struct Synth
{
    clap_plugin_t plugin {};
    const clap_host_t* host = nullptr;
    const clap_host_thread_check_t* threadCheck = nullptr;
    const clap_host_params_t* hostParams = nullptr;

    // Settings from the environment.
    std::uint32_t dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
    std::uint32_t preferred = CLAP_NOTE_DIALECT_CLAP;
    std::string fail, request;
    int crashAfter = 0, hangAfter = 0;
    bool allocate = false;

    std::array<Voice, 16> voices {};
    double rate = 48000.0;
    float attackStep = 0.0f, releaseStep = 0.0f;
    std::atomic<int> wave { 0 };  // 0 sine, 1 square
    long long blocks = 0;

    TestClapStats stats {};

    bool onMain() const { return threadCheck == nullptr || threadCheck->is_main_thread (host); }
    bool onAudio() const { return threadCheck == nullptr || threadCheck->is_audio_thread (host); }

    void noteOn (int channel, int key, double velocity)
    {
        auto it = std::find_if (voices.begin(), voices.end(), [] (const Voice& v) { return v.key < 0; });
        if (it == voices.end())
            it = voices.begin();
        *it = {};
        it->key = key;
        it->channel = channel;
        it->increment = 440.0 * std::pow (2.0, (key - 69) / 12.0) / rate;
        it->target = maxLevel * static_cast<float> (velocity);
    }

    void noteOff (int channel, int key, bool immediate)
    {
        for (auto& v : voices)
            if (v.key >= 0 && (key < 0 || v.key == key) && (channel < 0 || v.channel == channel))
            {
                if (immediate)
                    v = {};
                else
                    v.releasing = true;
            }
    }

    void handle (const clap_event_header_t* e)
    {
        if (e->space_id != CLAP_CORE_EVENT_SPACE_ID)
            return;
        switch (e->type)
        {
            case CLAP_EVENT_NOTE_ON:
            case CLAP_EVENT_NOTE_OFF:
            case CLAP_EVENT_NOTE_CHOKE:
            {
                const auto* n = reinterpret_cast<const clap_event_note_t*> (e);
                if (! (dialects & CLAP_NOTE_DIALECT_CLAP))
                {
                    stats.wrongDialectEvents++;
                    return;
                }
                if (e->type == CLAP_EVENT_NOTE_ON)
                {
                    stats.clapNoteOns++;
                    noteOn (n->channel, n->key, n->velocity);
                }
                else if (e->type == CLAP_EVENT_NOTE_OFF)
                {
                    stats.clapNoteOffs++;
                    noteOff (n->channel, n->key, false);
                }
                else
                {
                    stats.chokes++;
                    noteOff (n->channel, n->key, true);
                }
                break;
            }
            case CLAP_EVENT_MIDI:
            {
                const auto* m = reinterpret_cast<const clap_event_midi_t*> (e);
                const int status = m->data[0] & 0xf0, channel = m->data[0] & 0x0f;
                const int d1 = m->data[1], d2 = m->data[2];
                const bool isNote = status == 0x80 || status == 0x90;
                if (isNote && ! (dialects & CLAP_NOTE_DIALECT_MIDI))
                {
                    stats.wrongDialectEvents++;
                    return;
                }
                if (status == 0x90 && d2 > 0)
                {
                    stats.midiNoteOns++;
                    noteOn (channel, d1, d2 / 127.0);
                }
                else if (isNote)
                {
                    stats.midiNoteOffs++;
                    noteOff (channel, d1, false);
                }
                else if (status == 0xb0 && (d1 == 120 || d1 == 123))
                {
                    stats.midiAllOffs++;
                    noteOff (channel, -1, d1 == 120);
                }
                break;
            }
            default:
                break;
        }
    }

    clap_process_status process (const clap_process_t* p)
    {
        if (! onAudio())
            stats.processOffAudioThread++;
        ++blocks;
        stats.blocks.store (blocks);
        if (crashAfter > 0 && blocks >= crashAfter)
            std::abort();
        if (hangAfter > 0 && blocks >= hangAfter)
            for (;;)
                std::this_thread::sleep_for (std::chrono::milliseconds (10));
        if (allocate)
        {
            sink = new char[64];  // through a volatile pointer, so the compiler can't remove it
            delete[] sink;
        }
        if (blocks == 10)
        {
            if (request == "restart")
                host->request_restart (host);
            else if (request == "callback")
                host->request_callback (host);
            else if (request == "flush" && hostParams != nullptr)
                hostParams->request_flush (host);
        }

        const bool square = wave.load() == 1;
        const auto numEvents = p->in_events->size (p->in_events);
        std::uint32_t next = 0;
        for (std::uint32_t i = 0; i < p->frames_count; ++i)
        {
            while (next < numEvents)
            {
                const auto* e = p->in_events->get (p->in_events, next);
                if (e->time > i)
                    break;
                handle (e);
                ++next;
            }
            float sample = 0.0f;
            for (auto& v : voices)
            {
                if (v.key < 0)
                    continue;
                if (v.releasing)
                {
                    v.level -= releaseStep * maxLevel;
                    if (v.level <= 0.0f)
                    {
                        v = {};
                        continue;
                    }
                }
                else if (v.level < v.target)
                    v.level = std::min (v.target, v.level + attackStep * maxLevel);
                const auto s = static_cast<float> (std::sin (2.0 * 3.141592653589793 * v.phase));
                sample += v.level * (square ? (s >= 0.0f ? 1.0f : -1.0f) : s);
                v.phase += v.increment;
                v.phase -= std::floor (v.phase);
            }
            for (std::uint32_t ch = 0; ch < p->audio_outputs[0].channel_count; ++ch)
                p->audio_outputs[0].data32[ch][i] = sample;
        }
        while (next < numEvents)
            handle (p->in_events->get (p->in_events, next++));
        return CLAP_PROCESS_CONTINUE;
    }
};

Synth* self (const clap_plugin_t* p) { return static_cast<Synth*> (p->plugin_data); }

// --- Extensions.

std::uint32_t audioPortsCount (const clap_plugin_t*, bool isInput) { return isInput ? 0 : 1; }
bool audioPortsGet (const clap_plugin_t*, std::uint32_t index, bool isInput, clap_audio_port_info_t* info)
{
    if (isInput || index != 0)
        return false;
    *info = {};
    info->id = 0;
    std::strcpy (info->name, "Out");
    info->flags = CLAP_AUDIO_PORT_IS_MAIN;
    info->channel_count = 2;
    info->port_type = CLAP_PORT_STEREO;
    info->in_place_pair = CLAP_INVALID_ID;
    return true;
}
const clap_plugin_audio_ports_t audioPorts = { audioPortsCount, audioPortsGet };

std::uint32_t notePortsCount (const clap_plugin_t*, bool isInput) { return isInput ? 1 : 0; }
bool notePortsGet (const clap_plugin_t* p, std::uint32_t index, bool isInput, clap_note_port_info_t* info)
{
    if (! isInput || index != 0)
        return false;
    *info = {};
    info->id = 0;
    info->supported_dialects = self (p)->dialects;
    info->preferred_dialect = self (p)->preferred;
    std::strcpy (info->name, "Notes");
    return true;
}
const clap_plugin_note_ports_t notePorts = { notePortsCount, notePortsGet };

bool stateSave (const clap_plugin_t* p, const clap_ostream_t* out)
{
    const char* text = self (p)->wave.load() == 1 ? "wave=square\n" : "wave=sine\n";
    const auto size = static_cast<std::int64_t> (std::strlen (text));
    return out->write (out, text, static_cast<std::uint64_t> (size)) == size;
}
bool stateLoad (const clap_plugin_t* p, const clap_istream_t* in)
{
    auto* s = self (p);
    if (! s->onMain())
        s->stats.stateLoadsOffMainThread++;
    std::string text;
    char buffer[64];
    for (;;)
    {
        const auto n = in->read (in, buffer, sizeof buffer);
        if (n < 0)
            return false;
        if (n == 0)
            break;
        text.append (buffer, static_cast<std::size_t> (n));
    }
    while (! text.empty() && (text.back() == '\n' || text.back() == '\r'))
        text.pop_back();
    if (text == "wave=sine")
        s->wave.store (0);
    else if (text == "wave=square")
        s->wave.store (1);
    else
        return false;
    s->stats.stateLoads++;
    return true;
}
const clap_plugin_state_t state = { stateSave, stateLoad };

std::uint32_t paramsCount (const clap_plugin_t*) { return 1; }
bool paramsInfo (const clap_plugin_t*, std::uint32_t index, clap_param_info_t* info)
{
    if (index != 0)
        return false;
    *info = {};
    info->id = 0;
    std::strcpy (info->name, "Level");
    info->max_value = 1.0;
    info->default_value = 1.0;
    return true;
}
bool paramsValue (const clap_plugin_t*, clap_id id, double* value)
{
    if (id != 0)
        return false;
    *value = 1.0;
    return true;
}
bool paramsToText (const clap_plugin_t*, clap_id, double, char*, std::uint32_t) { return false; }
bool paramsFromText (const clap_plugin_t*, clap_id, const char*, double*) { return false; }
void paramsFlush (const clap_plugin_t* p, const clap_input_events_t*, const clap_output_events_t*)
{
    auto* s = self (p);
    s->stats.flushes++;
    if (! s->onMain())
        s->stats.flushesOffMainThread++;
}
const clap_plugin_params_t params = { paramsCount, paramsInfo, paramsValue, paramsToText, paramsFromText, paramsFlush };

const TestClapStatsExtension statsExtension = { [] (const clap_plugin_t* p) -> TestClapStats* { return &self (p)->stats; } };

// --- The plugin.

bool init (const clap_plugin_t* p)
{
    auto* s = self (p);
    s->threadCheck = static_cast<const clap_host_thread_check_t*> (s->host->get_extension (s->host, CLAP_EXT_THREAD_CHECK));
    s->hostParams = static_cast<const clap_host_params_t*> (s->host->get_extension (s->host, CLAP_EXT_PARAMS));
    const auto dialect = envString ("LIVEDAW_TEST_CLAP_DIALECT");
    if (dialect == "midi")
        s->dialects = s->preferred = CLAP_NOTE_DIALECT_MIDI;
    else if (dialect == "clap")
        s->dialects = s->preferred = CLAP_NOTE_DIALECT_CLAP;
    s->fail = envString ("LIVEDAW_TEST_CLAP_FAIL");
    s->request = envString ("LIVEDAW_TEST_CLAP_REQUEST");
    s->crashAfter = envInt ("LIVEDAW_TEST_CLAP_CRASH_AFTER_BLOCKS");
    s->hangAfter = envInt ("LIVEDAW_TEST_CLAP_HANG_AFTER_BLOCKS");
    s->allocate = envInt ("LIVEDAW_TEST_CLAP_ALLOCATE") != 0;
    return s->fail != "init";
}

void destroy (const clap_plugin_t* p) { delete self (p); }

bool activate (const clap_plugin_t* p, double sampleRate, std::uint32_t, std::uint32_t)
{
    auto* s = self (p);
    if (s->fail == "activate")
        return false;
    if (! s->onMain())
        s->stats.activationsOffMainThread++;
    s->stats.activations++;
    s->rate = sampleRate;
    s->stats.sampleRate.store (sampleRate);
    s->attackStep = static_cast<float> (1.0 / (0.002 * sampleRate));
    s->releaseStep = static_cast<float> (1.0 / (0.020 * sampleRate));
    s->voices = {};
    return true;
}

void deactivate (const clap_plugin_t* p)
{
    auto* s = self (p);
    if (! s->onMain())
        s->stats.activationsOffMainThread++;
}

bool startProcessing (const clap_plugin_t* p)
{
    auto* s = self (p);
    if (! s->onAudio())
        s->stats.processOffAudioThread++;
    s->stats.starts++;
    return true;
}

void stopProcessing (const clap_plugin_t* p)
{
    auto* s = self (p);
    if (! s->onAudio())
        s->stats.processOffAudioThread++;
    s->stats.stops++;
}

void reset (const clap_plugin_t* p) { self (p)->voices = {}; }

clap_process_status process (const clap_plugin_t* p, const clap_process_t* proc) { return self (p)->process (proc); }

const void* getExtension (const clap_plugin_t*, const char* id)
{
    if (std::strcmp (id, CLAP_EXT_AUDIO_PORTS) == 0)
        return &audioPorts;
    if (std::strcmp (id, CLAP_EXT_NOTE_PORTS) == 0)
        return &notePorts;
    if (std::strcmp (id, CLAP_EXT_STATE) == 0)
        return &state;
    if (std::strcmp (id, CLAP_EXT_PARAMS) == 0)
        return &params;
    if (std::strcmp (id, testClapStatsExtensionId) == 0)
        return &statsExtension;
    return nullptr;
}

void onMainThread (const clap_plugin_t* p)
{
    auto* s = self (p);
    s->stats.callbacks++;
    if (! s->onMain())
        s->stats.callbacksOffMainThread++;
}

// --- Factory and entry.

std::uint32_t factoryCount (const clap_plugin_factory_t*) { return 1; }
const clap_plugin_descriptor_t* factoryDescriptor (const clap_plugin_factory_t*, std::uint32_t index)
{
    return index == 0 ? &descriptor : nullptr;
}
const clap_plugin_t* factoryCreate (const clap_plugin_factory_t*, const clap_host_t* host, const char* id)
{
    if (! clap_version_is_compatible (host->clap_version) || std::strcmp (id, descriptor.id) != 0)
        return nullptr;
    auto* s = new Synth;
    s->host = host;
    s->plugin = { &descriptor, s, init, destroy, activate, deactivate, startProcessing, stopProcessing,
                  reset, process, getExtension, onMainThread };
    return &s->plugin;
}
const clap_plugin_factory_t factory = { factoryCount, factoryDescriptor, factoryCreate };

bool entryInit (const char*) { return envString ("LIVEDAW_TEST_CLAP_FAIL") != "entry"; }
void entryDeinit() {}
const void* entryFactory (const char* id) { return std::strcmp (id, CLAP_PLUGIN_FACTORY_ID) == 0 ? &factory : nullptr; }
}

extern "C" CLAP_EXPORT const clap_plugin_entry_t clap_entry = { CLAP_VERSION_INIT, entryInit, entryDeinit, entryFactory };
