# Phase 4 design: sequencer, mixer, song files

Goal: a song plays. Patterns trigger drum voices on the exact 16th-note step, tracks go through a mixer, and songs load from and save to `/songs/*.json`. Then audio clips and stems.

Split in two, each ending with something you can play:

- **4a: patterns, mixer, song files.**
- **4b: audio clips and stems**, pre-loaded on a background thread.

## 4a: patterns and drum voices

- The sequencer runs off phase 3's bar clock, so steps land on exact samples at any tempo, and a pattern edit queued for the next bar lands on its downbeat.
- Patterns are one bar of 16 steps, as in the prototype.
- Each drum track plays a built-in synthesized voice (kick, snare, hi-hat). The voices are deterministic, so renders can be compared sample by sample. Plugin instruments playing note patterns come later (see the open question below).
- Per-track state lives in the engine in a fixed table of 64 tracks, matched to the song's tracks by id. Adding, removing or reordering tracks never allocates on the audio thread.

## 4a: mixer

- Per track: volume, equal-power pan, mute, solo. A track is heard if it isn't muted and either nothing is soloed or it is.
- Then the song's master volume.
- Gain changes ramp over a block, so moving a fader never clicks.
- The metronome and test tone stay centred, outside the track mixer. The plugin slot is mixed after the master, as now; it becomes a proper track with phase 4b's track types.

## 4a: song files

```json
{
  "format": "livedaw-song",
  "version": 1,
  "title": "Example",
  "bpm": 110,
  "metronome": false,
  "masterVolume": 0.8,
  "tracks": [
    { "id": "kick", "name": "Kick", "type": "drum", "instrument": "kick",
      "volume": 0.9, "pan": 0, "mute": false, "solo": false, "steps": [1, 5, 9, 13] }
  ]
}
```

- Steps are numbered 1–16, as Claude sees them.
- Keys are written in a fixed order with a fixed layout, so a file round-trips byte for byte and diffs cleanly in git.
- Loading checks everything, and errors name the place: `tracks[2].volume must be a number from 0 to 1`. Unknown keys are errors, so a typo isn't silently ignored. A newer `version` than the app understands is refused.
- Files are read and written on the message thread, never the audio thread. Saving writes a temporary file and renames it, so a crash mid-save can't leave half a song.

## 4b: audio clips and stems

An **audio track** plays audio files (a stem, a loop, a one-shot) in time with the bar clock. It goes through the same mixer as drum tracks: volume, pan, mute, solo.

### In the song

```json
{ "id": "bass", "name": "Bass", "type": "audio", "volume": 0.8, "pan": 0, "mute": false, "solo": false,
  "clips": [
    { "file": "audio/bass-loop.wav", "bar": 1, "loopBars": 2 },
    { "file": "audio/bass-fill.wav", "bar": 9, "loopBars": 0 }
  ] }
```

- `file` is relative to the song's folder, with `/` separators. Absolute paths and `..` are refused, so a song (or Claude) can only point at files that travel with it.
- `bar` is where the clip starts (1 = the first bar after pressing play). `loopBars` 0 plays it once; N restarts it every N bars from its start bar.
- A track plays one clip at a time, like a mixer channel: when a clip starts, the one before it on that track fades out over a few milliseconds. Each start bar is used by at most one clip on a track.
- Audio plays at its own speed. Changing the tempo doesn't stretch it, so a stem made at 124 BPM drifts against the bars at 130. *Since phase 21 a clip that knows its own tempo follows the song's; see `docs/phase21-redesign.md`.*

### Commands and Claude tools

- `SetClips { track, clips }` replaces a track's clips; `AddTrack` adds audio tracks too.
- Tools: `add_audio_track` (name, file, start bar, loop length), `add_clip`, `remove_clip` (by start bar). `set_pattern` on an audio track is an error Claude can read and correct.
- Whether a file exists is checked when it loads, not by the command: a missing file shows on its track, and stays silent.

### Getting audio to the audio thread

- Files are decoded and resampled to the device rate (windowed-sinc, offline) on a **background loader thread**, then held in memory as 32-bit floats: about 23 MB per stereo minute at 48 kHz. The app shows the total.
- Decoded audio is kept out of `Song`, so songs stay plain values that compare, save and undo cheaply. It travels in a second snapshot, the **clip bank** (file → decoded audio), through the same lock-free exchange as songs. Old banks are freed on the message thread.
- When a bank or song arrives, the audio thread re-resolves each clip's audio by a hash of its file name, without allocating.
- A clip's playhead runs from its start bar whether or not its audio has loaded yet. If loading finishes mid-clip (or the device rate changes and everything reloads), the clip fades in at the right place instead of waiting for its next start.
- Formats: WAV, AIFF, FLAC, Ogg Vorbis and MP3.

### 4b tests

- Model: clip paths are checked, clips round-trip through song files, tools validate and label.
- Engine, sample by sample: a clip starts exactly on its bar line, at any block size; loops restart on the bar; a new clip fades out the old one; a clip whose audio arrives late joins at the right position; stop and PANIC silence clips; no allocation on the audio thread when songs or banks change.
- Loader: generated WAV files load at the right length after resampling 44.1 → 48 kHz; missing and corrupt files are reported, not fatal.
- Manual (`docs/tests/phase4-song.md`, 4b part): load the example song's stem, play, swap clips, kill the stem's file and reload.

## Tests

- **Offline renders, compared sample by sample:**
  - drum hits start on the exact step sample;
  - a render is bit-identical across block sizes 32–1024;
  - hard-left pan leaves the right channel exactly silent;
  - volume scales exactly;
  - solo and mute rules hold;
  - a queued pattern edit lands on the downbeat;
  - real-time safety, including tracks added and removed while playing.
- **Song files:** `/songs/example.json` round-trips byte for byte; a load and save keeps the song equal; each error message is checked.
- **Manual** (`docs/tests/phase4-song.md`): load the example song, play, edit steps and the mixer, undo, save, reopen.

## Open question for you (doesn't block 4a)

For synth parts played from patterns (a bassline through Surge, say), should a pattern hold notes (a piano-roll bar) sent to a plugin track? That would be the step after 4b.

## Commits

1. Drum voices and the sequencer.
2. The mixer.
3. Song files, `/songs/example.json`, round-trip tests.
4. App: step grid, mixer strip per track, New / Open / Save; manual test script.
5. 4b design (this section).
6. Audio tracks and clips in the model, song files and Claude tools.
7. Engine: clip playback on the bar clock, through the clip bank.
8. Background loader: decode, resample, cache.
9. App: audio track rows, adding files, loading status; example stem; manual script.
