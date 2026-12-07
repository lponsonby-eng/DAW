# Controller mappings

One JSON file per controller: which MIDI message does what. The format and the actions are described in `docs/phase5-controllers.md`.

`akai-mpk-mini-plus.json` is built to work whichever way the MPK mini Plus sends its transport buttons (MMC, CC 116/117 or MIDI start/stop); the knob CCs (70–77) and pad notes (36–51, channel 10) are the commonly reported defaults, to check on the hardware with the app's MIDI monitor (`docs/tests/phase5-mpk-mini-plus.md`). **Double-tap Stop is PANIC.**

The app keeps your changes (from MIDI learn) in a copy in its settings folder, so these files stay as shipped.
