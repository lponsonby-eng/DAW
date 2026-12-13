# Phase 14 design: take a song apart ("recreate")

Part of `docs/roadmap.md`. Designed and built without a go-ahead step, as agreed on 2026-12-13.

## What a musician gets

- **Recreate...** (a new button) → choose an audio file of a song you own (WAV, AIFF, FLAC, or MP3 where the machine can decode it). The analysis sidecar takes it apart in the background, usually in under a minute for a 4-minute song, while the app carries on playing.
- **What it finds**, shown in the Recreate window:
  - the **tempo** and where **bar 1** starts (4/4 assumed);
  - the **key**, and a **chord per bar**;
  - the **sections**: where the song changes, grouped by which parts sound alike (so the second chorus is "Chorus" again), and named Intro, Verse, Chorus, Break or Outro by a simple guess;
  - per section, a **drum pattern** (kick, snare, hat on the 16th grid), a **bass line** and, when stems are available, the **main riff**, as notes.
- **Build song** turns it into a song you can play live: one section per distinct part (at most 16 bars each; longer parts are split), the song order the original follows, its tempo, the drum patterns on kick, snare and hat tracks, and the bass line or the riff on the synth track. Your choices in the window decide which parts go in. **One undo** takes the whole build back.
- **The original as audio, optional:** each section can also get the original recording's matching slice on an audio track ("Original"), to play along with or to compare against while you rebuild it. With stems, the slices are split into Drums, Bass, Vocals and Other tracks instead, so you can keep the real vocal over your own drums.
- **Stems are optional.** Splitting a song into stems needs Demucs, a large download (PyTorch, about 2 GB) that runs on the machine, offline. Without it everything else works: drums are found from frequency bands of the mix, the bass from the low end, and the riff isn't offered.
- **Claude works on the result:** it can read the analysis (`get_song_analysis`) and build the song from it (`build_from_analysis`, with the same choices as the window), then go on with its usual tools: find samples close to the original's drums (phase 13), choose a synth sound (phase 7), tidy a pattern. Ask "recreate this as a starting point, with 909 drums and the bass on the synth".

## What it isn't

- It's a **starting point**, not a copy: drum and note transcription from a mixed recording is approximate. The window shows a confidence for each part, and the manual script asks you to judge it by ear.
- Only for songs you have the right to use. Nothing is uploaded: all analysis runs on the machine.
- One time signature (4/4) and one tempo per song, like the rest of the app.

## How the analysis works (`analysis/recreate`, Python, librosa)

1. **Grid:** librosa's beat tracker gives the tempo and beats. Bar 1 is the beat phase (of 4) with the most low-band onset energy, since kicks usually mark downbeats. Each beat is split into four 16ths between its own beat times, so a slightly drifting live tempo still lines up.
2. **Key and chords:** the Krumhansl key profile over the whole song's chroma; per bar, the best-matching major or minor triad ("N" when nothing fits).
3. **Sections:** bar-level features (chroma, timbre, loudness), a self-similarity novelty curve, boundaries only on 4-bar lines, each section 4 to 16 bars. Sections are grouped when their features are close and their lengths match. Names: an unrepeated opening is the Intro, an unrepeated end the Outro, the loudest repeated group the Chorus, the most common other group the Verse, the rest Break.
4. **Drums:** onsets in three bands (kick below 150 Hz, snare 150 Hz to 2.5 kHz, hat above 6 kHz) of the percussive part (or the drum stem), each snapped to the nearest 16th. For each section group, every bar votes; a step is on when it's hit in at least half of the bars. The pattern is 1, 2 or 4 bars: the shortest that fits nearly as well as 4.
5. **Bass and riff:** pitch tracking (pyin) on the low end (or the bass stem; the riff from the "other" stem), each 16th given the median pitch of its voiced frames, equal neighbours merged into notes. The pattern is the 1, 2 or 4 bars that repeat most in the group.
6. **Stems (optional):** Demucs `htdemucs`, if installed, splits drums, bass, vocals and other before steps 4 and 5.
7. **Slices:** for one occurrence of each section group, the original (or each stem) is cut from its first downbeat for exactly the section's bars and written as a WAV.

Results go to a folder in the app's settings (`analyses/<name>-<hash>/`): `analysis.json` and the slices. A second Recreate of the same file reuses it.

## Where it lives

- `analysis/recreate`: the analysis; an op `recreate` on the analysis sidecar, also runnable from the command line (`python -m recreate.analyse song.wav --out folder`).
- `src/recreate` (pure C++, no JUCE): reading `analysis.json`, and building a song from it with given choices.
- `src/commands`: a `ReplaceSong` command (the build is one edit, one undo).
- `src/claude`: tools the app plans itself (`build_from_analysis` needs the analysis, which only the app has), answered through the command schema like any edit.
- `src/app`: the Recreate window, running the analysis, copying slices into the song's folder.

## Choices

- **The build replaces the current song** as one undoable edit, rather than opening a new song, so it's one click to try and one undo to go back. Save As keeps it.
- **Sections repeat by group:** the song gets one section per distinct part and a song order that repeats them, matching how sections work live.
- **Bass on the synth by default**, the riff when there's no bass line: there's one synth track until phase 16.
- **Audio slices need a saved song**, because they're copied next to it.
- **Demucs isn't installed by default** (2 GB); `pip install -r analysis/requirements-stems.txt` adds it.

## Tests

- Python: a synthesized song (known tempo, kick/snare/hat pattern, bass notes, an A-B-A structure, a known key) analysed end to end: tempo within 1 BPM, bar 1 in the right place, the drum patterns and bass notes found, sections A, B, A of the right lengths, the key; plus the sidecar op and its errors.
- C++: reading analysis files (good, missing fields, bad values), building songs (sections, order, splitting long sections, patterns, notes, audio clips, choices), the `ReplaceSong` command and undo, the Claude tools with a scripted Claude.
- Manual script `docs/tests/phase14-recreate.md` with a real song.

## Steps (one commit each)

1. The analysis in Python, its tests and the sidecar op.
2. Reading the analysis and building songs in C++; `ReplaceSong`.
3. The Recreate window in the app.
4. Claude's tools, the manual script, docs and version line.

## As built

Built as designed, with these differences:

- **Bar 1** is chosen from three cues: kicks (low-band hits) on beats 1 and 3, snares on 2 and 4, and where the sound changes most (new sections start on bar lines). The beat tracker's times are straightened into a steady grid when the tempo is steady, and the grid is nudged and stretched (by at most 0.3%) to where the onsets line up best; a drifting live tempo keeps its own beat times.
- **Tempo range:** half and double time are moved into 78–165 BPM. A 70 BPM ballad comes out at 140; halve it by hand if needed.
- **Drums from the mix** use spectral flux in three bands (kick 30–100 Hz, snare 1.5–5 kHz, hat 7–16 kHz). A hit only counts on a clear rise (so a falling 808's tail isn't a second kick), and the snare and hat need a clearer hit where the sound below them also hits.
- **Bass from the mix** is pitch-tracked on the harmonic part below 250 Hz; a held note played again is found from a dip in its level, so a kick on top doesn't split it.
- **Parts of different lengths aren't grouped**: a 4-bar first chorus and the 8-bar later ones become two sections. Sections are grouped only when their lengths match.
- **Stems** come from `pip install -r analysis/requirements-stems.txt` rather than a setup script flag, since the Windows setup doesn't run bash.
- **Claude's build** (`build_from_analysis`) is planned by the app, the only place the analysis lives, and still goes through the command schema as one `ReplaceSong` edit.
