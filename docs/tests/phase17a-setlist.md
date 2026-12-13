# Manual test: phase 17a, the setlist

Checks the setlist (`docs/phase17a-setlist.md`) on the real machine:
- a show's songs in order, moving from one to the next with **Next song**;
- the next song's audio ready the moment it opens;
- unsaved changes never lost on the way.

**No API calls.**

**Needs:** a build from `docs/tests/phase0-skeleton.md` steps 1–3 with ASIO at 128 samples; Surge XT loaded with **Load plugin...** as in `docs/tests/phase2-plugin-host.md`.

## Automated check first (1 minute)

In a Developer PowerShell, from the repo folder:

```
build\src\Release\livedaw_tests.exe "[setlist]"
```

Expect **All tests passed**.

## Steps

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start `Live DAW.exe`. | The version line says "phase 17a: setlist". Next to **Unmute** there are **Setlist...** and **Next song (no setlist)**, greyed out. | |
| 2 | **Setlist... → Open...** → `songs/example-show.livedaw-set`. | The window lists 1. example, 2. one-loop. | |
| 3 | Double-click **example**. | It opens (Intro, Verse, Chorus). In the Setlist window it's marked ▶ and green; **one-loop** is marked NEXT. The main window's button reads **Next song: one-loop**. | |
| 4 | Press **Play**, launch **Verse**, then press **Next song** partway through the verse. | The button turns orange: "Next song: after this section". The verse plays to its last bar and stops exactly on the bar line, with no note cut off early and none from the next bar. Then **one-loop** opens at once, stopped. | |
| 5 | Look at the status panel straight after step 4, then press **Play**. | No "loading" shows for the bass loop; it plays from the first bar. | |
| 6 | Double-click **example** again, press **Play**, press **N** (the key), then **N** again. | The first N arms Next song (orange); the second calls it off: the song keeps playing past the section's end. | |
| 7 | Press **N**, then **Stop** (Space) before the section ends. | The song stops, and does **not** move on: the button goes back to "Next song: one-loop". | |
| 8 | With the song stopped, press **N**. | one-loop opens at once. | |
| 9 | Click a few drum steps in one-loop, then press **Next song**... | ...nothing happens: one-loop is the last song (the button says "end of setlist"). Double-click **example** instead: "Save the changes to this song?" asks Save / Discard / Cancel. **Cancel** keeps one-loop open with your edits; doing it again with **Discard** opens example and loses them. | |
| 10 | Edit a step in example, press **Play**, then **Next song**. | The Save question comes up now, while the song keeps playing. **Save** writes the file, and the button turns orange; the next song opens when the section ends. | |
| 11 | **Setlist... → New...**, save it as `Test.livedaw-set` in the songs folder, then **Add songs...** and pick both example songs (Ctrl-click). Select one and **Move down** / **Move up** / **Remove**. | Each change shows at once. Open `Test.livedaw-set` in Notepad: it lists the songs by file name only (no full paths), in the order shown. | |
| 12 | Close the app and start it again. | The same setlist and the same song are open; ▶ and NEXT are where they were. | |
| 13 | **Learn MIDI... → Next song**, then press a spare MPK pad or button. Press **Play** and press that button. | It arms Next song like the on-screen button. | |
| 14 | Rename `one-loop.json` in Explorer, then press **Next song** to reach it. | "Couldn't open the song" names the missing file; the current song stays open. Rename it back. | |
