# Manual test: the M-Audio Keystation Mini 32

Checks the Keystation's mapping (`controllers/m-audio-keystation-mini-32.json`) on the real hardware: **PANIC is a quick double-tap of the modulation button**, and the keys still play the synth.

**No API calls.**

**Needs:** a build or install of phase 20 or later; the Keystation Mini 32 on USB; a plugin loaded (Surge XT) or **Use test synth**.

The mapping was written without the hardware or M-Audio's manual to hand: it relies on the modulation button sending CC 1, which is its documented default. Steps 2 and 3 check that.

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Plug in the Keystation, open **Audio settings...** and tick it under MIDI inputs. | The **Controllers** panel lists it as "M-Audio Keystation Mini 32" with **no** "WARNING: no PANIC" line for it. If it shows "no mapping" instead, its USB name differs: send me the name it shows. | |
| 2 | Press the **modulation** button once, then release it. | The MIDI monitor shows a CC 1 line ending "(double-tap only)". Nothing happens to the sound. If it shows a different message (another CC, or a pitch bend), note what it says and skip to step 6. | |
| 3 | Press **Play**, then tap the modulation button **twice quickly** (within 0.4 s). | PANIC: instant silence, MUTED, and the transport stops, the same as the PANIC button. **Unmute** afterwards. | |
| 4 | Tap it twice slowly (about a second apart). | Nothing happens: a slow double-tap isn't PANIC. | |
| 5 | Play some keys, try the octave buttons, sustain and the pitch bend. | The synth plays, all as before. Only modulation is taken by the mapping, so it no longer reaches the synth. | |
| 6 | Only if step 2 or 3 didn't work: **Learn MIDI... → PANIC**, then press a button on the Keystation you won't press while playing. | The binding is shown in the MIDI monitor and the warning stays gone. Note: a learned PANIC fires on **one** press, not a double-tap. Tell me what the modulation button sent, and I'll fix the mapping. | |
| 7 | Unplug the Keystation's USB cable while the song plays. | The song plays on; the Keystation disappears from the Controllers panel. Plug it back in: it comes back with its mapping. | |
