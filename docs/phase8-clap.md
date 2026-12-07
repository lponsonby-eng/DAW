# Phase 8 design: CLAP plugins in the plugin host

Goal: load a CLAP instrument (for example Surge XT's `.clap`) into the out-of-process plugin host from phase 2, with the same guarantees as VST3: a crash or hang there can't stop the show, presets from sound match (phase 7) load into it, and PANIC silences it.

This finishes decision 2 in `docs/migration-plan.md` ("VST3 and CLAP; CLAP through the official CLAP SDK in the plugin host; VST3 first"). JUCE 9.0.6, which we pin, still hosts VST3, AU, LV2 and LADSPA but not CLAP (checked in its `format_types`), so the plugin host needs its own CLAP loader.

## What changes, and what doesn't

```
App process (unchanged)                    Host process
───────────────────────                    ────────────
PluginSlot ── shared memory ──────────────► HostConnection (unchanged)
watchdog, presets, PANIC                      │
                                              ▼
                                            Renderer
                                              ├─ TestSynth            (built in)
                                              ├─ PluginRenderer       (JUCE: .vst3)
                                              └─ ClapRenderer   NEW   (CLAP SDK: .clap)
```

- **Only the host process learns CLAP.** The shared-memory protocol, watchdog, one-block-behind scheme, preset handshake and PANIC are format-agnostic already: they talk to a `Renderer`. A new `ClapRenderer` implements `prepare`, `render` and `loadPreset`.
- **The app** changes in two small ways: **Load plugin...** accepts `*.clap` as well as `*.vst3` (default folder `C:\Program Files\Common Files\CLAP` on Windows, `~/.clap` on Linux), and the status panel says which format is loaded ("Surge XT (CLAP)").
- **No plugin windows**, as for VST3: editing sounds is out of scope for live use.

## The CLAP SDK

- `free-audio/clap`, **tag 1.2.11**, MIT licence, pinned with `FetchContent` like JUCE. It is C headers only: nothing to build, no licence conflict with AGPLv3.
- Not `clap-helpers`: we need a small host, and writing the dozen callbacks ourselves keeps every allocation and lock in view.

## ClapRenderer

**Loading** (host main thread): open the `.clap` file (`LoadLibraryW` on Windows, `dlopen` on Linux; on Windows a `.clap` is a DLL), call `clap_entry->init(path)`, get the plugin factory, and create the first plugin whose features include `"instrument"` (the only one, if there's just one). Then `init()`, check `audio-ports` for a stereo (or mono) output and `note-ports` for a note input, and `activate(sampleRate, 1, maxBlock)`. Any failure becomes the same "couldn't load" message a broken VST3 gives, via `markFailed`.

**Processing** (real-time thread, inside `render`):
- `start_processing()` on the first block, on that thread, as CLAP requires.
- MIDI from the app becomes CLAP events in a **pre-sized** input event list: `CLAP_EVENT_NOTE_ON/OFF` when the plugin prefers the CLAP note dialect, `CLAP_EVENT_MIDI` when it prefers MIDI. Pitch bend and CCs go as `CLAP_EVENT_MIDI` either way. PANIC's all-notes-off arrives as MIDI today and is sent as both CC 123 and `CLAP_EVENT_NOTE_CHOKE` for every key with a held note, so a plugin that ignores CC 123 still goes quiet.
- The output event list is a no-op sink (we don't record plugin output events).
- Audio buffers are `float` 32-bit, sized in `prepare`. `steady_time` counts samples; transport is `nullptr` (as the VST3 path gives no play head either).
- Nothing in `render` allocates, locks or does I/O, as for every renderer; the real-time-safety harness in tests covers it.

**The host side** (`clap_host_t` and the extensions we offer):

| Extension | What we do |
| --- | --- |
| `thread-check` | answers from a thread id stored at start, so plugins can assert on it |
| `log` | prints to the host's stderr (main thread only; from the audio thread, the message is dropped, since printing could block) |
| `params` | `request_flush` sets a flag; we call `params->flush` from the main thread when not processing |
| `state` | `mark_dirty` is ignored (the app owns the song) |
| `latency`, `tail`, `audio-ports`, `note-ports` | `changed` / `rescan` set a flag; we restart the plugin on the main thread (deactivate, activate) |

`request_callback` sets a flag that the existing 20 ms preset timer turns into `on_main_thread()`. `request_restart` is handled the same way. Everything the plugin asks for from the audio thread is an atomic flag, read on the main thread.

**Presets**: CLAP's `state` extension takes a byte stream. Surge XT's CLAP takes the same patch data that its `.fxp` holds after the 60-byte header, so `loadPreset` reads the `.fxp` with the existing `presets::surgeFxpChunk` and hands the chunk to `state->load` through an in-memory `clap_istream`. An empty path loads the state saved straight after `activate`, as for VST3. Loading state happens on the main thread, which CLAP allows while processing.

**Shutting down**: `stop_processing` on the audio thread, then `deactivate`, `destroy`, `clap_entry->deinit` and unload on the main thread, in that order.

## Testing

- **A test CLAP plugin** in `src/tests/clap-test-synth/`: a few hundred lines of C++ against the CLAP headers, built only for tests. It plays a sine per held note, keeps its waveform (`sine`/`square`) in its state, and has test switches (environment variables) to crash, hang, or ask for a restart, a callback or a flush from the audio thread. This lets the host be tested on Linux here and on Windows in CI, without Surge.
- **Unit and process tests** (Catch2):
  - load the test plugin, play a note, get a sine at the right pitch; the note off stops it;
  - both note dialects: the plugin says it prefers MIDI, and then CLAP notes;
  - PANIC silences a held note within one block;
  - state: load `wave=square`, hear a square; an empty path returns to the sine; a host restart (kill) comes back with the square;
  - a plugin crash and a plugin hang are recovered by the watchdog, as for VST3;
  - a plugin's requests from the audio thread (restart, callback, flush) are served on the main thread, never on the audio thread;
  - a file that isn't a CLAP, a CLAP with no instrument, and a CLAP that fails `init` each give a clear message;
  - `render` under the real-time-safety harness: no allocations.
- **Manual script** `docs/tests/phase8-clap.md` for Windows: load Surge XT's CLAP, play, latency and a 30-minute run at 128 samples (phase 2's criteria, again for CLAP), PANIC from the MPK mini Plus under load, Kill host, a sound-match preset into Surge's CLAP (the CLAP state route, like phase 7 step 4 for VST3), and switching between the VST3 and CLAP of the same plugin.

## As built

- **PANIC**: all notes off becomes a note off for every held key, and all sound off a choke for every held key plus a choke with CLAP's wildcard key (-1) on that channel, so notes still in their release are cut too. A MIDI-dialect plugin gets MIDI note offs for its held keys as well as the CCs.
- **Parameter flush**: while the plugin is processing, `process()` itself flushes, so `idle()` calls `params->flush` only when it isn't.
- **Presets**: a file that isn't a Surge `.fxp` is passed as it is, as a state the plugin saved. The test CLAP synth's state is the text `wave=square`.
- **Messages** a plugin logs reach stderr only from the main thread, and only warnings and worse.
- **The allocation check** sees allocations inside a plugin on Linux, where the plugin shares the test program's allocator; on Windows a plugin DLL has its own, so that one test is skipped there. The host's own `render()` is checked on both.
- **The status panel** names the plugin and its format: "Surge XT (CLAP)", "Surge XT (VST3)".

## Steps (one commit each)

1. Pin the CLAP SDK; build the test CLAP plugin and a test that loads it directly (no host process yet).
2. `ClapRenderer`: load, activate, render notes in both dialects; host callbacks on the main thread.
3. Presets through the CLAP state extension; restore after restart.
4. The plugin host picks `ClapRenderer` for `.clap` files; crash, hang and error tests across the process boundary.
5. The app: `.clap` in **Load plugin...**, the format in the status panel; version line "phase 8: CLAP"; manual script; plan marked built.

## Out of scope

- Plugin windows (VST3 or CLAP).
- CLAP effects, multiple plugins per host, note expressions (MPE), parameter automation from the song, and CLAP's `thread-pool` extension (plugins fall back to their own threads).
- Plugin scanning: you still choose the plugin file.
