# Phase 5 design: controllers

Goal: play the set from the Akai MPK mini Plus (and a second controller, once named) without touching the computer. PANIC, transport and the mixer are on the hardware, and every song change still goes through the command schema and undo.

## What a controller can do

| Action | Kind | Goes through |
| --- | --- | --- |
| `panic` | button | the engine directly, from the MIDI thread |
| `play`, `stop`, `play-stop` | button | the engine directly, from the MIDI thread |
| `undo`, `redo`, `cancel-queued`, `metronome` | button | the message thread → command store |
| `record` (phase 10) | button | the message thread: starts or ends a recording take, as the Record button does |
| `track-mute`, `track-solo` | button, with `track` (1–64, position in the song) | command store |
| `track-volume`, `track-pan`, `master-volume`, `tempo` | knob | command store, one undo step per turn |
| `none` (phase 20) | button | nothing: it only claims the control, for a binding whose `doubleTap` is the action (PANIC on the Keystation's modulation button) |

PANIC, play and stop skip the message thread. They set the same atomic flags the PANIC button and Space bar set, from the thread JUCE delivers MIDI on, so they work even if the UI is stuck (as the migration plan requires).

Everything else becomes a command, exactly as if the matching control in the app were used. A knob turn coalesces into one undo step, like a slider drag. Edits follow **Edits wait for the next bar** like the UI does.

Notes and controllers that no binding claims go to the plugin as before, so the keys still play Surge.

## Mapping files

One JSON file per controller in `/controllers`, in the song-file style: a fixed layout, strict loading, and errors that name the field.

```json
{
  "format": "livedaw-controller",
  "version": 1,
  "name": "Akai MPK mini Plus",
  "match": ["MPK mini Plus"],
  "bindings": [
    { "cc": 70, "action": "track-volume", "track": 1, "knob": "absolute" },
    { "note": 36, "channel": 10, "action": "track-mute", "track": 1 },
    { "mmc": "stop", "action": "stop", "doubleTap": "panic" },
    { "realtime": "start", "action": "play" }
  ]
}
```

**Matching.** `match` lists parts of device names; a device is mapped by the first file that matches it. A device with no file plays through to the plugin.

**Controls.** A control is one of:
- `note`: note-on with velocity above 0 is a press, and note-off is ignored;
- `cc`: for a button, a value above 0 is a press; for a knob, the value is read;
- `program`: program change;
- `mmc`: MIDI Machine Control (`play`, `stop`, `record`, `pause`, `rewind`, `forward`);
- `realtime`: MIDI clock messages (`start`, `stop`, `continue`).

`channel` is 1–16. If it's left out, any channel matches.

**Knobs.**
- `absolute` maps 0–127 to the target's range. It uses **pickup**: a knob whose position doesn't match the current value does nothing until it passes through that value, so turning it can't make the volume jump.
- `relative` is two's complement: 1–63 is up and 65–127 is down.
- `relative-offset` centres on 64.

Endless knobs like the MPK mini Plus's can send either form; the file says which.

**`doubleTap`.** A second press within 400 ms does this action instead. The MPK mapping puts PANIC on a double tap of **Stop**. That's a dedicated gesture that's quick to hit in an emergency and hard to hit by accident; one tap of Stop just stops.

## The MPK mini Plus mapping (to check on the hardware)

I couldn't confirm the factory defaults from Akai's documentation in this environment. The default file is therefore built to work whichever way the device is set up, and the manual script starts by checking it with the app's MIDI monitor:

- **Stop / Play / Record:** bound as MMC, as CC 116 / 117 / 118 (the values commonly reported), and as MIDI realtime stop / start. Whichever the device sends works.
- **Knobs 1–8:** CC 70–77, volume of tracks 1–8, `absolute`. If yours send relative values or other numbers, change the file, or use MIDI learn.
- **Pads, bank A:** notes 36–43 on channel 10, mute for tracks 1–8. **Bank B:** notes 44–51, solo.
- **Keys and joystick:** not bound, so they play the plugin.

## In the app

- **MIDI monitor:** the last few messages from each device, and what each one did ("CC 70 = 92 → Kick volume 0.72", "pickup: turn to 0.90", "not mapped → plugin").
- **MIDI learn:** click **Learn MIDI...**, choose what a control should do (PANIC, transport, undo, tempo, master volume, or a track's volume, pan, mute or solo), then move or press the control within 15 s. The binding uses that control's own channel and replaces what it did before; a control that triggers PANIC can only be relearned as PANIC. It's saved to that device's mapping file: a copy in your settings folder, so the shipped files stay as they are. (A menu rather than right-clicking each control, because a right-click on a JUCE button also clicks it, and nobody should PANIC by accident while learning.)
- The status panel lists the connected controllers and the mapping each one uses.

## Real-time safety

- The router (MIDI message → action) runs on the MIDI thread without allocating or locking. It looks up fixed tables: 16 channels × 128 numbers for notes, CCs and programs.
- Tables are immutable once built. A new mapping (after learn, or a device plugged in) is swapped in through an atomic pointer. Old tables are kept until exit (they're 12 KB each and change rarely), so nothing is freed while the MIDI thread might read it.
- Song-bound actions go to the message thread through a lock-free queue (SPSC, one per device).

## Tests

- **Mapping files:** the MPK file round-trips byte for byte; every error names its field.
- **Router:** each control kind and channel rule; knob modes; double tap at 399 ms and 401 ms; unmapped messages pass through; PANIC from the router reaches the engine with the message thread doing nothing; no allocation on the MIDI path.
- **Actions:** knob events become commands with one undo step per turn; pickup holds until the knob crosses; track numbers past the end of the song do nothing.
- **Manual** (`docs/tests/phase5-mpk-mini-plus.md`): monitor check, every control, PANIC by double-tapping Stop during playback, and the same with the UI frozen (a test button that blocks the message thread for 5 s).

## Open question for you

CLAUDE.md asks for PANIC on **both** controllers, but only the MPK mini Plus is named. What's the second one? Its mapping is a second file. Until then, PANIC is on the MPK, the Esc key and the on-screen button.

## Commits

1. This design.
2. Mapping model and files, `/controllers/akai-mpk-mini-plus.json`, tests.
3. Router on the MIDI thread: lookup, knob modes, double tap, direct PANIC and transport; tests.
4. Control events → commands on the message thread: pickup, coalescing; tests.
5. App: devices matched to mappings, MIDI monitor, status, the freeze-UI test button; manual script.
6. App: MIDI learn.
