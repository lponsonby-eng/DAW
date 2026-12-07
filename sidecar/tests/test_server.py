"""The wire protocol, against the scripted Claude. No network beyond a local socket."""

import json
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path

import pytest

from claude_sidecar import backend as b
from claude_sidecar.scripted import ScriptedBackend
from claude_sidecar.server import Server, read_token

CONFIGURE = {"type": "configure", "model": "claude-opus-5-5", "effort": "low", "system": "sys", "tools": []}
TOOL_REPLY = {
    "content": [
        {"type": "text", "text": "Kick on every beat."},
        {"type": "tool_use", "id": "t1", "name": "set_tempo", "input": {"bpm": 124}},
    ],
    "stop_reason": "tool_use",
}


class Peer:
    """The app's end of the connection."""

    def __init__(self, sock):
        self.sock = sock
        self.reader = sock.makefile("rb")

    def send(self, message):
        self.sock.sendall((json.dumps(message) + "\n").encode())

    def read(self, timeout=5.0):
        self.sock.settimeout(timeout)
        line = self.reader.readline()
        assert line, "connection closed"
        return json.loads(line)

    def read_until(self, kind):
        seen = []
        while True:
            m = self.read()
            seen.append(m)
            if m["type"] == kind:
                return m, seen


@pytest.fixture
def run_server():
    started = []

    def start(replies):
        app_side, sidecar_side = socket.socketpair()
        backend = ScriptedBackend(replies)
        server = Server(sidecar_side.makefile("rb"), sidecar_side.makefile("wb"), backend)
        thread = threading.Thread(target=server.serve, args=("secret",), daemon=True)
        thread.start()
        started.append((app_side, sidecar_side, thread))
        peer = Peer(app_side)
        assert peer.read() == {"type": "hello", "version": 1, "token": "secret"}
        return peer, backend, thread

    yield start
    for app_side, sidecar_side, thread in started:
        app_side.close()
        sidecar_side.close()
        thread.join(timeout=5)


def test_a_request_streams_text_then_the_message(run_server):
    peer, backend, _ = run_server([TOOL_REPLY])
    peer.send(CONFIGURE)
    messages = [{"role": "user", "content": "kick on every beat"}]
    peer.send({"type": "request", "id": 1, "messages": messages})
    final, seen = peer.read_until("message")
    text = "".join(m["text"] for m in seen if m["type"] == "text")
    assert text == "Kick on every beat."
    assert all(m["id"] == 1 for m in seen)
    assert final["message"]["stop_reason"] == "tool_use"
    assert final["message"]["content"] == TOOL_REPLY["content"]
    assert backend.requests == [messages]


def test_errors_carry_kind_and_retryable(run_server):
    peer, _, _ = run_server([{"error": {"kind": "connection", "message": "Lost the connection", "retryable": True}}])
    peer.send(CONFIGURE)
    peer.send({"type": "request", "id": 2, "messages": []})
    assert peer.read() == {"type": "error", "id": 2, "kind": "connection", "message": "Lost the connection", "retryable": True}


def test_request_before_configure_is_refused(run_server):
    peer, _, _ = run_server([TOOL_REPLY])
    peer.send({"type": "request", "id": 3, "messages": []})
    m = peer.read()
    assert (m["type"], m["id"], m["kind"]) == ("error", 3, b.INTERNAL)


def test_cancel_stops_a_slow_reply(run_server):
    peer, _, _ = run_server([{**TOOL_REPLY, "delay": 30}])
    peer.send(CONFIGURE)
    peer.send({"type": "request", "id": 4, "messages": []})
    time.sleep(0.1)
    start = time.monotonic()
    peer.send({"type": "cancel", "id": 99})  # another id: ignored
    peer.send({"type": "cancel", "id": 4})
    m = peer.read()
    assert (m["type"], m["id"], m["kind"]) == ("error", 4, b.CANCELLED)
    assert time.monotonic() - start < 2


def test_one_request_at_a_time(run_server):
    peer, _, _ = run_server([{**TOOL_REPLY, "delay": 0.5}, TOOL_REPLY])
    peer.send(CONFIGURE)
    peer.send({"type": "request", "id": 5, "messages": []})
    peer.send({"type": "request", "id": 6, "messages": []})
    m = peer.read()
    assert (m["type"], m["id"]) == ("error", 6)
    final, _ = peer.read_until("message")
    assert final["id"] == 5
    peer.send({"type": "request", "id": 7, "messages": []})  # free again
    final, _ = peer.read_until("message")
    assert final["id"] == 7


def test_bad_lines_are_reported_not_fatal(run_server):
    peer, _, _ = run_server([TOOL_REPLY])
    peer.sock.sendall(b"not json\n[1]\n")
    assert peer.read()["kind"] == b.INTERNAL
    assert peer.read()["kind"] == b.INTERNAL
    peer.send({"type": "what"})
    assert peer.read()["kind"] == b.INTERNAL
    peer.send(CONFIGURE)
    peer.send({"type": "request", "id": 8, "messages": []})
    assert peer.read_until("message")[0]["id"] == 8


def test_server_stops_when_the_app_hangs_up(run_server):
    peer, _, thread = run_server([])
    peer.sock.shutdown(socket.SHUT_WR)
    thread.join(timeout=5)
    assert not thread.is_alive()


def test_token_file_is_read_once_and_deleted(tmp_path):
    f = tmp_path / "token"
    f.write_text("abc123\n")
    assert read_token(f) == "abc123"
    assert not f.exists()


def test_the_process_end_to_end(tmp_path):
    """As the app runs it: listen, start run.py with --port and --token-file, read hello."""
    script = tmp_path / "script.json"
    script.write_text(json.dumps({"replies": [TOOL_REPLY]}))
    token = tmp_path / "token"
    token.write_text("t0ken")
    listener = socket.create_server(("127.0.0.1", 0))
    port = listener.getsockname()[1]
    run_py = Path(__file__).resolve().parents[1] / "run.py"
    proc = subprocess.Popen([sys.executable, str(run_py), "--port", str(port), "--token-file", str(token), "--script", str(script)])
    try:
        listener.settimeout(20)
        conn, _ = listener.accept()
        peer = Peer(conn)
        assert peer.read(20) == {"type": "hello", "version": 1, "token": "t0ken"}
        assert not token.exists()
        peer.send(CONFIGURE)
        peer.send({"type": "request", "id": 1, "messages": []})
        assert peer.read_until("message")[0]["message"]["stop_reason"] == "tool_use"
        peer.reader.close()  # a makefile keeps the socket open until it's closed too
        conn.close()
        assert proc.wait(timeout=10) == 0
    finally:
        proc.kill()
        listener.close()
