"""What every way of answering a request has in common."""

from __future__ import annotations

import threading
from dataclasses import dataclass, field
from typing import Any, Callable, Protocol

# Error kinds the app knows about (docs/phase6-claude-panel.md, Wire protocol).
AUTH = "auth"
RATE_LIMIT = "rate-limit"
CONNECTION = "connection"
API = "api"
CANCELLED = "cancelled"
BAD_TOOL_INPUT = "bad-tool-input"
INTERNAL = "internal"


@dataclass
class Config:
    """Sent once by the app. The system prompt and tools come from the app, so the schema
    Claude sees and the validation the app does are the same code."""

    model: str
    effort: str
    system: str
    tools: list[dict[str, Any]]


class BackendError(Exception):
    def __init__(self, kind: str, message: str, retryable: bool = False):
        super().__init__(message)
        self.kind = kind
        self.message = message
        self.retryable = retryable


class Cancelled(Exception):
    pass


@dataclass
class CancelToken:
    """Set from the reading thread when the app cancels; the backend checks it, and can
    register a callback that interrupts a blocked read (closing the HTTP stream)."""

    _event: threading.Event = field(default_factory=threading.Event)
    _lock: threading.Lock = field(default_factory=threading.Lock)
    _on_cancel: Callable[[], None] | None = None

    def cancel(self) -> None:
        with self._lock:
            self._event.set()
            callback = self._on_cancel
        if callback:
            callback()

    @property
    def cancelled(self) -> bool:
        return self._event.is_set()

    def on_cancel(self, callback: Callable[[], None] | None) -> None:
        with self._lock:
            self._on_cancel = callback
            already = self._event.is_set()
        if already and callback:
            callback()

    def check(self) -> None:
        if self.cancelled:
            raise Cancelled()


class Backend(Protocol):
    def run(
        self,
        config: Config,
        messages: list[dict[str, Any]],
        on_text: Callable[[str], None],
        cancel: CancelToken,
    ) -> dict[str, Any]:
        """Returns the whole reply as a JSON-ready dict (content, stop_reason, usage...),
        or raises BackendError or Cancelled."""
        ...
