# Manual test: phase 1, first sound

Run this on the Windows performance machine with the audio interface you'll gig with. Automated tests can't cover it, because they don't have a real ASIO driver.

**Needs:** a build from `docs/tests/phase0-skeleton.md` steps 1–3, the interface plugged in with its ASIO driver installed, and headphones or monitors at a **low** volume.

**Pass means:** sound at 128 samples or less, 10 minutes with no dropouts, and PANIC silencing everything within one block.

## Steps

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start `Live DAW.exe` for the first time (delete `%APPDATA%\Live DAW\Live DAW.settings` first if it exists). | Window opens. The status box shows the device type **ASIO**, your interface's name and a buffer of 128 samples (or the nearest size the driver offers). | |
| 2 | Click **Audio settings...** Pick your interface under ASIO if it isn't already selected, and set the buffer to **128** or lower. Close the dialog. | The status box shows the new buffer, its length in ms, and the output latency. If the buffer is above 128, a line says so. | |
| 3 | Click **Test tone**. | A steady 440 Hz tone at -20 dB, with no click at the start. | |
| 4 | Drag **Tone level** from -60 dB to 0 dB and back. | The volume follows smoothly, with no crackle. | |
| 5 | Leave the tone running for **10 minutes**. Use the machine normally meanwhile (open a browser, move windows). | No clicks or dropouts heard. Afterwards, **Driver dropouts** reads 0 (or "n/a" if the driver doesn't report them) and **Engine overruns** reads 0. Note the peak load: ______ % | |
| 6 | Press **PANIC**. | Silence at once, with no click. The red **MUTED** banner appears, **Test tone** turns off, and PANICs goes up by 1. | |
| 7 | Click **Test tone** while still muted. | Still silent: muted means muted until you unmute. | |
| 8 | Click **Unmute**. | The tone comes back with a short fade-in. The banner goes away and Unmute greys out. | |
| 9 | Click anywhere in the window, then press **Esc**. | The same as step 6. | |
| 10 | Unmute, turn the tone on, then click into the tone level box and press **Esc**. | PANIC still fires. | |
| 11 | Open Audio settings, switch to another buffer size (e.g. 64, then back to 128) while the tone plays. | The audio restarts cleanly and the status box updates. Peak load is reset. | |
| 12 | Quit and start the app again. | The same device and buffer size come back without opening Audio settings. | |
| 13 | Unplug the interface (or switch it off) while the tone plays, then plug it back in. | The app doesn't crash. Note what happens: ______ | |

## Results

| Date | Interface / driver | Buffer | Sample rate | Peak load | Dropouts | Tester | Result |
| --- | --- | --- | --- | --- | --- | --- | --- |
| | | | | | | | |

## Notes

- "Within one block" in step 6: the engine fades to zero over min(2 ms, one buffer), so at 128 samples and 48 kHz the tone is gone within 2.7 ms. The automated test `PANIC silences by the end of the next block` checks this at buffer sizes from 16 to 1024.
- If step 5 shows dropouts, write down the buffer size and what else was running. Try 256 samples to check whether it's the machine or the driver before changing code.
- Step 13 is information gathering. Handling device loss properly comes later.
