# Manual test: phase 13, samples and drum kits

Checks samples (`docs/phase13-samples.md`) on the real machine:
- indexing your own sample folders;
- searching and previewing samples;
- putting a sample on a drum track so it plays on its exact step;
- Claude finding samples and using them.

**No API calls**, except optional steps 17–19 (about three Claude requests, a few cents in all).

**Needs:**
- a build from `docs/tests/phase0-skeleton.md` steps 1–3, with ASIO at 128 samples;
- Python 3.11 set up for the analysis sidecar, as in `docs/tests/phase7-sound-match.md` (the scan uses it);
- a folder of drum samples: any sample pack works, such as a free 909 or 808 kit. Unzip it somewhere such as `Documents\Samples`.

## Automated check first (5 minutes)

In a Developer PowerShell, from the repo folder:

```
build\src\Release\livedaw_tests.exe "[samples]"
```

Expect **All tests passed**.

## Steps

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start `Live DAW.exe`. | The version line says "phase 13: samples". | |
| 2 | **Open...** → `songs/example.json`, then **Save As...** a copy, e.g. `Documents\Live DAW\sample test.json`. | Saved. (Samples are copied next to the song, so the song has to be saved first.) | |
| 3 | Click **Samples...**. | The sample browser opens: "No sample folders yet: Add folder..., then Scan." | |
| 4 | **Add folder...** → your sample folder, then **Scan**. | The button reads "Scanning..." and then a count, such as "Indexed 412 samples (3 skipped)". A big pack takes a minute or two the first time. | |
| 5 | Press **Scan** again. | Much faster: unchanged files aren't analysed twice. | |
| 6 | Type `kick` in the search box. | Kicks are listed, each with its role, "one-shot", and its folder. | |
| 7 | Choose **Loops** in the second drop-down, clear the search box, choose role **drums**. | Drum loops are listed, most with a tempo (e.g. "124 BPM"). Check a few against the tempo in their file names. | |
| 8 | Click a sample in the list. | You hear it once, through the main output, at a moderate level. Click another: the first stops. | |
| 9 | Press **PANIC** while a long sample previews. | It stops at once. Unmute after. | |
| 10 | Choose a kick, pick **Kick** in the track drop-down, click **Use on track**. | Under the Kick track's name, the sample's name appears in small text. In the song's folder there is now a `samples` folder holding a copy of the file. | |
| 11 | Press **Play**. | The kick is your sample, **exactly on the beat** with the hats and the synth: no flam, no drift after a minute. | |
| 12 | Right-click the **Snare** track's name → **Browse samples...**. | The browser opens with the role set to snare and Snare chosen as the track. Double-click a snare: it's on the track at once. | |
| 13 | Turn on all 16 steps of a track with a long sample (a crash or open hat). | Each hit cuts the one before cleanly, with no click. | |
| 14 | **Undo** twice. | The snare, then the kick, go back to their built-in sounds. **Redo** brings them back. | |
| 15 | **Save**, close the app, and reopen the song. | Both samples are still on their tracks and play. Move or rename your sample folder: the song still plays, because it uses its own copies. | |
| 16 | Right-click **Kick** → **Built-in kick**. | Back to the built-in kick sound. | |
| 17 | *(optional, API call)* In the Claude panel: "find me a dusty 808 kick and put it on the kick track". | The panel shows "Search samples: ...", then "N found.", then the kick track changes. The sample's name appears under the Kick track, and it's copied into `samples`. | |
| 18 | *(optional, API call)* "Use the file C:\Windows\Media\chord.wav on the snare." | Claude says it can't: only samples from the index can be used. The song doesn't change. | |
| 19 | *(optional, API call)* Click **Undo** in the panel, or press Ctrl+Z. | The kick from step 17 goes back to what it was. | |

## What to send back

- the sample pack you used, how many samples were indexed and skipped, and how long the first scan took;
- any role or loop tempo that was clearly wrong in steps 6–7, with the file name;
- whether step 11 was exactly in time;
- the step number and what happened for anything that didn't match.
