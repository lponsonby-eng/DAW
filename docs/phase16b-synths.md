# Phase 16b design: more than one synth track

Part of `docs/roadmap.md` (the second half of phase 16). Designed and built without a go-ahead step, as agreed on 2026-12-13.

Until now a song had at most one synth track, playing the one plugin. A cover usually needs at least a bass and a lead or chords, each with its own sound.

## What a musician gets

- **Up to 4 synth tracks per song.** **Add synth track** stays available until there are 4.
- **Each synth track has its own sound:** its own copy of the plugin, in its own host process, with its own preset. **Match a sound...** and the preset menu set the sound of the selected synth track.
- **The keys play the selected synth track.** Click a synth track's name to select it: its name shows a small **KEYS** badge. The MPK keys play it, through its volume, pan, mute and effects, and **Record** records into it. Opening a track's note editor selects it too. With no synth track, the keys play the first plugin outside the mixer, as before.
- **A crash stays local.** If one synth's plugin crashes, only that track goes quiet while its host restarts; the others keep playing.
- **Claude** can add up to 4 synth tracks and write each one's notes, so "add a lead playing this riff" works alongside the bass. Choosing sounds stays the musician's, as now (Match a sound... and the preset menu).

## Choices

- **One plugin for all synth tracks**, chosen with **Load plugin...** as now (Surge XT is the expected one). Each track picks its own preset. Different plugins per track can come later; it would change the file format again.
- **Host processes start when needed:** the first plugin starts with the app as now; the second to fourth start when a song with that many synth tracks is open, and stop when it no longer has them. Each takes a moment to start (about the plugin's load time); its track is silent until it's ready.
- **Synth tracks play plugin copies in order:** the first synth track (top to bottom) plays copy 1, the second copy 2, and so on. Removing or adding a synth track reloads the presets of the copies after it, which is an edit-time action, not a stage one.
- **The first synth track's sound stays where it always was**, in the song's `"synth"` object, so songs with one synth track save exactly as before and older builds read them. The other synth tracks keep theirs in their own `"preset"`.

## Real-time safety

- The engine has 4 plugin slots, fixed; it's given them before audio starts. Each synth track's notes go to its own slot; each slot's audio, one block late as before, goes through its own track.
- PANIC sends all-sound-off to every slot. A muted or removed synth track releases its held notes as now.
- No allocation, locks or waiting on the audio thread; tested by the real-time harness with 4 synth tracks.

## Files

- A synth track after the first gains an optional `"preset"` (as `"synth"."preset"`), written only when set.
- Version 6 only when a song has more than one synth track; others save as before.

## Where it lives

- `src/commands`: at most 4 synth tracks; `Track::preset`; `SetSynthPreset` gains a track; the tools and prompt allow and describe several.
- `src/engine`: the slots array, per-slot note scheduling and audio, the keys going to the selected slot.
- `src/app`: a slot and a watchdog per copy, started as needed; selecting a synth track; presets per track; the status panel per copy.

## Tests

- Model and file: 4 synth tracks, presets per track, the first one's in `"synth"`, version 6 only when needed, round trip, removing the first synth track moves the next one's sound up; tools.
- Engine: two synth tracks, each pattern's notes reach only its own slot, on its exact step; each slot's audio goes through its own track's volume and mute; the keys reach only the selected slot; PANIC reaches every slot; the real-time harness.
- Plugin host: two hosts at once in the plugin tests (the built-in test synth), one killed while the other keeps playing.
- Manual script `docs/tests/phase16b-synths.md`: bass and lead with different Surge presets, the keys switching between them, killing one host.

## Steps (one commit each)

1. The model, file format, commands, tools and prompt.
2. The engine: 4 slots, notes and audio per synth track, the keys to the selected one.
3. The app: a host per copy, started as needed, selecting a synth track, presets per track.
4. The manual script, an example song with two synths, docs and version line.

## As built

All four steps, as designed, with these details:

- **Selecting a synth track:** a click on its name, opening its note editor, or adding it. With no selection (say the selected track was removed), the first synth track is selected. **Kill host (test)** kills the selected track's host.
- **Recording** records into the selected synth track; with no synth track, Record adds one as before and selects it.
- **New synth tracks** are named "Synth", "Synth 2", and so on.
- **The status panel** keeps the full detail for the first copy and adds one line per other running copy: its track, its state, restarts and preset.
- **The example song** has a second synth track, **Chords**: held A minor, F, C and G chords in the chorus only, with some reverb and a duck on the kick. Opening it starts a second host.
- **Not built:** a different plugin per synth track (all copies play the plugin chosen with Load plugin...).
- Checked in the app in a virtual display with the built-in test synth: adding a synth track starts its host and moves the KEYS badge, a click moves it back, and undo stops the extra host. Not heard (no audio device here); the manual script covers it with Surge.

