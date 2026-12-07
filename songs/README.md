# Songs

One JSON file per song. The format is described in `docs/phase4-sequencer-songs.md`; `example.json` shows every field. Files are written by the app in a fixed layout, so they diff cleanly.

Audio clips are found relative to the song file. `audio/bass-loop.wav` is synthesized by `audio/make-bass-loop.py` (no third-party audio in the repo). When you add audio in the app from another folder, it's copied into `audio/` next to the song; **Save as** into another folder takes the song's audio along.
