# Claude sidecar

Python 3.11. The live DAW's link to Claude: the app's Claude panel sends it a conversation over a local socket, and it streams Claude's reply back. It holds no song state and runs no tools; the app validates every tool call and turns it into commands with undo. Design: [`docs/phase6-claude-panel.md`](../docs/phase6-claude-panel.md).

The app starts it when you first use the Claude panel (`python run.py --port N --token-file F`); you don't run it yourself.

## Setup

```bash
python -m pip install -r requirements.txt
```

Then sign in, in the terminal you start the app from:

```bash
ant auth login
```

or set `ANTHROPIC_API_KEY` in the environment instead. The app never asks for a key and never stores one.

## Scripted mode (no API calls)

`--script replies.json` plays back canned replies instead of calling Claude, for tests and rehearsals. The format is described in `claude_sidecar/scripted.py`. The app uses it when the setting `claudeScript` names a file; `examples/rehearsal.json` goes with the manual test `docs/tests/phase6-claude-panel.md`.

## Tests

```bash
python -m pytest -q
```

Nothing in the tests calls the API: the SDK's stream is replaced by a fake, and the protocol tests use the scripted mode.
