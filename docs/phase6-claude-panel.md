# Phase 6 design: the Claude panel

Goal: talk to Claude while the set is playing ("kick on every beat, drop the hats for a bar") and the song changes. The changes are safe: every one is checked, lands on the next bar line, and one Undo takes it back. Text only in this phase; voice comes later.

## The pieces

```
 ┌───────────── Live DAW (C++) ──────────────┐        ┌──── claude sidecar (Python 3.11) ────┐
 │ Claude panel (message thread)             │        │                                      │
 │   ClaudeSession: the tool loop            │  TCP   │  anthropic SDK, streaming            │
 │     planToolCall → CommandStore (undo,    │◄──────►│  credentials from the environment    │
 │     next-bar queue)                       │ local  │  or `ant auth login`                 │
 │   SidecarClient: socket + reader thread   │  only  │                                      │
 │ Engine / audio thread: untouched          │        │                                      │
 └───────────────────────────────────────────┘        └──────────────────────────────────────┘
```

- **The sidecar** (`/sidecar`, Python 3.11, the official `anthropic` SDK) does the one thing that needs the network: it sends a conversation to Claude and streams the reply back. It holds no song state and runs no tools. The credentials and the network code stay in it, out of the performance app.
- **The tool loop runs in the app** (`src/claude/ClaudeSession`), as it did in the browser prototype. Every tool call goes through `planToolCall` (phase 3), which validates the input against the song as it will be once queued edits land, and turns it into commands. The commands go through the `CommandStore` like any edit from the UI or a controller. Nothing else can change the song, which is CLAUDE.md's rule for the panel.
- **Threads.** The audio thread never sees any of this. The session runs on the message thread and never waits: it sends a request and returns, and the reply arrives as events. The socket is read on its own background thread, which queues events for the message thread (it polls them 30 times a second). A slow or stuck network can't freeze the UI or the audio.

## Wire protocol

Newline-delimited JSON over TCP on `127.0.0.1`, version 1.

The app listens on a port the OS picks and starts the sidecar with `--port N --token-file F`. The sidecar connects and sends the token first, so no other local program can pose as the sidecar and feed tool calls to the app. The token file is written in the app's temporary folder and deleted by the sidecar once read.

| Direction | Message |
| --- | --- |
| sidecar → app | `{"type":"hello","version":1,"token":"…"}` |
| app → sidecar | `{"type":"configure","model":"claude-opus-5-5","effort":"low","system":"…","tools":[…]}`: once, after hello |
| app → sidecar | `{"type":"request","id":7,"messages":[…]}` |
| app → sidecar | `{"type":"cancel","id":7}` |
| sidecar → app | `{"type":"text","id":7,"text":"Kick on"}`: streamed reply text |
| sidecar → app | `{"type":"message","id":7,"message":{"content":[…],"stop_reason":"tool_use","usage":{…}}}`: the whole reply |
| sidecar → app | `{"type":"error","id":7,"kind":"auth","message":"…","retryable":false}` |

`kind` is one of `auth`, `rate-limit`, `connection`, `api`, `cancelled`, `bad-tool-input` or `internal`. The tool definitions and the system prompt come from the app (`toolsForApi()`), so the schema Claude sees and the validation the app does can't drift apart.

## Requests to Claude

- Model `claude-opus-5-5`, adaptive thinking, effort `low` by default. Live use favours fast answers; model and effort can be changed in the settings file.
- Streamed, so text shows as it arrives, with `eager_input_streaming` on every tool so tool inputs aren't held back. With eager streaming the API no longer validates tool inputs, but the app already checks every input with `planToolCall`. An input the SDK can't parse at all comes back as a retryable `bad-tool-input` error, and the session asks again (at most twice).
- Prompt caching on (`cache_control` on the request). The system prompt and tools never change, so every turn after the first reads them from the cache.
- Server-side refusal fallback (`fallbacks: "default"`, beta `server-side-fallback-2026-07-01`): if a request is declined, the API retries it on a suitable model. If the whole chain declines, the panel says so.

## The tool loop (`ClaudeSession`)

Ported from the prototype's `session.ts`, with its tests:

1. The musician's message goes out with the current song: `<song_state>` (tempo, transport, every track's steps, volume, pan, mute/solo, clips), so Claude works from what's actually there.
2. Each `tool_use` block is planned and carried out. Each result goes back to Claude: "Queued for the next bar.", "Applied.", or the validation error (`is_error`), which Claude can fix and retry.
3. The loop repeats until Claude stops calling tools, with at most 8 round trips per message.
4. `refusal`, `max_tokens` and errors end the turn with a message in the panel. A turn that changed nothing is dropped from the history, so the conversation stays valid.

**Next bar, one undo.** While the song plays (with "Edits wait for the next bar" on, the default), Claude's edits are queued exactly like UI edits. Every edit from one reply lands on the same bar line as one undo step, so "ask for a change during playback, it lands on the next bar, one Undo reverts it" holds. If Claude needs a second round trip and a bar line passes in between, that's two steps; the panel lists each change with its label, as the undo history does. Claude's own `undo` tool cancels its newest queued edit, or undoes the last change.

**PANIC** also cancels any Claude request in progress, so nothing Claude was about to do lands after a PANIC.

## The panel

A strip on the right of the main window:
- the conversation: your messages, Claude's replies as they stream, and one line per change ("✓ Kick pattern: queued for the next bar", "✗ set_tempo: bpm must be 40–300");
- a text box (Enter sends), **Stop** (cancels the request; changes already made stay, and Undo takes them back) and **New conversation**;
- status: starting, ready, thinking, or what's wrong ("Claude can't sign in: run `ant auth login` or set ANTHROPIC_API_KEY, then press Retry");
- tokens used this session, so the cost is visible.

The sidecar starts when the panel is first used, not when the app opens. If it dies, the panel says so, and the next message starts it again. The song is never affected.

## Credentials and cost

- The app never asks for or stores a key. The sidecar uses the SDK's default credentials: `ant auth login` (recommended), or `ANTHROPIC_API_KEY` in the environment.
- Nothing calls the API unless you type a message in the panel. Tests and CI never call it: they use a scripted fake Claude (below).

## Tests

- **Tool loop (C++)**, against a scripted fake Claude that plays back replies and records what it was sent, as in the prototype: tool calls run and their results go back; edits during playback are queued, land together on the next bar, and one undo reverts them; invalid tool input goes back as an error and changes nothing; refusal, `max_tokens`, cancel, retryable and fatal errors; the round-trip limit; the conversation stays valid after each.
- **Song description**: snapshot of the default song.
- **Sidecar client (C++)**: the protocol against an in-test peer: token check, split and joined lines, the peer dying mid-reply.
- **Sidecar (pytest)**: protocol, request shape (model, tools with `eager_input_streaming`, caching, fallbacks), error mapping, cancel. The SDK's stream is replaced by a fake, so there's no network.
- **End to end**: the app's client against the real Python sidecar in `--script` mode (scripted replies, no API), when Python is available.
- **Manual** (`docs/tests/phase6-claude-panel.md`): ask for a change during playback, it lands on the next bar, one Undo reverts it; plus sign-in errors, Stop, PANIC during a request, and killing the sidecar. The script says which steps call the real API.

## Commits

1. This design.
2. Sidecar: protocol, Claude requests, scripted mode, pytest; CI job.
3. App side: `SidecarClient` (socket, token, reader thread) and the song description; tests.
4. `ClaudeSession` (the tool loop) and its scripted-Claude tests.
5. The panel in the app, launching the sidecar; manual script.
