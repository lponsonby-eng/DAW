# Project: Live DAW
Purpose: performing classic dance/pop songs live. Reliability beats features.

Stack: C++20 + JUCE (audio, MIDI, plugin hosting, UI). Python 3.11 sidecar for offline AI analysis.
Platform: Windows, ASIO driver, target buffer 128 samples or lower.

Hard rules:
- Never allocate memory, lock, or do file/network I/O on the audio thread.
- All AI/analysis work runs offline or on background threads, never in the live audio path.
- Plugins are hosted out-of-process where possible so a crashing plugin can't kill the show.
- Every feature needs a test or a manual test script in /docs/tests.
- The Claude panel never changes anything without going through the command schema in /src/commands.
- Keep a PANIC action (all notes off, mute, reset) reachable from both controllers.
- Small commits. Explain plans before large changes.

Folders: /src (C++), /analysis (Python), /docs, /songs (per-song JSON), /library (plugin and preset index)

## Transition note
The repo still holds the earlier browser prototype (React + Web Audio, in /src, /server) and the Surge preset tool in /tools/sound-match. They are being moved to this layout; see docs/migration-plan.md. Until that lands, treat the prototype as reference only and don't extend it.
