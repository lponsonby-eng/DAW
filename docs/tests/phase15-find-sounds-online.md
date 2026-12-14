# Manual test: phase 15, find sounds online

Checks finding sounds on Freesound (`docs/phase15-find-sounds-online.md`) on the real machine: the key, searching, hearing a preview, using a sound on a drum and an audio track, and its credit.

**Part 1: no API calls to Claude, only to Freesound (free).** **Part 2: one request to the real Claude, a few cents; optional.**

**Needs:**
- a build from `docs/tests/phase0-skeleton.md` with ASIO at 128 samples;
- Python 3.11 with `analysis/requirements.txt`, as in `docs/tests/phase7-sound-match.md`;
- a Freesound API key: sign up at freesound.org, then apply at freesound.org/apiv2/apply (any name and description) and copy the **Client secret/Api key**;
- an internet connection.

## Automated check first (1 minute)

In a Developer PowerShell, from the repo folder:

```
build\src\Release\livedaw_tests.exe "[freesound]"
```

Expect **All tests passed**.

## Part 1: the Online tab

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 1 | Start the app, open `songs/example.json` and **Save as...** a copy in a new folder (so downloads don't go into the repo). Click **Samples...**. | The Samples window has two tabs: **Library** and **Online (Freesound)**. | |
| 2 | Click **Online (Freesound)**. | "No Freesound key yet", and a line on where to get one. **Search** is greyed out. | |
| 3 | Type `abc` in the key box and click **Save key**, then search for `kick`. | After a few seconds: "Freesound refused the key. Check it in Samples... > Online." | |
| 4 | Paste your real key and click **Save key**. | "Freesound key saved." The box empties: the key isn't shown. | |
| 5 | Search for `vinyl crackle loop`. | "Searching Freesound..." then, within about 15 s, a list. Each row: the name, author and licence (only **CC0** or **CC BY**), length, loop or one-shot, and for loops a tempo with how it fits the song's 124 BPM. | |
| 6 | Click a result. | You hear its preview within a second or two. | |
| 7 | Search for `909 kick`. Pick **Kick** in the track list, select a short kick and click **Use on track**. | "Downloading..." then "Added: Kick: sample ... (Freesound: <name> by <author>)". Under the list, **Credits** shows the sound, its author, licence and page. | |
| 8 | Press **Play**. | The kick track plays the new sound. | |
| 9 | Look in the song's folder. | `samples\freesound\<id> <name>.wav` is there. | |
| 10 | Press **Undo**. | The kick goes back to its old sound, and the credit disappears. **Redo** brings both back. | |
| 11 | Add an audio track (**Add audio track...**, cancel the file choice if asked, or use an existing one). Find a loop, choose the audio track, and double-click the loop. | It's added as a clip on bar 1 of the section being edited, with its credit. | |
| 12 | **Save**, close and reopen the song. | The sounds play and the credits are still listed. | |
| 13 | Tick **Allow non-commercial (CC BY-NC)** and search again. | Some results may now say **CC BY-NC**. Untick it afterwards: those can't be used at paid gigs. | |
| 14 | Unplug the network (or turn Wi-Fi off) and search. | "Freesound can't be reached: is the computer online?" The app keeps playing normally. Reconnect. | |
| 15 | Open `%APPDATA%\Live DAW\logs` and the song file in Notepad. | The key appears in neither (it's only in the settings file). | |

## Part 2: Claude finds a sound (optional, a few cents)

| # | Do | Expect | Pass? |
| --- | --- | --- | --- |
| 16 | In the Claude panel type `find a vinyl crackle loop on Freesound and put it on the audio track`, press Enter. | A line "Search Freesound: vinyl crackle..." showing **Working...**, then "N found." Then "Use Freesound sound ... on <track>" and the clip is added, with its credit. The Online tab shows the same results. | |
| 17 | Ask again, and press **PANIC** while the line says **Working...**. | Everything stops; nothing is added later. The next request works normally. | |
| 18 | Remove the key (empty the box, **Save key**) and ask Claude to find a sound. | Claude says there's no key and where to add it. Nothing is searched. | |
