# Phase 3 design: commands, undo, next-bar queue

Goal: every change to a song goes through one command vocabulary, in `/src/commands`, whoever makes it: the UI, a controller, or (phase 6) Claude. Changes can be undone, and changes made during playback can wait for the next bar line and land on it to the sample.

## What's ported from the prototype

| Prototype | Native |
| --- | --- |
| `project.ts` Project/Track | `commands/Song.h`: plain value types (tempo, metronome, master volume, tracks with 16-step patterns). Phase 4 adds clips and stems. |
| `state.ts` actions + reducer | `commands/Command.h`: a `std::variant` of command structs, and a pure `apply(song, command)` that clamps values the same way. |
| `claude/tools.ts` zod schemas | `commands/Tools.h`: one table of tool definitions (fields, types, ranges, descriptions). The JSON Schema Claude sees is generated from it, and tool calls are validated against the same table, then turned into commands. Errors name the problem and the valid values, as before. |
| `store.ts` | `commands/CommandStore.h`: present song, undo/redo with labels (200 steps), coalescing of quick edits with the same key (one slider drag = one undo step), the next-bar queue, `projected()`. Message thread only. |

JSON parsing uses nlohmann/json, fetched at a pinned version like JUCE and Catch2. It's only used off the audio thread.

## Getting songs to the audio thread

The audio thread reads an immutable `Song` snapshot. It never allocates or frees one:

```
message thread                                     audio thread
CommandStore ── publish(now | at next bar) ──► SnapshotExchange ──► engine reads current song
             ◄── "applied at bar N, seq S" ───                 ◄── at a bar line: swap in the queued snapshot
             ◄── retired snapshots ───────────  (freed here, never on the audio thread)
```

- An edit that applies **now** (most UI clicks) is published at once; the audio thread picks it up at the next block.
- An edit **queued for the next bar** (Claude's edits during playback, or a "queue" button) is published as the song as it will be once the queue lands (`projected()`). The audio thread swaps it in at the exact sample where the next bar starts, splitting the block there if needed, then reports which publication it applied.
- The store then commits those queued batches as one undo step, as the prototype did. Batches queued after that publication stay queued for the following bar.
- If the store and the audio thread ever disagree (for example a queued change is cancelled just as the bar passes), the store republishes its present song, which takes effect next block.

## A bar clock to land on

Phase 4 brings the full transport and sequencer. Phase 3 adds the minimum needed to prove "lands on the downbeat": play/stop, a sample-accurate bar clock from the song's tempo (4/4), and the song's metronome as an audible click (accented on the downbeat). Play and stop aren't song edits, so they aren't undoable.

## Tests

Automated, ported from the prototype: reducer clamping, undo/redo, coalescing, queue and cancel, every tool's validation and error messages, and the generated JSON Schemas. New: a queued edit (metronome on, tempo change) takes effect at exactly the first sample of the next bar, at several block sizes and tempos, including bar lines in the middle of a block; snapshots are never freed on the audio thread (real-time harness); store and audio thread agree after cancel races.

Manual (`docs/tests/phase3-next-bar.md`): during playback, queue "metronome on" and a tempo change; both come in on the next downbeat; one undo reverts both.

## Commits

1. Song, commands and the reducer.
2. Tool table: JSON Schema generation, validation, tool calls to commands.
3. CommandStore: undo/redo, coalescing, the next-bar queue.
4. Snapshot exchange, bar clock and metronome in the engine; sample-level downbeat tests.
5. App: play/stop, tempo, metronome, undo/redo, the pending list; manual test script.
