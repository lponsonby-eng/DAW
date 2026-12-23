# Manual test scripts

One script per feature, for what automated tests can't show: real audio hardware, ASIO, controllers, plugins and long runs. Each script lists its setup, numbered steps, and what you should see or hear. Record each run at the bottom of the script: date, machine, build, pass or fail, and notes.

| Script | Covers |
| --- | --- |
| [phase0-skeleton.md](phase0-skeleton.md) | The app builds and opens on Windows |
| [phase1-first-sound.md](phase1-first-sound.md) | ASIO at 128 samples, test tone, 10-minute run, PANIC and Esc, settings persist |
| [phase2-plugin-host.md](phase2-plugin-host.md) | Surge XT out of process: latency, 30-minute run, crash recovery, PANIC, orphan clean-up |
| [phase3-next-bar.md](phase3-next-bar.md) | Undo/redo, edits queued for the next bar landing on the downbeat, cancel, PANIC drops the queue |
| [phase4-song.md](phase4-song.md) | Step sequencer, mixer (volume, pan, mute, solo), next-bar edits, song open/save, audio clips and stems |
| [phase5-mpk-mini-plus.md](phase5-mpk-mini-plus.md) | MPK mini Plus mapping check, knobs with pickup, pads, transport, PANIC by double-tapping Stop (also with the UI frozen) |
| [phase6-claude-panel.md](phase6-claude-panel.md) | The Claude panel: replies streaming in, edits as commands with undo and next-bar timing, errors, the sidecar starting and stopping |
| [phase7-sound-match.md](phase7-sound-match.md) | Sound match: a clip to the closest Surge XT presets, choosing one at the next bar, undo, presets kept across a host crash and in the song file |
| [phase8-clap.md](phase8-clap.md) | Surge XT as a CLAP: latency, 30-minute run, crash recovery, PANIC from the MPK, a sound-match preset through CLAP state, switching VST3 and CLAP |
| [phase9-synth-tracks.md](phase9-synth-tracks.md) | Synth tracks: Surge playing the example riff in time with the drums, the note editor, the mixer on the plugin, PANIC and a killed host mid-pattern |
| [phase10-note-recording.md](phase10-note-recording.md) | Recording from the MPK keys: count-in, timing, overdub, one undo per take, the MPK's Rec button, PANIC mid-take |
| [phase11-gig-safety.md](phase11-gig-safety.md) | Master limiter, unplugging the interface mid-song, recovery after a crash, the no-PANIC warning, staying awake |
| [phase12-song-sections.md](phase12-song-sections.md) | Song sections: launching on the beat from the screen, keys and MPK pads, editing ahead, longer drum patterns, the song order, old songs |
| [phase13-samples.md](phase13-samples.md) | Samples: indexing your sample folders, search and preview, samples on drum tracks in time, Claude finding and using samples |
| [phase14-recreate.md](phase14-recreate.md) | Recreate: taking real songs apart, judging the drums and bass by ear, building a song with and without the original as audio, Claude building from the analysis |
| [phase16-effects.md](phase16-effects.md) | Effects: reverb and delay sends, the duck, the master Filter knob on screen and on a controller, PANIC stopping tails |
| [phase16b-synths.md](phase16b-synths.md) | Several synth tracks: each with its own Surge copy and sound, the keys and Record following the KEYS track, one copy crashing while the rest play |
| [phase17a-setlist.md](phase17a-setlist.md) | The setlist: a show's songs in order, Next song at the end of a section, the next song's audio ready at once, unsaved changes kept |
| [phase17b-cue-and-recording.md](phase17b-cue-and-recording.md) | The cue output: the click in the in-ears on outputs 3+4, never on the PA; recording the show to WAV across song changes, surviving a crash |
| [phase17c-clock-and-macros.md](phase17c-clock-and-macros.md) | Beat repeat and echo throw from the screen and the MPK pads, PANIC ending them; MIDI clock out with Start and Stop driving other gear |
| [keystation-mini-32.md](keystation-mini-32.md) | The Keystation Mini 32: PANIC on a double-tap of the modulation button, the keys still playing the synth |
| [phase20-ready-for-real-use.md](phase20-ready-for-real-use.md) | The installer from CI, first-run Setup, the session log, a deliberate crash and its report, uninstalling, and the engine's speed at 64 samples |
| [phase15-find-sounds-online.md](phase15-find-sounds-online.md) | Freesound: the key, searching, previews, a sound on a drum and an audio track with its credit, undo, offline, and Claude searching |
| [phase19-show-mode.md](phase19-show-mode.md) | Show mode: Claude refused anything the audience hears, preparing a new greyed section instead, which becomes the musician's once launched |
| [phase18-session-grid.md](phase18-session-grid.md) | The session grid: a track launched into another section's part in time, stopped, put back on the song; Stop and PANIC resetting it |
| [phase21-redesign.md](phase21-redesign.md) | The Make, Play and Setup screens, loops following the tempo, the synth's own window, drag and drop, swing, words on stage, the microphone, the installer with Python inside. **Start here on a new machine.** |

## Where things moved in phase 21

Scripts for phases 0–20 name buttons as they were. Now:

| The script says | Now |
| --- | --- |
| Open..., Save, Save as..., New, Recreate... | **Make → Song** menu |
| Samples... (Library and Online tabs) | **Make → + Add a sound → Find a sound...**; folders under **My folders...**, the key under **Freesound...** |
| Add synth track, Add audio, Match a sound... | **Make → + Add a sound** |
| Load plugin..., Audio settings..., Learn MIDI... | **Setup**, in its four steps |
| Cue..., Clock..., Test tone, Hold: a note, Kill host, Freeze | **Setup**, below the steps |
| Setlist..., Next song, Record show, Filter, Repeat, Throw | **Play** |
| Click a section to launch it | A click launches in **Play**; in **Make** it edits. Keys 1–9 launch in both |
| Right-click a section or a track | Still works; also **Section...** and each track's **...** |

Scripts for phases 4–11 use `songs/one-loop.json`, the single-loop example from before sections; `songs/example.json` now has an intro, verse and chorus.
