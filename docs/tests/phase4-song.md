# Manual test: phase 4a, step sequencer, mixer and song files

Checks by ear what the automated tests check sample by sample: patterns play in time, mixer moves are smooth, edits queued for the next bar land on the downbeat, and songs save and load unchanged.

**Needs:** a build from `docs/tests/phase0-skeleton.md` steps 1–3, the ASIO interface at 128 samples, headphones or monitors. The build copies `songs/` next to the app.

## Steps

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start the app. Click **Open...** and choose `songs/example.json`. | The title reads "Example: four on the floor (example.json)", 124 BPM, four tracks with their steps lit. | |
| 2 | Press **Space**. | Kick on every beat, snare on 2 and 4, offbeat hats and 16th hats. A blue playhead moves across the steps in time. | |
| 3 | Click a lit kick step to turn it off, and an unlit one to turn it on. | The change is heard on the next pass of that step. **Undo** names it ("Undo: Kick step 5"). | |
| 4 | Drag **Kick** volume down and up, and its pan left and right, while it plays. | Smooth, no clicks or zipper noise; the kick moves across the stereo field. One drag is one undo step. | |
| 5 | Click **M** on 16th hats. | They go silent at once, with no click. Click again to bring them back. | |
| 6 | Click **S** on Kick, then **S** on Snare. | Only the kick, then only kick and snare. Turn both off and all tracks play again. | |
| 7 | Tick **Edits wait for the next bar**. In the middle of a bar, toggle three steps and mute a track. | All four are listed under "Waiting for the next bar" and all land together on the next beat 1. One **Ctrl+Z** reverts them. | |
| 8 | Press **PANIC**. | Silence at once, transport stopped, queued edits dropped. **Unmute**. | |
| 9 | Press **Ctrl+S**. Close the app and start it again. | The same song reopens with your edits. | |
| 10 | Open `songs/example.json` in a text editor. | Readable: one key per line, each track's steps as a list of step numbers (1–16) on one line, no `0.30000000000000004` style numbers. | |
| 11 | Click **Save as...**, choose `songs/test.json`, then **New**. | An empty song. **Open...** `test.json` brings the pattern back. | |
| 12 | Edit `test.json` by hand: change `"bpm": 124` to `"bpm": "fast"`, then **Open...** it. | An error naming the field (`bpm`); the current song is left as it was. | |
| 13 | Play the example for 10 minutes at 128 samples. | No dropouts: driver dropouts and engine overruns stay at 0. | |

## Results

| Date | Interface / driver | Buffer | Tester | Result | Notes |
| --- | --- | --- | --- | --- | --- |
| | | | | | |

## Notes

- The automated tests behind this: `SequencerTests.cpp` (steps land on exact samples, gain ramps, pan law, solo/mute), `SongFileTests.cpp` (every song file round-trips byte for byte, bad files name the field) and `TransportTests.cpp`.
- Audio clips and stems come in phase 4b.
