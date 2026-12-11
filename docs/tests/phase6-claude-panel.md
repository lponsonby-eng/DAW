# Manual test: phase 6, the Claude panel

Checks the Claude panel (`docs/phase6-claude-panel.md`): a change asked for during playback lands on the next bar and one Undo reverts it, plus Stop, PANIC, errors and a sidecar crash.

**Part 1 makes no API calls**: it uses scripted replies. **Part 2 calls the real Claude API** and costs a few cents (each message is roughly 3–5k input tokens, mostly cached after the first, at `claude-opus-5-5` with effort `low`). The panel shows the tokens used.

**Needs:** a build from `docs/tests/phase0-skeleton.md` steps 1–3, the ASIO interface at 128 samples, `songs/one-loop.json`, and Python 3.11 with the sidecar's requirements:

```bash
python -m pip install -r sidecar/requirements.txt
```

The app finds Python on the PATH (`python3.11`, `python`, `python3`). If it picks the wrong one, set `claudePython` to the full path in the settings file (`%APPDATA%\Live DAW\Live DAW.settings`, with the app closed): `<VALUE name="claudePython" val="C:\Python311\python.exe"/>`.

## Part 1: rehearsal, no API calls

With the app closed, add this to the settings file, with the full path to the file in your checkout:

```xml
<VALUE name="claudeScript" val="C:\path\to\DAW\sidecar\examples\rehearsal.json"/>
```

The scripted replies come in order, whatever you type, so do the steps in order. If you go wrong, restart the app (the script starts over).

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start the app and open `songs/one-loop.json`. | The Claude panel on the right says "Type a request and press Enter." The version line says "phase 6: Claude panel". | |
| 2 | Tick **Edits wait for the next bar**. Press **Play**. Click in the Claude box, type `drop the hats and bring the snare down`, press **Enter**. | "Starting the Claude sidecar...", then the reply streams in. Two changes are listed: a line for the 16th hats and one for the snare (track "clap"), each "Queued for the next bar." "Waiting for the next bar" lists both. | |
| 3 | Listen to the next bar line. | The 16th hats stop and the snare drops **exactly on the downbeat**, together. No glitch. The tokens line appears in the panel's status. | |
| 4 | Click outside the text box, then press **Undo** once (or Ctrl+Z). | Hats and snare are back as they were, together. Redo brings the change back; Undo again. | |
| 5 | Type `anything`, Enter. While "Claude is working..." shows, press **Stop**. | "Stopped." within a second; the button says Send again. Nothing changed. | |
| 6 | Hold a note on the test synth. Type `anything`, Enter, then press **Esc** while Claude is working (the cursor is still in the box). | PANIC: silence, MUTED, transport stopped, and the panel says "PANIC: stopped Claude...". Wait 30 s: the tempo stays as it was (the scripted reply would have set 200 BPM). Unmute. | |
| 7 | Type `anything`, Enter. | A red message: "Claude can't sign in. Run `ant auth login`..." The song is unchanged. | |
| 8 | In Task Manager, end the `python` process running the sidecar. Then type `are you there`, Enter. | The panel starts the sidecar again and Claude answers. (A new sidecar reads the script from the top, so you get the first scripted reply again; the song is stopped now, so its changes say "Applied.") | |
| 9 | Press **New conversation**. | The conversation clears; the song doesn't change. | |
| 10 | Close the app. | It closes at once; no `python` sidecar process is left in Task Manager. | |

Remove the `claudeScript` line from the settings file afterwards.

## Part 2: the real Claude (calls the API)

Sign in first, in the terminal you'll start the app from: `ant auth login` (or set `ANTHROPIC_API_KEY` there). Start the app from that terminal, so the sidecar inherits the sign-in.

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 11 | Open `songs/one-loop.json`, tick **Edits wait for the next bar**, press **Play**. Ask: `put the kick on every beat and take the hats out`. | Claude replies in a sentence or two. The changes are listed as queued, land together on the next downbeat, and you hear them. | |
| 12 | Press **Undo** once. | Everything from that request goes back at once. | |
| 13 | Ask: `make it 300 bpm`. | Claude gets an error from the tool (the limit is 240) and says so, or picks 240 and says so. The tempo never goes above 240. | |
| 14 | Ask: `bring the bass loop in at bar` followed by a bar a few bars ahead of the one shown under **Playing**. | The bass clip appears on that bar of the audio track and starts there. | |
| 15 | Ask something that needs a few steps, e.g. `make a new track called Rim with a snare on the offbeats, panned left`. | One or more queued changes; the new track appears and plays from the next bar. | |
| 16 | Stop the transport. Ask `swing the hats` (something the tools can't do). | Claude says it can't, and offers the closest thing. Nothing changes unless it says so. | |
| 17 | Note the token count in the panel's status. | Write it down with the results; it shows what a set's worth of requests costs. | |

## If something fails

- "Python 3.11 wasn't found" or "The Claude sidecar exited while starting": check `python -c "import anthropic"` works for the Python the app uses, or set `claudePython`.
- "Claude can't sign in": run `ant auth login` (or set `ANTHROPIC_API_KEY`) in the terminal you start the app from, restart the app, and send again. Never paste a key into the panel.
