# Manual test: phase 19, show mode

Checks show mode (`docs/phase19-show-mode.md`) on the real machine: Claude can't change what the audience hears, and prepares new sections instead.

**Part 1: no API calls.** **Part 2: two requests to the real Claude, a few cents; optional.**

**Needs:** a build from `docs/tests/phase0-skeleton.md` steps 1–3 with ASIO at 128 samples; Python 3.11 set up as in `docs/tests/phase6-claude-panel.md`.

## Automated check first (1 minute)

In a Developer PowerShell, from the repo folder:

```
build\src\Release\livedaw_tests.exe "[show-mode]"
```

Expect **All tests passed**.

## Part 1: rehearsal, no API calls

With the app closed, add this to the settings file (`%APPDATA%\Live DAW\Live DAW.settings`), with the full path to the file in your checkout:

```xml
<VALUE name="claudeScript" val="C:\path\to\DAW\sidecar\examples\show-mode.json"/>
```

The scripted replies come in order, whatever you type, so do the steps in order. If you go wrong, restart the app (the script starts over).

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start the app and open `songs/example.json`. | The version line says "phase 19: show mode". The Claude panel has a **Show mode** tick box next to **New conversation**. | |
| 2 | Tick **Show mode**. | The panel's status adds "Show mode: Claude only prepares new sections." The MIDI monitor says "Show mode on". | |
| 3 | Press **Play**. Type `make a breakdown from the chorus, and speed it up`, press **Enter**. | A red line: **set_tempo** refused, "Show mode is on...". Then green lines: Breakdown made from Chorus, kick and snare patterns emptied in it. The tempo stays 124. The music doesn't change at all. | |
| 4 | Look at the section strip. | A 4th section, **Breakdown**, darker with a dashed purple outline and a "Claude" tag. | |
| 5 | Click **Breakdown** in the strip. | It launches as usual and plays at the section end: the chorus with no kick or snare. The dashed outline and tag are gone. | |
| 6 | Type `put a kick on 1 and 9 in the breakdown`, Enter. | A red line: **set_pattern** refused, "isn't one you made in show mode". Breakdown is unchanged. | |
| 7 | Untick **Show mode**, then tick it again. | The status line follows. Nothing else changes. | |
| 8 | Close and reopen the app. | **Show mode** is still ticked. | |

Remove the `claudeScript` line from the settings file afterwards.

## Part 2: the real Claude (calls the API, optional)

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 9 | With **Show mode** ticked and Verse playing, type `turn the bass down and make an 8 bar build-up from the verse with the hats on 16ths`. | Claude says it can't change the bass now (or tries and is refused), and makes a new greyed section from the verse with 16th hats. Nothing you hear changes until you launch it. | |
| 10 | Untick **Show mode** and ask `turn the bass down a little`. | It works as before: the bass goes down at the next bar. | |

## Notes

Write down anything Claude managed to change that you could hear while show mode was on: that would be a bug.
