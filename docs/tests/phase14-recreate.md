# Manual test: phase 14, take a song apart ("recreate")

Checks Recreate (`docs/phase14-recreate.md`) on the real machine with real songs:
- taking a song apart in the background while the app keeps playing;
- how close the tempo, bar 1, sections, drums and bass come to the original, judged by ear;
- building a playable song from it, with and without audio tracks;
- Claude reading the analysis and building from it.

**No API calls**, except optional steps 16–18 (about three Claude requests, a few cents in all).

**Needs:**
- a build from `docs/tests/phase0-skeleton.md` steps 1–3, with ASIO at 128 samples;
- Python 3.11 set up for the analysis sidecar, as in `docs/tests/phase7-sound-match.md`; run `pip install -r analysis\requirements.txt` again, since this phase adds scipy;
- two or three songs you own as WAV or FLAC files (MP3 works for the analysis, but can't be cut into audio tracks). Best: one steady electronic track (house, techno, pop) and one live-played song, to see the difference.
- optional, for steps 13–15: Demucs for stems, `pip install -r analysis\requirements-stems.txt` into the analysis Python (about 2 GB).

## Automated check first (5 minutes)

In a Developer PowerShell, from the repo folder:

```
build\src\Release\livedaw_tests.exe "[recreate]"
```

Expect **All tests passed**.

## Steps

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start `Live DAW.exe`. | The version line says "phase 14: recreate". | |
| 2 | **Open...** → `songs/example.json` and press **Play**. Leave it playing. | The example song plays. | |
| 3 | Click **Recreate...**, then **Choose song...**, and pick your electronic track. | The button reads "Taking apart..." and the status counts seconds. **The example song keeps playing without a glitch.** | |
| 4 | Wait. | Within about a minute for a 4-minute song: "Took ... apart in N s", and a summary: tempo, key, the song order (e.g. Intro Verse Chorus Verse Chorus Outro) and per part its chords, drums and bass with how sure it is. Write down the time it took. | |
| 5 | Check the tempo against the song's real tempo (if you know it, or tap along). | Within 1 BPM. | |
| 6 | Stop the example. Choose **Synth plays: Bass line, else riff**, **Audio tracks: None**, and click **Build song**. | The song is replaced: sections named as in the summary, the tempo, Kick, Snare, Hi-hat and a Bass synth track. Follow song order is available, and the order matches the summary. | |
| 7 | Load Surge (or **Use test synth**), tick **Follow song order**, press **Play**. | It plays through the parts in the original's order. Judge by ear: does the kick pattern match the original's? The snare? The hats? Is the bass line recognisable? Note what's wrong. | |
| 8 | Press **Undo**. | The example song is back exactly as it was. | |
| 9 | **Save As...** a new song (e.g. `Documents\Live DAW\recreate test.json`). In the Recreate window, choose **Audio tracks: The original, per section**, then **Build song**. | An **Original** audio track appears. In the song's folder, `recreate\<song name>-xxxxxxxx\` holds a WAV per part. | |
| 10 | Play with Follow song order on. Mute and unmute **Original**. | Each section plays its slice of the original, **starting exactly with the section** and in time with your drums. If the drums drift against the original within a section, note which section and how far (a 16th? a beat?). | |
| 11 | Choose the same song again in Recreate. | The analysis comes back at once (it's kept), with the same summary. | |
| 12 | Choose your live-played song. | It works, but expect lower confidences and a less exact grid. Note the tempo it found and whether bar 1 is right. | |
| 13 | *(optional, needs Demucs)* Tick **Split into stems (Demucs)** and choose the electronic song again. | It takes several minutes. The summary says "split into stems", and parts may also have a **riff**. | |
| 14 | *(optional)* **Audio tracks: The stems, per section**, **Synth plays: Riff**, **Build song**. | Drums, Bass, Vocals and Other (stem) tracks, and the Riff on the synth. Solo **Vocals (stem)** over your own drums. | |
| 15 | *(optional)* Without Demucs installed, tick **Split into stems** and choose a song. | It's analysed without stems; the summary says Demucs isn't installed, and the stems box can't be ticked again. | |
| 16 | *(optional, API call)* With an analysis in the window, ask Claude: "what did recreate find?" | Claude summarises the tempo, key and parts; the panel shows "Read the song analysis". | |
| 17 | *(optional, API call)* "Build it with the bass on the synth, and put 909 samples on the drums." | The song is rebuilt (one undo, "Recreate ..."), then samples are searched and set (needs a sample index from phase 13). | |
| 18 | *(optional, API call)* Press Undo until the rebuild is gone. | Back to the song before step 17. | |

## What to send back

- for each song: the tempo found and the real one, whether bar 1 was right, the song order it found against the real one, and the analysis time;
- which drum and bass parts were close and which were wrong (step 7);
- any drift between the Original slices and your drums (step 10);
- the step number and what happened for anything that didn't match.
