# Roadmap: from loop player to a live rig with Claude in it

Written 2026-12-13, after phase 12. The user handed over the design of everything past "I design the songs and play them live, much like Ableton Live". This is the plan Claude is working to. Each phase still gets its own design doc, small commits, tests and a manual script, and any decision here can be overridden at any time.

## The idea in one paragraph

Two halves, kept apart on purpose. **The workshop** is where songs get made: you bring a song you want to cover, Claude and the analysis sidecar take it apart (tempo, key, chords, sections, drum pattern, bass line, riff), find or match the sounds (your sample folders, Surge presets, free-licensed samples online), and build a playable song you then shape by hand. **The stage** is where songs get played: sections and clips launched on the beat, mixer, effects and PANIC on the controllers, a setlist, a click in your ears, and nothing that can stall or surprise you. Claude is in the workshop all the time; on stage it can only *prepare* things you then choose to launch.

## What Claude does, and what it doesn't

- **Does:** analyse audio you own, propose songs and changes as commands you can see and undo, search your sample folders by description, search Freesound for Creative Commons samples and record their licences, match sounds to presets and samples, prepare variations (fills, breakdowns, extended choruses) as sections ready to launch.
- **Doesn't:** run in the audio path; change anything outside the command schema; download commercial recordings from streaming sites. Recreating a song means rebuilding its parts from analysis and licensed sounds, plus stems you separate yourself from files you own for your own performance. Performing covers in public is normally covered by the venue's performing-rights licence; using someone's recording is not, so the tools keep track of where every sound came from.
- **Costs:** building and testing these phases makes no API calls (tests use scripted Claude responses). Using Claude in the app costs what each request costs, as now. Freesound needs a free API key of your own, entered in the app's settings on your machine.

## Phases

**13. Samples and drum kits.** Drum tracks play samples, not only the three built-in sounds. A background indexer scans folders you choose and tags each file: one-shot or loop, length, loudness, tempo and key for loops, and a guessed role (kick, snare, clap, hat, percussion, bass, chord, vocal, FX). Samples load into memory off the audio thread; the audio thread plays them with no allocation. A sample browser in the app, and Claude tools to search the index ("a tight 909-style closed hat") and put a sample on a track. The prototype's built-in sounds stay as the fallback.

**14. Take a song apart ("recreate").** Drop in an audio file of a song you own. The analysis sidecar finds the beat grid and tempo, the downbeats, the key, a chord per bar, and section boundaries; optional stem separation (Demucs, local, offline) splits drums, bass, vocals and the rest. From the stems it transcribes a drum pattern per section (kick, snare, hat onsets onto the 16th grid) and the bass line and main riff (monophonic pitch tracking onto notes). Claude turns that into a proposed song: sections with the original's lengths and order, tempo, drum parts, synth parts, the matched sounds from phases 7 and 13, shown as a plan you accept as one undo. Stems can also go straight onto audio tracks as clips.

**15. Find sounds online.** A Freesound search through the analysis sidecar, Creative Commons licences only, previews before download, files saved into the song's folder, and the licence and attribution stored in the song. Claude searches by description and the sidecar checks the result's key and tempo fit before offering it. Works offline without a key: the online part simply isn't offered. *Built (2026-12-14), last of the roadmap: see `docs/phase15-find-sounds-online.md`.*

**16. A fuller sound.** More than one synth track (each plugin in its own host process), insert effects per track, two built-in send effects (reverb and tempo-synced delay), a sidechain duck from the kick (the pumping sound dance music needs), and a filter on the master for sweeps. All real-time safe; the limiter stays last. *Effects built 2026-12-13 (`docs/phase16-effects.md`); several synth tracks (16b, `docs/phase16b-synths.md`) too. Insert effects per track are left for later.*

**17. The stage.** A setlist: songs in order, the next one loaded in the background while the current one plays, and a clean change between them. A cue output: a click and spoken count-in on a second pair of outputs for in-ear monitors, never on the PA. Recording the performance to disk (a background writer thread). MIDI clock out for lights or other gear. Performance macros on the knobs: filter sweep, beat repeat, echo throw, all tempo-synced. *Setlist built 2026-12-13 (17a, `docs/phase17a-setlist.md`); the cue output and recording the show too (17b, `docs/phase17b-cue-and-recording.md`); MIDI clock and the performance macros too (17c, `docs/phase17c-clock-and-macros.md`).*

**18. Clips per track.** A session grid like Ableton's: sections are rows, tracks are columns, and each cell (a track's part in a section) can be launched on its own, so the chorus bass can come in under the verse drums. Launching a whole row is what launching a section is now. Stopping a single track's clip. *Built 2026-12-14 (`docs/phase18-session-grid.md`).*

**19. Claude on stage, safely.** A **show mode** switch. In show mode Claude can't touch the playing song: it prepares variations as new sections ("an 8-bar breakdown from the chorus with the drums out") that appear in the strip greyed until you launch them, and answers questions. Rehearsal mode stays as now. Optional push-to-talk voice requests, transcribed on the machine. *Show mode built 2026-12-14 (`docs/phase19-show-mode.md`); voice left for later.*

**20. Ready for real use.** An installer, a first-run setup (audio device, controllers, sample folders, plugin scan), crash logs written somewhere you can send, a profiling pass at 64 samples, and the JUCE licence decision. *Built 2026-12-14 (`docs/phase20-ready-for-real-use.md`); the licence is yours to decide.*

**21. Simpler screens, and the gaps against other DAWs.** Make, Play and Setup; loops that follow the tempo; the synth's own window; drag and drop with one sound search; swing and drum levels; words on stage; a microphone; one installer. *Built 2026-12-23 (`docs/phase21-redesign.md`).*

## How the work goes

- One phase at a time, in the order above: samples first, because a cover needs the right sounds; the recreate workflow next, because it's the reason Claude is in the rig.
- Each phase: design doc, then build in small commits, CI green on Windows and Linux, then a short report.
- Without you, Claude can design, build, test on Linux and Windows CI, and check the screens in a virtual display. It can't hear anything or touch your hardware, so the manual scripts keep piling up: running phases 1, 2 and 12 on the Windows machine soon would catch any basic audio problem before more is built on top.
- Decisions Claude makes along the way are written into each phase's design doc under "Choices", so they're easy to find and reverse.
