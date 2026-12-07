"""A scripted Claude for tests and rehearsals: plays back replies from a file, no network.

The file is JSON: {"replies": [reply, ...]}, used in order, one per request. A reply is
- a message: {"content": [...], "stop_reason": "tool_use"}; its text blocks are streamed;
- or an error: {"error": {"kind": "connection", "message": "...", "retryable": true}}.
Either can have "delay": seconds to wait first (cancel interrupts it).
When the replies run out, every request gets an "internal" error.
"""

from __future__ import annotations

import copy
import json
import threading
from pathlib import Path
from typing import Any, Callable

from claude_sidecar import backend as b


class ScriptedBackend:
    def __init__(self, replies: list[dict[str, Any]]):
        self._replies = list(replies)
        self._lock = threading.Lock()
        self.requests: list[list[dict[str, Any]]] = []  # what each request sent, for tests

    @classmethod
    def from_file(cls, path: str | Path) -> "ScriptedBackend":
        data = json.loads(Path(path).read_text(encoding="utf-8"))
        replies = data.get("replies") if isinstance(data, dict) else None
        if not isinstance(replies, list):
            raise ValueError(f"{path}: expected {{\"replies\": [...]}}")
        return cls(replies)

    def run(
        self,
        config: b.Config,
        messages: list[dict[str, Any]],
        on_text: Callable[[str], None],
        cancel: b.CancelToken,
    ) -> dict[str, Any]:
        with self._lock:
            self.requests.append(copy.deepcopy(messages))
            reply = self._replies.pop(0) if self._replies else None
        if reply is None:
            raise b.BackendError(b.INTERNAL, "The script has no more replies.")

        delay = float(reply.get("delay", 0))
        if delay > 0:
            wake = threading.Event()
            cancel.on_cancel(wake.set)
            wake.wait(delay)
            cancel.on_cancel(None)
        cancel.check()

        if "error" in reply:
            e = reply["error"]
            raise b.BackendError(e.get("kind", b.INTERNAL), e.get("message", "scripted error"), bool(e.get("retryable")))

        message = {
            "type": "message",
            "role": "assistant",
            "model": config.model,
            "stop_reason": reply.get("stop_reason", "end_turn"),
            "content": reply.get("content", []),
            "usage": reply.get("usage", {"input_tokens": 0, "output_tokens": 0}),
        }
        for block in message["content"]:
            if block.get("type") == "text":
                text = block.get("text", "")
                for i in range(0, len(text), 12):
                    cancel.check()
                    on_text(text[i : i + 12])
        return message
