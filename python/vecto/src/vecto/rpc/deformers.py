"""Deformers over explicit IDs through the desktop's own commands (API-009)."""


class Deformers:
    """Deformers over explicit IDs through the desktop's own commands (API-009).

    ``describe`` reports what each target deforms (``scope``: its nested ``inputs``, or as a leaf
    modifier its ``parent``/``artboard`` with the parent's ordered deformer ``stack``), its Affects
    (with Material Mapping availability), space, cage, the deformed branch's latest published
    output and Grid Warp knots, Noise remap points and Envelope corners. Adding a deformer is
    ``document.create.object("modifier.deformer.<name>", ...)``, reordering is
    ``document.hierarchy.reorder``, parameters are ``document.properties`` and Spline/cutter
    references ``document.references``. The edits below run the desktop's deformer commands;
    each call records at most one undo step, a no-op commits with ``history.recorded`` false and
    refusals change nothing.
    """

    def __init__(self, connection):
        self.connection = connection

    def describe(self, targets: list[str]):
        return self.connection.call("deformer_describe", {"targets": list(targets)})

    def _edit(self, kind, targets, params, expected, options):
        params.update(kind=kind, targets=list(targets),
                      expected=expected if expected is not None else self.connection.call("document")["state"])
        return self.connection.mutate("deformer_edit", params, **options)

    def reset_targets(self, targets: list[str], *, expected: dict | None = None, **options):
        """Reset Affects to each deformer kind's default (keyed through Auto Key/an enabled track)."""
        return self._edit("reset_targets", targets, {}, expected, options)

    def edit_grid_warp(self, deformer: str, knots: list[dict], *, expected: dict | None = None, **options):
        """Move/reshape Grid Warp knots: each ``{"id", "position"?, "handle_u"?, "handle_v"?,
        "linked"?, "reset"?}`` with ``{"x", "y"}`` normalized cage points. Unnamed knots and
        omitted fields keep their current-frame values; ``reset`` restores the identity knot."""
        return self._edit("grid_warp_knots", [deformer], {"knots": list(knots)}, expected, options)

    def set_noise_remap(self, targets: list[str], points: list[dict], *, replace_values: bool = False,
                        expected: dict | None = None, **options):
        """Edit the Noise value remap of the targets (the first is primary). Points are
        ``{"id"?, "position"?, "value"?, "in_handle"?, "out_handle"?, "linked"?}``; an ``id``
        must be one of the primary's current point IDs, a point without one is new."""
        return self._edit("noise_remap", targets, {"remap": list(points), "replace_values": replace_values},
                          expected, options)

    def set_envelope_coordinates(self, targets: list[str], mode: str, *, expected: dict | None = None, **options):
        """Switch Envelope Coordinates (``normalized`` or ``destinations``) keeping content in place;
        ``kept`` counts Envelopes whose keyed/graph-driven corners kept their values."""
        return self._edit("envelope_coordinates", targets, {"mode": mode}, expected, options)

    def reset_envelope_corner(self, targets: list[str], component: int, *, expected: dict | None = None, **options):
        """Reset one corner coordinate (0..7: TL x, TL y, TR x, TR y, BR x, BR y, BL x, BL y)."""
        return self._edit("envelope_reset_corner", targets, {"component": component}, expected, options)
