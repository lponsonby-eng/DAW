"""The connection to the app: newline-delimited JSON over a local TCP socket.

The app listens on 127.0.0.1 and starts this process with --port and --token-file. We connect,
send the token, and then answer one request at a time on a worker thread, so a cancel can
arrive while Claude is replying. When the app closes the connection, we exit.
"""

from __future__ import annotations

import argparse
import json
import socket
import sys
import threading
from pathlib import Path
from typing import Any, BinaryIO

from claude_sidecar import PROTOCOL_VERSION
from claude_sidecar import backend as b


class Server:
    def __init__(self, reader: BinaryIO, writer: BinaryIO, backend: b.Backend):
        self._reader = reader
        self._writer = writer
        self._backend = backend
        self._write_lock = threading.Lock()
        self._config: b.Config | None = None
        self._busy_lock = threading.Lock()
        self._current: tuple[int, b.CancelToken] | None = None
        self._worker: threading.Thread | None = None

    def send(self, message: dict[str, Any]) -> None:
        line = json.dumps(message, ensure_ascii=False, separators=(",", ":")) + "\n"
        with self._write_lock:
            try:
                self._writer.write(line.encode("utf-8"))
                self._writer.flush()
            except OSError:
                pass  # the app went away; the read loop will notice and stop

    def serve(self, token: str) -> None:
        """Runs until the app closes the connection."""
        self.send({"type": "hello", "version": PROTOCOL_VERSION, "token": token})
        for raw in self._reader:
            line = raw.strip()
            if not line:
                continue
            try:
                message = json.loads(line)
                if not isinstance(message, dict):
                    raise ValueError("not an object")
            except ValueError as err:
                self.send({"type": "error", "id": None, "kind": b.INTERNAL, "message": f"bad message: {err}", "retryable": False})
                continue
            self.handle(message)
        self.cancel_current()
        if self._worker:
            self._worker.join(timeout=5)

    def handle(self, message: dict[str, Any]) -> None:
        kind = message.get("type")
        if kind == "configure":
            try:
                self._config = b.Config(
                    model=str(message["model"]),
                    effort=str(message["effort"]),
                    system=str(message["system"]),
                    tools=list(message["tools"]),
                )
            except (KeyError, TypeError) as err:
                self.send({"type": "error", "id": None, "kind": b.INTERNAL, "message": f"bad configure: {err}", "retryable": False})
        elif kind == "request":
            self.start_request(message)
        elif kind == "cancel":
            with self._busy_lock:
                current = self._current
            if current and current[0] == message.get("id"):
                current[1].cancel()
        else:
            self.send({"type": "error", "id": message.get("id"), "kind": b.INTERNAL, "message": f"unknown message type {kind!r}", "retryable": False})

    def start_request(self, message: dict[str, Any]) -> None:
        request_id = message.get("id")
        messages = message.get("messages")
        if not isinstance(request_id, int) or not isinstance(messages, list):
            self.send({"type": "error", "id": request_id, "kind": b.INTERNAL, "message": "request needs an integer id and a messages list", "retryable": False})
            return
        if self._config is None:
            self.send({"type": "error", "id": request_id, "kind": b.INTERNAL, "message": "request before configure", "retryable": False})
            return
        token = b.CancelToken()
        with self._busy_lock:
            if self._current is not None:
                self.send({"type": "error", "id": request_id, "kind": b.INTERNAL, "message": "a request is already running", "retryable": False})
                return
            self._current = (request_id, token)
        config = self._config
        self._worker = threading.Thread(target=self._run, args=(request_id, config, messages, token), daemon=True)
        self._worker.start()

    def _run(self, request_id: int, config: b.Config, messages: list[dict[str, Any]], token: b.CancelToken) -> None:
        try:
            reply = self._backend.run(config, messages, lambda text: self.send({"type": "text", "id": request_id, "text": text}), token)
            result: dict[str, Any] = {"type": "message", "id": request_id, "message": reply}
        except b.Cancelled:
            result = {"type": "error", "id": request_id, "kind": b.CANCELLED, "message": "Stopped.", "retryable": False}
        except b.BackendError as err:
            result = {"type": "error", "id": request_id, "kind": err.kind, "message": err.message, "retryable": err.retryable}
        except Exception as err:  # noqa: BLE001 - report it rather than leave the app waiting
            result = {"type": "error", "id": request_id, "kind": b.INTERNAL, "message": f"{type(err).__name__}: {err}", "retryable": False}
        with self._busy_lock:
            self._current = None
        self.send(result)

    def cancel_current(self) -> None:
        with self._busy_lock:
            current = self._current
        if current:
            current[1].cancel()


def read_token(path: Path) -> str:
    """The app writes the token to a private temporary file; we read it once and delete it."""
    token = path.read_text(encoding="utf-8").strip()
    try:
        path.unlink()
    except OSError:
        pass
    if not token:
        raise ValueError(f"{path} is empty")
    return token


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(prog="claude_sidecar", description=__doc__)
    parser.add_argument("--port", type=int, required=True, help="the app's port on 127.0.0.1")
    parser.add_argument("--token-file", type=Path, required=True)
    parser.add_argument("--script", type=Path, help="play back scripted replies instead of calling Claude (no network)")
    args = parser.parse_args(argv)

    try:
        token = read_token(args.token_file)
        if args.script:
            from claude_sidecar.scripted import ScriptedBackend

            backend: b.Backend = ScriptedBackend.from_file(args.script)
        else:
            from claude_sidecar.claude import ClaudeBackend

            backend = ClaudeBackend()
        sock = socket.create_connection(("127.0.0.1", args.port), timeout=10)
    except (OSError, ValueError) as err:
        print(f"claude sidecar: {err}", file=sys.stderr)
        return 2
    sock.settimeout(None)
    sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    with sock, sock.makefile("rb") as reader, sock.makefile("wb") as writer:
        try:
            Server(reader, writer, backend).serve(token)
        except OSError:
            pass  # connection dropped: the app is gone
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
