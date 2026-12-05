# DAW

A web-based digital audio workstation, built with React, TypeScript, Vite and the Web Audio API.

![Screenshot](docs/screenshot.png)

## Features so far

- Transport: play / stop (Space), tempo, metronome
- Three synthesized drum tracks (kick, snare, hi-hat) with a 16-step pattern each
- Per-track volume, pan, mute and solo, summed into a master bus

## Getting started

```bash
npm install
npm run dev
```

Then open the URL Vite prints. Audio starts when you press Play, since browsers block sound until you click something.

| Command | What it does |
| --- | --- |
| `npm run dev` | Dev server with hot reload |
| `npm test` | Unit tests plus offline audio render tests |
| `npm run lint` | Lint with oxlint |
| `npm run build` | Type-check and build to `dist/` |

On Linux the render tests need the PipeWire library (`sudo apt-get install libpipewire-0.3-0`), which `node-web-audio-api` links against. macOS and Windows need nothing extra.

## How it's put together

```
src/
  project.ts          Project / track data model and the default song
  state.ts            Reducer: every edit to the project goes through here
  audio/
    timing.ts         Pure lookahead step scheduling
    mixer.ts          Channel strip (gain -> pan) and mute/solo rules
    instruments.ts    Synthesized drum voices and metronome click
    render.ts         Builds the mix graph and queues a step's sounds
    engine.ts         Real-time playback: AudioContext + lookahead timer
  components/         Transport and track rows
```

The engine uses the lookahead pattern: a timer wakes every 25 ms and queues the notes due in the next 100 ms on the audio clock. Timing stays sample-accurate even when the UI thread is busy. `render.ts` works with any `BaseAudioContext`, so tests render the same graph into an `OfflineAudioContext` and check the actual samples.
