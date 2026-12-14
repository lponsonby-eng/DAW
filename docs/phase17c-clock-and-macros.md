# Phase 17c design: MIDI clock out and performance macros

Part of `docs/roadmap.md`, phase 17 (the stage), after 17a (the setlist) and 17b (the cue output and recording). Designed and built without a go-ahead step, as agreed on 2026-12-13.

## What a musician gets

**MIDI clock out.** Lights, a drum machine, a looper or a hardware synth's arpeggiator can follow the song's tempo:
- **Clock: off** (performance row) chooses a MIDI output; the choice is remembered.
- 24 clocks per beat at the song's tempo, all the time the app runs, so connected gear locks to the tempo before the song starts; **Start** on bar 1's downbeat (after the count-in, if there is one) and **Stop** when the song stops.
- The clock is delayed by the audio interface's output latency, so the lights flash with what the audience hears, not a few milliseconds before it.

**Performance macros,** held effects for builds and breaks, on screen and on controller buttons:
- **Repeat (hold):** the classic stutter. While held, the last 1/8 note (or 1/4, 1/16, 1/32: right-click to choose) loops in time, starting on the next 1/8 (or chosen) line; let go and the song is back where it would have been, because it carried on underneath. Seams are smoothed (2 ms), so it never clicks.
- **Throw (hold):** an echo throw. While held, the whole mix goes into the delay at full; let go and the echoes ring out in time and die away by themselves. Works even when no track sends to the delay.
- Both are held from a controller button too: **Learn MIDI... → Beat repeat (hold)** or **Echo throw (hold)**. Like PANIC, they act on the MIDI thread the moment the button moves, not when the screen catches up.
- PANIC ends both.

The **Filter** knob moves to the same performance row, with Repeat, Throw and Clock beside it.

## Choices

- **Repeat loops what just played,** not what's about to: pressing it repeats the last 1/8 at once (on the next line), which is what a performer expects when they hit it on the beat.
- **Macros aren't recorded in the song or the undo history:** they're performance gestures, like the filter knob.
- **Clock only, no song position pointer:** Start always means "from the top", which is what lights and drum machines need for a song started from its first section.

## Real-time safety

- The clock: the audio thread finds each clock's exact sample, stamps it with a time and puts it in a lock-free queue; a sender thread sends each one when it's due. The audio thread never touches MIDI.
- Repeat: a history buffer of 2 seconds of the mix, allocated when audio starts; reading and writing it is arithmetic. Throw: one more input to the delay that's already there.
- Held flags are atomics, read once per block.

## Where it lives

- `src/engine`: the clock's timing, repeat and throw.
- `src/sync/ClockSender`: the sender thread (pure C++, tested with a fake output).
- `src/controllers`: `beat-repeat` and `echo-throw` as held actions on the MIDI thread.
- `src/app`: the performance row, Clock menu, MIDI output.

## Tests

- Clock: exactly every 1000 samples at 120 BPM and 48 kHz, playing and stopped; Start on bar 1's first sample, after a count-in too; Stop on stop; nothing when off; the sender sends in order, on time, with the latency added.
- Repeat: starts on the grid line, loops the slice exactly, the song afterwards exactly as without it; nothing while stopped; seams without jumps.
- Throw: echoes at the delay time after the throw, none without it; tails end.
- PANIC ends both; held actions on the MIDI thread on press and release; the real-time harness.
- Manual script `docs/tests/phase17c-clock-and-macros.md`.

## Steps (one commit each)

1. The engine: clock timing, repeat and throw; the sender; tests.
2. Controllers: the held actions.
3. The app: the performance row, the Clock menu.
4. The manual script, docs and version line.

## As built

- **The performance row** sits under the song buttons: Filter, **Repeat 1/8** (the length is in its name; right-click to change, remembered in the settings), **Throw**, **Clock: off**. Both macro buttons light orange while held, from the screen or a controller.
- **Clock timing:** the engine smooths each block's time against the audio clock (callbacks wobble, the sample count doesn't) and never sends out of order. On Windows the sender asks for 1 ms timers and a time-critical thread while it runs.
- **Clock and output latency:** the delay is the interface's output latency plus one buffer, updated as the device changes.
- **The song buttons' row** had grown wider than the column, which had pushed **Samples...** and **Recreate...** out of sight since phases 13 and 14; it's re-laid out to fit, with the performance row below it.
- **Checked in the app** with a virtual JACK device: holding Repeat while playing (it lit and stuttered), and the Clock menu (this container has no MIDI outputs, so the sending is covered by the tests).
