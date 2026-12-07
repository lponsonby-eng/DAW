# Manual test: phase 3, commands, undo and the next-bar queue

Checks, by ear, what the automated tests check at sample level: edits queued during playback land on the next downbeat, and one undo reverts them. Phase 6 will make Claude's edits use this same queue.

**Needs:** a build from `docs/tests/phase0-skeleton.md` steps 1–3, the ASIO interface at 128 samples, headphones or monitors.

## Steps

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start the app. Click **Metronome**, then press **Space**. | The metronome plays at 110 BPM, with a higher click on beat 1. Bar and beat count up under the buttons. The Metronome button is blue. | |
| 2 | Press **Ctrl+Z**. | The metronome stops at once. Metronome button no longer blue. **Redo** shows "Redo: Metronome on". | |
| 3 | Press **Ctrl+Shift+Z** (or Ctrl+Y). | The metronome is back. | |
| 4 | Tick **Edits wait for the next bar**. In the middle of a bar, drag **Tempo** to 140. | "Waiting for the next bar" lists the tempo change; the click keeps its old speed until the next beat 1, then speeds up exactly on that downbeat. | |
| 5 | In the middle of a bar, click **Metronome** (to turn it off). | The click carries on to the end of the bar and stops exactly at the next beat 1. | |
| 6 | Click **Metronome**, then drag **Tempo** to 90, both within one bar. | Both are listed as waiting, and both land together on the next downbeat. **Undo** shows both labels. | |
| 7 | Press **Ctrl+Z** once. | Both changes are reverted together, at once (undo doesn't wait for a bar). | |
| 8 | Queue a tempo change, then click **Cancel queued** before the bar ends. | Nothing changes at the downbeat; the list is empty. | |
| 9 | Queue a tempo change, then press **PANIC** before the bar ends. | Silence, MUTED, transport stopped. The queued change is dropped, not applied later. **Unmute**. | |
| 10 | Untick **Edits wait for the next bar**. Press **Space** to play, drag **Tempo**. | The tempo follows the slider straight away. One drag is one undo step: **Ctrl+Z** returns to the tempo before the drag. | |
| 11 | Stop (**Space**). Tick **Edits wait for the next bar**, change the tempo. | While stopped there's no bar to wait for, so it applies at once. | |
| 12 | Click a button, then press **Space** and **Esc**. | Space still plays/stops and Esc still PANICs: buttons never take the keyboard. | |

## Results

| Date | Interface / driver | Buffer | Tester | Result | Notes |
| --- | --- | --- | --- | --- | --- |
| | | | | | |

## Notes

- The automated tests that back this up: `TransportTests.cpp` (downbeats at sample level for block sizes 64–1024 and odd tempos, no drift over 20 bars) and `SongSyncTests.cpp` (the store-to-audio path, including a cancel racing a bar line).
- Undo applies at once, even with **Edits wait for the next bar** ticked. Say if you'd rather undo during playback also wait for the bar.
