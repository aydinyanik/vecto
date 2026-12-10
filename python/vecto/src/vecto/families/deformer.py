"""The ``Deformer`` family: scope, Affects, cage and the desktop's deformer commands (API-009). Adding one is
``create``/``wrap``/``create_child``, reordering ``move_before``/``move_after``, parameters generated attributes and
Spline/cutter references ``set_reference``."""
from ..node import Node, Record
from .field import FieldOwner


class Deformer(FieldOwner, Node):
    family = "deformer"

    @property
    def deformer_info(self) -> Record:
        """``scope`` (nested inputs or leaf modifier with its parent's ordered ``stack``), ``affects``, ``cage``,
        ``commands``, ``output``, ``grid_warp`` knots, ``noise`` remap and ``envelope`` corners."""
        return Record(self, self.session.call(self.session.rpc.document.deformers.describe, [self.id])["targets"][0])

    @property
    def inputs(self) -> list:
        """The nested children it deforms (a leaf modifier deforms its parent; see ``deformer_info.scope``)."""
        return [self.document.node(item["id"]) for item in self.deformer_info.inputs or ()]

    @property
    def grid_warp_knots(self) -> list:
        grid = self.deformer_info.grid_warp or {}
        return [Record(self, knot) for knot in grid.get("knots") or ()]

    def reset_targets(self):
        """Reset Affects to the kind's default (keyed through Auto Key/an enabled track)."""
        self.document.nodes(self).reset_targets()
        return self

    def edit_grid_warp(self, knots: list):
        """Move/reshape Grid Warp knots: ``{"id", "position"?, "handle_u"?, "handle_v"?, "linked"?, "reset"?}``
        with normalized ``{"x", "y"}`` points (or ``(x, y)`` pairs); unnamed knots keep their values."""
        def point(value):
            return value if value is None or isinstance(value, dict) else {"x": value[0], "y": value[1]}
        knots = [{key: (point(value) if key in ("position", "handle_u", "handle_v") else value)
                  for key, value in (knot.data if isinstance(knot, Record) else knot).items()} for knot in knots]
        self.session.mutate(self.session.rpc.document.deformers.edit_grid_warp, self.id, knots)
        return self

    def set_noise_remap(self, points: list, *, replace_values: bool = False):
        self.document.nodes(self).set_noise_remap(points, replace_values=replace_values)
        return self

    def set_envelope_coordinates(self, mode: str) -> int:
        """``normalized`` or ``destinations``, content kept in place; returns how many kept keyed corners."""
        return self.document.nodes(self).set_envelope_coordinates(mode).get("kept") or 0

    def reset_envelope_corner(self, component: int):
        """Reset one corner coordinate (0..7: TL x, TL y, TR x, TR y, BR x, BR y, BL x, BL y)."""
        self.document.nodes(self).reset_envelope_corner(component)
        return self


__all__ = ["Deformer"]
