# Phase 10 design: recording notes from the keys

Goal: play a part on the MPK keys while the song loops, and it becomes the synth track's pattern. It's quantised to 16ths, and one take is one undo. Phase 9 left this out of scope ("Recording notes from the keys into a pattern, a natural phase 10").

## What a musician gets

- **A Record button** on screen, the **R** key, and the MPK's **Rec** button.
- **While playing, press Record**: from that moment, every key you play is added to the synth pattern. Notes are **overdubbed** pass after pass as the pattern loops; nothing already there is erased. Press Record again, or Stop, to end the take.
- **While stopped, press Record**: a **one-bar count-in** (metronome clicks, nothing else), then the song plays from bar 1 and records.
- **What you hear is what you get**: each note lands on the 16th nearest to where you played it *as you heard it*. Its length is rounded to 16ths (at least one), and it keeps its velocity. A note held over the pattern's end is cut there, as the editor does.
- **Notes appear as you play them** in the synth row and the note editor (on release, with their length), and play from the pattern on the next pass.
- **One take is one undo**: "Undo: Record take (14 notes)" takes the whole take out, however long it ran.
- **No synth track yet?** Record adds one (1 bar), as part of the same undo.
- **The next-bar queue doesn't hold recorded notes**: you've already heard them, so they go into the pattern at once even if **Edits wait for the next bar** is ticked.
- **PANIC** ends the take. Notes still held are dropped; finished ones stay, so Undo can still take the take out.
- **The status panel** shows "Recording take: 7 notes", and the Record button is red while recording and amber during the count-in.

## Timing

The keys reach the engine through its MIDI queue (phase 5), once per audio block. When the engine takes a note-on or note-off off the queue, it **stamps it with the song position**: the pattern step, as a fraction of a 16th, at the start of that block. The stamp is pushed to a lock-free queue for the message thread, with no allocation or lock.

Because you play along with what you hear, the stamp is moved **back by the output latency** before it is rounded: the device's output latency plus the plugin's one block. You hear the drums that late, so a key hit exactly with the kick you hear comes in that late too. At 120 BPM a 16th is 125 ms, and the correction is around 3–10 ms. It only decides the nearer 16th for hits close to halfway between two steps, but there it's the difference between "on the beat" and "a 16th late".

## Where it lives

- **`NoteRecorder`** (`/src/commands`, no JUCE, no threads). It takes stamped key events in order and the current pattern, and gives the notes of the take so far. It pairs each note-on with its note-off, quantises step and length, cuts at the pattern end, and handles the same key pressed twice, a pattern loop during a held note, and the 256-note limit (further notes are dropped and the status says so). It is pure, so every case is a unit test.
- **The engine** gains `recordStamps` (an `SpscQueue` of { position in 16ths, key, velocity, on/off }). It also gains **count-in**: a play request that first sounds one bar of metronome only, then starts bar 1 as Play does today.
- **CommandStore** gains **takes**: `beginTake(label)` ... `endTake()`. Every edit between the two (the synth track's `AddTrack` if any, then each `SetNotes`) becomes **one undo step**. Today's 600 ms coalescing can't do this, because a take is minutes long. Undo during a take ends the take first.
- **Controllers**: a `record` action in the mapping format. The MPK file binds it to MMC Record and CC 118, beside the existing Stop (116) and Play (117) bindings. 118 is my guess from the MPK's numbering, and the manual script checks it with the MIDI monitor.
- **The app**: the Record button, the R key, and the status line, plus a **Clear** button in the note editor (one undoable `SetNotes` with no notes), since recording invites starting over.
- **Claude**: nothing new. It can already change what you recorded with `set_notes` ("move what I just played up an octave", "take out the notes in bar 2").

## Tests

- **NoteRecorder**:
  - quantising to the nearest 16th, including exactly halfway (rounds later) and the last 16th rounding to step 1 of the next pass;
  - lengths;
  - a note held over the loop end;
  - the same key twice;
  - velocity;
  - overdub replacing a note on the same step and key;
  - the 256-note limit;
  - latency moving a hit to the step before.
- **Engine**, with the recording plugin from phase 9's tests: keys pushed at known blocks give stamps at the right positions; count-in is one bar of clicks and then bar 1 exactly; the real-time harness on the stamping path.
- **CommandStore**: a take of many edits is one undo and one redo; undo during a take; a take with no notes leaves no undo step.
- **Controllers**: the `record` action parses, and MMC Record reaches it.
- **App**: a recorded take seen in the row and the editor, in the virtual display, by injecting MIDI.
- **Manual script** `docs/tests/phase10-note-recording.md` for Windows: record a riff from the MPK over the drums, with and without count-in; check it plays back in time; one undo; Rec from the MPK; PANIC mid-take.

## As built

- **Undo during a take doesn't end it.** The take carries on, recording on top of the song as the undo left it, in a new undo step. So Undo while recording takes out the pass you just played, and you can keep going. The same happens when the editor or Claude changes the pattern mid-take: the next note is recorded on top of their change.
- **Record latency** is the device's output latency plus two buffers: one for the plugin's block, and one because keys are stamped at the start of the block after they arrive. The engine stamps at block starts, so a key's position is exact to within one block, a small part of a 16th.
- **The count-in** is bar 0 of the transport: clicks on its beats (accent on the first), even with the metronome off, and no drums, clips or synth notes. Synth notes after a count-in land exactly on bar 1. With plain Play the first one is a block late, since the lookahead can't see play coming.
- **Keys played in the count-in** count if they round to bar 1's first 16th (half a 16th early at most); earlier ones are ignored.
- **The take ends** on Record again, R, MPK Rec, Stop, or PANIC. After PANIC, held notes are dropped and finished ones kept, as designed. If the synth track is removed mid-take, the take ends and keeps what it recorded.
- **Checked in the app** (virtual display, no audio device): the Record button, its count-in colour, and Record adding a synth track, which an empty take then undoes in one step. Recording itself needs a running audio device, so it is covered by the engine and recorder tests and the manual script.

## Steps (one commit each)

1. `NoteRecorder` and its tests.
2. CommandStore takes (one undo per take) and the editor's Clear button.
3. Engine: key stamps to the message thread, latency correction, count-in.
4. Record in the app (button, R key, status), with a synth track added if missing.
5. The `record` controller action, with MPK Rec bound to it; manual script; plan marked built; version line "phase 10: note recording".

## Out of scope

- Recording drums from the pads, or recording audio.
- Replace mode (a take that clears the pattern first). Use **Clear**, then record.
- Recording finer than 16ths, swing, or pitch bend and mod wheel.
- Punch in and out at set bars.
