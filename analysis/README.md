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

### Tests

```bash
.venv/bin/python -m pytest
```

### What step 1 showed

- surgepy renders without a display or sound card, and is fast.
- Some presets are deterministic (same samples every time); others, like most pads, use random detune and phase, so two renders differ sample by sample while sounding the same. The matcher must compare tone, not waveforms, and the evaluation should measure how far two renders of one preset drift apart.
- Pitch detection is reliable on clear tones but can read pads an octave low.
- Presets transposed down two octaves produce sub-audible renders at C2. Step 2 should pick notes per preset so every render sounds in a useful range.
