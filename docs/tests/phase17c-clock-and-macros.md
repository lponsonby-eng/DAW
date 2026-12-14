# Manual test: phase 17c, MIDI clock out and performance macros

Checks MIDI clock and the held macros (`docs/phase17c-clock-and-macros.md`) on the real machine:
- Repeat and Throw from the screen and from the MPK's pads;
- another piece of gear (or a MIDI monitor) following the song's tempo.

**No API calls.**

**Needs:** a build from `docs/tests/phase0-skeleton.md` steps 1–3 with ASIO at 128 samples; the MPK mini Plus. For steps 10–15, something that takes MIDI clock: a drum machine or synth with an arpeggiator on a MIDI interface, or **loopMIDI** plus **MIDI-OX** (both free) to watch the messages.

## Automated check first (1 minute)

In a Developer PowerShell, from the repo folder:

```
build\src\Release\livedaw_tests.exe "[macros]"
```

Expect **All tests passed**.

## Steps

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start `Live DAW.exe`, open `songs/example.json`. | The version line says "phase 17c: clock and macros". Under the tracks: a row of song buttons ending in **Samples...** and **Recreate...**, then the performance row: **Filter**, **Repeat 1/8**, **Throw**, **Clock: off**. | |
| 2 | Launch **Chorus**, press **Play**, then hold **Repeat 1/8** for two beats and let go. | On the next 1/8 line the last 1/8 note stutters in time; no clicks. The button is orange while held. When you let go, the song is back exactly where it would have been (it kept going underneath). | |
| 3 | Right-click **Repeat** and choose **1/16**, then **1/32**; hold it each time. | Faster stutters; the button reads "Repeat 1/16", "Repeat 1/32". Back to **1/8** after. | |
| 4 | Hold **Throw** for one beat on a snare, then let go. | The mix echoes in time with the song's delay and dies away by itself, even on tracks with no delay send. | |
| 5 | Hold **Repeat** and press **PANIC** while holding. | Silence, and Repeat is off (not orange) when you **Unmute**, even if you're still holding the mouse. | |
| 6 | **Learn MIDI... → Beat repeat (hold)**, then press an MPK pad. Do the same for **Echo throw (hold)** with another pad. | The MIDI monitor shows the binding each time. | |
| 7 | Play, then hold the Repeat pad. | Same as step 2, and the on-screen **Repeat** lights while the pad is down. Let go: it stops at once. | |
| 8 | Hold the Throw pad on a beat. | Same as step 4; **Throw** lights. | |
| 9 | Close and restart the app. | The repeat length you chose is remembered; the pads still work. | |
| 10 | Connect the clock gear (or start loopMIDI and MIDI-OX listening to its port). **Clock: off → (that output)**. | The button names the output. | |
| 11 | Leave the song stopped. | The gear shows 124 BPM (the example's tempo), or MIDI-OX shows a steady stream of "Timing Clock" (F8). | |
| 12 | Press **Play**. | MIDI-OX shows **Start** (FA). A drum machine starts on bar 1 with the song, and stays in time for a minute. | |
| 13 | Change the tempo to 100 while playing. | The gear follows within a beat. | |
| 14 | Press **Record** (notes) while stopped, for a count-in. | Start comes after the count-in bar, on bar 1, not at the first click. | |
| 15 | Press **Stop**. | MIDI-OX shows **Stop** (FC); the drum machine stops. **Clock → Off** stops the clock messages. | |
