# Phase 18 design: the session grid (clips per track)

Part of `docs/roadmap.md`, phase 18. Designed and built without a go-ahead step, as agreed on 2026-12-13.

Until now a song plays one section at a time: every track plays its part of that section. Phase 18 lets each track play its part from **any** section, or stop, so the chorus bass can come in under the verse drums. It's Ableton's session view on top of the sections we already have: sections are the rows (scenes), tracks are the columns, and each cell is one track's part in one section.

## What a musician gets

- **Grid...** (next to Order... above the tracks) opens the session grid: a column per track, a row per section.
  - Each **cell** shows whether that part has anything in it (steps, notes or clips).
  - **Click a cell** to launch it: that track plays that section's part, starting from its first bar, when the playing section ends (or at the next bar line, with "Switch at next bar"), while the other tracks carry on.
  - **Click a row's name** to launch the whole section, as the section strip does: every track goes back to following the section.
  - Under each column, **Stop** silences that track at the same moment a launch would happen, and **Song** puts it back to following the playing section.
  - Colours: green is playing, orange is waiting to start, grey is stopped. The column header turns blue while the track plays a part from another section.
- **A track playing another section's part keeps it** while the song moves on through its sections (by the song order, or a section looping), until you launch a section, launch another cell, or press Song. That's what lets a bass line carry over from the chorus into the next verse.
- **Stop resets the grid:** pressing Stop, or PANIC, puts every track back to following its section, so each Play starts the song as written. A cell launched while stopped plays from the first bar when you press Play.
- **Editing is unchanged:** the track rows still show and edit the selected section's parts.

## Choices

- **The grid is a performance state, not part of the song:** it isn't saved and isn't undone, like launching a section. The song file and Claude's tools are unchanged.
- **A launched cell starts from its first bar,** on a bar line, as clips do in Ableton; it loops at its section's length.
- **Launching a section resets every track,** as launching a scene does in Ableton.
- **No controller mapping for single cells yet:** a pad needs both a track and a section; sections and Stop-all are reachable already, and a cell mapping can come later if it's missed.

## Real-time safety

- Requests go from the grid to the audio thread through a lock-free queue; each track's cell (which section's part, its bar, stopped or not) is a small value the transport and the synth lookahead both move on at each bar line, so synth notes from another section's part still land exactly on their step.
- The grid reads back each track's state through atomics.

## Where it lives

- `src/engine/SectionClock`: the cells' rules (pure, tested): what plays, when a launch takes effect, a section launch resetting them.
- `src/engine`: drums, synth notes and audio clips from each track's cell.
- `src/app/SessionGrid`: the window.

## Tests

- Cells: a launch due at the next bar or the section's end; moving on and looping at the cell's own section length; a section launch resetting; a removed section falling back to following; stop and follow.
- Engine: drums from another section's part on the exact steps; a stopped track silent while others play; synth notes from a pinned cell sent ahead and exactly on time; an audio clip starting with its cell; Stop resetting; the real-time harness.
- Manual script `docs/tests/phase18-session-grid.md`.

## Steps (one commit each)

1. The cells' rules and their tests.
2. The engine playing each track's cell.
3. The session grid window.
4. The manual script, docs and version line.

## As built

- As designed. The grid is `src/app/SessionGrid`; the engine takes cell requests through a queue next to section launches, moves every track's cell on at each bar line (in the transport and in the synth lookahead alike), and publishes each column's state, while stopped too.
- Audio clips follow their cell (a stopped track fades its clip out), but the automated tests cover drums and synth notes only; clips are checked by the manual script.
- Launch messages in the monitor say when the launch lands: at the next bar, when its section starts over, or from Play.
