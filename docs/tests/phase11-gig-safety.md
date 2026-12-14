# Manual test: phase 11, gig safety

Checks the safety features (`docs/phase11-gig-safety.md`) on the real machine:
- the master limiter;
- losing and getting back the audio interface;
- autosave and recovery after a crash;
- the warning for a controller without PANIC;
- the computer staying awake.

**No API calls.**

**Needs:**
- a build from `docs/tests/phase0-skeleton.md` steps 1–3, with ASIO at 128 samples;
- an **external** audio interface (USB) for steps 6–11; with ASIO4ALL on the built-in sound card, skip them;
- Surge XT, for step 4;
- the MPK mini Plus, with its MIDI input enabled in **Audio settings**;
- headphones or speakers at a **low** volume: steps 3–4 play loud signals on purpose.

## Automated check first (5 minutes)

In a Developer PowerShell, from the repo folder:

```
build\src\Release\livedaw_tests.exe "[limiter],[devicewatch],[autosave],[panic]"
```

Expect **All tests passed**.

## Steps

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start `Live DAW.exe`. | The version line says "phase 11: gig safety". The status panel has a line "Limiter (-1 dBFS): idle". | |
| 2 | Open `songs/one-loop.json` and press **Play**. | It sounds as before. The limiter line stays "idle", or shows only a dB or two on the loudest hits. | |
| 3 | Stop. Set **Tone level** to 0 dB and click **Test tone**. | The tone plays, a little quieter than full scale, and the limiter line says about "-1.0 dB now". Turn the tone off: the line goes back to "idle" within a second. | |
| 4 | Load Surge XT, pick a loud patch (e.g. a saw lead), and play a big chord on the MPK keys, hard, with the synth track's volume up. | No harsh clipping: it gets louder up to a point, then stops getting louder. The limiter line shows how much it took off, and "most" remembers the biggest. | |
| 5 | Close the app and start it again. | No "Recover" question: the last quit was clean and nothing was unsaved. | |
| 6 | Open `songs/one-loop.json` and press **Play**. While it plays, **unplug the audio interface's USB cable**. | Within about half a second, a red banner: "Audio interface lost: reconnecting... (N s)", counting. The song is stopped (Play shows as stopped). The app doesn't freeze or crash. | |
| 7 | Wait more than 10 seconds. | A **Use another device...** button appears on the left of the banner. Don't click it yet. | |
| 8 | Plug the interface back in. | Within a few seconds the banner turns green: "Audio back after N s - press Play to go on". The song does **not** start by itself. | |
| 9 | Press **Play**. | It plays normally, with no hanging note from before the unplug. After 5 s the green banner goes. | |
| 10 | While playing, hold a key on the MPK and unplug the interface again. Release the key, plug back in, press Play. | No stuck note when the sound returns. | |
| 11 | Unplug once more and wait for **Use another device...**. Click it and choose the laptop's own output (e.g. "Windows Audio" or your speakers). | Sound comes out of the laptop. The banner goes. Afterwards, choose your interface again in **Audio settings** before going on. | |
| 12 | Click a few drum steps so the title shows `*` (unsaved). Wait 3 seconds. Then open **Task Manager**, find **Live DAW**, and **End task**. | The app is gone. | |
| 13 | Start the app again. | It asks: "Live DAW didn't close properly. Recover the unsaved changes to "..." from HH:MM?" with **Recover** and **Discard**. The time is when you clicked. | |
| 14 | Click **Recover**. | The song opens with your clicked steps, marked `*`. The bass loop still plays when you press Play (its file is found from the song's folder). The song file itself hasn't changed: check by opening it again later, or by its date in Explorer. | |
| 15 | Click **Save**, then close and reopen the app. | No question: saving cleared the autosave. | |
| 16 | Click a step (so `*`), wait 3 s, close the app normally with the X, and reopen it. | It asks "Live DAW was closed without saving. Recover...". Click **Discard**: the song opens as it was last saved. | |
| 17 | Look at the **Controllers** part of the right-hand panel with the MPK connected. | The MPK shows its mapping and there's **no** "WARNING: no PANIC" line. | |
| 18 | Connect another MIDI controller (any keyboard or pad controller), enable it in **Audio settings**. | Unless it's mapped with a PANIC control, a line reads "WARNING: no PANIC on *its name* - Learn MIDI... > PANIC". Use **Learn MIDI... > PANIC** and press a button on it: the warning goes. (The Keystation Mini 32 has its own mapping and shows no warning: see `docs/tests/keystation-mini-32.md`.) | |
| 19 | Set Windows to turn the screen off after 1 minute (Settings > System > Power). Leave the app running, idle, with another window (e.g. a browser) in front, for 2 minutes. | The screen stays on. Close the app: after a minute the screen goes off as set. Put the setting back. | |

## What to send back

- Your interface's name, and the "Audio back after N s" time from step 8.
- In step 4: whether you heard any harshness, and the "most" figure.
- Any step that didn't match: the number and what happened.
