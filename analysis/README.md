# Analysis sidecar

Python 3.11. Offline analysis for the live DAW; never runs in the live audio path. It will also make the Claude API calls for the app's Claude panel (see `docs/migration-plan.md`).

## sound-match

Prototype: render Surge XT presets, embed them, and find the presets closest to an audio clip. Runs offline only, never in the live audio path.

**Status:** step 1 of 4, rendering presets headlessly, works. Embedding, querying and evaluation come next.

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

### Tests

```bash
.venv/bin/python -m pytest
```

### What step 1 showed

- surgepy renders without a display or sound card, and is fast.
- Some presets are deterministic (same samples every time); others, like most pads, use random detune and phase, so two renders differ sample by sample while sounding the same. The matcher must compare tone, not waveforms, and the evaluation should measure how far two renders of one preset drift apart.
- Pitch detection is reliable on clear tones but can read pads an octave low.
- Presets transposed down two octaves produce sub-audible renders at C2. Step 2 should pick notes per preset so every render sounds in a useful range.
