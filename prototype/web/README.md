# DAW browser prototype

> **Reference only.** This was the first prototype of the live DAW. The real app is being built natively (C++/JUCE); see the repository's `CLAUDE.md` and `docs/migration-plan.md`. Its ideas (command schema, Claude panel, next-bar edits, undo) are being ported; don't extend this code.

A web-based digital audio workstation, built with React, TypeScript, Vite and the Web Audio API.

![Screenshot](docs/screenshot.png)

## Features so far

- Transport: play / stop (Space), tempo, metronome
- Synthesized drum tracks (kick, snare, hi-hat) with a 16-step pattern each
- Per-track volume, pan, mute and solo, summed into a master bus
- Undo / redo for every change (Ctrl/⌘+Z, Ctrl/⌘+Shift+Z)
- **Claude panel**: ask for changes in plain words while you play ("kick on every 4th beat", "pan the hats left", "add a second hat track on the offbeats"). Claude edits the song through the same commands as the UI. While playing, its edits queue up and land together on the next bar line, shown in a "Next bar" banner. One undo reverts a whole batch.

![Claude panel](docs/claude-panel.png)

## Getting started

```bash
npm install
npm run dev
```

Run these from `prototype/web/`. Then open the URL Vite prints. Audio starts when you press Play, since browsers block sound until you click something.

### Connecting Claude

The Claude panel calls the Claude API through the dev server, so your credentials never reach the browser. Before `npm run dev`, either sign in with the Anthropic CLI:

```bash
ant auth login
```

or set an API key from the Claude Console:

```bash
export ANTHROPIC_API_KEY=...
```

API usage is billed to that Console account. Optional settings:

| Variable | Default | Meaning |
| --- | --- | --- |
| `CLAUDE_MODEL` | `claude-opus-5-5` | Model to use |
| `CLAUDE_EFFORT` | `low` | Thinking effort: `low` answers fastest for live play; `medium`/`high` for bigger arranging requests |

`npm run build && npx vite preview` serves the built app with the same `/api/claude` route.

| Command | What it does |
| --- | --- |
| `npm run dev` | Dev server with hot reload |
| `npm test` | Unit tests plus offline audio render tests |
| `npm run lint` | Lint with oxlint |
| `npm run build` | Type-check and build to `dist/` |

On Linux the render tests need the PipeWire library (`sudo apt-get install libpipewire-0.3-0`), which `node-web-audio-api` links against. macOS and Windows need nothing extra.

## How it's put together

```
server/
  claude.ts           POST /api/claude: one streamed Claude turn (NDJSON)
src/
  project.ts          Project / track data model and the default song
  state.ts            Actions + reducer: the command vocabulary for UI and Claude
  store.ts            Project store: undo/redo, edits queued for the next bar
  claude/
    tools.ts          Tool definitions and validation (shared with the server)
    prompt.ts         System prompt and the project summary sent each turn
    session.ts        The tool loop, run in the browser against the live project
  audio/
    timing.ts         Pure lookahead step scheduling
    mixer.ts          Channel strip (gain -> pan) and mute/solo rules
    instruments.ts    Synthesized drum voices and metronome click
    render.ts         Builds the mix graph and queues a step's sounds
    engine.ts         Real-time playback: AudioContext + lookahead timer
  components/         Transport, track rows, Claude panel
```

Claude's tool calls run in the browser, so they act on the live project. Each is validated, turned into ordinary actions, and either applied at once (stopped) or queued; the engine applies the queue just before it schedules the next downbeat, and timed mixer moves land on that downbeat too.

The engine uses the lookahead pattern: a timer wakes every 25 ms and queues the notes due in the next 100 ms on the audio clock. Timing stays sample-accurate even when the UI thread is busy. `render.ts` works with any `BaseAudioContext`, so tests render the same graph into an `OfflineAudioContext` and check the actual samples.
