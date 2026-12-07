# Phase 9 design: synth tracks (note patterns that play the plugin)

Goal: a song can hold a synth part, such as a bassline or a riff, as a **note pattern** that plays the plugin (Surge XT, VST3 or CLAP) in time with the drums. It's edited like everything else: on screen, from Claude, with undo and the next-bar queue, and saved in the song.

This answers the open question in `docs/phase4-sequencer-songs.md` ("should a pattern hold notes sent to a plugin track?") with yes, and makes the plugin a proper track, as that doc planned. Today the synth only plays from the keys, and its audio skips the song's mixer.

## What a musician gets

- **A synth track** in the track list, beside the drum and audio tracks. Its row shows the notes as blocks across the bar. Volume, pan, mute and solo work as for any track, and **now apply to the plugin's sound**, keys included.
- **A note editor**: click the row's notes to open a grid with steps across and keys down (two octaves at a time, with octave up and down). Click a cell to add a note, click a note to remove it. New notes take the length chosen above the grid (1/16, 1/8, 1/4 or 1/2). The changes land like drum steps: at once when stopped, or on the next bar if **Edits wait for the next bar** is ticked; one Undo each.
- **Patterns of 1, 2 or 4 bars**, looping like the drums. A bassline is often 2 bars long.
- **Claude can write them**: "give me a driving bassline in A minor", "move the bass up an octave", "make the riff 2 bars". Notes are named like "A2" in the tools, so Claude doesn't have to count MIDI numbers.
- **The keys still play the synth live**, on top of the pattern.

## The song

```json
{ "id": "bass", "name": "Bass", "type": "synth", "volume": 0.7, "pan": 0, "mute": false, "solo": false,
  "bars": 2,
  "notes": [ { "step": 1, "key": "A1", "length": 2, "velocity": 100 },
             { "step": 4, "key": "A2", "length": 1, "velocity": 80 } ] }
```

- `step` is a 16th within the pattern, counted from 1 like drum steps (1 to 16 × bars). `length` is in 16ths (1 to 16 × bars). `velocity` is 1 to 127. `key` is a note name from C-1 to G9, where middle C is C4, as Surge shows it.
- **At most one synth track per song**, because there is one plugin slot. (More plugins per song would be a later phase.) At most 256 notes in it.
- Strict loading as before: a bad note names its index and field. Songs with a synth track are saved as format version 2; songs without one stay version 1, so older builds still open them. Songs without a synth track load as they do now, and the plugin then plays at full level outside the mixer, as today.
- `songs/example.json` gains a 2-bar bassline played by the synth.

## Commands (`/src/commands`)

- `AddTrack` takes `type: synth`. It is refused if the song already has one.
- **`SetNotes { id, bars, notes }`** replaces a synth track's pattern. Validation drops nothing silently: an out-of-range note is an error with its index, so Claude can fix it.
- `UpdateTrack` (volume, pan, mute, solo, name) works unchanged.
- The Claude tools gain `add_synth_track` (name, bars, notes) and `set_notes` (replace, add or remove notes, optionally a new length; removal matches step and key). The system prompt describes the synth track and its current notes compactly, as key@step+length with vNN for a velocity that isn't 100: `bass: "Bass", synth (plays the synth plugin), …, 2 bars, notes A1@1+2 C2@4+1v80 …`.

## Engine (audio thread)

- **Sample-accurate notes.** The transport already runs per sample. When a step starts, the synth track's notes starting there are sent to the plugin slot as MIDI note-ons, **with their sample offset in the block** (`PluginSlot::queueMidi` already takes one). Each note's note-off is due a set number of steps later. It is scheduled in a fixed table of the 128 keys (no allocation) and sent at its exact sample.
- **Edits don't cut sounding notes**: a note ends at its own length, even if the pattern changed meanwhile. **Stop, PANIC, muting the track, removing it, or a song without it** send note-offs for every pattern note still held. PANIC already sends all-notes-off as well.
- **Channel**: pattern notes go out on MIDI channel 2, and the keys stay on channel 1, so a pattern note-off never cuts a key you're holding on the same note. Surge listens on all channels by default.
- **The plugin's audio goes through the track mixer.** The slot renders into a buffer sized in `prepare()`, and that buffer is mixed with the synth track's volume, pan, mute and solo, under the song's master volume and the PANIC fade. With no synth track, it's mixed as today. The output is still one block late (phase 2), so pattern notes are sent one block early to land on the beat. The engine knows the next block's notes because the transport is deterministic. This keeps the synth exactly in time with the drums.

## Tests

- **Commands**: add a synth track, refuse a second one, set notes (with errors per note), undo and redo, the next-bar queue, and save and load round trips including note names.
- **Engine**, with the slot's test synth in-process:
  - note-ons land on the exact sample of their step, and note-offs after their length;
  - a note crossing the loop end is cut there, not hung;
  - stop, PANIC, mute and removal leave no note held;
  - an edit mid-note lets the note finish;
  - the one-block compensation puts the synth's audio on the same sample as a drum hit on that step;
  - volume, pan, mute and solo apply to the plugin's audio.
- **Real-time harness**: the pattern path doesn't allocate or lock.
- **Claude**: tool schema tests, and a scripted (no API calls) conversation that writes a bassline and undoes it.
- **Manual script** `docs/tests/phase9-synth-tracks.md` for Windows: Surge playing the example bassline in time with the drums, the editor, next-bar edits, Claude writing a part, PANIC from the MPK mid-pattern, and kill host mid-pattern (no hung notes when it's back).

## As built

- **Timing**: `PluginSlot::process` is split into `pullAudio` (this block's sound, rendered last block) and `pushRequest` (the next block's MIDI). After each block, the engine runs the bar clock on through the next block and sends that block's pattern notes with their sample offsets. The one note that can't be sent ahead, the first after Play, sounds one block late; every later note lands on its step's exact sample (`src/tests/SynthEngineTests.cpp`, at block sizes 64, 113, 128 and 480).
- **Edits queued for the next bar** are seen ahead too: the engine peeks the song waiting for the bar line, so the new pattern's first note is on the downbeat.
- **Steps 3 and 4 were one commit**: they change the same engine code.
- **Muting the synth track mutes the live keys as well**, since the plugin's whole output goes through the track. A song without a synth track plays the plugin at full level outside the mixer, as before.
- **The note editor** is a separate window. The synth row's strip opens it. It starts on the octave of the lowest note, and says how many notes are out of view above or below. **Pattern** made longer repeats the notes to fill; made shorter, it keeps the first bars (`resizePattern`). The click rule (remove the note sounding on that cell, else add one) is `clickNote`. Both are in `/src/commands` and unit tested.
- **The example song** has a 2-bar riff in A minor (A2 to E3) on a synth track named "Synth riff", over the bass loop.

## Steps (one commit each)

1. Song model, validation and song file: the synth track type, notes, note names.
2. Commands and Claude tools: `SetNotes`, synth `AddTrack`, prompt summary.
3. Engine: pattern notes to the plugin slot, sample-accurate, with note-off bookkeeping.
4. Engine: the plugin's audio through the track mixer; one-block timing compensation.
5. App: the synth track row and the note editor.
6. Example song, manual script, plan marked built, version line "phase 9: synth tracks".

## Out of scope

- Recording notes from the keys into a pattern (a natural phase 10).
- More than one synth track or plugin per song.
- Per-note pitch bend, slides, automation, swing.
