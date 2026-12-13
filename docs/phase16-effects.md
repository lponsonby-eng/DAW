# Phase 16 design: a fuller sound (effects)

Part of `docs/roadmap.md`. Designed and built without a go-ahead step, as agreed on 2026-12-13.

The roadmap's phase 16 has two halves. This is the first: built-in effects, all inside the engine, real-time safe. The second, more than one synth track (a plugin host process each), is its own phase, 16b, later.

## What a musician gets

- **Reverb and delay sends on every track.** Each track gets a **Reverb** and a **Delay** amount, 0 to 1 (off by default). They feed two shared effects:
  - a **reverb** (a classic Freeverb-style room) with one setting for the song, its **size**;
  - a **tempo-synced delay** whose time is a number of 16ths (3 = a dotted 8th, the classic dance delay), with **feedback**. It follows tempo changes.
- **Sidechain duck.** Each track gets a **Duck** amount, 0 to 1: every kick hit pushes that track down and lets it swell back over a short release (2 16ths by default), the pumping sound dance music is built on. Kicks come from any unmuted drum track playing the built-in kick or a kick sample; the duck starts exactly on the kick's sample, not from listening to the audio, so it can never be late.
- **Master filter.** A **Filter** knob on the main window and on a controller knob: left of centre a low-pass closes down, right of centre a high-pass thins out, centre is off. It's a performance control: it isn't saved in the song, and it's always back at centre when the app starts.
- **Claude** can set a track's sends and duck ("put some delay on the riff", "make the bass pump") and the song's effect settings, through the command schema as always, with undo.

## Where things go in the signal

Per track: the voice → the track's volume and pan → the duck → the main mix, and from after the duck, the two sends. The reverb and delay return into the song's mix, which then goes through the master filter, the master volume, and the limiter, which stays last. The tone and sample preview don't go through the effects.

## Real-time safety

- All effect memory (reverb combs, the delay line, at most 2 seconds long) is allocated in `prepare`, never on the audio thread.
- Every amount is smoothed per sample, so moving a send or the filter never clicks.
- A song with no sends, no duck and the filter at centre produces exactly the same samples as before: the effects are skipped, not just turned down (tested bit for bit).
- PANIC clears the reverb and delay tails at once.

## Files

- Tracks gain optional `"reverb"`, `"delay"` and `"duck"` (0 to 1), written only when not 0.
- The song gains an optional `"effects"`: `{"reverbSize": 0.5, "delaySteps": 3, "delayFeedback": 0.35, "duckSteps": 2}`, written only when not the defaults.
- The file version goes up to 5 only when a song uses any of these; others save exactly as before.

## Where it lives

- `src/commands`: the fields, `UpdateTrack` gaining the three amounts, a `SetEffects` command, the tools.
- `src/engine`: `Reverb.h`, `Delay.h`, `Filter.h` (small, allocation-free DSP), sends and duck in the mixer.
- `src/controllers`: a **Filter** action for a controller knob.
- `src/app`: an **FX** menu per track (three sliders), an **Effects...** window for the song settings, the Filter knob.

## Tests

- Model and file: the fields, defaults not written, version 5 only when used, round trip, commands and undo, tools.
- Engine: the bit-for-bit check with effects off; a delay send of an impulse comes back exactly the delay time later, at the feedback's level after each repeat; the reverb tail is there and decays; the duck is at its deepest right on the kick's sample and recovers by the release; the filter cuts highs (low-pass) and lows (high-pass); PANIC empties the tails; the real-time harness (no allocation, no locks) with everything on.
- Manual script `docs/tests/phase16-effects.md`: listening.

## Steps (one commit each)

1. The model, file format, commands and tools.
2. The engine: reverb, delay, duck and the master filter.
3. The app: FX menu, Effects window, Filter knob, the controller action.
4. The manual script, docs and version line.

## As built

All four steps, as designed, with these differences:

- **Track effects are a menu, not sliders.** Right-click any track's name (drum, audio or synth): **Reverb send**, **Delay send** and **Duck on kick**, each at Off, 10, 25, 50, 75 or 100%. Each choice is one undo and quick to reach on stage. A value Claude set between those shows as a ticked, greyed "(set by Claude)" line. A track using any effect shows its name in blue, and its tooltip lists them.
- **The duck's attack is 2 ms**, not instant: a duck that drops in one sample clicks. So the deepest point is 2 ms after the kick, which the tests check.
- **The effects' tail:** after the last send is turned off, the reverb and delay keep running until their tails are under -80 dB (at least 8 seconds, at most 60), then stop using any CPU.
- **The Filter knob's middle is wide:** within 2% of centre, a controller knob opens the filter fully, so a knob that doesn't sit exactly at 64 doesn't leave a faint filter on.
- **Undo names a drag by where it ended.** Before, a drag of any slider (tempo, a level) was named in the undo history by its first value; now by its last. This applies to every slider, not just the effects.
- **The example song** uses effects: a little reverb on the snare, delay and reverb on the synth riff, and the bass ducking on the kick. It's now saved as version 5.
- Checked in the app in a virtual display: the track menu, the Effects window (a drag is one undo) and the Filter knob. Not heard: there's no audio device in the build machine, so the manual script is the listening test.

