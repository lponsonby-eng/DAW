# Manual test: phase 18, the session grid

Checks the session grid (`docs/phase18-session-grid.md`) on the real machine: each track launched into another section's part in time, stopped, and put back on the song.

**No API calls.**

**Needs:** a build from `docs/tests/phase0-skeleton.md` steps 1–3 with ASIO at 128 samples. For step 9, Surge XT loaded as in `docs/tests/phase9-synth-tracks.md`.

## Automated check first (1 minute)

In a Developer PowerShell, from the repo folder:

```
build\src\Release\livedaw_tests.exe "[cells]"
```

Expect **All tests passed**.

## Steps

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start `Live DAW.exe`, open `songs/example.json`. | The version line says "phase 18: session grid". Next to **Order...** there's a **Grid...** button. | |
| 2 | Click **Grid...**. | A "Session grid" window: Intro, Verse and Chorus down the left, one column per track, Stop and Song under each column. Cells with something in them show a white dot. | |
| 3 | Press **Play** (Intro plays). | The Intro row and its name turn green. | |
| 4 | Click the **Kick** column's **Chorus** cell. | It flashes amber until Intro starts over (4 bars), then turns green, exactly on the bar line: the chorus kick comes in under the intro's other tracks with no flam or gap. The Kick header turns blue and its **Song** button lights. | |
| 5 | Click the **Snare** column's **Stop**. | At Intro's next start the snare goes silent and its column turns grey. Nothing else changes. | |
| 6 | Click the **Snare** column's **Song**. | At Intro's next start the snare comes back, playing the Intro part. | |
| 7 | Set **Switch at next bar**, then click the **Bass loop** column's **Verse** cell. | The verse bass starts on the very next bar line, from its first bar, in time with the drums. | |
| 8 | Click **Verse** in the grid's left column. | At the next bar line the whole song moves to Verse: every column green on the Verse row, no blue headers. | |
| 9 | With Surge loaded, click the **Synth riff** column's **Chorus** cell while Verse plays. | The chorus riff plays over the verse, its first note exactly on the bar line. | |
| 10 | Launch some cells, then press **Stop** and **Play**. | Every track is back on the song: Play starts the song as written. | |
| 11 | While stopped, click the **Kick** column's **Chorus** cell, then press **Play**. | The chorus kick plays from bar 1. | |
| 12 | Launch cells, then press **PANIC**, then **Unmute** and **Play**. | Silence at once; the grid is reset like Stop. | |
| 13 | Close the grid window and open it again. | It shows what's playing now. | |
| 14 | Leave a pinned cell playing for 5 minutes, with **Follow song order** ticked. | The pinned track keeps its part as the song moves through its sections; no clicks or dropouts (Driver dropouts and Engine overruns stay 0). | |

## Notes

Write down anything that came in late or early, and by how much if you can tell (a flam on the kick is easiest to hear).
