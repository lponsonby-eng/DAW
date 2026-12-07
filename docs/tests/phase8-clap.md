# Manual test: phase 8, CLAP plugins

Checks CLAP hosting (`docs/phase8-clap.md`) on the real machine with Surge XT's CLAP: the same three exit criteria as phase 2 (one extra buffer at most, 30 minutes at 128 samples with no dropouts, recovery from a killed host in under 2 s), PANIC from the MPK mini Plus, and a sound-match preset reaching Surge through CLAP's state. **No API calls.**

**Needs:**
- a build from `docs/tests/phase0-skeleton.md` steps 1–3, with ASIO at 128 samples;
- Surge XT installed **with its CLAP** (the Surge installer puts it in `C:\Program Files\Common Files\CLAP\Surge Synth Team\Surge XT.clap`; tick CLAP in the installer if it asks);
- the MPK mini Plus plugged in;
- for step 9, the analysis Python from `docs/tests/phase7-sound-match.md`.

## Automated check first (5 minutes)

In a Developer PowerShell, from the repo folder:

```
build\src\Release\livedaw_tests.exe "[clap]"
```

It runs the CLAP host against the test CLAP synth that the build makes (`LiveDAWTestSynth.clap`), in this process and in host processes: notes in both note dialects, PANIC, presets, crash, hang, and threading. Expect **All tests passed** (one test is skipped on Windows: it checks the plugin's own allocations, which only Linux can see).

## Steps

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start `Live DAW.exe`. | The version line says "phase 8: CLAP". The plugin box shows **built-in test synth**, running. | |
| 2 | **Load plugin...** The chooser is titled "Choose a VST3 or CLAP instrument" and shows `.vst3` and `.clap` files. Go up one folder to `Common Files`, into `CLAP\Surge Synth Team`, pick `Surge XT.clap`. | The plugin box shows **Surge XT (CLAP)**, starting..., then running with a host pid. Startup time: ______ ms | |
| 3 | Play the MPK keys. | Surge's default patch (Init Saw). Feels as immediate as with the VST3. **Added latency** 1 block. | |
| 4 | Play chords and use the pitch bend and mod wheel. | Chords play fully. Pitch bend bends; the mod wheel does whatever the patch maps it to (on Init Saw maybe nothing; try a lead patch later). Note: _______ | |
| 5 | **30-minute run.** Hold a key (or play) for 30 minutes while using the machine normally. | No clicks or dropouts. Afterwards **late blocks** 0, **Driver dropouts** 0 (or n/a), **Engine overruns** 0. Host render peak: ______ us | |
| 6 | Hold a key. **Kill host (test)**. | The Surge note stops, the test tone (if on) carries on. Running again within 2 s with a new pid. **Last recovery** ______ ms (must be under 2000). Play: Surge plays again. | |
| 7 | Hold a few keys. **Double-tap Stop** on the MPK (PANIC). | Silence within one block, MUTED. **Unmute**: no stuck notes. Then the on-screen **PANIC** button: the same. | |
| 8 | Hold a key and press PANIC while Task Manager shows the CPU busy (e.g. start a big file copy or a build). | Silence within one block, as in step 7. | |
| 9 | **Match a sound...** → `analysis\examples\bass-3-a2.wav`, choose **Bass 3**. Play keys. | "Synth preset: Bass 3". **The keys play Bass 3**, not Init Saw. (If the status says "couldn't load" or "didn't accept", write the message here: the `.fxp` → CLAP state route is the part I couldn't test.) ______ | |
| 10 | **Undo**. Play. Then **Kill host (test)** with Bass 3 chosen again (Redo). | Undo: Init Saw again. After the kill: the host comes back **playing Bass 3**. | |
| 11 | **Load plugin...** → Surge's **VST3**. Play. Then **Load plugin...** → the **CLAP** again. | The box says **Surge XT (VST3)**, then **Surge XT (CLAP)**; the chosen preset (Bass 3) plays with both. | |
| 12 | Quit and restart the app. | Surge XT (CLAP) loads by itself, with the song's preset. | |
| 13 | **Load plugin...** → `LiveDAWTestSynth.clap` from the build folder (`build\src\Release\` or `build\src\`). | The box shows **LiveDAWTestSynth (CLAP)**, running; keys play a sine. (It's the test plugin: useful to tell a host problem from a Surge problem.) | |
| 14 | **Load plugin...** → any `.clap` renamed from a `.txt` file. | **FAILED** with "Can't open ….clap: Windows error 193" (or similar); no restart loop; PANIC and the tone still work. **Use test synth** brings the sine back. | |
| 15 | With Surge's CLAP playing, end `Live DAW.exe` in Task Manager. Wait 3 s. | `LiveDAWPluginHost.exe` has gone too. | |

## What to report

- Step 2 and 6 times, step 5's late blocks and render peak (compare with the VST3 in phase 2).
- Step 9: did Surge's CLAP really switch to Bass 3?
- Step 4: anything that didn't respond (pitch bend, mod wheel, sustain pedal if you have one).

## Results

| Date | Interface / driver | Buffer | Startup ms | Recovery ms | Late blocks in 30 min | Host render peak us | Bass 3 via CLAP? | Tester | Result |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| | | | | | | | | | |
