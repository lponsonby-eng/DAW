# Phase 12 design: song sections

Goal: a song becomes more than one loop. You build **sections** (intro, verse, chorus, break...), each with its own drum, synth and audio parts. On stage you **launch** them in whatever order the night needs, and each one switches in exactly on time. This is the "song structure" step of the plan in `docs/migration-plan.md`.

## What a musician gets

- **A section strip** above the tracks: one button per section ("Intro", "Verse", "Chorus"...), up to 16.
  - **green**: playing now;
  - **flashing amber**: launched, waiting for its moment;
  - **outlined**: the section the grid is showing for editing.
- **Launching:** click a section's button, press its number key (**1** to **9**), or a controller pad. The playing section keeps looping until you launch another. The launched one starts when the playing section **reaches its end**, so a 4-bar chorus is never cut off mid-phrase. Launching while stopped picks where Play starts.
- **Launch at the next bar instead:** a "Switch at: section end / next bar" choice for when you need to move fast. The new section then starts from its own first bar.
- **Each section has its own length**, 1 to 16 bars. Each track's part in it can be shorter and repeats to fill: a 1-bar hi-hat pattern plays 8 times in an 8-bar verse.
- **Longer drum patterns:** a drum part can be 1, 2 or 4 bars, as synth patterns already are. The grid shows one bar at a time, with bar buttons (1 2 3 4) to pick which bar.
- **The mixer is shared by all sections:** volume, pan, mute, solo and the drum sound belong to the track. So muting the bass mutes it in every section, as you'd expect on stage. Only the content (steps, notes, clips) differs per section.
- **Editing:** the grid, note editor and clip buttons show the **outlined** section. Clicking a section's button launches it and shows it. **Alt-click** shows it without launching, so you can prepare the next section while the current one plays.
- **Section menu** (right-click a section): rename, length, **duplicate** (the quick way to make a variation), move left or right, delete. Every change is undoable, and respects "Edits wait for the next bar".
- **Song order** (optional): a list such as Intro, Verse, Verse, Chorus, Break, Chorus. With **Follow song order** ticked, each section moves on to the next in the list by itself at its end; launching a section by hand jumps there and carries on from that point. With it unticked, sections loop until you launch another. At the end of the list it either stops or goes back to the start (your choice per song).
- **Controllers:** new mapping actions "launch section N" and "next section", so pads can launch sections. The MPK file gets pads for sections 1 to 8 on its second pad bank, so the first bank's drum and PANIC pads don't change.
- **Claude** can work with sections, through new tools in the command schema:
  - add, rename, resize, duplicate, move and remove a section;
  - set the song order;
  - the existing step, note and clip tools take an optional section (by default, the one being edited).

  Launching isn't a song edit, so it isn't a Claude tool, as Play isn't today.
- **The recorder** (phase 10) records into the playing section's synth part.

## Existing songs

- A song saved before phase 12 opens as **one section**, called "A", holding everything it had. It plays exactly as before.
- **Audio clips** are placed by bar from the start of their section, and loop as today. An old song's clips keep their bars, and its single section is made long enough to hold them (at most 16 bars; a clip starting later is kept but listed as out of range, as a bad path is today).
- **Song files** go to format version 3. A song with one section and only 1-bar drum parts is still written as version 1 or 2, so older builds can open it, as phase 9 did for synth tracks.

## Timing

- The engine already knows the bar it's on and swaps in queued edits at the bar line (`SnapshotExchange`). A section switch works the same way: the engine reads the launched section at the first sample of the bar where it's due, with no allocation, lock or file access.
- **Where a section is in its own bars** is kept by the engine: bar 1 of the section, 2, and so on. Each part plays at `(bar in section - 1) mod (part bars)`.
- Audio clips restart from their section's start.
- Synth notes keep their one-block lookahead across a switch, so a note on the first step of a new section is on time. Notes held over a section switch are released at the switch, unless the same note continues.
- The metronome and the bar counter carry on through switches.

## Where it lives

- **`Song`** gains `sections` (each with an id, name, bars, and one part per track: steps, notes or clips) and `order` (section ids, plus "at the end: stop or loop"). `Track` keeps the mixer settings. Pure functions do the reading and the migration from old songs, so every case is a unit test.
- **Commands:**
  - new: `AddSection`, `UpdateSection` (name, bars), `DuplicateSection`, `MoveSection`, `RemoveSection`, `SetOrder`;
  - `SetSteps`, `ToggleStep`, `SetNotes` and `SetClips` take a section id;
  - `SetSteps` also takes a length (1, 2 or 4 bars).
- **The engine:**
  - a launch queue: launch(section, at section end or next bar), read once per block;
  - the playing section and the bar within it;
  - "follow order" applied at each section end;
  - `stats()` reports the playing and launched sections for the screen.
- **The app:**
  - the section strip, the drum grid's bar buttons, the section menu and the order editor (a small window: a list you add sections to and drag);
  - number keys 1–9 launch sections.

## Tests

- **Model:** migration of old songs, byte for byte (an old song saves back unchanged); parts shorter than the section repeat; section and order checks; duplicate gives new ids; removing a section takes it out of the order.
- **Commands and undo:** each section edit undoes in one step; edits to a section not playing still wait for the next bar if asked; a section removed while launched cancels the launch.
- **Engine, all sample-exact:**
  - a section launched mid-section starts exactly at the end of the playing one;
  - "next bar" switches at the next bar line;
  - follow order goes A, A, B... and stops or loops at the end;
  - clips restart at a section's start;
  - a synth note on step 1 of a new section is on time;
  - no note hangs across a switch;
  - the real-time harness sees no allocation or lock.
- **Claude tools:** the new tools validate and apply; the old ones still work on songs with one section.
- **Manual script** `docs/tests/phase12-song-sections.md`: build a three-section song, launch sections from the screen, keys and MPK pads, check the switch is on the beat, follow the order, and open an old song.

## Steps (one commit each)

1. The model, file format and migration, with tests.
2. The section commands and undo; the Claude tools.
3. The engine: playing sections, launching, follow order.
4. The app: section strip, launching, Alt-click editing, the section menu, drum bar buttons.
5. The song order window; controller actions and the MPK pads; the example song gets an intro, verse and chorus; the manual script and version line "phase 12: song sections".

## As built

Built as designed, with these differences:

- **MPK pads:** the second pad bank already solos tracks 1–8, so section launching uses the pads in **Prog Change** mode instead: program changes 0–15 (bank A, then bank B) launch sections 1–16. The MPK's forward (>>) button is "next section". The drum mute and solo pads are unchanged.
- **Play-once clips** play once each time their section is launched, rather than on every pass of a section that loops. A stem in a 4-bar section would otherwise restart every 4 bars.
- **A section grows to fit its parts:** its length is at least its longest drum or synth pattern and covers every clip, so a part can never be cut off by the section's end. Shrinking a section trims parts to fit.
- **Recording:** a take records into the section playing, and ends by itself when another section starts.
- **Controls:** "Switch at section end / next bar", "Follow song order" and "Order..." sit on a row under the section strip, with the Bar 1–4 buttons that choose which bar of 2- and 4-bar drum patterns the grid shows. A drum track's pattern length is set by right-clicking its name.
- **"Next section"** launches the section to the right of the one playing (or waiting to start), wrapping round; it doesn't follow the song order.
- **Example songs:** `songs/example.json` now has an Intro (4 bars), Verse (8) and Chorus (8, with a snare fill in a 2-bar pattern) and the order Intro, Verse, Chorus, Verse, Chorus. The old single-loop example is kept as `songs/one-loop.json`, which the earlier manual scripts now use.

Code: `src/engine/SectionClock.*`, sections in `src/commands/Song.*`, `SongFile.cpp` and `Tools.cpp`, `src/app/SectionStrip.*`, `src/app/SongOrder.*`. Tests: `SectionTests`, section cases in `SynthEngineTests`, `ClipTests`, `MappingTests` and `ControlActionsTests`.

## Out of scope

- A linear timeline (an arrangement view with clips laid out over the whole song). Sections and the song order cover a live set, and a timeline is a large UI of its own.
- Different tempo per section, and tempo changes.
- Per-section mixer settings, and automation.
- Recording audio.
