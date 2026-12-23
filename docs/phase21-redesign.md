# Phase 21: simpler screens, and the gaps against other DAWs

Approved 2026-12-23, after comparing the app with Ableton Live, Bitwig, FL Studio, Logic Pro and Gig Performer. Built in this order, one commit or more each:

1. **Three screens.** *Make* builds songs, *Play* performs them, *Setup* holds everything technical.
2. **Loops that follow the song's tempo**, and clips and synths that change key.
3. **The synth's own window**, and any plugin's sound saved with the song.
4. **Drum feel:** louder and softer hits, and swing.
5. **One sound search, and drag and drop.**
6. **Words on stage, and a microphone or instrument input.**
7. **One installer with the Python helper inside.**

Left out on purpose: a full timeline, mastering, score writing, AI-generated audio. Left for later: recording knob moves, blending two songs.

## Screens: choices

- PANIC and Start/Stop sit in the same place, top right, on every screen. The window opens no larger than the display and lays out down to 960 x 600. F11 is full screen.
- In Make, a click on a section edits it and (when stopped) sets where Start begins; it never cuts into what's playing. Keys 1-9 still launch. In Play, a click launches.
- Play locks undo, redo and recording takes, and turns Claude's show mode on; going back to Make turns it off again if Play turned it on. Mixer moves, sections and performance effects still work.
- The app reopens on Play if that's where it was, so a crash mid-show doesn't leave you on the wrong screen.
- What a right-click did is also on a visible button: "..." on each track, "Section..." for the section shown.
- MUTED and "audio interface lost" have their own strip, so they never cover a control.

## As built

**Tempo and key.** A clip can carry its own tempo (`sourceBpm`). The clip loader renders it at the song's tempo and key in the background (Signalsmith Stretch, MIT), and the audio thread swaps to the new version at the same musical position; until it's ready the old one plays on. More than about a 40% change plays at half or double time instead. Loops from the sample index and Freesound arrive with their tempo known. Drum loops don't follow key changes.

**The synth's window** belongs to the plugin's own process, so a crash in it can't take the app down. Closing it saves the sound to `sounds/` beside the song under a new name each time, which is what makes undo work. Unused sound files are left there. The song must be saved first. Going to Play closes it.

**Drum levels and swing.** A step is soft (55), normal (100) or accented (127). Swing delays every second 16th.

**Find a sound** searches the index and presets as you type, and Freesound on Enter. `planSound()` decides what a dropped sound becomes: loops and anything over 4 seconds become audio, the rest drums.

**Words** belong to a section. Claude may change them in show mode, because the audience can't hear them.

**The microphone** is off at every start, joins after the filter and beat repeat, and goes through the limiter. PANIC switches it off and Unmute doesn't bring it back, because a howling microphone is a likely reason for a PANIC. Its delay is the interface's input plus output latency; the app adds none.

**The installer** carries Python 3.11 with both helpers' packages. CI installs it silently and imports them from Program Files.

**File format.** Version 8, written only by songs that use something new here; others still open in older builds.

**Not proven here:** real plugins' windows on Windows, ASIO inputs, and how anything sounds. `docs/tests/phase21-redesign.md` covers them.
