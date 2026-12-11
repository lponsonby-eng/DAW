# Manual test: phase 9, synth tracks

Checks synth tracks (`docs/phase9-synth-tracks.md`) on the real machine with Surge XT:
- the one-loop song's riff playing Surge in time with the drums;
- the note editor and next-bar edits;
- the synth track's mixer controls on Surge's sound;
- PANIC from the MPK mini Plus mid-pattern;
- a killed host mid-pattern, with no hung notes.

Steps 9 and 14 ask Claude to change the song: **about four API calls in all** (a few cents). Skip them if you'd rather not.

**Needs:**
- a build from `docs/tests/phase0-skeleton.md` steps 1–3, with ASIO at 128 samples;
- Surge XT (VST3 or CLAP) loaded with **Load plugin...**, as in phase 2 or 8;
- the MPK mini Plus plugged in.

## Automated check first (5 minutes)

In a Developer PowerShell, from the repo folder:

```
build\src\Release\livedaw_tests.exe "[synth]"
```

It checks:
- notes landing on their exact sample at several block sizes;
- 2-bar patterns;
- note-offs at the loop end;
- stop, PANIC, mute, solo and removal leaving no note held;
- edits mid-note, and next-bar edits;
- the mixer on the plugin's audio;
- the real-time harness (no allocations or locks).

Expect **All tests passed**.

## Steps

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start `Live DAW.exe`. | The version line says "phase 9: synth tracks". Surge XT is running in the plugin box. | |
| 2 | **Open...** → `songs/one-loop.json`. | A sixth row, **Synth riff**, shows small orange notes across 2 bars. **Add synth track** is greyed out (a song has at most one). | |
| 3 | **Play**. | Surge plays the riff (Init Saw unless a preset is chosen) **in time with the kick**: the first note of each 2-bar pass lands on the kick, not after it. A faint white band moves across the riff's row. | |
| 4 | Mute the **Bass loop** row so the riff is clear. Listen for a minute. | Steady timing; no notes hang between passes; no clicks. | |
| 5 | Move the **Synth riff** volume slider down and up, then pan it left and right. Click **M**, then **M** again. Then **S** on the Kick. | Surge's sound follows the slider and pan. Muted: silent, and **the MPK keys are silent too** (the keys play through the synth track). Kick solo: only the kick. Unsolo. | |
| 6 | While it plays, play the MPK keys, including the riff's own notes (A2, C3, E3). | The keys play on top of the riff. A key you hold isn't cut when the riff plays the same note. | |
| 7 | Click the riff's row. | The **Synth riff notes** window opens on C2 to B3 (the octave of the riff's lowest note, E2), with the 12 notes and a moving playhead. Click an empty cell: a note appears and is heard next time round. Click a note: it goes. Change **New notes** to 1/4 and add one: it's 4 cells long. **Octave +/-** move the view. | |
| 8 | Tick **Edits wait for the next bar**. Add and remove notes in the editor. Then **Pattern** → **4 bars**, and back to **2 bars**. | Each change is listed under "Waiting for the next bar" and is heard from the next downbeat. 4 bars repeats the riff to fill. **Undo** takes back one click at a time; the labels read like "Synth riff C3 at step 6 removed". | |
| 9 | *(API calls: about 3.)* In the Claude panel: "Replace the synth riff with a driving 1-bar bassline in A minor, lower, around A1." | Claude uses `set_notes`. The row and the open editor show the new notes; they're heard from the next bar. **Undo** brings the riff back in one step. | |
| 10 | Hold a few keys while the riff plays. **Double-tap Stop** on the MPK (PANIC). | Silence within one block, MUTED; nothing hangs. **Unmute**: the riff carries on in time on the next step. | |
| 11 | **Stop** (Space) in the middle of a long note. | The note stops at once; nothing hangs. | |
| 12 | Play. **Kill host (test)** mid-pattern. | The riff stops, and is back in time within 2 s. No note keeps sounding after the restart. | |
| 13 | **Save as...** → `riff-test.json`. **New**. **Open...** → `riff-test.json`. | The riff and your edits are back. The file says `"version": 2` and lists notes like `{ "step": 1, "key": "A2", ... }`. | |
| 14 | *(API calls: 1.)* Ask Claude: "remove the synth riff track". | The row goes, and the editor closes if it's open. **Add synth track** is enabled again. The keys play Surge **at full level** again, outside the song's volume, as before phase 9. **Undo** brings the track back. | |
| 15 | **Add synth track**. | A **Synth** row and an empty editor open. Add a few notes; they play. | |

## What to report

- Step 3: is the riff exactly with the kick, or does it drag or rush? A recording of the output, compared by eye at the first kick, is the best evidence.
- Step 6: anything odd when the keys and the riff play the same note.
- Step 12: any hung note after the host restarts.

## Results

| Date | Interface / driver | Buffer | Riff in time? | Hung notes? | Tester | Result |
| --- | --- | --- | --- | --- | --- | --- |
| | | | | | | |
