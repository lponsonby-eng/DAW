# Phase 17b design: the cue output and recording the show

Part of `docs/roadmap.md`, phase 17 (the stage), after 17a (the setlist). Designed and built without a go-ahead step, as agreed on 2026-12-13.

## What a musician gets

**A cue output for in-ear monitors.** On an interface with more than two outputs (most have four or more), a second pair of outputs carries what the performer needs and the audience doesn't:
- **Cue...** (top row) chooses the pair: Off, Outputs 3+4, 5+6 or 7+8 (only those the interface has), and two levels: the song in the cue (off to full), and the click (quiet, normal, loud).
- **With a cue pair chosen, the click never reaches the PA.** The metronome and the count-in play on the cue only; the main outputs carry the song alone. Turning the metronome on mid-song is safe.
- **The cue has its own safety limiter** at -1 dBFS, like the main outputs, and PANIC silences it with everything else.
- **Off** (the default) is exactly the app as it was: the click on the main outputs.
- The choice is the machine's, not the song's: it's remembered in the settings, not saved in songs.

**Recording the show.** **Record show** (transport row) records exactly what the audience hears, the main outputs after the limiter, to a WAV file:
- one file for the whole show, across song changes and the gaps between songs, until you press it again;
- 24-bit WAV at the interface's rate, named by date, time and the setlist (or song) title, in a "Live DAW recordings" folder in Documents (changeable);
- written on a background thread; the audio thread only copies samples into a buffer, so recording can't cause a dropout;
- the file stays playable if the app crashes or the power goes mid-show: its header is brought up to date every few seconds;
- the status panel shows the time and size recorded, and any samples dropped because the disk fell behind (it should always read 0). If the disk fills or the folder can't be written, recording stops with a message; the music never does.

## Choices

- **No spoken count-in:** the roadmap mentioned one, but it needs recorded voices; the count-in clicks (accented downbeat) go to the cue. A count-in sample can come later with the sample library.
- **The recording is the main mix, not separate tracks.** Stems (one file per track) are out of scope; a stereo mix is what you share after a show.
- **Record show and Record (notes) are separate buttons:** one records your keys into the pattern, the other the audio of the night.

## Real-time safety

- The cue: a few multiplies and a second limiter per sample; levels and the pair are atomics read once per block. An interface with fewer channels than the chosen pair just means no cue (and the click stays on the main outputs, so it isn't lost).
- Recording: a single-producer, single-consumer ring buffer of about 20 seconds, allocated when the app starts. The audio thread writes into it with no locks or allocation; if it's full (the disk stalled for 20 s), the samples are counted as dropped, never waited for.

## Where it lives

- `src/engine`: the cue routing (`setCue`), and the hand-off of the output to the recorder.
- `src/record`: the ring buffer and the WAV writer thread (pure C++, tested).
- `src/app`: the Cue menu, Record show, the recordings folder, the status line.

## Tests

- Engine: cue off is bit-identical to before; with a cue pair the click is on the cue only and the song on both at the chosen level; count-in clicks on the cue only; PANIC silences the cue; too few channels keeps the click on the main outputs; the real-time harness.
- Ring buffer: wrap-around, full means dropped and counted, nothing torn.
- WAV writer: a valid 24-bit file with exactly the samples given (to 24-bit rounding); readable with an up-to-date header while still recording; an unwritable folder reports an error.
- Engine and recorder together: the recording is the main output, sample for sample.
- Manual script `docs/tests/phase17b-cue-and-recording.md`: in-ears on outputs 3+4, a recorded set.

## Steps (one commit each)

1. The recorder (ring buffer, WAV writer) and its tests.
2. The engine: the cue routing and feeding the recorder.
3. The app: Cue..., Record show, the status line.
4. The manual script, docs and version line.

## As built

- **Where the buttons are:** **Cue: off / Cue: outputs 3+4** at the right of the top row; **Record show** after Metronome on the transport row. While recording, it's red and shows the time (REC 0:12:34); right-click it for the recordings folder.
- **Choosing a pair turns those outputs on** in the interface's settings (and the ones before it), so there's no trip to Audio settings first.
- **If the interface changes sample rate mid-recording,** the recording carries on in a new file (one WAV holds one rate).
- **The status panels:** "Cue: outputs 3+4 (click on the cue only)", or a warning when the interface doesn't have that pair; "Show recording on: N MB, dropped 0" under the transport status.
- **Checked in the app** with a virtual JACK device with four outputs: the cue menu (pairs the device lacks greyed out), the cue routing live, and a recording made while playing, read back as a valid 24-bit, 48 kHz stereo file with the song in it.
