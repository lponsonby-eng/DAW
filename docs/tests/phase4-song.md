# Manual test: phase 4, step sequencer, mixer, song files and audio clips

Checks by ear what the automated tests check sample by sample: patterns play in time, mixer moves are smooth, edits queued for the next bar land on the downbeat, and songs save and load unchanged.

**Needs:** a build from `docs/tests/phase0-skeleton.md` steps 1–3, the ASIO interface at 128 samples, headphones or monitors. The build copies `songs/` next to the app.

## Steps

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start the app. Click **Open...** and choose `songs/one-loop.json`. | The title reads "One loop: four on the floor (one-loop.json)", 124 BPM, four drum tracks with their steps lit and a **Bass loop** audio track with one clip, `bass-loop.wav @1 loop 1`, in blue (loaded). "Audio in memory: 0.4 MB". | |
| 2 | Press **Space**. | Kick on every beat, snare on 2 and 4, offbeat hats and 16th hats, and an offbeat bass line in time with them, from the first beat. A blue playhead moves across the steps in time. | |
| 3 | Click a lit kick step to turn it off, and an unlit one to turn it on. | The change is heard on the next pass of that step. **Undo** names it ("Undo: Kick step 5"). | |
| 4 | Drag **Kick** volume down and up, and its pan left and right, while it plays. | Smooth, no clicks or zipper noise; the kick moves across the stereo field. One drag is one undo step. | |
| 5 | Click **M** on 16th hats. | They go silent at once, with no click. Click again to bring them back. | |
| 6 | Click **S** on Kick, then **S** on Snare. | Only the kick, then only kick and snare. Turn both off and all tracks play again. | |
| 7 | Tick **Edits wait for the next bar**. In the middle of a bar, toggle three steps and mute a track. | All four are listed under "Waiting for the next bar" and all land together on the next beat 1. One **Ctrl+Z** reverts them. | |
| 8 | Press **PANIC**. | Silence at once, transport stopped, queued edits dropped. **Unmute**. | |
| 9 | Press **Ctrl+S**. Close the app and start it again. | The same song reopens with your edits. | |
| 10 | Open `songs/one-loop.json` in a text editor. | Readable: one key per line, each track's steps as a list of step numbers (1–16) on one line, no `0.30000000000000004` style numbers. | |
| 11 | Click **Save as...**, choose `songs/test.json`, then **New**. | An empty song. **Open...** `test.json` brings the pattern back. | |
| 12 | Edit `test.json` by hand: change `"bpm": 124` to `"bpm": "fast"`, then **Open...** it. | An error naming the field (`bpm`); the current song is left as it was. | |
| 13 | Play the example for 10 minutes at 128 samples. | No dropouts: driver dropouts and engine overruns stay at 0. | |

### Audio clips (4b)

Have a WAV, AIFF, FLAC, Ogg or MP3 file handy somewhere outside the songs folder (a drum loop or a stem).

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 14 | Play the example. Click the bass clip, **Loop → Every 2 bars**. | From its next start, the bass plays one bar and rests one bar, starting on the downbeat each time. | |
| 15 | **Ctrl+Z**. | Back to every bar. | |
| 16 | Click **Add audio track...** and choose your file. | It is copied to `songs/audio/`; a new track appears, its clip shows "..." briefly, then turns blue; it starts on the next pass through bar 1 (press Space twice to restart). | |
| 17 | On the new track, click **+ clip**, choose a different file. Click it and set **Start at → Bar 3**. | At bar 3 the first clip fades out quickly (no click) and the second one starts on the downbeat. | |
| 18 | Mute, solo, pan and fade the audio track while it plays. | As for drum tracks: smooth, no clicks; pan moves it across the stereo field. | |
| 19 | Change the tempo to 140. | The drums speed up; the audio clip still starts on its bars but plays at its own speed (no time-stretch yet). | |
| 20 | Stop the app. Rename the file in `songs/audio/`, start the app. | The clip shows "!" in red; hover says "file not found". The rest of the song plays. Rename it back, reopen the song: it loads. | |
| 21 | Change the audio device's sample rate (44.1 ↔ 48 kHz) while the song is open. | Clips reload ("loading" briefly), then play in tune at the new rate. | |
| 22 | **Save as...** into a new folder. Open that folder. | The song file and an `audio/` folder with the song's clips. Opening the song from there plays the clips. | |
| 23 | **PANIC** while clips play. | Silence within one block; clips don't come back after **Unmute** until Play. | |

## Results

| Date | Interface / driver | Buffer | Tester | Result | Notes |
| --- | --- | --- | --- | --- | --- |
| | | | | | |

## Notes

- The automated tests behind this: `SequencerTests.cpp` (steps land on exact samples, gain ramps, pan law, solo/mute), `SongFileTests.cpp` (every song file round-trips byte for byte, bad files name the field) and `TransportTests.cpp`.
- The automated tests behind the clip steps: `ClipTests.cpp` (clips start on the exact sample of their bar at any block size, loops, cut-offs, late audio joining in place, stop and PANIC, real-time safety), `ClipLoaderTests.cpp` and `AudioFileDecoderTests.cpp` (44.1 → 48 kHz resampling in tune and in place to within 0.01 samples).
- An audio track plays one clip at a time. Audio doesn't stretch with the tempo yet.
