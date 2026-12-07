"""The request sent to Claude and how failures are reported. The SDK's stream is faked: no network."""

from types import SimpleNamespace

import anthropic
import httpx2 as httpx
import pytest

from claude_sidecar import backend as b
from claude_sidecar.claude import FALLBACK_BETA, ClaudeBackend, describe_error, request_params

CONFIG = b.Config(
    model="claude-opus-5-5",
    effort="low",
    system="You are Claude, built into a live-performance DAW.",
    tools=[{"name": "set_tempo", "description": "Set the tempo", "input_schema": {"type": "object"}}],
)
MESSAGES = [{"role": "user", "content": "faster"}]


def test_request_params():
    p = request_params(CONFIG, MESSAGES)
    assert p["model"] == "claude-opus-5-5"
    assert p["messages"] == MESSAGES
    assert p["system"] == CONFIG.system
    assert p["thinking"] == {"type": "adaptive"}
    assert p["output_config"] == {"effort": "low"}
    assert p["cache_control"] == {"type": "ephemeral"}
    assert p["betas"] == [FALLBACK_BETA] and p["fallbacks"] == "default"
    assert p["tools"] == [{**CONFIG.tools[0], "eager_input_streaming": True}]
    assert "eager_input_streaming" not in CONFIG.tools[0]  # the config isn't changed


def _response(status):
    return httpx.Response(status, request=httpx.Request("POST", "https://api.anthropic.com/v1/messages"))


@pytest.mark.parametrize(
    "err, kind, retryable",
    [
        (anthropic.AuthenticationError("bad key", response=_response(401), body=None), b.AUTH, False),
        (anthropic.PermissionDeniedError("no", response=_response(403), body=None), b.AUTH, False),
        (anthropic.RateLimitError("slow down", response=_response(429), body=None), b.RATE_LIMIT, False),
        (anthropic.APIConnectionError(request=httpx.Request("POST", "https://x")), b.CONNECTION, True),
        (anthropic.InternalServerError("oops", response=_response(500), body=None), b.API, False),
        (anthropic.APIStatusError("busy", response=_response(529), body=None), b.API, False),
        (anthropic.AnthropicError("Could not resolve authentication method"), b.AUTH, False),
        (ValueError("Unable to parse tool parameter JSON"), b.BAD_TOOL_INPUT, True),
        (RuntimeError("boom"), b.INTERNAL, False),
    ],
)
def test_error_kinds(err, kind, retryable):
    e = describe_error(err)
    assert (e.kind, e.retryable) == (kind, retryable)
    assert e.message


class FakeStream:
    def __init__(self, events, final, fail=None):
        self.events, self.final, self.fail, self.closed = events, final, fail, False

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.closed = True

    def __iter__(self):
        for e in self.events:
            if self.closed:
                raise anthropic.APIConnectionError(request=httpx.Request("POST", "https://x"))
            yield e
        if self.fail:
            raise self.fail

    def close(self):
        self.closed = True

    def get_final_message(self):
        return self.final


class FakeClient:
    def __init__(self, stream):
        self.calls = []
        self.beta = SimpleNamespace(messages=SimpleNamespace(stream=self._stream))
        self._s = stream

    def _stream(self, **params):
        self.calls.append(params)
        return self._s


def _final():
    return SimpleNamespace(model_dump=lambda **kw: {"content": [{"type": "text", "text": "Done."}], "stop_reason": "end_turn", "dump_args": kw})


def test_streams_text_and_returns_the_message():
    events = [SimpleNamespace(type="text", text="Do"), SimpleNamespace(type="thinking"), SimpleNamespace(type="text", text="ne.")]
    client = FakeClient(FakeStream(events, _final()))
    texts = []
    reply = ClaudeBackend(client).run(CONFIG, MESSAGES, texts.append, b.CancelToken())
    assert texts == ["Do", "ne."]
    assert reply["stop_reason"] == "end_turn"
    assert reply["dump_args"] == {"mode": "json", "exclude_none": True}
    assert client.calls[0]["model"] == "claude-opus-5-5"


def test_cancel_closes_the_stream():
    token = b.CancelToken()
    events = [SimpleNamespace(type="text", text="a")] * 5
    stream = FakeStream(events, _final())
    client = FakeClient(stream)

    def on_text(_):
        token.cancel()  # as if the app's cancel arrived mid-reply

    with pytest.raises(b.Cancelled):
        ClaudeBackend(client).run(CONFIG, MESSAGES, on_text, token)
    assert stream.closed


def test_a_failure_mid_stream_is_mapped():
    stream = FakeStream([], _final(), fail=ValueError("Unable to parse tool parameter JSON"))
    with pytest.raises(b.BackendError) as info:
        ClaudeBackend(FakeClient(stream)).run(CONFIG, MESSAGES, lambda _: None, b.CancelToken())
    assert info.value.kind == b.BAD_TOOL_INPUT and info.value.retryable


def test_sign_in_failure_forgets_the_client():
    stream = FakeStream([], _final(), fail=anthropic.AuthenticationError("bad key", response=_response(401), body=None))
    backend = ClaudeBackend(FakeClient(stream))
    with pytest.raises(b.BackendError) as info:
        backend.run(CONFIG, MESSAGES, lambda _: None, b.CancelToken())
    assert info.value.kind == b.AUTH
    assert backend._client is None  # new credentials are picked up on the next try
