# Manual test: phase 21, simpler screens and the new tools

Checks `docs/phase21-redesign.md` on the real machine. **No API calls** except step 16, which is optional (one or two requests).

**Needs:** the installer from GitHub (repo → **Actions** → the latest green **CI** run → **Artifacts** → **live-daw-setup**), your interface, Surge XT, one keyboard. For steps 13-14, a microphone and headphones.

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Run the installer and start the app from the Start menu. Don't install Python or anything else. | It opens on **Setup**, and nothing says Python is missing. The whole window fits your screen. | |
| 2 | Work down the four steps: your ASIO driver at 128 samples, the keyboard, your sample folder, Surge XT. | Each turns green. | |
| 3 | **Make** → **Song** → **Open...** `songs/example.json`. **Song → Save as...** into a new folder of your own. | The Make screen: sections at the top, tracks below. | |
| 4 | **+ Add a sound** → **Find a sound...**. Type `kick`. | Your own kicks are listed as you type. Click one: you hear it. | |
| 5 | Drag a kick onto the **Kick** row; press **Start**. | The row lights up as you hover. The drum changes, in time. **Undo** brings the old one back. | |
| 6 | **Freesound... → Add my key**, paste your key. Search `house drum loop 120`, press Enter, and drag a 120 BPM loop below the tracks. | A new track with the loop, **locked to the song at 124** for at least a minute. The kick doesn't drift. | |
| 7 | Change the tempo to 110, then 130, while it plays. | After a moment the loop follows. No click or gap; its pitch stays the same. | |
| 8 | Drag a WAV from Windows Explorer onto the tracks. | Same as step 5 or 6. | |
| 9 | **Swing and key** → a swing amount; then a key change of +2. | The off-beat steps move later. Synths and pitched loops go up; drums don't. | |
| 10 | Right-click a hat step: **Soft**, another **Accent**. | A shorter and a brighter step; you hear the difference. | |
| 11 | Synth riff → **Sound**. Turn some knobs in Surge while the song plays, then close Surge's window. | Surge's own window opens in front. The change is heard at once. After closing, Undo reads "Synth riff: edited sound" and works; Redo brings it back. | |
| 12 | Save, close the app, open it again. Then **Setup → Crash the plugin**. | Your edited sound is back both times. | |
| 13 | Headphones on. **Setup → Input** → your microphone's input. Go to **Play**, press **Mic off**. | It turns to **Mic ON** and you hear yourself. Write down whether the delay is comfortable. | |
| 14 | Hold **Throw** while you say a word. Then press **PANIC**, and **Unmute**. | The word echoes. PANIC silences everything, and the microphone **stays off** after Unmute. | |
| 15 | In Make, **Section... → Add words for the stage...**. Go to **Play** and launch that section. | The words show large beside the pads, and change with the section. | |
| 16 | (Optional, uses the API) In Make, ask Claude: "Make the hats softer on the off-beats and add a little swing". | One change you can undo. | |
| 17 | Play a whole set from the **Play** screen, by mouse and by controller. | Nothing you need is missing from the screen. Write down anything that is. | |

## Notes

Date, machine, build, pass or fail, and anything confusing:
