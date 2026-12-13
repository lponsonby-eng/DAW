# Manual test: phase 16b, several synth tracks

Checks several synth tracks (`docs/phase16b-synths.md`) on the real machine:
- each synth track playing its own copy of Surge XT with its own sound;
- the keys playing the selected synth track (the KEYS badge), and recording into it;
- one copy crashing while the others keep playing.

**No API calls**, except optional step 15 (one Claude request, a cent or two).

**Needs:** a build from `docs/tests/phase0-skeleton.md` steps 1–3 with ASIO at 128 samples; Surge XT loaded with **Load plugin...** as in `docs/tests/phase2-plugin-host.md` (CLAP or VST3); the sound library set up as in `docs/tests/phase7-sound-match.md` (for step 6); the MPK mini Plus.

## Automated check first (2 minutes)

In a Developer PowerShell, from the repo folder:

```
build\src\Release\livedaw_tests.exe "[synths]"
```

Expect **All tests passed** (one of them starts two real plugin host processes).

## Steps

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start `Live DAW.exe`. | The version line says "phase 16b: several synths". | |
| 2 | **Open...** → `songs/example.json`. | There are two synth tracks: **Synth riff** and **Chords** (scroll the track list). Synth riff has an orange **KEYS** badge under its name. The status panel lists "Copy 2 (Chords): starting..." and then "running". In Task Manager there are now two Live DAW plugin host processes. | |
| 3 | Launch **Chorus** and press **Play**. | The riff plays as before, and held chords (A minor, F, C, G) play under it, both from Surge, both exactly in time with the drums. Both use Surge's default sound for now. | |
| 4 | Mute **Chords**, then unmute it; then mute **Synth riff** and unmute it. | Each mutes only its own part, with no hanging notes. | |
| 5 | Play a few notes on the MPK keys. | You hear them with the riff's sound (the KEYS track). | |
| 6 | Click **Chords**' name. Then **Match a sound...** with any pad or chord audio file you have, and pick a match. | The KEYS badge moves to Chords. The match menu says "For Chords". The chords change to the chosen sound; the riff keeps its sound. The keys now play the chords' sound. The status panel's "Copy 2" line names the preset. | |
| 7 | Click **Synth riff**' name and match a bass or lead sound for it. | The riff gets that sound; the chords keep theirs. | |
| 8 | Press **Undo** twice. | Each undo puts one track's sound back, the other unchanged. Redo both. | |
| 9 | With **Chords** selected (KEYS), press **Record**, play a few notes on the keys over a few bars, then **Record** again. | The notes appear in the Chords row, not in the riff. One **Undo** takes the take out. | |
| 10 | Click **Add synth track** twice. | "Synth 3" and "Synth 4" appear, each opening its note editor, each starting its own host ("Copy 3", "Copy 4" in the status panel). **Add synth track** is now greyed out. Add a few notes to each; they play with Surge's default sound. | |
| 11 | Watch the load in the status panel with all four synth tracks playing for 5 minutes. | No clicks or dropouts; **Engine overruns** stays 0. Note the **peak** load. | |
| 12 | Select Synth 3 (click its name) and press **Kill host (test)**. | Only Synth 3 goes quiet, for under 2 seconds, then comes back by itself; the riff, chords and drums never stop. "Copy 3" shows 1 restart. | |
| 13 | Press **Undo** until Synth 3 and Synth 4 are gone. | "Copy 3" and "Copy 4" disappear from the status panel and their host processes end (Task Manager). | |
| 14 | **Save As...** a copy, close the app, reopen it and open the copy. | Both synth tracks and both sounds come back. In a text editor the file has `"version": 6`, the riff's sound under `"synth"` and the chords' under the Chords track's `"preset"`. | |
| 15 | *(Optional, one Claude request.)* In the Claude panel type: `add a lead synth that plays a simple 2 bar melody over the chorus`. | Claude adds a third synth track with notes in the chorus; it plays with Surge's default sound. One **Undo** removes it. | |

## What to send back

The step numbers that didn't match, what you heard instead, and the peak load from step 11.
