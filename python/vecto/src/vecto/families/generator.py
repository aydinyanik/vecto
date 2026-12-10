"""Generators, Live Booleans, modifiers and groups: inputs, published output, Collapse/Release, Effector lists and
Layout variants (API-008/010). Parameters stay generated attributes; creating one is ``create``/``wrap``."""
from ..node import Node, Record, node_id
from .field import FieldOwner, field_target
from .shape import Styled, Styles
from .character import CharacterRoot


class Generated:
    """What a generator-like node consumes and publishes (``generator_describe``)."""

    @property
    def generator_info(self) -> Record:
        """``kind``, ``mode``, ``inputs``, ``output``, ``collapse`` availability, ``releasable``, ``layout``, …"""
        return Record(self, self.session.call(self.session.rpc.document.generators.describe, [self.id])["targets"][0])

    @property
    def inputs(self) -> list:
        """The nested children and explicit references it consumes (never implicit siblings). Nested Effectors and
        Fields configure it rather than feed it, so they are not inputs (``nested_effectors``/``nested_fields``)."""
        inputs = self.generator_info.inputs
        ids = [child["id"] for child in inputs.get("children") or ()]
        ids += [ref["source"] for ref in inputs.get("references") or () if ref.get("source")]
        return [self.document.node(id) for id in dict.fromkeys(ids)]

    @property
    def nested_effectors(self) -> list:
        """Effectors parented under it (configuring it, never cloned); the assigned list is ``effectors``."""
        return [self.document.node(item["id"]) for item in self.generator_info.data.get("nested_effectors") or ()]

    @property
    def nested_fields(self) -> list:
        """Fields parented under it (configuring it, never cloned)."""
        return [self.document.node(item["id"]) for item in self.generator_info.data.get("nested_fields") or ()]

    @property
    def published_output(self) -> Record:
        """The latest published output (``bounds``, ``items``, ``points``, ``frame``, ``pending``)."""
        return Record(self, self.generator_info.output or {})

    def collapse(self) -> Node:
        """Collapse (Current Frame) into editable curves or a point cloud; the ID is kept (returned re-typed)."""
        return self.document.nodes(self).collapse()[0]

    def release(self, *, preserve_animation: bool = True) -> list:
        """Release: the children move up and become the selection (returned)."""
        return self.document.nodes(self).release(preserve_animation=preserve_animation)


class EffectorEntry(Record):
    """One entry of a generator's Effector list: ``effector`` (ID; ``node`` is the Effector), ``strength``,
    ``member_anchor``, ``text_grouping``, ``enabled``, ``kind``."""

    @property
    def effector_node(self) -> Node:
        return self.node.document.node(self.data["effector"])

    def spec(self, **changes) -> dict:
        return {"effector": self.data["effector"], **changes}


class LayoutVariant(Record):
    """A Layout variant (``id``, ``name``, ``enabled``)."""

    def _edit(self, name: str, *args, **kwargs) -> dict:
        return self.node.session.mutate(getattr(self.node.session.rpc.document.generators, name), self.node.id,
                                        *args, **kwargs)

    def duplicate(self) -> "LayoutVariant":
        return self.node._variant(self._edit("duplicate_layout_variant", self.id)["variant"])

    def rename(self, name: str) -> "LayoutVariant":
        self._edit("rename_layout_variant", self.id, name)
        return self.node._variant(self.id)

    def remove(self):
        self._edit("remove_layout_variant", self.id)


class Generator(Generated, FieldOwner, Styles, Node):
    """Cloner, Repeat, Blend, Layout, Point Generator, … (generated leaf classes derive from it)."""

    family = "generator"

    @property
    def effectors(self) -> list:
        """The ordered Effector list (``EffectorEntry``)."""
        return [EffectorEntry(self, item) for item in field_target(self).get("effectors") or ()]

    def set_effectors(self, effectors: list):
        """Replace the Effector list: Effector nodes/IDs, ``EffectorEntry.spec(strength=…)`` or dicts
        (listed Effectors keep unspecified fields); one undo step."""
        entries = [e.spec() if isinstance(e, EffectorEntry) else dict(e) if isinstance(e, dict) else node_id(e)
                   for e in effectors]
        self.session.mutate(self.session.rpc.document.fields.set_effectors, self.id, entries)
        return self

    def add_effector(self, effector, *, strength: float | None = None):
        entry = {"effector": node_id(effector)}
        if strength is not None:
            entry["strength"] = strength
        return self.set_effectors([e.spec() for e in self.effectors] + [entry])

    def make_editable_point_cloud(self) -> Node:
        """Copy a Point Generator's evaluated points into a new editable Point Cloud."""
        receipt = self.session.mutate(self.session.rpc.document.generators.make_editable_point_cloud, self.id)
        return self.document.node(receipt["created"][0])

    # Layout.
    @property
    def variants(self) -> list:
        layout = self.generator_info.layout or {}
        return [LayoutVariant(self, variant) for variant in layout.get("variants") or ()]

    def _variant(self, variant_id: str) -> LayoutVariant:
        return next(v for v in self.variants if v.id == variant_id)

    def add_variant(self, name: str | None = None) -> LayoutVariant:
        receipt = self.session.mutate(self.session.rpc.document.generators.add_layout_variant, self.id, name)
        return self._variant(receipt["variant"])

    def fit_items(self):
        """Layout: fit the items to their cells."""
        self.document.nodes(self).fit_layout_items()
        return self


class LiveBoolean(Generated, Styled, Node):
    family = "boolean"


class Modifier(Generated, FieldOwner, Node):
    """Generate modifiers (Trim, Offset, Outline, …)."""

    family = "modifier"


class Group(CharacterRoot, Styles, Node):
    """Null groups, 3D Layers and Patterns."""

    family = "group"

    def release(self, *, preserve_animation: bool = True) -> list:
        return self.document.nodes(self).release(preserve_animation=preserve_animation)

    def use_single_pass(self, *, pass_name: str | None = None):
        """Beauty Pass Only on a Render Passes group (a placed multichannel EXR): replaces it with one image
        of the beauty pass (or ``pass_name``) at its place; returns the ``Image``."""
        return self.document.nodes(self).use_single_pass(pass_name=pass_name)[0]

    def use_single_frame(self, *, wait: bool = True):
        """Single Frame on a group of image sequences (a Render Passes group of numbered EXR frames): each image
        becomes a still of the frame at the playhead."""
        return self.document.nodes(self).use_single_frame(wait=wait)


__all__ = ["EffectorEntry", "Generated", "Generator", "Group", "LayoutVariant", "LiveBoolean", "Modifier"]
