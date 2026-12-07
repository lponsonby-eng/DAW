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
