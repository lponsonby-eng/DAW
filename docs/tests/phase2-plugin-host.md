# Manual test: phase 2, out-of-process plugin host

Checks the three agreed exit criteria on the real machine, with Surge XT played from the MPK mini Plus:

1. at most one extra buffer of latency;
2. 30 minutes at 128 samples with no dropouts from the plugin path;
3. a killed host recovers in under 2 s, with only the plugin going quiet.

**Needs:** the phase 1 script passed on this machine; Surge XT installed (VST3, from surge-synthesizer.github.io); the MPK mini Plus plugged in by USB; a build from `docs/tests/phase0-skeleton.md` steps 1–3 (it now also builds `LiveDAWPluginHost.exe` next to `Live DAW.exe`).

## Automated check first (5 minutes)

In a Developer PowerShell, from the repo folder:

```
$env:LIVEDAW_TEST_VST3 = "C:\Program Files\Common Files\VST3\Surge Synth Team\Surge XT.vst3"
build\src\Release\livedaw_tests.exe "[vst3]"
```

Adjust the path if Surge is installed elsewhere. It loads Surge in a host process, plays a note, kills the host, and checks it comes back in under 2 s. Write down the three numbers it prints:

- plugin startup: ______ ms
- recovery after kill, including plugin reload: ______ ms
- late blocks: ______ of ______

## Steps

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start `Live DAW.exe`. | The plugin box shows **built-in test synth - running**. Device ASIO at 128 samples, as in phase 1. **MIDI in** lists the MPK mini Plus. (If not: Audio settings → tick it under MIDI inputs.) | |
| 2 | Hold **Hold: test note**. | A plain sine tone while held, stopping shortly after release. | |
| 3 | Play the MPK keys. | Sine tones follow the keys. | |
| 4 | Click **Load plugin...**, pick `C:\Program Files\Common Files\VST3\Surge Synth Team\Surge XT.vst3`. | The plugin box shows **Surge XT (VST3)** (before phase 8: **Surge XT.vst3**), **starting...**, then **running** with a host pid. Startup time: ______ ms | |
| 5 | Play the MPK keys. | Surge's default patch plays. It feels as immediate as the test synth. **Added latency** reads 1 block (2.67 ms at 128 / 48 kHz). | |
| 6 | Turn the test tone on as well, and play the keys. | Both together; nothing distorts. | |
| 7 | **30-minute run.** Play, or leave a key held down (a pad patch is easiest), for 30 minutes. Use the machine normally. | No clicks or dropouts heard. Afterwards: **late blocks** 0, **Driver dropouts** 0 (or n/a), **Engine overruns** 0. Host render peak: ______ us | |
| 8 | Hold a key. Click **Kill host (test)**. | The Surge note stops; **the test tone keeps playing without a gap**. Within 2 s the plugin box shows running again with a new pid. **Host restarts** 1, **last recovery** ______ ms (must be under 2000). | |
| 9 | Play the keys. | Surge plays again (with its default patch: restoring the sound comes later). | |
| 10 | Hold a key. Open Task Manager → Details, find `LiveDAWPluginHost.exe`, **End task**. | As step 8, with no error dialog anywhere. Recovery: ______ ms | |
| 11 | Hold a key, press **PANIC**. | Everything silent within one block; MUTED banner. Release the key and press it again: still silent. | |
| 12 | **Unmute**, play. | Surge plays; no stuck notes from before the PANIC. | |
| 13 | Quit and start the app again. | Surge loads again by itself. | |
| 14 | With Surge playing, end `Live DAW.exe` in Task Manager. Wait 3 s. | `LiveDAWPluginHost.exe` has gone from Task Manager too. | |
| 15 | **Load plugin...** and pick something that isn't an instrument plugin, e.g. any `.txt` file. | The plugin box shows **FAILED** with a reason; it doesn't restart in a loop; the tone and PANIC still work. Then **Use test synth** brings back the sine. | |

## Results

| Date | Interface / driver | Buffer | Startup ms | Recovery ms (kill / Task Manager) | Late blocks in 30 min | Host render peak us | Tester | Result |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| | | | | | | | | |

## Notes

- Criterion 1 holds by construction (the app plays the block the host rendered last time, never waits), and is checked sample-exact by the unit test `slot audio arrives exactly one block late`. Step 5 is the feel check.
- **Late blocks** count every block where the host hadn't finished in time, so the slot played silence. In step 7 any late block is a dropout from the plugin path and fails criterion 2. After a kill (steps 8 and 10), a handful of late blocks while the host is down is expected.
- If late blocks appear in step 7, note the host render peak. A peak near the block length (2667 us at 128 samples) means the plugin itself is too heavy at this buffer size; a low peak with late blocks means the hand-off between processes is being delayed, which is what this phase is here to find out.
