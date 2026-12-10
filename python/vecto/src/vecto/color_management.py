"""The document's color management as an object (API-040): ``doc.color``."""
import os

from .records import node_id

_UNSET = object()


class ColorManagement:
    """``doc.color``: editing profile, CMYK profile, saved proof setup, Blend Mode Space, Compositing Precision and 3D
    Rendering Space. Reads describe the live document; each edit is the desktop's command (one undo step, refusals
    raise ``Refused`` and change nothing). Per-object General › Precision is ``node.precision``."""

    def __init__(self, document):
        self.document = document

    @property
    def _rpc(self):
        return self.document.session.rpc.document.color

    def _edit(self, operation, *args, **kwargs):
        self.document.session.mutate(operation, *args, **kwargs)
        return self

    def describe(self, *targets) -> dict:
        """The native ``color_describe`` (with the Precision of explicit ``targets``)."""
        return self.document.session.call(self._rpc.describe, [node_id(t) for t in targets] or None)

    @property
    def profile(self) -> str:
        """The editing profile token (``srgb``, ``adobe-rgb-1998``, ``display-p3``)."""
        return self.describe()["profile"]

    @property
    def cmyk_profile(self) -> dict | None:
        """``{sha256, description, resolved, bytes}`` or ``None`` (uncalibrated)."""
        return self.describe()["cmyk_profile"]

    @property
    def proof(self) -> dict:
        """Saved Proof Setup: ``profile`` (ICC record or ``None``), ``intent``, ``simulate_paper``, ``simulate_ink``."""
        return self.describe()["proof"]

    @property
    def blend_mode_space(self) -> str:
        return self.describe()["blend_mode_space"]

    @blend_mode_space.setter
    def blend_mode_space(self, value: str):
        self._edit(self._rpc.set_blend_mode_space, value)

    @property
    def compositing_precision(self) -> str:
        """``half`` (16-bit) or ``float`` (32-bit)."""
        return self.describe()["compositing_precision"]

    @compositing_precision.setter
    def compositing_precision(self, value: str):
        self._edit(self._rpc.set_compositing_precision, value)

    @property
    def float_supported(self) -> bool | None:
        """Whether this GPU renders 32-bit float (``None`` before a canvas exists); otherwise 32-bit renders 16-bit."""
        return self.describe()["float_supported"]

    @property
    def rendering_space(self) -> str:
        return self.describe()["rendering_space"]

    @property
    def overrides(self) -> list:
        """Nodes with their own General › Precision."""
        return [self.document.node(id) for id in self.describe()["overrides"]]

    def set_editing_profile(self, profile: str):
        """Edit › Document Color Profile: new colors and controls only; existing colors keep numbers and tag."""
        return self._edit(self._rpc.set_profile, profile, change="editing")

    def assign_profile(self, profile: str):
        """Assign Profile: every document color and key keeps its RGB numbers in ``profile`` (appearance may change)."""
        return self._edit(self._rpc.set_profile, profile, change="assign")

    def convert_profile(self, profile: str):
        """Convert to Profile: every document color and key changes its numbers to keep its appearance."""
        return self._edit(self._rpc.set_profile, profile, change="convert")

    def assign_cmyk_profile(self, path):
        """Document CMYK profile from an absolute ICC file (or ``None``), keeping every ink number."""
        return self._edit(self._rpc.set_cmyk_profile, None if path is None else os.fspath(path), change="assign")

    def convert_cmyk_profile(self, path):
        """Document CMYK profile from an absolute ICC file (or ``None``), re-deriving inks to keep appearance."""
        return self._edit(self._rpc.set_cmyk_profile, None if path is None else os.fspath(path), change="convert")

    def set_proof(self, *, profile=_UNSET, intent: str | None = None, simulate_paper: bool | None = None,
                  simulate_ink: bool | None = None):
        """Proof Setup members in one step (``profile=None`` clears the printer profile); others stay."""
        options = {} if profile is _UNSET else {"profile": None if profile is None else os.fspath(profile)}
        return self._edit(self._rpc.set_proof, intent=intent, simulate_paper=simulate_paper,
                          simulate_ink=simulate_ink, **options)

    def convert_rendering_space(self, value: str):
        """Convert 3D Rendering Space (``acescg``, ``linear-rec2020``)."""
        return self._edit(self._rpc.set_rendering_space, value)
