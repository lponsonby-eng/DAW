# Phase 13 design: samples and drum kits

Part of `docs/roadmap.md`. Designed and built without a go-ahead step, as agreed on 2026-12-13.

## What a musician gets

- **Drum tracks play samples.** Right-click a drum track's name → **Choose sample...** to pick a file, or pick one from the sample browser. **Built-in sound** goes back to the synthesized kick, snare or hat. A track with a sample shows the sample's name under its own.
- **The file is copied into the song's folder** (`samples/`), like audio clips, so a song carries its sounds with it and never depends on an external drive on stage.
- **A sample browser** (the **Samples...** button). Choose your sample folders once, press **Scan**, and every WAV, AIFF and FLAC in them is indexed in the background: length, loudness, one-shot or loop, and for loops the tempo and key. Each sample gets a guessed **role** (kick, snare, clap, hat, cymbal, percussion, drums (full drum loops), bass, chord, lead, vocal, FX) from its name and folder, then its sound. Search by words ("909 open hat"), filter by role, and click a result to **hear it** on the cue (it plays through the master, quietly, not through the song). **Use on track** puts it on a drum track.
- **Claude can search your samples** ("find me a punchier kick", "use a clap instead of the snare") with a `search_samples` tool and put one on a track with `set_drum_sample`, through the command schema as always, with undo.

## Timing and safety

- Samples are decoded, resampled to the device rate and kept in memory by the existing clip loader (`ClipBank`), off the audio thread. The audio thread finds a track's sample by hash and plays it with no allocation.
- A drum hit on a sample retriggers it: the old hit fades out over 64 samples (about 1.3 ms) while the new one starts, so fast hats don't click.
- Until a sample has loaded, or if its file is missing, the track plays its built-in sound, so a song never goes silent because of a missing file. The track row shows "missing" in that case.
- The sample's own level is used as is; the track's volume and pan apply as before. The master limiter catches anything hot.

## Files

- A drum track gains an optional `"sample": "samples/909-kick.wav"`, a path relative to the song file.
- The song file's version only goes up to 4 when a track uses a sample; songs without samples save exactly as before.
- The sample index lives in the app's settings folder (`sample-index.json`), not in the repository: it's about your machine's folders.

## Where it lives

- `src/commands`: `Track::sample`, a `SetDrumSample` command, the `set_drum_sample` tool; file format version 4.
- `src/engine`: a sample voice per drum track (playing from the clip bank, with the retrigger fade).
- `analysis/sample_index`: the indexer (Python, librosa): scans folders, writes the index; a `scan` op on the analysis sidecar, also runnable from the command line.
- `src/samples`: reading the index and searching it (pure C++, no JUCE), used by the browser and by the `search_samples` tool.
- `src/claude`: tools that read rather than change: `search_samples` is answered by the app, not turned into a command, so it can't change the song.
- `src/app`: the sample browser window, the track menu, the cue preview.

## Choices

- **Copy, don't reference:** samples are copied next to the song. Costs disk space, saves a show.
- **Roles come from names first:** sample packs name their files well ("BD", "Kick", "HH_open"), better than any sound-based guess; the sound decides only when the name says nothing.
- **Search runs in the app** over the index, not in the sidecar, so it's instant and works without Python running.
- **One sample per drum track**, no velocity layers or round robin yet.
- **No pitch or length controls** for samples yet.

## Tests

- Song model and file: the sample field, version 4 only when needed, round trip, bad paths refused, the command and tool, undo.
- Engine: a track with a loaded sample plays its samples exactly from the step's sample offset; retrigger fades the old hit; missing sample falls back to the built-in sound; real-time harness (no allocation, no locks).
- Index search: words, roles, one-shot or loop, ranking, an empty or broken index.
- Indexer (Python): synthesized kick, hat and loop files get the right kind, tempo and role; names beat sound; unreadable files are listed as skipped, not fatal.
- Claude: scripted conversations that search and then set a sample; a search changes nothing.
- Manual script `docs/tests/phase13-samples.md`.

## Steps (one commit each)

1. The model, file format, command and tool.
2. The engine: sample voices, loading samples with the clips.
3. The indexer and the C++ index search.
4. The app: track menu, sample browser, preview.
5. Claude's sample tools, the manual script, docs and version line.

## As built

Built as designed, with these differences:

- **A "drums" role** for full drum loops, alongside the single-hit roles, so "drum loop 124" finds them.
- **The index records the indexer's version:** after an update that changes how roles or tempos are worked out, Scan analyses every file again instead of keeping old answers.
- **Claude's library paths are checked by the app:** `set_drum_sample` given a path from `search_samples` is copied into the song's `samples` folder first, and the song gets that copy's path. A path that isn't in the index is refused with the reason, so Claude can't reach other files on the machine. The song must be saved first.
- **The panel shows "N found."** for a search; Claude gets the full list (path, role, one-shot or loop, tempo, key, length).
