"""The analysis sidecar's protocol, with a real library and synthetic clips (no Surge)."""
import json
import socket
import subprocess
import sys
import threading
import time
import wave
from pathlib import Path

import numpy as np
import pytest

from sound_match.server import Matching, Server, default_library, read_token

ANALYSIS = Path(__file__).resolve().parents[1]


def write_wav(path, audio, sr=44_100):
    pcm = (np.clip(np.atleast_2d(audio), -1, 1).T * 32767).astype("<i2")
    with wave.open(str(path), "wb") as w:
        w.setnchannels(pcm.shape[1])
        w.setsampwidth(2)
        w.setframerate(sr)
        w.writeframes(pcm.tobytes())
    return str(path)


def saw(seconds=1.5, f0=110.0, sr=44_100):
    t = np.arange(int(seconds * sr)) / sr
    return 0.3 * sum(np.sin(2 * np.pi * f0 * k * t) / k for k in range(1, 40)).astype(np.float32)


class Peer:
    """The app's end of the connection."""

    def __init__(self, sock):
        self.sock = sock
        self.reader = sock.makefile("rb")

    def send(self, message):
        self.sock.sendall((json.dumps(message) + "\n").encode())

    def read(self, timeout=30.0):
        self.sock.settimeout(timeout)
        line = self.reader.readline()
        assert line, "connection closed"
        return json.loads(line)

    def close(self):
        self.reader.close()
        self.sock.close()


@pytest.fixture(scope="module")
def matching():
    m = Matching(default_library())
    m.load()
    return m


@pytest.fixture
def connect():
    opened = []

    def start(ops, warm_up=None):
        app_side, sidecar_side = socket.socketpair()
        server = Server(sidecar_side.makefile("rb"), sidecar_side.makefile("wb"), ops, warm_up)
        thread = threading.Thread(target=server.serve, args=("secret",), daemon=True)
        thread.start()
        peer = Peer(app_side)
        opened.append((peer, sidecar_side, thread))
        assert peer.read() == {"type": "hello", "version": 1, "token": "secret"}
        peer.send({"type": "configure", "model": "x", "effort": "low", "system": "", "tools": []})  # ignored
        return peer

    yield start
    for peer, sidecar_side, thread in opened:
        peer.close()
        thread.join(timeout=5)
        sidecar_side.close()


def test_a_match(connect, matching, tmp_path):
    peer = connect({"match": matching})
    loop = np.concatenate([np.zeros(22_050, dtype=np.float32), saw(1.2)])
    peer.send({"type": "request", "id": 3, "op": "match", "file": write_wav(tmp_path / "bass.wav", loop), "count": 4})
    reply = peer.read()
    assert reply["type"] == "message" and reply["id"] == 3
    query = reply["message"]["query"]
    assert query["start"] == pytest.approx(0.5, abs=0.01)
    assert query["seconds"] == pytest.approx(1.2, abs=0.02)
    assert query["soundingNote"] == 45  # A2
    matches = reply["message"]["matches"]
    assert len(matches) == 4
    assert set(matches[0]) == {"id", "name", "category", "score"}
    assert matches[0]["id"].endswith(".fxp") and matches[0]["score"] >= matches[-1]["score"]


@pytest.mark.parametrize(
    "request_body, kind, message",
    [
        ({"op": "match", "file": "/nowhere/x.wav"}, "bad-audio", "Can't find /nowhere/x.wav"),
        ({"op": "match", "file": "SILENT"}, "bad-audio", "The clip is silent."),
        ({"op": "match", "file": "NOT_AUDIO"}, "bad-audio", "Can't read junk.wav"),
        ({"op": "match"}, "bad-request", "match needs a file"),
        ({"op": "match", "file": "SILENT", "count": 0}, "bad-request", "count must be 1-20"),
        ({"op": "transmogrify"}, "bad-request", "unknown op 'transmogrify'"),
    ],
)
def test_errors_say_why(connect, matching, tmp_path, request_body, kind, message):
    files = {"SILENT": write_wav(tmp_path / "silent.wav", np.zeros(44_100)), "NOT_AUDIO": str(tmp_path / "junk.wav")}
    (tmp_path / "junk.wav").write_text("not audio")
    body = {k: files.get(v, v) if isinstance(v, str) else v for k, v in request_body.items()}
    peer = connect({"match": matching})
    peer.send({"type": "request", "id": 7, **body})
    reply = peer.read()
    assert (reply["type"], reply["id"], reply["kind"], reply["retryable"]) == ("error", 7, kind, False)
    assert reply["message"].startswith(message)


def test_a_broken_library_is_reported_on_each_request(connect, tmp_path):
    broken = tmp_path / "library.json"
    broken.write_text('{"format": "other"}')
    m = Matching(broken)
    m.load()
    peer = connect({"match": m})
    peer.send({"type": "request", "id": 1, "op": "match", "file": "x.wav"})
    reply = peer.read()
    assert reply["kind"] == "library" and "format must be" in reply["message"]
    m = Matching(tmp_path / "missing.json")
    m.load()
    assert "isn't there" in m.error


def test_requests_are_answered_in_order_and_a_cancel_stops_a_queued_one(connect):
    gate = threading.Event()

    def slow(request):
        gate.wait(5)
        return {"n": request["n"]}

    peer = connect({"slow": slow})
    for i in (1, 2, 3):
        peer.send({"type": "request", "id": i, "op": "slow", "n": i})
    peer.send({"type": "cancel", "id": 2})
    peer.send({"type": "cancel", "id": 99})  # unknown: ignored
    time.sleep(0.1)
    gate.set()
    replies = [peer.read() for _ in range(3)]
    assert [(r["id"], r["type"]) for r in replies] == [(1, "message"), (2, "error"), (3, "message")]
    assert replies[1]["kind"] == "cancelled"


def test_a_crash_in_an_op_is_an_internal_error(connect):
    peer = connect({"boom": lambda r: 1 / 0})
    peer.send({"type": "request", "id": 4, "op": "boom"})
    reply = peer.read()
    assert reply["kind"] == "internal" and "ZeroDivisionError" in reply["message"]
    peer.send({"type": "request", "id": "four", "op": "boom"})
    assert peer.read()["kind"] == "bad-request"


def test_a_scan(connect, tmp_path):
    from sound_match.server import scan_samples

    peer = connect({"scan": scan_samples})
    folder = tmp_path / "Samples"
    folder.mkdir()
    write_wav(folder / "Kick 1.wav", saw(0.3))
    index = tmp_path / "index.json"
    peer.send({"type": "request", "id": 5, "op": "scan", "folders": [str(folder)], "index": str(index)})
    reply = peer.read()
    assert reply["type"] == "message" and reply["id"] == 5
    assert reply["message"]["samples"] == 1
    assert index.is_file()
    peer.send({"type": "request", "id": 6, "op": "scan", "folders": [], "index": str(index)})
    reply = peer.read()
    assert reply["type"] == "error" and reply["kind"] == "bad-request"


def test_a_recreate(connect, tmp_path):
    import test_recreate
    from sound_match.server import recreate_song

    peer = connect({"recreate": recreate_song})
    song = test_recreate.render(tmp_path / "song.wav", form=[("A", 4), ("B", 4)])
    peer.send({"type": "request", "id": 7, "op": "recreate", "file": str(song), "out": str(tmp_path / "out")})
    reply = peer.read(timeout=120)
    assert reply["type"] == "message" and reply["id"] == 7
    assert reply["message"]["format"] == "livedaw-song-analysis"
    assert (tmp_path / "out" / "analysis.json").is_file()
    (tmp_path / "bad.wav").write_bytes(b"nope")
    peer.send({"type": "request", "id": 8, "op": "recreate", "file": str(tmp_path / "bad.wav"), "out": str(tmp_path / "o2")})
    reply = peer.read(timeout=60)
    assert reply["type"] == "error" and reply["kind"] == "bad-audio"
    peer.send({"type": "request", "id": 9, "op": "recreate", "file": str(song)})
    reply = peer.read()
    assert reply["type"] == "error" and reply["kind"] == "bad-request"


def test_read_token_deletes_the_file(tmp_path):
    f = tmp_path / "token"
    f.write_text("abc\n")
    assert read_token(f) == "abc" and not f.exists()


def test_run_py_end_to_end(tmp_path):
    """The real process, as the app starts it."""
    listener = socket.socket()
    listener.bind(("127.0.0.1", 0))
    listener.listen(1)
    listener.settimeout(60)
    token_file = tmp_path / "token"
    token_file.write_text("t0k3n")
    proc = subprocess.Popen([sys.executable, str(ANALYSIS / "run.py"), "--port", str(listener.getsockname()[1]), "--token-file", str(token_file)])
    try:
        conn, _ = listener.accept()
        peer = Peer(conn)
        assert peer.read(60)["token"] == "t0k3n"
        assert not token_file.exists()
        peer.send({"type": "request", "id": 1, "op": "match", "file": write_wav(tmp_path / "a.wav", saw()), "count": 2})
        reply = peer.read(60)
        assert reply["type"] == "message" and len(reply["message"]["matches"]) == 2
        peer.close()
        assert proc.wait(timeout=10) == 0  # exits when the app closes the connection
    finally:
        proc.kill()
        listener.close()
