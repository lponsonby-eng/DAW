# Phase 17a design: the setlist

Part of `docs/roadmap.md`, phase 17 (the stage). Designed and built without a go-ahead step, as agreed on 2026-12-13.

Phase 17 is split in three, each useful alone:
- **17a, the setlist** (this document): the songs of a show in order, moving from one to the next cleanly.
- **17b, cue output and recording the show:** the click and count-in on a second pair of outputs for in-ear monitors, never on the PA; the performance recorded to disk.
- **17c, MIDI clock and performance macros:** clock out for lights and other gear; tempo-synced macros on the knobs (beat repeat, echo throw).

## What a musician gets

- **A setlist file** listing song files in order (`.livedaw-set`, a small JSON file). Song paths are stored relative to it, so a show folder can be copied to another machine whole.
- **The Setlist window** (**Setlist...**): New, Open and Save setlist; **Add song...** (one or several files), Remove, Move up and Move down; double-click a song to open it now. The song playing is marked ▶, the one coming next is marked NEXT.
- **A Next song button** in the main window, also on the keyboard (**N**) and as a controller action (`next-song`), showing the next song's name:
  - **stopped:** the next song opens at once, ready at its first section; press Play when ready;
  - **playing:** the song finishes the section it's in and stops on its last bar line, then the next song opens. The button shows "Next song: after this section" meanwhile; pressing it again calls it off.
- **No waiting for audio:** while a song plays, the next song's audio clips and drum samples are decoded in the background, so they're ready the moment it opens. Each synth's sound loads when the song opens (a fraction of a second with Surge), shown in the status panel.
- **Unsaved changes are never lost silently:** if the current song has unsaved edits when Next song would open the next one, a question asks to Save, Discard or Cancel (it's the one dialog on this path, and only after editing on stage).
- **The setlist is remembered:** the app reopens the last setlist and remembers where in it you were.

## Choices

- **Songs change between songs, not mid-song:** the new song starts from its first section when you press Play, at its own tempo. A seamless DJ-style blend (both songs playing) is out of scope; it would mean two songs' plugins running at once.
- **Next song while playing waits for the section's end,** not the bar's: a song ends on a phrase.
- **The setlist doesn't hold the songs,** only their files: editing a song between shows edits it for every setlist that uses it.

## Real-time safety

- Stopping at the section's end is a flag the audio thread reads once per block; the transport and the synth lookahead both honour it, so no note is sent for a bar that won't play. Stop and PANIC clear it.
- Prefetching decodes on the clip loader's thread, never the audio thread; the bank the engine plays from changes only when the next song becomes current.

## Where it lives

- `src/setlist`: the file format, relative paths and edits (pure, tested).
- `src/clips/ClipLoader`: `prefetch()`.
- `src/engine`: `stopAtSectionEnd()`.
- `src/controllers`: a `next-song` action.
- `src/app`: the Setlist window, the Next song button, opening the next song.

## Tests

- Setlist files: round trip byte for byte, errors with the place, relative paths, edits.
- Clip loader: prefetched files ready at once without decoding again, a song opened mid-prefetch, folder and rate changes.
- Engine: stopping on the section's last bar line with no note sent past it, calling it off, Stop clearing it.
- Controller action: `next-song` maps and round-trips.
- Manual script `docs/tests/phase17a-setlist.md`: a three-song show with audio clips and synths.

## Steps (one commit each)

1. The setlist model, prefetching, and stopping at the section's end.
2. The app: the Setlist window, Next song, the controller action.
3. The manual script, an example setlist, docs and version line.

## As built

- **Where the buttons are:** **Setlist...** and **Next song** sit on the PANIC row, the largest free space and easy to hit on stage. The Next song button names the next song, turns orange while armed, and says "end of setlist" on the last song.
- **No Save setlist button:** every change (adding, removing, moving) is saved to the setlist file straight away, so there's nothing to forget. **New...** asks where to save the file first.
- **Telling a section-end stop from Stop:** the engine counts section-end stops; when the transport stops while Next song is armed, the next song opens only if that count went up. A manual Stop or PANIC calls it off.
- **Unsaved changes while playing:** the Save / Discard / Cancel question comes when you press Next song, not when the section ends, so no dialog ever appears by itself mid-show.
- **Opening a song another way** (Open..., recovery) finds its place in the setlist if it's on it; otherwise ▶ disappears and Next song goes to the first song after nothing, i.e. song 1.
- **The status panel** shows "Next song audio: N ready, M loading".
- Checked in the app on a virtual display: opening the setlist, Next song when stopped, moving songs (the open song keeps ▶), the unsaved question and Discard. Later, with a virtual JACK audio device: Next song while playing (the section ran to its end, then the next song opened with its audio already decoded) and a manual Stop calling it off.
