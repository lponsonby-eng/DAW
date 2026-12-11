# Manual test: phase 7, sound match

Checks sound match (`docs/phase7-sound-match.md`) end to end: an audio clip goes to the analysis sidecar, the closest Surge XT factory presets come back, choosing one switches Surge XT at the next bar line, and one Undo switches it back. Also: a crashed host keeps the sound, the song file keeps the preset, and failures say what's wrong. **No API calls**: matching runs locally.

**Needs:**
- a build from `docs/tests/phase0-skeleton.md` steps 1–3, the ASIO interface at 128 samples, and `songs/one-loop.json`;
- **Surge XT** installed (its VST3, and its factory patches in `C:\ProgramData\Surge XT\patches_factory`);
- **Python 3.11 with the analysis requirements** (numpy, librosa; not surgepy, which is only for building the library):

```bash
python -m venv analysis\.venv
```

```bash
analysis\.venv\Scripts\python -m pip install -r analysis\requirements.txt
```

Then, with the app closed, point the settings file (`%APPDATA%\Live DAW\Live DAW.settings`) at that Python, with the full path to your checkout: `<VALUE name="analysisPython" val="C:\path\to\DAW\analysis\.venv\Scripts\python.exe"/>`. Without the setting, the app looks for `analysis\.venv` next to itself, then Python on the PATH.

The test clip is `analysis\examples\bass-3-a2.wav`: Surge XT's **Bass 3** played at A2 and E2, pitches the sound library doesn't have.

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start the app. | The version line says "phase 7: sound match". The status panel says "Synth preset: none (the plugin's own sound)" and "Sound match: starts on first use". | |
| 2 | **Load plugin...** → Surge XT's VST3. Hold a key or **Hold: test note**. | Surge XT's default sound (Init Saw). Host: running. | |
| 3 | **Match a sound...** → `analysis\examples\bass-3-a2.wav`. | Within a few seconds (the first match starts the sidecar): a menu headed "bass-3-a2.wav: 1.2 s from 0:00.2, sounding A2". **Bass 3 · Basses** is first, around 85 %, well ahead of the rest (around 30 %). Note the scores: ______ | |
| 4 | With the song stopped, choose **Bass 3**. Play some keys. | Within a moment, "Synth preset: Bass 3". **The keys play Bass 3**, not Init Saw. (If the status says "couldn't load", write down the message: the `.fxp` → VST3 state route is the one part I couldn't test.) | |
| 5 | **Undo**. Play keys. | "Synth preset: none (the plugin's own sound)", and Surge plays Init Saw again. **Redo**: Bass 3 again. | |
| 6 | Open `songs/one-loop.json`. Tick **Edits wait for the next bar**. Press **Play**. Click the bass loop's clip chip → **Find a matching synth sound**. | A menu headed "bass-loop.wav: 0.5 s from 0:00.7, sounding A1". The scores are low, around 10 %: the loop is a synthesised saw, not a Surge preset. | |
| 7 | Hold a key. Choose any preset from the menu (not the one ticked). | "Waiting for the next bar" lists "Synth: …". The sound changes **on the next downbeat**, not before. | |
| 8 | **Undo** (still playing). | The synth goes back to its previous sound. One Undo. | |
| 9 | Choose a preset again and let it land. Press **Kill host (test)**. When the host is back, hold a key. | The host restarts (restarts: 1) and plays **the same preset**, not Init Saw. | |
| 10 | **Save as...** a new song file. Open it in a text editor. | It has `"synth": {"preset": "…/….fxp"}` before `"tracks"`. Open it again in the app: the status shows that preset, and Surge plays it. | |
| 11 | Close the app. In the settings file, set `surgePatchesFolder` to a folder that doesn't exist. Start the app, open the song from step 10. | "Synth preset: … - couldn't load: Can't open …". The song plays as normal. Remove the setting afterwards. | |
| 12 | **Use test synth**, then choose any preset from a match. | "couldn't load: The built-in test synth can't play Surge patches. Load Surge XT…". The test synth keeps playing its sine. | |
| 13 | **Match a sound...** → a WAV of silence, or any file that isn't audio (rename a `.txt` to `.wav`). | A message: "The clip is silent." or "Can't read …". Nothing else changes. | |
| 14 | Close the app. Set `analysisPython` to a path that doesn't exist. Start the app and **Match a sound...** | "The analysis sidecar exited while starting. Is Python 3.11 with analysis/requirements.txt (numpy, librosa) installed? …". Put the setting back. | |
| 15 | Match something, then close the app. | It closes at once; no `python` process is left in Task Manager. | |

## What to report

- Step 3's scores, and whether Bass 3 was first.
- Step 4: did Surge XT really switch to Bass 3? This is the check that the preset reaches Surge through its VST3 state; it can't run in my build environment.
- Step 7: did the change land exactly on the downbeat?
