# Phase 20 design: ready for real use

Part of `docs/roadmap.md`, phase 20. Designed and built without a go-ahead step, as agreed on 2026-12-13, except the licence, which is the musician's decision (below).

## What a musician gets

- **An installer for Windows** (`Live DAW Setup.exe`): installs the app, its plugin host, the Claude and analysis sidecars, the example songs and controller mappings into Program Files, with a Start menu entry and an uninstaller. CI builds it on every push, so a fresh one is always in the Actions tab.
- **First-run setup:** the first start opens a **Setup** window with four steps, each showing whether it's done and a button that does it:
  1. the audio device (ASIO, 128 samples);
  2. controllers (which are connected, and whether PANIC is mapped on each);
  3. sample folders (where the sample browser looks);
  4. Python for Claude and the analysis, and a plugin (Surge XT).
  Nothing in it is required; **Setup...** opens it again later.
- **Crash reports you can send:**
  - the app keeps a **session log** (what you pressed, what Claude changed, device changes), the last 2,000 lines, in `%APPDATA%\Live DAW\logs`;
  - if the app crashes, it writes a **crash report** there: the version, the time, where it crashed (a stack trace) and the last 200 lines of the log; on Windows also a minidump file for debugging;
  - the next start says so and offers **Show the report**, alongside the existing offer to recover unsaved changes.
- **A profiling pass at 64 samples:** a benchmark runs the engine with a full song (drums, synth tracks, clips, effects, sections) at 64 samples and reports the average and worst block time against the 1.33 ms budget. Results and any fixes go into this doc.

## The JUCE licence (your decision)

JUCE 8 is dual-licensed: AGPLv3, or JUCE's own licence with tiers by revenue (Starter free up to $20k a year, Indie up to $300k, Pro beyond, as JUCE's announcement sets them out; check the current EULA on juce.com).
- **Using the app yourself, not distributing it:** nothing to decide; any choice works.
- **Sharing the app or its source with others:** either publish all the source under AGPLv3 (the repo is already public), or take a JUCE licence (Starter if the app brings in under $20k a year).
- **Selling it, or closed source:** a JUCE licence at the tier that matches the revenue.

The build is the same either way. Until you choose, the installer's licence page says the app is a personal build, not for redistribution.

**Decided 2026-12-14:** the app is only for the owner's own use and performances, and won't be shared. So nothing needs choosing: JUCE's licence only matters when the app or its source goes to someone else. If that ever changes, the options above still apply. The installer's licence page says the same.

## Choices

- **Inno Setup** for the installer: free, scriptable, already on GitHub's Windows runners. No code signing (it needs a paid certificate): Windows SmartScreen will warn on first run; "More info → Run anyway".
- **Python isn't bundled**: it's large and has its own installer; setup checks for it and links to it.
- **Crash reports stay on the machine;** nothing is sent anywhere. You attach one to a message if you want help.
- **The session log is plain text** and never holds API keys or file contents, only actions and names.

## Where it lives

- `src/logs`: the session log and crash report text (pure, tested).
- `src/app/CrashHandler`, `src/app/SetupWindow`: the crash hook and the setup window.
- `installer/LiveDAW.iss` and a CI job.
- `src/tests/ProfileTests.cpp`: the benchmark (tagged `[.profile]`, so it only runs when asked).

## Tests

- The session log: lines with times, the size cap and rotation, the previous session kept; the crash report's text; finding reports newer than the last start.
- The benchmark runs on CI (but doesn't fail on speed there: CI machines are shared).
- Manual script `docs/tests/phase20-ready-for-real-use.md`: install, first run, a deliberate crash (a hidden test key), uninstall.

## Steps (one commit each)

1. The session log and crash reports.
2. The setup window.
3. The installer and its CI job.
4. The profiling pass, the manual script, docs and version line.

## As built

- As designed. The session log is `src/logs/SessionLog`; the crash hook is `src/app/CrashHandler` (JUCE's crash handler, which on Windows also gets the exception for the minidump); Setup is `src/app/SetupWindow`; the installer is `installer/LiveDAW.iss`.
- The log takes every line the MIDI monitor shows (so launches, learning and controller actions), edits by name (a knob drag is one line, not one per move), Claude's changes, Playing and Stopped, and PANIC.
- A deliberate crash key (Ctrl+Alt+Shift+F12) works only with `testCrashKey` set in the settings file, so it can't be hit by accident on stage.
- The profiling benchmark is `src/tests/ProfileTests.cpp`, hidden behind the `[.profile]` tag; it doesn't run in CI, where the shared machines make timings meaningless.

### Profiling results (Linux container, 4 cores, 2026-12-14)

The engine alone, no plugin and no audio files loaded; 30 s of playing each:

| Song | Block | Mean | 99th percentile | Budget |
| --- | --- | --- | --- | --- |
| `example.json` (7 tracks, 3 sections, song order) | 64 samples | 9–15 µs (about 1%) | 27–50 µs | 1,333 µs |
| `example.json` | 128 samples | 21–29 µs (about 1%) | 52–80 µs | 2,667 µs |
| every track sending to reverb and delay, ducking | 64 samples | 9–14 µs (about 1%) | 22–42 µs | 1,333 µs |
| same | 32 samples | 7–8 µs (about 1%) | 18–36 µs | 667 µs |

The worst single blocks varied from 100 µs to 3 ms between runs, and landed at different places each time (not on bar lines or section changes). Measured on the thread's own CPU time they stayed under 0.5 ms, so the rest was this shared machine pausing the thread, not engine work. No change to the engine was needed. The real test is manual step 14: the plugin host (Surge) costs far more than the engine, and only the Windows machine with ASIO at 64 samples can show it.
