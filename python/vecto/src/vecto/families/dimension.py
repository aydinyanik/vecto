"""Live Dimensions, Selection Objects from members and 2D Particle Systems (API-043). FX layers and empty Selection
Objects are generated ``Group`` classes (``vecto.FXLayer``, ``vecto.SelectionObject``) created with ``create``;
Rasterize is ``Node.rasterize_object`` / ``NodeSet.rasterize_objects``."""
from ..node import Node, node_id
from .generator import Group


def endpoint(point) -> dict:
    """An attachment point: a ``Node.attachment_points()`` entry, ``{"object", "anchor"|"semantic"|"ordinal"}`` or
    ``(node, ordinal)`` (the 1-based "Point N")."""
    if isinstance(point, dict):
        return {**point, "object": node_id(point["object"])}
    owner, ordinal = point
    return {"object": node_id(owner), "ordinal": ordinal}


class Dimension(Group):
    """A Live Dimension (Objects › Live Dimension): a live measurement between two attachment points. Its settings
    (``offset``, ``unit``, ``text_size``, …) are ordinary, keyable attributes."""

    type_token = "dimension"

    def describe(self) -> dict:
        """``start``/``end`` attachments with labels and the ``measurement`` (``value``, ``label``, world ``start`` and
        ``end``) or the ``problem`` that stops it."""
        return self.session.call(self.session.rpc.document.dimensions.describe, [self.id])["objects"][0]["dimension"]

    @property
    def measurement(self) -> dict | None:
        return self.describe()["measurement"]

    def attach(self, which: str, point):
        """Re-attach the ``"start"`` or ``"end"`` to another attachment point (the inspector's Pick Start/End)."""
        self.session.mutate(self.session.rpc.document.dimensions.attach, [self.id], which, endpoint(point))
        return self


class ExtraCreation:
    """``Artboard`` creation of Live Dimensions, Selection Objects from members and 2D Particle Systems (API-043; the
    artboard must be active)."""

    def create_dimension(self, start, end, *, offset: float | None = None, under=None, values: dict | None = None,
                         **named) -> Dimension:
        """A Live Dimension from ``start`` to ``end`` (attachment points: ``Node.attachment_points()`` entries or
        ``(node, ordinal)``), ``offset`` from the measured points (default 32); ``under`` makes it a child of that
        node; ``values`` (attribute names or addresses) are set in the same undo step."""
        self._require_active()
        merged = {**(values or {}), **named}
        edits = self.session.catalog.node_class("dimension", "group")._edits(merged) if merged else None
        mode, references = ("child", [node_id(under)]) if under is not None else ("normal", [])
        receipt = self.session.mutate(self.session.rpc.document.dimensions.create, endpoint(start), endpoint(end),
                                      offset=offset, mode=mode, references=references, values=edits)
        return self.document.node(receipt["created"][0])

    def create_selection_object(self, *members) -> Node:
        """Create Selection Object from ``members`` (the Object Manager command): one include rule (the hierarchy
        path) per member root."""
        self._require_active()
        receipt = self.session.mutate(self.session.rpc.document.selection_objects.create,
                                      [node_id(m) for m in members])
        return self.document.node(receipt["created"][0])

    def create_particle_system(self, *emitters, starter_graph: bool = False) -> Node:
        """A 2D Particle System wrapping ``emitters`` (its emitter sources; none: an empty system), as Create ›
        Particle System; ``starter_graph`` is the node-graph panel's Create Particle System (owner and starter
        graph)."""
        self._require_active()
        kind = "particle_system.graph" if starter_graph else "modifier.generate.particle-system"
        receipt = self.session.mutate(self.session.rpc.document.generators.create, kind,
                                      mode="selection_aware" if emitters else "normal",
                                      references=[node_id(e) for e in emitters])
        return self.document.node(receipt["created"][0])


__all__ = ["Dimension", "ExtraCreation", "endpoint"]
