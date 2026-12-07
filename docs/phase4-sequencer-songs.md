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

## 4b: audio clips and stems (outline; detailed when 4a is done)

- An `audio` track type: a file and the bar it starts on, playing in sync with the bar clock.
- Files are decoded and converted to the device's sample rate on a background thread, held in memory, and handed to the audio thread inside the song snapshot. They're freed only on the message thread, as songs are now.
- Memory is about 23 MB per stereo minute at 48 kHz in 32-bit floats. If whole-set preloading turns out too heavy, streaming with read-ahead can replace it.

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
