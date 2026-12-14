# Manual test: phase 16, effects

Checks the built-in effects (`docs/phase16-effects.md`) by ear on the real machine:
- reverb and delay sends on tracks, and the song's effect settings;
- the duck: tracks pumping on the kick;
- the master Filter knob, on screen and on a controller;
- PANIC stopping effect tails.

**No API calls**, except optional step 19 (one Claude request, a cent or two).

**Needs:** a build from `docs/tests/phase0-skeleton.md` steps 1–3, with ASIO at 128 samples, and headphones or speakers you can hear detail on. The MPK mini Plus for steps 16–17.

## Automated check first (2 minutes)

In a Developer PowerShell, from the repo folder:

```
build\src\Release\livedaw_tests.exe "[effects]"
```

Expect **All tests passed**.

## Steps

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start `Live DAW.exe`. | The version line says "phase 16: effects" (or a later phase). | |
| 2 | **Open...** → `songs/example.json`. Launch **Chorus** and press **Play**. | The Snare, Bass loop, Synth riff (and, in later builds, Chords) names are blue: they use effects. You hear a short room on the snare, echoes on the synth riff, and the bass dipping on every kick and swelling back. | |
| 3 | Hover over **Synth riff**'s name. | The tooltip ends "effects: reverb delay". | |
| 4 | Right-click **Synth riff**'s name → **Delay send** → **Off**. | The echoes stop; the riff is dry apart from a little reverb. The last echoes die away naturally rather than cutting off. **Undo** shows "Undo: Synth riff delay off". | |
| 5 | Press **Undo**. | The echoes come back. | |
| 6 | Click **Effects...**. Drag **Delay time** to "8th", then "quarter". | The echoes move to the new timing, still exactly in time with the drums, with no click while you drag. Undo shows only one step, named by where you let go. | |
| 7 | Drag **Delay repeats** up to about 80%. | Many more echoes, each quieter than the last. Never runaway, never louder than the riff. Put it back to 35%. | |
| 8 | Drag the tempo slider from 124 to 100 BPM. | The echoes stay locked to the beat as it slows. Put it back to 124. | |
| 9 | Right-click **Snare**'s name → **Reverb send** → **100%**. In **Effects...** drag **Reverb size** to 100% (hall). | A big, long hall on the snare. Drag size down to 0%: a small, tight room. Put it back to 50% and the send to 25%. | |
| 10 | Right-click **Bass loop** → **Duck on kick** → **Off**, then **100%**. | Off: the bass is steady. 100%: the bass nearly vanishes on each kick and swells back over an 8th. | |
| 11 | In **Effects...** drag **Duck time** to "quarter". | The swell back is slower: more pumping. Put it back to "8th". | |
| 12 | Mute the **Kick** track. | The bass stops pumping (a muted kick doesn't duck anything). Unmute. | |
| 13 | Turn the **Filter** knob (the performance row, under the tracks) slowly left. | Its box reads "low-pass" and a percentage; the whole mix gets darker and muffled, with no zipper noise. | |
| 14 | Turn it slowly right, past the middle. | Through "open" in the middle, then "high-pass": the kick and bass thin out until only hats and top are left. Double-click the knob: back to "open" at once, with no click. | |
| 15 | With reverb on the snare and delay on the riff, press **PANIC**. | Instant silence: no reverb or echo tail rings on. **Unmute** and **Play**: the effects work again. | |
| 16 | **Learn MIDI...** → **Filter (knob)**, then turn one of the MPK's knobs. | The MIDI monitor shows the knob bound to "filter". | |
| 17 | Turn that knob. | The on-screen Filter knob follows it, and the monitor reads "filter low-pass ..." / "filter open" / "filter high-pass ...". The knob's middle position opens the filter fully. | |
| 18 | **Save As...** a copy, close the app, reopen it and open the copy. | The sends, duck and effect settings are all back. The Filter knob is at "open": it isn't saved with the song. | |
| 19 | *(Optional, one Claude request.)* In the Claude panel type: `put a dotted 8th delay on the snare and make the hats pump`. | Claude sets a delay send on the Snare (and the delay time to 3 16ths if it wasn't), and a duck on the hat tracks. One **Undo** takes it all out. | |
| 20 | Leave the chorus playing with all the effects on for 10 minutes. | No clicks or dropouts; the status panel's **Engine overruns** stays at 0. Note the **peak** load next to it, compared with phase 1's. | |

## What to send back

The step numbers that didn't match, what you heard instead, and the peak load from step 20.
