# Phase 19 design: Claude on stage, safely (show mode)

Part of `docs/roadmap.md`, phase 19. Designed and built without a go-ahead step, as agreed on 2026-12-13.

On stage, the musician needs Claude to help without any risk of it changing what the audience hears. Show mode makes that a rule the app enforces, not something Claude is asked to remember.

## What a musician gets

- A **Show mode** switch at the top of the Claude panel. The app remembers it.
- **In show mode, Claude can't change anything you can hear.** It can:
  - answer questions about the song;
  - **prepare variations as new sections**: "make an 8-bar breakdown from the chorus with the drums out" duplicates the chorus as a new section and edits that copy;
  - keep editing the sections it made in show mode, until you launch them.
- **Claude's new sections show in the strip greyed**, with a dashed outline and a "Claude" tag, until you launch one. Then it's yours like any other section, and Claude can no longer touch it.
- **Everything else is refused, with a reason Claude can pass on:** tempo, metronome, master volume, the mixer, adding or removing tracks, the synth sound, drum samples, effects, the song order, replacing the song, and editing, resizing, moving or removing any section it didn't make. Undo is refused too, because it could take back the musician's own edit; Claude fixes its sections by editing them again.
- **Rehearsal mode** (show mode off) works exactly as now.

## Choices

- **The rules are checked by the app** on each tool call, after the call is planned and before it reaches the song, so a mistaken or confused request can't get through. Claude is also told about show mode in the song state it gets with every message, so it plans within the rules instead of trying and being refused.
- **A section counts as Claude's** only if Claude added or duplicated it while show mode was on, and only until it's launched. Turning show mode off clears the list: in rehearsal Claude can edit anything anyway.
- **Claude's edits still follow "Edits wait for the next bar"**, though they can't be heard until launched: keeping one path keeps undo behaving the same.
- **Claude's sections aren't added to the song order**, since changing the order is refused; you launch them by hand (strip, grid, or pads).
- **Voice requests are left for later.** Transcribing on the machine needs a speech model of a few hundred MB, a microphone input path and push-to-talk mapping; that's a phase of its own, and typing in the panel works meanwhile.

## Where it lives

- `src/commands/ShowMode`: the rules (pure, tested): which commands a show-mode tool call may carry, and the sections a call makes.
- `src/claude`: the session asks the host to check each edit and undo before carrying it out; the song state tells Claude about show mode and its sections.
- `src/app`: the switch, the list of Claude's sections, and the greyed sections in the strip.

## Tests

- The rules: every command type allowed or refused as listed; content edits only in Claude's own sections that aren't playing or launched; section ids made by add and duplicate.
- The session: a refused edit reaches Claude as an error and changes nothing; refused undo; the song state describing show mode.
- Manual script `docs/tests/phase19-show-mode.md` (two Claude requests, a few cents; marked).

## Steps (one commit each)

1. The rules, the session's check, the song state, and their tests.
2. The switch, Claude's sections and the greyed strip in the app.
3. The manual script, docs and version line.

## As built

- As designed. The rules are `src/commands/ShowMode` (`showModeVeto`, and `ShowGuard` for the switch and Claude's sections); the session calls the host's `vetoTool` before each edit or undo.
- Edit results now give Claude the ids of sections they add ("New section id: breakdown."), in rehearsal too, so it can fill in a new section in the same turn.
- Where Play would start counts as playing, so Claude can't change it while the song is stopped either.
- `sidecar/examples/show-mode.json` rehearses show mode with no API calls (manual script part 1).
