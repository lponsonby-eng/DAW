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
