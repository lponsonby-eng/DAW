# Phase 2 design: out-of-process plugin host

Goal: run one instrument plugin (Surge XT, VST3) in its own process so a crash there can't stop the show, and prove it meets the agreed targets.

## Agreed exit criteria (2026-12-07)

1. **At most one extra buffer of latency.**
2. **30 minutes at 128 samples with no dropouts** caused by the plugin path.
3. **A killed host process recovers in under 2 s**, with only that plugin's slot going quiet meanwhile; the tone, PANIC and the UI keep working.

## Shape

```
App process                                       Host process (one per plugin)
───────────                                       ─────────────────────────────
audio thread ── PluginSlot ──┐                  ┌── processing thread (real-time priority)
  (never waits)              │  shared memory   │     wakes on signal, runs plugin->processBlock
                             ├─ request: MIDI ─►│
                             │◄─ reply: audio ──┤
watchdog thread ─────────────┘  heartbeats       └── main thread: JUCE message loop
  restarts a dead or stuck host                       (plugins need one; plugin windows live here later)
```

### One block behind, never waiting

At audio callback *N* the app's audio thread:

1. Checks whether the host finished block *N−1*. If so, it copies that audio out. If not, it outputs silence for the slot and counts a **late block**; it never waits.
2. If the host is idle, writes block *N*'s request (sample count, MIDI events) and signals the host. If the host is still busy, MIDI is kept and sent with the next request, so no note-off is lost.

That gives exactly one buffer of extra latency (criterion 1) by construction, and the audio thread does only memory copies, atomic loads/stores and one non-blocking signal (`sem_post` on Linux, `SetEvent` on Windows). It runs under the real-time-safety harness in tests like the rest of the engine.

Only one request is in flight at a time, so a single request/reply area per slot is enough.

### Shared memory

One fixed-size block per slot, created by the app: a header (magic, version, sample rate, max block size, sequence counters, both sides' heartbeats, host state), a MIDI area (up to 256 short events per block; SysEx is out of scope) and the stereo output buffer. Sequence counters and heartbeats are lock-free `std::atomic` values, which work across processes. Nothing in it is a pointer.

### Watchdog

A background thread in the app, every 50 ms:

- restarts the host if its process has exited, or its heartbeat hasn't moved for 500 ms (hung);
- on restart: marks the slot offline (the audio thread outputs silence and stops sending), kills what's left, starts a new host on the same shared memory, waits for it to report ready, then puts the slot back online;
- records the recovery time, so criterion 3 is measured, not guessed.

The host exits by itself if the app's heartbeat stops for 2 s, so no orphan processes are left behind.

Not in the spike: restoring the plugin's state after a restart (it comes back with its default sound) and re-sending held notes. Both are small follow-ups once the approach is proven.

### PANIC

PANIC also sends all-notes-off and all-sound-off on all 16 MIDI channels to every slot, as well as the existing mute.

## Testing

**Automated (Linux and Windows CI):** the host has a built-in test instrument (a sine voice per note), so CI tests the whole path without Surge.

- Shared memory and the wake signal work across processes.
- Audio comes back exactly one block late, sample-accurate.
- When the host is late: silence, a late block counted, and MIDI is carried to the next request.
- The audio-thread side does no allocation or locking.
- Killing the host process: the slot goes quiet, the watchdog restarts it in under 2 s, and notes play again.

**Manual (your Windows machine):** `docs/tests/phase2-plugin-host.md`. Surge XT at 128 samples, played from the MPK mini Plus; 30-minute run; kill the host from Task Manager mid-note; read late blocks, restarts and recovery time off the stats panel.

## Commits

1. Shared memory and wake signal, with cross-process tests.
2. `PluginSlot`, the app side, tested against an in-process fake host.
3. The host process, with the built-in test instrument and VST3 loading; integration tests including the kill test; the watchdog.
4. The app: load a plugin, MIDI input, a slot in the engine, stats, a "kill host" button for testing.
5. The manual test script and results.
