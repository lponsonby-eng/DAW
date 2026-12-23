# Manual test: phase 20, ready for real use

Checks the installer, first-run setup, crash reports and the engine's speed (`docs/phase20-ready-for-real-use.md`) on the real machine.

**No API calls**.

**Needs:** the installer from GitHub: the repo's **Actions** tab → the latest green **CI** run → **Artifacts** → **live-daw-setup** (a zip holding `Live DAW Setup 0.1.0.exe`). For step 14, the build from `docs/tests/phase0-skeleton.md`.

## Steps

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Run `Live DAW Setup 0.1.0.exe`. | Windows SmartScreen may warn (the installer isn't signed): **More info → Run anyway**. The setup wizard opens. | |
| 2 | Click through: the licence page, then the options. Tick **Create a desktop shortcut**. | The licence page says it's a personal build, not for redistribution. It installs to `C:\Program Files\Live DAW`. | |
| 3 | Leave **Start Live DAW** ticked and finish. | The app starts. Because it's the first start, it opens on the **Setup** screen, with four steps. | |
| 4 | In Setup, click **Audio settings...** and choose your interface's ASIO driver at 128 samples. | Step 1 turns green and shows the driver and buffer. At 256 samples it would stay amber and say to choose 128 or less. | |
| 5 | Plug in the MPK and tick it under MIDI inputs. | Step 2 lists it. If its mapping has PANIC, the step is green; if not, it says "No PANIC on ..." until you Learn MIDI... > PANIC. | |
| 6 | Click **Find a sound...**, then **My folders... → Add a folder**. Then **Load plugin...**, choose Surge XT. | Steps 3 and 4 turn green. | |
| 7 | Click **Make**. Close the app, start it from the Start menu. | It opens on Make. **Setup** at the top goes back. | |
| 8 | Play a song for a minute, press a few things, then close the app. Open `%APPDATA%\Live DAW\logs`. | `session.log` has a line for each thing you did (Playing, Stopped, edits, sections launched), each with its time. After the next start, the last one is `previous session.log`. | |
| 9 | Close the app. In `%APPDATA%\Live DAW\Live DAW.settings`, add `<VALUE name="testCrashKey" val="1"/>` before `</PROPERTIES>`. Start the app, press **Play**, then **Ctrl+Alt+Shift+F12**. | The app closes at once (the deliberate crash). | |
| 10 | Start the app again. | A box: "Live DAW crashed last time", with the report's path. **Show the report** opens the logs folder with it selected. If you had unsaved edits, the recovery question also appears. | |
| 11 | Open the report. | It has the version, the time, "exception 0xC0000005", a stack, and the session log's last lines ending with "Test crash". A `.dmp` file with the same name is next to it. Remove the `testCrashKey` line from the settings afterwards. | |
| 12 | Run the installer again over the top. | It installs without questions about Python, and your settings and songs are unchanged. | |
| 13 | Uninstall from **Settings → Apps → Live DAW**. | The app, shortcuts and Program Files folder are gone. `%APPDATA%\Live DAW` (settings, logs) and your songs are still there. | |
| 14 | In a Developer PowerShell in the repo folder, with the ASIO interface at 64 samples: `build\src\Release\livedaw_tests.exe "[.profile]"`. Then run the app at 64 samples with `songs/example.json` and Surge for 10 minutes. | The test prints the engine's mean and worst block times: the mean should be a few percent of the budget at most. In the app, Driver dropouts and Engine overruns stay 0 and the peak load stays under 70%. Write down the numbers. | |

## Notes

Write down the peak load at 64 and 128 samples, and anything the installer or Setup got wrong.
