# Phase 7 design: sound match

Goal: point at an audio clip (a stem, a loop, a sample from a reference track) and get the Surge XT factory presets that sound closest to it. Pick one, and the synth switches to it at the next bar line; one Undo switches back.

## The pieces

```
 offline, on a dev machine                           live, on the performance machine
 ─────────────────────────                           ────────────────────────────────
 analysis/sound_match                                Live DAW
   render 50 presets (surgepy)                         clip menu: "Find a matching synth sound"
   features per render          ──► /library ──►       │  local socket, background thread
   evaluate                         (committed)        ▼
                                                     analysis sidecar (Python 3.11, numpy + librosa)
                                                       features of the clip, nearest presets
                                                       │
                                                     results ──► SetSynthPreset command (undo, next bar)
                                                       │
                                                     plugin host loads the preset into Surge XT
```

- **Building the library** happens once, offline, with surgepy (Surge's Python bindings, built by `analysis/setup.sh`). The result is a small JSON file in `/library` that is committed, so the performance machine needs no Surge source or build, only numpy and librosa.
- **Matching** runs in the analysis sidecar, a second Python process that uses the same local-socket protocol as the Claude sidecar (phase 6). The app asks it on a background thread and never waits.
- **The result is a command**, `SetSynthPreset`, so it goes through validation, undo and the next-bar queue like every other edit, and is saved with the song.

## 1. Rendering 50 presets (finishing step 2)

- 50 presets in the quotas `presets.py` already sets (8 basses, 8 leads, 7 pads, 7 plucks, 6 polysynths, 5 keys, 3 brass, 2 winds, 2 FX, 2 percussion).
- Step 1 found that transposed presets render too low or too high at fixed notes. Each preset's transposition is read from its scene octave settings, so every render **sounds** at C2, C3, C4 and C5.
- A preset is swapped for the next candidate in its category if a render is silent, shorter than 0.3 s, or (outside FX and percussion) unpitched.
- WAVs stay out of git (about 200 MB); the manifest records what was rendered and why any preset was swapped.

## 2. Features (step 3)

One vector per render, built to compare **tone, not waveforms**. Step 1 showed that pads with random phase never render the same samples twice. Every feature is computed from the clip itself, so a query and a library render are treated alike.

| Group | Features | Catches |
| --- | --- | --- |
| Spectral shape | MFCC 1–20 mean and spread over the held part (MFCC 0, the loudness, is left out) | the overall timbre |
| Brightness | spectral centroid relative to the pitch; spectral rolloff; contrast in 7 bands | dark vs bright, hollow vs full |
| Noise | spectral flatness; how much of the energy is harmonic | clean oscillators vs noise and breath |
| Envelope | attack time, level after 0.5 s against the peak, decay rate | plucks vs pads vs sustained leads |
| Movement | how much the spectrum changes over the note | static vs filter sweeps and LFOs |
| Width | side/mid energy | mono vs wide stereo |

Each feature is standardised over the library, and each group gets the same say, so that 40 MFCC numbers don't drown out the envelope. (Step 4 then tuned the group weights on a dev set; see `analysis/README.md`.) A query is compared with each preset's render closest to its own pitch, and the distance is turned into a 0–100 % match score for the UI. (As built: the query is also read an octave either side, because pitch detection is often an octave out on basses and pads, and the score is 50 % at a typical nearest neighbour's distance, about 70 % for a held-out render of the right preset.)

**The query clip.** A clip may be a loop rather than one held note. The sidecar finds the onsets, takes the longest clear note (at least 0.2 s, so a kick counts), measures its pitch, and uses up to 2.5 s from that note's start. It works best on one synth part on its own: a stem, not a full mix. The results say what was analysed ("1.8 s from 0:04.2, sounding A2"), so a poor match can be explained.

## 3. The library (`/library`)

`library/surge-xt-factory.json`, in the song-file style: a fixed layout, strict loading, and errors that name the field.

```json
{
  "format": "livedaw-sound-library",
  "version": 1,
  "synth": "Surge XT",
  "surgeVersion": "1.4.HEAD.5bc43b6",
  "featureVersion": 1,
  "featureNames": ["mfcc1.mean", "..."],
  "scale": { "mean": [], "std": [] },
  "presets": [
    { "id": "Basses/Bass 1.fxp", "name": "Bass 1", "category": "Basses", "transpose": -12,
      "renders": [ { "playedNote": 48, "soundingNote": 36, "features": [] } ] }
  ]
}
```

A preset's `id` is its path inside Surge's `patches_factory` folder. The app finds that folder at Surge XT's install location (`C:\ProgramData\Surge XT\patches_factory` on Windows), or in the `surgePatchesFolder` setting.

## 4. Evaluation (step 4)

Ran here, with the results written into `analysis/README.md`:

- **Held out:** each preset rendered again at pitches the library doesn't have (D3, A3, E4). Is the source preset first? In the top 5?
- **Robustness:** the same queries with the level 10 dB down, noise at 20 dB SNR, a small room reverb, a dull 6 kHz low-pass (a phone or MP3-ish copy), and cut to 1 s.
- **Chance level** is 2 % top-1 and 10 % top-5. The target is top-5 ≥ 80 % on the clean held-out set. Wherever the results fall short, the README says so.
- Pairs of presets that are confused often are listed: they show what the features miss.

## 5. The analysis sidecar

`python run.py --port N --token-file F --library L` in `analysis/`, with the same handshake and NDJSON framing as the Claude sidecar. The app's `SidecarClient` is generalised to send any request body.

| Direction | Message |
| --- | --- |
| app → sidecar | `{"type":"request","id":3,"op":"match","file":"C:/…/bass.wav","count":5}` |
| sidecar → app | `{"type":"message","id":3,"message":{"query":{"start":4.2,"seconds":1.8,"soundingNote":45},"matches":[{"id":"Basses/Bass 1.fxp","name":"Bass 1","category":"Basses","score":0.82}]}}` |
| sidecar → app | `{"type":"error","id":3,"kind":"bad-audio","message":"No clear note in this clip."}` |

The library is loaded once at start. A match takes well under a second, and nothing is cached on disk.

## 6. The song and the synth

- `Song` gains `synthPreset`: a library id, or empty for whatever the plugin has. The new command is `SetSynthPreset { preset }`, labelled "Synth: Bass 1". It is saved in the song file as an optional `"synth": { "preset": "Basses/Bass 1.fxp" }`; files without it load as before.
- When the present song's preset changes (the command lands, Undo, opening a song), the message thread asks the plugin host to load it. Queued edits land at the bar, so the sound changes at the bar line; Surge loads a patch in well under a bar.
- **Plugin host:** the shared memory gains a preset request (path, sequence number, acknowledgement, error text; protocol version 2). The host's main thread loads it, so the real-time thread doesn't. The app owns the shared memory and it outlives a crashed host, so a restarted host loads the preset already there before it reports ready, and a crash doesn't lose the sound. (As built; the plan was a `--preset` argument, which would also have needed Windows paths quoted on a command line.) An empty path brings back the state the plugin had when it loaded, so undoing to "no preset" really does.
- **Getting a `.fxp` into Surge XT** goes through the VST3 component state, which for Surge is the patch data after the 60-byte `.fxp` header. Surge's source supports this: its own patch loader passes exactly those bytes to `loadRaw`, its `setStateInformation` passes its data to the same `loadRaw`, and it's built with `JUCE_VST3_CAN_REPLACE_VST2=0`, so its VST3 state is the plain processor state. JUCE hosts VST3 state as XML holding the component state in base64, so the host wraps the chunk that way. **I still can't confirm it end to end here:** Surge XT's VST3 can't run in this environment. The manual script checks it on Windows; if it fails, the host reports why and the song is unaffected.
- The built-in test synth gets a two-line preset format (`wave=sine|square`), so CI tests the whole round trip from command to host to sound.

## 7. In the app

- Each audio clip's menu gets **Find a matching synth sound**. There is also **Match a sound...** for any audio file.
- The results appear as a menu: name, category and match score, plus what was analysed. Choosing one sends `SetSynthPreset`.
- The status panel shows the synth's preset and any error from loading it.
- The sidecar starts on first use, like the Claude one. Its Python is the `analysisPython` setting, else `analysis/.venv` next to the app, else the Python found on the PATH. The build copies `analysis/run.py`, `analysis/sound_match` and `/library` next to the app.

## Tests

- **Python:** features on synthetic tones (a saw is brighter than a sine; a pluck's attack is shorter than a pad's); finding a note inside a loop; library validation, where every error names its field; ranking on a small synthetic library; the sidecar protocol; an evaluation smoke test on 3 presets (skipped without surgepy).
- **C++:** `SetSynthPreset` with undo and the song file; the generalised sidecar client; the host loading a test-synth preset over shared memory, and keeping it after a crash; the app's handling of results.
- **Manual** (`docs/tests/phase7-sound-match.md`): install the analysis requirements and Surge XT, match the example bass loop, pick a preset and hear it at the bar line, Undo, kill the host and keep the sound.

## Commits

1. This design.
2. Rendering 50 presets at sounding pitches, with checks and replacements; tests.
3. Features, the library builder, `/library/surge-xt-factory.json`; tests.
4. Matching and the evaluation, with results in the README; tests.
5. The analysis sidecar service; tests; CI.
6. `SetSynthPreset` in the song, the song file and undo; the generalised sidecar client; tests.
7. Plugin host: presets over shared memory, `--preset` on restart, the test-synth format, Surge's `.fxp`; tests.
8. App: Find a matching synth sound, the results menu, the status panel; manual script.
