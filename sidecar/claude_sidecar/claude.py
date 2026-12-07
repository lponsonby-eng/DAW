"""Requests to Claude through the official SDK. The only code here that touches the network."""

from __future__ import annotations

from typing import Any, Callable

from claude_sidecar import backend as b

# Live use: short replies; streaming keeps long ones safe from HTTP timeouts anyway.
MAX_TOKENS = 16000
FALLBACK_BETA = "server-side-fallback-2026-07-01"

SIGN_IN_HELP = (
    "Claude can't sign in. Run `ant auth login` (or set ANTHROPIC_API_KEY) "
    "where the app was started, then press Retry."
)


def request_params(config: b.Config, messages: list[dict[str, Any]]) -> dict[str, Any]:
    """Everything sent to the Messages API for one request."""
    tools = [{**tool, "eager_input_streaming": True} for tool in config.tools]
    return {
        "model": config.model,
        "max_tokens": MAX_TOKENS,
        "system": config.system,
        "tools": tools,
        "messages": messages,
        "thinking": {"type": "adaptive"},
        "output_config": {"effort": config.effort},
        # The system prompt and tools never change: every turn after the first reads them from the cache.
        "cache_control": {"type": "ephemeral"},
        # A declined request is retried server-side on a suitable model.
        "betas": [FALLBACK_BETA],
        "fallbacks": "default",
    }


def describe_error(err: Exception) -> b.BackendError:
    """Most specific first. Import here so the scripted mode works without the SDK installed."""
    import anthropic

    if isinstance(err, (anthropic.AuthenticationError, anthropic.PermissionDeniedError)):
        return b.BackendError(b.AUTH, SIGN_IN_HELP)
    if isinstance(err, anthropic.RateLimitError):
        return b.BackendError(b.RATE_LIMIT, "Claude is rate limited right now. Try again in a moment.")
    if isinstance(err, anthropic.APIConnectionError):  # includes timeouts
        return b.BackendError(b.CONNECTION, "Lost the connection to Claude.", retryable=True)
    if isinstance(err, anthropic.APIStatusError):
        if err.status_code == 529:
            return b.BackendError(b.API, "Claude is overloaded right now. Try again in a moment.")
        return b.BackendError(b.API, f"Claude API error {err.status_code}: {err.message}")
    if isinstance(err, anthropic.AnthropicError):
        # Raised before any request when no credentials can be found.
        return b.BackendError(b.AUTH, SIGN_IN_HELP)
    if isinstance(err, ValueError):
        # With eager input streaming, tool input JSON the SDK can't parse at all. Worth asking again.
        return b.BackendError(b.BAD_TOOL_INPUT, "Claude sent a tool call that couldn't be read.", retryable=True)
    return b.BackendError(b.INTERNAL, f"{type(err).__name__}: {err}")


class ClaudeBackend:
    def __init__(self, client: Any = None):
        self._client = client

    def _get_client(self) -> Any:
        if self._client is None:
            import anthropic

            # Default credentials: ANTHROPIC_API_KEY, or the `ant auth login` profile.
            self._client = anthropic.Anthropic()
        return self._client

    def run(
        self,
        config: b.Config,
        messages: list[dict[str, Any]],
        on_text: Callable[[str], None],
        cancel: b.CancelToken,
    ) -> dict[str, Any]:
        cancel.check()
        try:
            client = self._get_client()
            with client.beta.messages.stream(**request_params(config, messages)) as stream:
                cancel.on_cancel(stream.close)
                try:
                    for event in stream:
                        cancel.check()
                        if event.type == "text":
                            on_text(event.text)
                    cancel.check()
                    message = stream.get_final_message()
                finally:
                    cancel.on_cancel(None)
        except (b.Cancelled, b.BackendError):
            raise
        except Exception as err:  # noqa: BLE001 - mapped to a kind the app understands
            if cancel.cancelled:
                raise b.Cancelled() from err
            if _is_auth_problem(err):
                self._client = None  # pick up new credentials on the next try
            raise describe_error(err) from err
        return message.model_dump(mode="json", exclude_none=True)


def _is_auth_problem(err: Exception) -> bool:
    return describe_error(err).kind == b.AUTH
