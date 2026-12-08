# Manual test: phase 10, recording notes from the keys

Checks recording (`docs/phase10-note-recording.md`) on the real machine:
- recording a part from the MPK keys over the drums, with and without the count-in;
- that it plays back in time;
- one undo per take;
- the MPK's Rec button;
- PANIC mid-take.

**No API calls.**

**Needs:**
- a build from `docs/tests/phase0-skeleton.md` steps 1–3, with ASIO at 128 samples;
- Surge XT loaded with **Load plugin...** (or the test synth: its sine is fine for timing);
- the MPK mini Plus plugged in, with its MIDI input enabled in **Audio settings**.

## Automated check first (5 minutes)

In a Developer PowerShell, from the repo folder:

```
build\src\Release\livedaw_tests.exe "[recording]"
```

It checks:
- quantising, lengths, loops, chords and the count-in in the recorder;
- the engine's key stamps and record latency;
- the count-in's clicks and bar 1;
- one undo per take;
- MMC Record reaching the record action;
- the real-time harness.

Expect **All tests passed**.

## Steps

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start `Live DAW.exe`. **New**. | The version line says "phase 10: note recording". A **Record (R)** button is beside Play. | |
| 2 | Click **Record**. | Record turns amber and the status says "Count-in... then recording". A **Synth** row appears. You hear 4 clicks (the first higher), and no drums. Then the drums start, Record turns red, and the status says "Recording take: 0 notes". | |
| 3 | Play a simple one-bar riff on the keys, in time, for two or three passes, e.g. A2 on beats 1 and 3 and C3 on the "and" of 2. | Each note appears in the Synth row when you let go of its key, and the count in the status goes up. From the next pass, Surge also plays them from the pattern, together with your playing. | |
| 4 | Press **R** (or click Record) to end the take. Listen to a few passes. | Record goes back to normal. **The riff plays back in time with the kick**, as you played it, rounded to 16ths. **Undo** reads "Undo: Record take (N notes)". | |
| 5 | Click the Synth row to open the editor. | The notes are on the steps you meant. Hits a little early or late landed on the nearest 16th. Write down any that are a 16th off: ______ | |
| 6 | **Undo** once. | The whole take goes, and the Synth row too (Record added it as part of the take). | |
| 7 | **Redo**. Press **Play**, then press **Record** while it's playing. | No count-in: Record turns red at once. Play a few notes on top: they're **added** to the riff (overdub). End the take with **Stop** (Space). | |
| 8 | Hold a key across the end of the bar, then let go. | The note is cut at the end of the pattern (it doesn't wrap round to step 1). | |
| 9 | **The MPK's Rec button.** With the MIDI monitor visible, press Rec on the MPK. | Recording starts (count-in from stop). The monitor shows what Rec sent: MMC Record or CC ___ . If it shows something else and nothing happens, write it here: ______ (the fix is a line in `controllers/akai-mpk-mini-plus.json`, or **Learn MIDI...** → Record). Press Rec again to end the take. | |
| 10 | Record, play a few notes, then hold a key and **double-tap Stop** on the MPK (PANIC). | Silence within one block, MUTED; the take ends. The notes you'd finished are in the row; the one you were holding isn't. **Undo** takes the take out. | |
| 11 | Tick **Edits wait for the next bar**. Record a few notes. | They still appear at once (they don't wait for the bar), since you've already heard them. | |
| 12 | Open the note editor, click **Clear**. Then **Undo**. | Clear empties the pattern; Undo brings the notes back. | |
| 13 | During a take, press **Undo**. Keep playing. | The pass so far goes; the take carries on recording, and Record stays red. | |
| 14 | Turn the metronome on, set the tempo to 90, and record a 2-bar part: set the editor's **Pattern** to 2 bars first. | Notes in the second bar land in the second half of the pattern, in time at 90 BPM. | |

## What to report

- Steps 4–5: is the recorded riff in time? Are any notes consistently a 16th late or early? If so, the record latency correction (output latency + 2 buffers) needs adjusting. Say which way.
- Step 9: what the MPK's Rec button sends.
- Anything that felt wrong about when recording starts and stops.

## Results

| Date | Interface / driver | Buffer | Riff in time? | Notes a 16th off? | Rec button sends | Tester | Result |
| --- | --- | --- | --- | --- | --- | --- | --- |
| | | | | | | | |
