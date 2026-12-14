"""The analysis sidecar: matches audio clips against the sound library for the app.

The same local-socket protocol as the Claude sidecar (sidecar/claude_sidecar/server.py): the
app listens on 127.0.0.1 and starts this process with --port and --token-file; we connect, send
the token, then answer requests one at a time, as newline-delimited JSON.

    app → us   {"type":"request","id":3,"op":"match","file":"C:/…/bass.wav","count":5}
    us → app   {"type":"message","id":3,"message":{"query":{…},"matches":[…]}}
    us → app   {"type":"error","id":3,"kind":"bad-audio","message":"…","retryable":false}

Ops: "match" (a clip against the sound library), "scan" (index sample folders), "freesound-search"
and "freesound-use" (docs/phase15-find-sounds-online.md), and "recreate"
(take a song apart).

Error kinds: bad-audio (the clip can't be read or has no clear note), bad-request, library (the
library couldn't be loaded), cancelled, internal. When the app closes the connection, we exit.
"""
from __future__ import annotations

import argparse
import json
import queue
import socket
import sys
import threading
from pathlib import Path
from typing import Any, BinaryIO, Callable

import numpy as np

PROTOCOL_VERSION = 1
MAX_COUNT = 20

BAD_AUDIO = "bad-audio"
BAD_REQUEST = "bad-request"
LIBRARY = "library"
CANCELLED = "cancelled"
INTERNAL = "internal"


class RequestError(Exception):
    def __init__(self, kind: str, message: str):
        super().__init__(message)
        self.kind = kind
        self.message = message


Handler = Callable[[dict[str, Any]], dict[str, Any]]


class Matching:
    """The work behind op "match". Loads the library once; the first match also warms up
    librosa's compiled code, so it's done straight after start rather than on a request."""

    def __init__(self, library_path: Path):
        self.library_path = library_path
        self.matcher = None
        self.error: str | None = None

    def load(self) -> None:
        from .library import LibraryError, load
        from .match import Matcher

        try:
            self.matcher = Matcher(load(self.library_path))
        except FileNotFoundError:
            self.error = f"The sound library isn't there: {self.library_path}"
        except LibraryError as e:
            self.error = f"The sound library can't be used: {e}"

    def warm_up(self) -> None:
        if self.matcher is None:
            return
        t = np.arange(24_000) / 48_000
        try:
            self.matcher.match(np.sin(2 * np.pi * 220 * t).astype(np.float32), 48_000)
        except Exception:  # noqa: BLE001 - warming up is only to save time later
            pass

    def __call__(self, request: dict[str, Any]) -> dict[str, Any]:
        from .audio import read_audio
        from .match import BadAudio

        if self.matcher is None:
            raise RequestError(LIBRARY, self.error or "The sound library isn't loaded.")
        file = request.get("file")
        count = request.get("count", 5)
        if not isinstance(file, str) or not file:
            raise RequestError(BAD_REQUEST, "match needs a file")
        if not isinstance(count, int) or isinstance(count, bool) or not 1 <= count <= MAX_COUNT:
            raise RequestError(BAD_REQUEST, f"count must be 1-{MAX_COUNT}")
        try:
            audio, sr = read_audio(file)
        except FileNotFoundError:
            raise RequestError(BAD_AUDIO, f"Can't find {file}.") from None
        except Exception as e:  # noqa: BLE001 - any decoder failure means the same to the musician
            raise RequestError(BAD_AUDIO, f"Can't read {Path(file).name}: {e}") from None
        try:
            note, matches = self.matcher.match(audio, sr, count)
        except BadAudio as e:
            raise RequestError(BAD_AUDIO, str(e)) from None
        return {
            "query": {"start": round(note.start, 3), "seconds": round(note.seconds, 3), "soundingNote": note.sounding_note},
            "matches": [{"id": m.id, "name": m.name, "category": m.category, "score": m.score} for m in matches],
        }


class Server:
    def __init__(self, reader: BinaryIO, writer: BinaryIO, ops: dict[str, Handler], warm_up: Callable[[], None] | None = None):
        self._reader = reader
        self._writer = writer
        self._ops = ops
        self._warm_up = warm_up
        self._write_lock = threading.Lock()
        self._queue: queue.Queue = queue.Queue()
        self._cancelled: set[int] = set()
        self._cancel_lock = threading.Lock()
        self._ids: set[int] = set()  # queued or running

    def send(self, message: dict[str, Any]) -> None:
        line = json.dumps(message, ensure_ascii=False, separators=(",", ":")) + "\n"
        with self._write_lock:
            try:
                self._writer.write(line.encode("utf-8"))
                self._writer.flush()
            except OSError:
                pass  # the app went away; the read loop will notice and stop

    def error(self, request_id, kind: str, message: str) -> None:
        self.send({"type": "error", "id": request_id, "kind": kind, "message": message, "retryable": False})

    def serve(self, token: str) -> None:
        """Runs until the app closes the connection."""
        self.send({"type": "hello", "version": PROTOCOL_VERSION, "token": token})
        worker = threading.Thread(target=self._work, daemon=True)
        worker.start()
        for raw in self._reader:
            line = raw.strip()
            if not line:
                continue
            try:
                message = json.loads(line)
                if not isinstance(message, dict):
                    raise ValueError("not an object")
            except ValueError as err:
                self.error(None, INTERNAL, f"bad message: {err}")
                continue
            self.handle(message)
        self._queue.put(None)
        worker.join(timeout=5)

    def handle(self, message: dict[str, Any]) -> None:
        kind = message.get("type")
        if kind == "configure":
            return  # the app's client sends one to every sidecar; nothing to configure here
        if kind == "cancel":
            with self._cancel_lock:
                if message.get("id") in self._ids:
                    self._cancelled.add(message["id"])
            return
        if kind != "request":
            self.error(message.get("id"), INTERNAL, f"unknown message type {kind!r}")
            return
        request_id = message.get("id")
        if not isinstance(request_id, int) or isinstance(request_id, bool):
            self.error(request_id, BAD_REQUEST, "request needs an integer id")
            return
        if message.get("op") not in self._ops:
            self.error(request_id, BAD_REQUEST, f"unknown op {message.get('op')!r}")
            return
        with self._cancel_lock:
            self._ids.add(request_id)
        self._queue.put(message)

    def _work(self) -> None:
        if self._warm_up:
            self._warm_up()
        while (message := self._queue.get()) is not None:
            request_id = message["id"]
            if not self._take_cancel(request_id):
                try:
                    result = {"type": "message", "id": request_id, "message": self._ops[message["op"]](message)}
                except RequestError as e:
                    result = {"type": "error", "id": request_id, "kind": e.kind, "message": e.message, "retryable": False}
                except Exception as e:  # noqa: BLE001 - report it rather than leave the app waiting
                    result = {"type": "error", "id": request_id, "kind": INTERNAL, "message": f"{type(e).__name__}: {e}", "retryable": False}
                if not self._take_cancel(request_id):
                    with self._cancel_lock:
                        self._ids.discard(request_id)
                    self.send(result)
                    continue
            with self._cancel_lock:
                self._ids.discard(request_id)
            self.error(request_id, CANCELLED, "Stopped.")

    def _take_cancel(self, request_id: int) -> bool:
        with self._cancel_lock:
            if request_id in self._cancelled:
                self._cancelled.discard(request_id)
                return True
            return False


def scan_samples(request: dict[str, Any]) -> dict[str, Any]:
    """Op "scan" (docs/phase13-samples.md): {"folders": [...], "index": path} -> a summary.
    One request at a time, so a match waits for a scan to finish."""
    from sample_index import scan

    folders = request.get("folders")
    index = request.get("index")
    if not isinstance(folders, list) or not all(isinstance(f, str) and f for f in folders) or not folders:
        raise RequestError(BAD_REQUEST, "folders must be a list of folder paths")
    if not isinstance(index, str) or not index:
        raise RequestError(BAD_REQUEST, "index must be a file path")
    try:
        return scan.run(Path(index), folders)
    except OSError as err:
        raise RequestError(INTERNAL, f"couldn't write the sample index: {err}") from err


def recreate_song(request: dict[str, Any]) -> dict[str, Any]:
    """Op "recreate" (docs/phase14-recreate.md): {"file": song, "out": folder, "stems": bool} ->
    the analysis (also written to out/analysis.json, with the slices beside it)."""
    from recreate import analyse

    song = request.get("file")
    out = request.get("out")
    if not isinstance(song, str) or not song:
        raise RequestError(BAD_REQUEST, "file must be the song's path")
    if not isinstance(out, str) or not out:
        raise RequestError(BAD_REQUEST, "out must be a folder path")
    try:
        return analyse.analyse(Path(song), Path(out), bool(request.get("stems", False)))
    except analyse.AnalysisError as err:
        raise RequestError(BAD_AUDIO, str(err)) from err
    except OSError as err:
        raise RequestError(INTERNAL, f"couldn't write the analysis: {err}") from err


def freesound_op(name: str) -> Handler:
    """Ops "freesound-search" and "freesound-use": Freesound's problems become errors of kind
    "freesound-<kind>" (key, offline, busy, missing, licence, server, bad-request)."""

    def handler(request: dict[str, Any]) -> dict[str, Any]:
        from freesound import client

        try:
            return (client.search if name == "search" else client.use)(request)
        except client.FreesoundError as err:
            raise RequestError(f"freesound-{err.kind}", err.message) from err
        except OSError as err:
            raise RequestError(INTERNAL, f"couldn't save the sound: {err}") from err

    return handler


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


def default_library() -> Path:
    """Next to the app (copied there by the build), else the repository's /library."""
    here = Path(__file__).resolve().parent
    for candidate in (here.parent / "library" / "surge-xt-factory.json", here.parents[1] / "library" / "surge-xt-factory.json"):
        if candidate.is_file():
            return candidate
    return here.parents[1] / "library" / "surge-xt-factory.json"


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(prog="sound_match.server", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", type=int, required=True, help="the app's port on 127.0.0.1")
    parser.add_argument("--token-file", type=Path, required=True)
    parser.add_argument("--library", type=Path, default=None, help="the sound library (default: surge-xt-factory.json)")
    args = parser.parse_args(argv)

    try:
        token = read_token(args.token_file)
        sock = socket.create_connection(("127.0.0.1", args.port), timeout=10)
    except (OSError, ValueError) as err:
        print(f"analysis sidecar: {err}", file=sys.stderr)
        return 2
    matching = Matching(args.library or default_library())
    matching.load()  # a broken library is reported on each request, not by failing to start
    sock.settimeout(None)
    sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    with sock, sock.makefile("rb") as reader, sock.makefile("wb") as writer:
        try:
            Server(reader, writer, {"match": matching, "scan": scan_samples, "recreate": recreate_song,
                                     "freesound-search": freesound_op("search"), "freesound-use": freesound_op("use")}, matching.warm_up).serve(token)
        except OSError:
            pass  # connection dropped: the app is gone
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
