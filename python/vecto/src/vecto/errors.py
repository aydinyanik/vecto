"""SDK errors. Native refusals change nothing; the SDK raises instead of returning ``committed: False``."""
from .rpc.client import OutcomeUnknown, VectoError


class Refused(VectoError):
    """The desktop refused the operation; the document is unchanged.

    ``code`` is the native refusal code, ``refused_targets`` the per-target refusals (``target``, ``code``, …)
    when the native receipt lists them and ``response`` the full native reply.
    """

    def __init__(self, code: str, message: str, refused_targets=(), response: dict | None = None):
        super().__init__(code, message, response)
        self.refused_targets = list(refused_targets or ())


class StaleState(Refused):
    """The desktop changed since this session last saw it (document, history, selection, artboard, frame or Auto
    Key). Nothing was applied and the SDK never retries a mutation: inspect, then ``session.refresh()``."""


def translate(error: VectoError) -> VectoError:
    """The SDK error for a native error reply; lost replies stay ``OutcomeUnknown``."""
    if isinstance(error, (OutcomeUnknown, Refused)):
        return error
    response = error.response or {}
    kind = StaleState if error.code == "stale_context" else Refused
    return kind(error.code, str(error), response.get("refused") or (), error.response)


__all__ = ["OutcomeUnknown", "Refused", "StaleState", "VectoError", "translate"]
