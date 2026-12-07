# Analysis sidecar

Python 3.11. Offline analysis for the live DAW; never runs in the live audio path. The Claude panel's API calls go through a separate sidecar, [`/sidecar`](../sidecar).

## sound-match

Prototype: render Surge XT presets, embed them, and find the presets closest to an audio clip. Runs offline only, never in the live audio path.

**Status:** steps 1 and 2 of 4 done: rendering presets headlessly, and the 50-preset set. Features, matching and evaluation are phase 7 (`docs/phase7-sound-match.md`).

### Setup

```bash
./setup.sh
```

This fetches Surge XT at a pinned commit into `vendor/surge` (for its factory presets) and compiles **surgepy**, Surge's own Python bindings, into `.venv`. It needs git, cmake, a C++17 compiler and Python 3.11 (set `PYTHON=` to point at a different 3.11 interpreter), and takes about 10–20 minutes.

Surge XT is GPL-3. Using it as a local tool is fine; shipping it inside the DAW would require the DAW to be GPL-compatible.

### Render presets

```bash
.venv/bin/python -m sound_match.render --out renders/test "Basses/Bass 1.fxp" "Pads/Alias Pornography.fxp"
```

Patch paths are relative to Surge's `patches_factory` folder (override with `--patches`). For each preset and each of C2, C3, C4 and C5, it:

1. creates a fresh Surge instance (so reverb tails never leak between renders) and loads the patch,
2. plays a velocity-100 note for 1 s, releases it and renders 1.5 s of tail at 48 kHz,
3. trims silence and normalises to −20 dBFS RMS (never past −1 dBFS peak),
4. writes a WAV and measures the pitch you actually hear with pYIN.

`manifest.json` lists every render with its loudness before normalisation and its **sounding note**. That often differs from the note played, because many presets are transposed (`Basses/Bass 1` sits an octave down, `Leads/Acidofil` two).

Rendering takes about 15 ms per note; the pitch measurement takes about 0.4 s.

### Render the 50-preset set (step 2)

```bash
.venv/bin/python -m sound_match.build_set --out renders/set50
```

Picks 50 presets by the category quotas in `presets.py` and plays each one so it **sounds** at C2, C3, C4 and C5: a preset whose scene is set an octave down is played an octave up. A preset is skipped for the next one in its category if a render is silent, shorter than 0.3 s, or (outside FX and Percussion) has no clear pitch. `manifest.json` lists the set, each preset's transposition, the skips and why, and pitch warnings: presets that sound off the expected note by more than a semitone (e.g. `Keys/Artificial 2` sounds a fifth down). Takes about 5 minutes.

On Surge 1.4.HEAD.5bc43b6 all 50 first picks passed; three have pitch warnings.

### Build the library (step 3)

```bash
.venv/bin/python -m sound_match.library renders/set50/manifest.json
```

Computes 56 features per render (`features.py`: spectral shape and spread, brightness relative to the pitch, noise, envelope, movement, stereo width) and writes `/library/surge-xt-factory.json`: the presets, each render's sounding note and features, and the library's mean and spread per feature, so a query is standardised the same way. The file is committed, so matching needs only numpy and librosa, not Surge. Loading is strict, and every error names its field. About 10 seconds for 200 renders.

### Match and evaluate (step 4)

```python
from sound_match.library import load, DEFAULT_OUT
from sound_match.match import Matcher
from sound_match.audio import read_audio

note, matches = Matcher(load(DEFAULT_OUT)).match(*read_audio("bass-loop.wav"))
```

`match.py` finds the longest clear note in the clip (a new note is a dip, then a level jump of 9 dB within 80 ms; at least 0.2 s; up to 2.5 s), measures its pitch, and compares it with each preset's render nearest that pitch. Pitch detection is often an octave out on basses and pads, so the query is also read an octave either side, and each preset takes the closest reading. The score is 50 % at the distance of a typical nearest neighbour in the library, and falls off gently: a held-out render of the right preset scores about 70 %, and a sound from outside the library (the example song's synthesised bass loop) about 10 %. About 0.2 s per clip.

```bash
.venv/bin/python -m sound_match.evaluate --tune   # tune group weights on the dev set (F#3)
.venv/bin/python -m sound_match.evaluate          # the test set: D3, A3, E4
```

Every library preset is rendered again at pitches the library doesn't have, and matched as a query, clean and damaged. Group weights were tuned on F#3 only. The results below are from the held-out D3, A3 and E4 (150 queries per row), run once, on Surge 1.4.HEAD.5bc43b6 and feature version 2:

| Query | Top 1 | Top 5 |
| --- | --- | --- |
| clean | 89% | 99% |
| 10 dB quieter | 89% | 99% |
| noise at 20 dB SNR | 23% | 44% |
| small room (RT60 0.4 s, 6 dB under the dry sound) | 52% | 81% |
| 6 kHz low-pass | 76% | 98% |
| cut to 1 s | 86% | 97% |

Chance is 2 % top 1 and 10 % top 5; the target was top 5 ≥ 80 % on clean queries.

What this says, and what it doesn't:
- **Clean stems match well,** at pitches the library doesn't have, and when dull or short.
- **Broadband noise breaks it** (44 % top 5). White noise at 20 dB below the sound fills the spectrum, and the noise, spread and contrast features read the hiss rather than the synth. Flooring the spectrum 50 dB under its peak (feature version 2) didn't fix this. Use a clean stem, not a noisy recording.
- **Reverb hurts,** less so: a wet copy loses its decay and gains width.
- **The query is a rendered preset.** A sound from another synth, or a Surge patch that was edited, will score lower, and no test here measures that. The score in the app is a guide, not a promise.
- **A legato line is one note:** a change of pitch without a dip in level isn't split. The pitch is then the median over both notes.
- Confused pairs (clean): House Organ → Synth Brass 3 and Dreamy Flute → Retro Choir (2 of 3 pitches each). They're sustained, harmonically similar sounds that differ mostly in detail the features average out.

### The analysis sidecar (step 5)

The app runs `python run.py --port N --token-file F [--library L]` from this folder, with the same local-socket protocol as the Claude sidecar (`/sidecar`): it connects to the app, sends the token, and answers requests as newline-delimited JSON.

| Direction | Message |
| --- | --- |
| app → sidecar | `{"type":"request","id":3,"op":"match","file":"C:/…/bass.wav","count":5}` |
| sidecar → app | `{"type":"message","id":3,"message":{"query":{"start":4.2,"seconds":1.8,"soundingNote":45},"matches":[{"id":"Basses/Bass 1.fxp","name":"Bass 1","category":"Basses","score":0.82}]}}` |
| sidecar → app | `{"type":"error","id":3,"kind":"bad-audio","message":"No clear note in this clip: …","retryable":false}` |

Error kinds: `bad-audio` (can't read the clip, or no clear note), `bad-request`, `library` (the library is missing or broken; every request says so), `cancelled`, `internal`. Requests are answered in order; a `cancel` stops one that hasn't finished. The library is loaded once at start, and the first match is made on a test tone straight away so librosa's compiled code is ready before the first real request. It needs only numpy and librosa (`requirements.txt`), not Surge.

### Tests

```bash
.venv/bin/python -m pytest
```

### What step 1 showed

- surgepy renders without a display or sound card, and is fast.
- Some presets are deterministic (same samples every time); others, like most pads, use random detune and phase, so two renders differ sample by sample while sounding the same. The matcher must compare tone, not waveforms, and the evaluation should measure how far two renders of one preset drift apart.
- Pitch detection is reliable on clear tones but can read pads an octave low.
- Presets transposed down two octaves produce sub-audible renders at C2. Step 2 should pick notes per preset so every render sounds in a useful range.
