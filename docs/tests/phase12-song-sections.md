# Manual test: phase 12, song sections

Checks song sections (`docs/phase12-song-sections.md`) on the real machine:
- launching sections on the beat from the screen, the number keys and the MPK pads;
- editing one section while another plays;
- 2- and 4-bar drum patterns;
- following the song order;
- old songs opening as before.

**No API calls**, except optional step 22 (one Claude request, a few cents).

**Needs:**
- a build from `docs/tests/phase0-skeleton.md` steps 1–3, with ASIO at 128 samples;
- Surge XT loaded (or **Use test synth**), for the synth riff;
- the MPK mini Plus, with its MIDI input enabled in **Audio settings**, for steps 17–19.

The example song is at 124 BPM: one bar is just under 2 seconds, so a 4-bar intro lasts about 8 seconds.

## Automated check first (5 minutes)

In a Developer PowerShell, from the repo folder:

```
build\src\Release\livedaw_tests.exe "[sections]"
```

Expect **All tests passed**.

## Steps

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start `Live DAW.exe`. | The version line says "phase 12: song sections". | |
| 2 | **Open...** → `songs/example.json`. | Title "Example: intro, verse, chorus". Above the tracks, a strip of three sections: **1 Intro** (4 bars), **2 Verse** (8 bars), **3 Chorus** (8 bars). Intro has a white outline: it's the one shown in the grid. Below the strip: "Switch at section end", "Follow song order" (unticked), **Order...**, and Bar buttons 1–4. | |
| 3 | Press **Play**. | The intro plays: kick, offbeat hats and the synth riff, no snare or bass. Its button fills in, and a thin bar along its bottom shows how far through its 4 bars it is. After 4 bars it starts again, seamlessly. | |
| 4 | While the intro plays, click **Verse** early in the intro's 4 bars. | Verse's button flashes: it's waiting. The intro carries on to the end of its 4 bars, then the verse comes in **exactly on the downbeat**: snare and bass loop start, the riff stops. No gap, no double kick. The grid now shows the verse. | |
| 5 | Choose **Switch at next bar** in the drop-down. Click **Chorus** in the middle of a bar. | The chorus comes in on the next bar line, not at the end of the verse's 8 bars. 16th hats join, and every second bar has a snare fill at the end. | |
| 6 | Press **1**, then **2**, then **3** on the computer keyboard, a few bars apart. | Each launches its section at the next bar line, as in step 5. | |
| 7 | While the chorus plays, **Alt-click Intro**. | The grid shows the intro (outlined) but the chorus keeps playing. There is no playhead in the grid, because the intro isn't playing. | |
| 8 | Still in the intro, click a few kick steps on and off. Then click **Intro** (no Alt). | The chorus is unaffected. When the intro comes in, it plays with your changes. | |
| 9 | Click **Chorus**. In the grid, click Bar **2**. | The snare row shows the fill: steps 5, 13 and 16 lit. Bar 2's playhead shows only while the chorus plays its second, fourth, sixth... bar. The 1-bar tracks show the same steps on every Bar button. | |
| 10 | Right-click the **Kick** name → **2 bars**. Click Bar **2**, then add a kick on step 15. | Bar 2 starts as a copy of bar 1. You hear the extra kick every second bar. **Undo** takes it out, then undo again puts the kick back to 1 bar. | |
| 11 | Press **Stop**. Click **Verse**. | Nothing plays; Verse is filled in, showing that Play will start there. Press **Play**: the verse starts at once, on its first bar. | |
| 12 | Right-click **Chorus** → **Duplicate**. | A fourth section **Chorus 2** appears to its right, outlined, with the same parts. Change a few steps in it. Undo twice: the changes go, then Chorus 2 goes. | |
| 13 | Right-click **Verse** → **Rename...**, type `Verse A`, press Enter. Then right-click → **Length** → **4 bars**. | The button reads "Verse A", 4 bars. The bass loop still plays in it. Undo twice puts the name and length back. | |
| 14 | Click **+**. | A new **Section 4**, 4 bars, appears and is shown in the grid, empty. It doesn't play until you launch it. Launch it: silence for 4 bars apart from what you add. Right-click it → **Delete**: it's gone, and the song goes back to a section that exists. | |
| 15 | Stop. Tick **Follow song order**. Click **Order...**. | A "Song order" window lists: 1. Intro, 2. Verse, 3. Chorus, 4. Verse, 5. Chorus, with "Loop back to the start at the end" unticked. | |
| 16 | Click **Intro** in the strip, then press **Play** and leave it for about 70 seconds. | It plays Intro, Verse, Chorus, Verse, Chorus, each once, each change on the downbeat; the green mark in the order window follows. After the last chorus, the song **stops by itself**. | |
| 17 | Tick **Loop back to the start at the end** and play through again (or launch Chorus by hand to get to the end sooner). | After the last chorus it goes back to the intro and carries on. | |
| 18 | While following the order, launch **Verse** by hand during the intro. | At the intro's end it goes to the verse, then on through the list from that verse (Chorus next). | |
| 19 | In the order window, select **3. Chorus** → **Move down**, then **Remove** an entry, then **Add section...** → Intro. | The list changes each time; each change is one **Undo** in the main window. | |
| 20 | On the MPK, press **PROG CHANGE** so the pads send program changes. Press pads 1, 2 and 3 a few bars apart. | Sections 1–3 launch, as clicks do. The MIDI monitor shows a program change and "launch Intro" etc. **If it shows program numbers that aren't 0, 1, 2**, write them below: the mapping guessed 0–15. | |
| 21 | Press the MPK's **>>** (forward) button. | The next section to the right launches ("next section" in the monitor). Press **PAD** mode again: the pads go back to drum mutes and solos. | |
| 22 | *Optional, one Claude request:* ask Claude `add a 4-bar bridge with just kick and hats, and put it before the last chorus in the song order`. | A **Bridge** section appears with those parts, and the order window shows it before the last Chorus. One undo takes it all out. | |
| 23 | While a section is waiting to start (flashing), press **PANIC**. | Silence at once, no hung synth notes. Unmute and press Play: it plays from the section that was waiting, cleanly. | |
| 24 | **Save as...** `sections-test.json`. Open another song, then open `sections-test.json` again. | The sections, their parts and lengths, the order and the loop setting are all as saved. In a text editor, the file has `"version": 6` (3 if you removed the effects and the Chords track), a `"sections"` list and `"parts"` under each track. | |
| 25 | **Open...** → `songs/one-loop.json` (the example from before sections). Press Play. | One section, **A**, 2 bars long (the synth riff's length). It sounds exactly as it did in phase 11. **Save as...** a copy: in a text editor it still has `"version": 2` and no `"sections"`, so an older build can open it. | |
| 26 | Open `songs/example.json`, play the chorus and press **R** to record. Play some notes on the keys, then launch **Verse**. | The notes go into the chorus's synth part (the riff row shows them in the chorus only). When the verse starts, the take ends by itself. One undo removes the take. | |

## Results

| Date | Machine | Build | Pass/fail | Notes (MPK program numbers from step 20) |
| --- | --- | --- | --- | --- |
| | | | | |
