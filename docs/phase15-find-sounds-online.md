# Phase 15 design: find sounds online

Part of `docs/roadmap.md`, phase 15. Built without a go-ahead step, as agreed on 2026-12-13 and again on 2026-12-14 ("continue without my say"). Built and tested against a fake Freesound: the build machine can't reach freesound.org, and the real thing needs the owner's own key.

## What a musician gets

- **A free Freesound key, entered in the app:** Samples... → **Online** → **Freesound key...** asks for it once and keeps it in the app's settings file on this computer. It's never sent anywhere but freesound.org. Without a key, the Online part says how to get one and nothing else changes: everything works offline as before.
- **Search Freesound from the sample browser:** type "dusty vinyl crackle loop" or "909 closed hat". The results list each sound's name, author, licence, length, and **how it fits the song**: for loops, the tempo found and whether it matches the song's (or half or double it); for tonal sounds, the key and whether it suits the song's.
- **Preview before using:** click a result to hear its preview through the app (the preview button stops it). PANIC stops it too.
- **Use:** puts the sound into the song's folder (`samples/freesound/`), as a WAV, and on the selected drum track (as its sample) or, for an audio track, as a looping clip from bar 1. One undo takes it back.
- **The licence and credit go in the song:** each sound used from Freesound adds a credit (title, author, licence, link) to the song file, shown in the sample browser's **Credits** list, so you know what you used and can credit it if you ever need to.
- **Claude can search too:** "find me a vinyl crackle loop at 90 BPM" runs the same search and lists what fits; "use the second one on the perc track" uses it. In show mode it can search, and use a sound only on a section it's preparing.

## Choices

- **Licences: CC0 and Attribution only, by default.** Freesound also has Attribution-NonCommercial sounds; paid gigs count as commercial use, so those are left out unless you tick **Include non-commercial** (for practice, say). Sampling+ sounds are never offered.
- **Previews, not originals.** Downloading Freesound's original files needs a full sign-in (OAuth) for every user; the high-quality previews (MP3, about 128 kbps) need only the key and are good enough for loops and hits on stage. The sound is saved as a WAV so the rest of the app treats it like any sample.
- **The fit check runs on the preview,** with the same analysis the sample index uses (loop or one-shot, tempo, key, role). It takes a few seconds for 10 results, in the analysis sidecar, never on the audio thread.
- **The song must be saved first,** so the sound has a folder to go into, as with library samples.
- **Searching doesn't change the song;** using a sound is one edit, through the command schema, with undo.
- **The key isn't in the song,** the session log or crash reports.

## Where it lives

- `analysis/freesound`: the Freesound client (search, previews), the fit check, and saving a sound as a WAV; ops `freesound-search` and `freesound-use` in the analysis sidecar.
- `src/commands`: credits in the song (file format, an `AddCredit` command), and the Claude tools.
- `src/claude`: tools whose answers take a while (a search) answer later, without blocking the app.
- `src/app`: the Online tab, the key, previews, Use, and credits.

## Tests

- Sidecar (pytest, a fake Freesound): the request (query, licence filter, fields, key header), results with fit, previews cached, bad key and no network reported clearly, saving as WAV with its credit, refusing unsafe names.
- Song: credits round-trip, old songs unchanged, AddCredit is one undo and doesn't duplicate.
- Session: a tool that answers later; PANIC and Stop while it's waiting.
- Manual script `docs/tests/phase15-find-sounds-online.md` with the real key.

## Steps (one commit each)

1. The sidecar's Freesound client and its tests.
2. Credits in the song.
3. Tools that answer later, and Claude's two tools.
4. The Online tab in the app.
5. The manual script, docs and version line.

## As built (2026-12-14)

All five steps are built as designed, with these details:

- **The Samples window has tabs:** Library (the phase 13 browser) and Online (Freesound). The key is pasted there and kept in the settings file only (`freesoundKey`); the box empties after saving.
- **Claude's tools wait without blocking.** A new tool kind, *later*, hands the call to the app and the conversation waits; the panel shows **Working...** until the answer comes. Other tools in the same reply run at once, and the results go back to Claude in the order it asked. Stop or PANIC while waiting drops the answer when it arrives, and the conversation stays valid.
- **Before anything starts,** Claude is told if there's no key, the analysis sidecar can't run, or (for a download) the song isn't saved.
- **A sound used** on a drum track becomes its sample (in every section); on an audio track, a clip in the section being edited (or the one Claude names), on bar 1 unless another is given. The sound and its credit are one edit, with one undo.
- **Show mode** (phase 19) applies when a download lands: a drum sample changes every section, so it's refused; a clip in a section Claude made is allowed.
- **Previews are cached** in the temp folder (`LiveDAW-freesound`), so clicking a result again, or using it, doesn't download it twice.
- **Checked against the real Freesound (with your key):** searches for "909 kick", "vinyl crackle loop" and "house drum loop 124" listed CC0 and CC BY sounds with their fit (the 124 BPM house loops read "fits"); in the app, "House Beat 124bpm" was downloaded into the song's folder as a WAV, added as a clip on the audio track, and credited. This found a bug, fixed: the sound's id was sent to the sidecar as "id", which the sidecar link overwrites with its request number, so every download from the app asked for the wrong sound. It's now "soundId".
- **Long previews are judged on their first 30 seconds,** so the fit check stays quick.
