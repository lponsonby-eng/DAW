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
