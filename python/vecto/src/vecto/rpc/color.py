"""Document color management through the desktop's own color commands (API-040): editing profile, Assign/Convert,
CMYK profile, saved proof setup, Blend Mode Space, Compositing Precision, 3D Rendering Space and General › Precision."""
import os

_UNSET = object()


class ColorManagement:
    """The document's color settings (Edit menu and Artboard Manager › Document rows).

    Each edit is one desktop command and one undo step (``history``); an unchanged value commits without a step;
    refusals change nothing. Profile, intent and space tokens come from ``describe()["choices"]``. ICC files are read
    as the desktop's choosers read them (the document keeps the bytes, never the path).
    """

    def __init__(self, connection):
        self.connection = connection

    def _edit(self, kind, params, expected, options):
        params.update(kind=kind, expected=expected if expected is not None else self.connection.call("document")["state"])
        return self.connection.mutate("color_edit", params, **options)

    def describe(self, targets: list[str] | None = None):
        """``profile`` (editing profile token), ``working_space``, ``cmyk_profile`` / ``proof.profile`` (null or
        ``{sha256, description, resolved, bytes}``), ``proof`` (``intent``, ``simulate_paper``, ``simulate_ink``),
        ``blend_mode_space``, ``compositing_precision``, ``float_supported`` (whether this GPU renders 32-bit; null
        before a canvas exists), ``rendering_space``, ``overrides`` (objects with their own Precision), ``objects``
        (``id``, ``precision`` inherit/half/float, ``effective``) of explicit ``targets`` (≤ 256), ``artboards``
        (``id``, ``name``, ``output_profile`` token or null, ``output_icc``) and ``choices``. Side-effect free."""
        return self.connection.call("color_describe", {"targets": list(targets)} if targets else {})

    def set_profile(self, profile: str, *, change: str, expected: dict | None = None, **options):
        """``change="editing"``: Edit › Document Color Profile (new colors and controls only; existing colors keep
        their numbers and tag). ``"assign"``: Assign Profile keeps every document color's and key's RGB numbers and
        retags them. ``"convert"``: Convert to Profile changes the numbers to keep their appearance. Placed images keep
        their own profiles."""
        return self._edit("profile", {"profile": profile, "change": change}, expected, options)

    def set_cmyk_profile(self, path, *, change: str, expected: dict | None = None, **options):
        """Document CMYK profile from an absolute ICC file (both A2B and B2A tables), or ``None`` (uncalibrated).
        ``change="assign"`` keeps every ink number; ``"convert"`` re-derives inks to keep CMYK colors' appearance."""
        return self._edit("cmyk_profile", {"path": None if path is None else os.fspath(path), "change": change},
                          expected, options)

    def set_proof(self, *, profile=_UNSET, intent: str | None = None, simulate_paper: bool | None = None,
                  simulate_ink: bool | None = None, expected: dict | None = None, **options):
        """View › Proof Setup saved with the document: printer ``profile`` (absolute ICC path, ``None`` clears),
        ``intent`` (perceptual, relative_colorimetric, saturation, absolute_colorimetric), Simulate Paper Color /
        Black Ink. Members not given stay. Proof Colors and Gamut Warning are view toggles, not document edits."""
        params = {}
        if profile is not _UNSET:
            params["profile"] = None if profile is None else os.fspath(profile)
        for key, value in (("intent", intent), ("simulate_paper", simulate_paper), ("simulate_ink", simulate_ink)):
            if value is not None:
                params[key] = value
        return self._edit("proof_setup", params, expected, options)

    def set_blend_mode_space(self, value: str, *, expected: dict | None = None, **options):
        """Edit › Blend Mode Space: ``perceptual`` (sRGB-encoded, the default) or ``linear``."""
        return self._edit("blend_mode_space", {"value": value}, expected, options)

    def set_compositing_precision(self, value: str, *, expected: dict | None = None, **options):
        """Edit › Compositing Precision: ``half`` (16-bit, the default) or ``float`` (32-bit; renders as 16-bit where
        ``describe()["float_supported"]`` is false)."""
        return self._edit("compositing_precision", {"value": value}, expected, options)

    def set_rendering_space(self, value: str, *, expected: dict | None = None, **options):
        """Convert 3D Rendering Space (``acescg`` or ``linear-rec2020``); refused when a 3D material or light color
        lies outside the new space."""
        return self._edit("rendering_space", {"value": value}, expected, options)

    def set_precision(self, targets: list[str], value: str, *, expected: dict | None = None, **options):
        """General › Precision of explicit objects (``inherit``, ``half``, ``float``), inherited down each branch; one
        step for all targets."""
        return self._edit("object_precision", {"targets": list(targets), "value": value}, expected, options)

    def set_artboard_output(self, artboard: str, *, profile: str | None = None, path=None,
                            expected: dict | None = None, **options):
        """Artboard Settings › Output of one artboard (its PNG/JPEG/TIFF delivery profile): a built-in ``profile``
        token from ``choices["profiles"]``, a custom ICC file at an absolute ``path`` (RGB, or CMYK output with a B2A
        table; the document keeps the bytes), or neither for Same as document. ``describe()["artboards"]`` lists
        each artboard's ``output_profile`` and ``output_icc``. One ``Artboard Settings`` step."""
        params = {"artboard": artboard}
        if profile is not None:
            params["profile"] = profile
        if path is not None:
            params["path"] = os.fspath(path)
        return self._edit("artboard_output", params, expected, options)
