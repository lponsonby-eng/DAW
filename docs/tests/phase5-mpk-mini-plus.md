# Manual test: phase 5, Akai MPK mini Plus

Checks the MPK mini Plus mapping (`controllers/akai-mpk-mini-plus.json`) on the real device, PANIC from the controller (including with the UI frozen), and that the keys still play the plugin. Design: `docs/phase5-controllers.md`.

**Needs:** a build from `docs/tests/phase0-skeleton.md` steps 1–3, the ASIO interface at 128 samples, the MPK mini Plus on USB, and `songs/one-loop.json`.

## Part 1: what the device sends (fills in the mapping)

The factory CC numbers couldn't be confirmed from Akai's documentation, so first record what your unit sends. The **MIDI monitor** (bottom right) shows each message and what it did.

| # | Do | Write down | Expect |
| --- | --- | --- | --- |
| 1 | Start the app. Look at **Controllers**. | | "MPK mini Plus ...: Akai MPK mini Plus". If it says "no mapping", note the exact device name shown. |
| 2 | Press **Stop**, **Play**, **Rec** on the MPK. | The message each shows (e.g. "MMC stop", "CC 116 = 127 ch1", "MIDI stop"). | Stop and Play show "-> stop" / "-> play". Rec shows "-> plugin" (not mapped). |
| 3 | Turn knobs 1–8. | The CC number of each, and whether the value goes 0–127 (absolute) or sits near 1 / 127 or 63 / 65 when turned slowly (relative). | CC 70–77 absolute: "-> Kick volume ..." etc., or a pickup note. |
| 4 | Hit pads 1–8 in bank A, then bank B. | The note number and channel of each. | Bank A notes 36–43 ch10 → mute tracks 1–8; bank B 44–51 → solo. |
| 5 | Play some keys, move the joystick. | | "-> plugin" for each. |

If anything differs, fix it with **Learn MIDI...** (part 3), or edit `controllers/akai-mpk-mini-plus.json` next to the app and restart, or tell Claude what you wrote down. Knobs that turned out to be relative need the file edited (`"knob": "relative"`), as learning assumes absolute.

## Part 2: playing the set

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 6 | **Use test synth**, then play the keys. | The test synth sounds; the pads don't trigger notes in it. | |
| 7 | Press **Play** on the MPK. | The example song plays. | |
| 8 | Turn knob 1 slowly from fully left. | "Kick volume: pickup, turn up to 0.90" until the knob reaches the kick's level, then the kick follows the knob smoothly. No jump. | |
| 9 | Stop turning, press **Ctrl+Z**. | The whole knob turn is undone in one step. Turn knob 1 again: it must pick up the restored level first. | |
| 10 | Pad 1 (bank A) twice. | Kick mutes, then unmutes; the **M** button follows. | |
| 11 | Pad 2 in bank B. | Snare solo; again to unsolo. | |
| 12 | Tick **Edits wait for the next bar**, hit pad 1 mid-bar. | The kick mutes exactly on the next beat 1. | |
| 13 | Press **Stop** once. | Playback stops. | |
| 14 | Play the song and hold a key on the test synth. **Double-tap Stop** quickly. | PANIC: silence within one block, MUTED, transport stopped; monitor shows "PANIC". **Unmute** on screen. | |
| 15 | Play again, holding a key. Click **Freeze UI 5 s (test)**, then at once double-tap **Stop** on the MPK. | Silence immediately, while the UI is still frozen. The UI catches up after 5 s showing MUTED. | |
| 16 | Unplug the MPK while the app runs, plug it back in. | Controllers shows it gone, then back within a second or two; its mapping works again. | |

## Part 3: MIDI learn

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 17 | **Learn MIDI... → Metronome**, then press **Rec** on the MPK. | Monitor: "learned ... -> metronome (saved to .../controllers/akai-mpk-mini-plus.json)". Rec now toggles the metronome. | |
| 18 | **Learn MIDI... → Track 5: Bass loop → Volume**, turn knob 8. | Knob 8 now moves the bass loop's volume (with pickup); it no longer moves track 8. | |
| 19 | **Learn MIDI... → Undo**, then press **Stop**. | "not learned: ... is PANIC's control". Stop still stops, double-tap still PANICs. | |
| 20 | **Learn MIDI... → Redo**, wait 15 s without touching anything. | "timed out". | |
| 21 | Restart the app. | The learned bindings are still there. | |

## Results

| Date | Interface / driver | Buffer | Tester | Result | Notes (what the device sends, from part 1) |
| --- | --- | --- | --- | --- | --- |
| | | | | | |
