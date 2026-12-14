# Phase 11 design: gig safety

Goal: the things that go wrong at a gig shouldn't become the audience's problem. A loud mistake doesn't reach the PA, an audio interface that drops out comes back by itself, a crash doesn't lose the evening's edits, and PANIC is on both controllers, as the spec requires.

Nothing here is a new musical feature. Each part is small, and each is tested.

## 1. A master limiter (always on)

The last stage of the engine, after the mixer and before the PANIC fade.

- **A ceiling of -1 dBFS** that the output never exceeds, whatever a plugin, a clip or a mixer setting does. Both channels are limited together, so the stereo image doesn't move.
- **Instant attack, 100 ms release, no lookahead.** Lookahead would add latency, which the 128-sample target can't spare. The limiter is a safety net, not a sound: with sensible levels it never acts. When it does act on a sharp peak, the peak is flattened rather than let through.
- **Bad numbers are caught.** A NaN or infinity from a plugin (it happens with buggy plugins) is replaced by silence for that block, and counted. One bad sample would otherwise turn into a full-scale burst or permanent silence.
- **Always on**, with no switch to forget. The status panel shows "Limiter: -3.2 dB now", the most it has reduced since the last reset, and a count of bad blocks.
- On the audio thread: per-sample arithmetic only. No allocation, no locks; the real-time harness covers it.

## 2. When the audio interface drops out

A USB interface knocked loose, a driver hiccup, a power blip to the interface.

- **Noticing**: a watch on the message thread checks every 100 ms that the engine is still getting audio blocks. It sees the interface is gone when blocks stop for 500 ms while a device should be running, or when the driver reports an error or the device disappears from the list.
- **What the app does**: a big red banner, "Audio interface lost: reconnecting...". The transport stops and held notes are released, so nothing hangs when sound comes back. The plugin host keeps running, so Surge needn't restart.
- **Reconnecting**: every second, the app tries to reopen the saved device with the same buffer size. When it opens, the banner changes to "Audio back after 4.2 s" for a few seconds. The app stays stopped until you press Play: restarting mid-song on its own would be a surprise.
- **Plan B**: after 10 s without the interface, the banner adds a **Use another device...** button. It opens Audio settings, for example to switch to the computer's own output to finish the song.
- The decisions (lost, retry, back, plan B) are made by a small `DeviceWatch` class with no JUCE in it, so it can be tested with a fake clock and a fake block counter.

## 3. Autosave and crash recovery

- **Autosave**: 2 s after any change to the song, it is written to the app's settings folder (`%APPDATA%\Live DAW\autosave.json`), with where the song came from. The write happens on a background thread and is atomic: a temporary file, then a rename, so a crash mid-write can't leave a broken file. Your song file itself is only changed when you **Save**, as now.
- **Crash detection**: the app leaves a "running" marker in the settings folder while it runs, and removes it on a clean quit.
- **On the next start**, if the marker is still there and the autosave has changes your saved song doesn't: "Live DAW didn't close properly. Recover the unsaved changes to *Example: four on the floor* from 21:14?" **Recover** opens the autosaved song as unsaved (`*`), so you can still Save or discard it. **Discard** opens the song file as it was saved. Audio clips are found from the original song's folder, so they still play.
- A clean quit with unsaved changes asks as it does now; autosave doesn't change that.

## 4. PANIC on both controllers, and staying awake

- **The second controller** gets a mapping file like the MPK's, with PANIC on a control that can't be hit by accident (a double-tap, as on the MPK). **I need its make and model** to write it.
- **A check for any controller**: when a MIDI controller is connected whose mapping has no PANIC binding, the status panel says so in orange: "No PANIC on *nanoKONTROL2*: use Learn MIDI... → PANIC". This keeps the spec's rule visible even for a controller added later.
- **Staying awake**: while the app runs, Windows is told not to sleep or start the screen saver, so a long break between songs can't put the laptop to sleep mid-gig.

## Tests

- **Limiter**: a +12 dB sine stays under -1 dBFS from its first sample; quiet audio passes unchanged, bit for bit; the release recovers in about 100 ms; stereo is linked; NaN and infinity become silence and are counted; the real-time harness sees no allocation or lock.
- **DeviceWatch**: lost after 500 ms without blocks, not before; a driver error is lost at once; retries once a second; back when blocks flow again; plan B at 10 s; no false alarms while stopped on purpose (in Audio settings, or with no device chosen).
- **Autosave**: written 2 s after the last change, not on every keystroke; atomic (a leftover temporary file is ignored); recovery offered only after a crash with unsaved changes; a recovered song round-trips; relative clip paths resolve from the original folder.
- **Controllers**: the missing-PANIC check; the second controller's mapping loads and has PANIC.
- **Manual script** `docs/tests/phase11-gig-safety.md` for Windows: a hot plugin patch into the limiter, unplugging the interface mid-song, killing the app from Task Manager and recovering, PANIC from the second controller, and the laptop not sleeping during a long pause.

## Steps (one commit each)

1. The master limiter and bad-number guard, with tests.
2. `DeviceWatch` and its tests; the banner, stop and reconnect in the app.
3. Autosave, the crash marker and recovery, with tests.
4. Staying awake, the missing-PANIC check, and the second controller's mapping (once named).
5. Manual script, plan marked built, version line "phase 11: gig safety".

## As built

All four parts are built as designed, with these differences:

- **Quitting with unsaved changes**: the app has never asked to save on quit, so "asks as it does now" wasn't true. Instead, the autosave of unsaved changes is kept on a clean quit too, and the next start offers it: "Live DAW was closed without saving. Recover...". After a crash the wording is "didn't close properly". Saving, or undoing back to the saved song, removes the autosave, so there's nothing to offer then.
- **A device that never opened**: if the saved interface isn't there when the app starts, the red banner shows from the start and the app keeps trying to open it. Plugging it in late picks it up, as after a dropout.
- **The missing-PANIC warning** is a line in the Controllers panel ("WARNING: no PANIC on ..."), in the panel's text colour rather than orange. It also covers a connected controller with no mapping at all.
- **Staying awake**: on Windows the app calls `SetThreadExecutionState` directly. JUCE's own screen-saver switch only works while the app is the front window.
- **Releasing notes on a dropout** is a new `Engine::releaseAll()`: it stops the transport and sends all-notes-off to the plugin, without the PANIC mute, so the keys still play when the sound returns.
- **Built 2026-12-14**: the second controller is the M-Audio Keystation Mini 32. `controllers/m-audio-keystation-mini-32.json` puts PANIC on a double-tap of its modulation button (it has no transport buttons), with a new `none` action so a single press does nothing. Manual script `docs/tests/keystation-mini-32.md`.

Code: `src/engine/Limiter.h`, `src/common/DeviceWatch.*`, `src/commands/Autosave.*`, `src/app/KeepAwake.*`, `hasPanic` in `src/controllers/Mapping.*`. Tests: `LimiterTests`, `DeviceWatchTests`, `AutosaveTests`, the PANIC test in `MappingTests`, and `releaseAll` in `SynthEngineTests`.

## Out of scope

- Switching to a backup interface automatically (plan B is your choice, by hand).
- Redundant playback (a second laptop in sync).
- A configurable limiter (ceiling, release) or a limiter per track.
