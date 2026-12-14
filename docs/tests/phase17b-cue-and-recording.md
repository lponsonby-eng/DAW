# Manual test: phase 17b, the cue output and recording the show

Checks the cue output and the show recording (`docs/phase17b-cue-and-recording.md`) on the real machine:
- the click in your in-ears on outputs 3+4, never on the main outputs;
- a set recorded to a WAV file, across song changes.

**No API calls.**

**Needs:** a build from `docs/tests/phase0-skeleton.md` steps 1–3 with ASIO at 128 samples, on an interface with **at least four outputs** (for steps 2–8; steps 9–15 work on any interface); headphones on outputs 3+4 and speakers or other headphones on 1+2.

## Automated check first (1 minute)

In a Developer PowerShell, from the repo folder:

```
build\src\Release\livedaw_tests.exe "[cue],[recorder]"
```

Expect **All tests passed**.

## Steps

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start `Live DAW.exe`, open `songs/example.json`. | The version line says "phase 17b: cue and recording" (or later). Top right of the controls: **Cue: off**. | |
| 2 | Click **Cue: off**. | A menu lists "Off", "Outputs 3+4" and further pairs; pairs your interface doesn't have are greyed out. | |
| 3 | Choose **Outputs 3+4**. | The button reads **Cue: outputs 3+4**. The status panel says "Cue: outputs 3+4 (click on the cue only)". | |
| 4 | Turn **Metronome** on and press **Play**. | The click is in the headphones on 3+4, with the song at half level. On outputs 1+2 you hear the song and **no click at all**. | |
| 5 | **Cue → Song in the cue → Off**, then **Full**. **Cue → Click in the cue → Loud**, then **Quiet**. | Each changes only the headphones on 3+4; 1+2 never change. | |
| 6 | Stop, then press **Record** (notes) to get a count-in. | The count-in bar's clicks are in the headphones only; 1+2 stay silent until bar 1. Press Record again to end the take. | |
| 7 | Press **PANIC**. | Both pairs go silent at once. **Unmute**. | |
| 8 | **Cue → Off**. | The click comes back on 1+2, as before this phase. | |
| 9 | Close the app and start it again. | The cue setting is as you left it. | |
| 10 | Press **Record show**. | The button turns red and counts up (REC 0:00:01, ...). The panel under the status shows "Show recording on: ... MB, dropped 0". | |
| 11 | Play a few sections; open the next song in a setlist with **Next song** (or **Open...** another song) and play that too. | The recording keeps going across the change. | |
| 12 | Press **Record show** again; right-click it → **Show the recordings folder**. | Explorer opens "Documents\Live DAW recordings" with a file named by date, time and the setlist (or song) title. It plays in any media player: everything you heard on 1+2, without the cue's click, including the song change. | |
| 13 | Start **Record show**, then end the app in Task Manager after 20 seconds. | The file in the recordings folder still plays, up to within a couple of seconds of the end. | |
| 14 | Right-click **Record show → Change the recordings folder...** and choose a USB stick; record 30 seconds; pull the stick out while recording. | "The show recording stopped" explains why; the music keeps playing without a glitch. | |
| 15 | Record for 10 minutes while playing. | **dropped** stays 0, and Engine overruns stays 0. | |
