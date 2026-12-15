"""Tags: components on an owner node with their own IDs (API-026/027/028/030 behind SDK-2b).

``node.tags`` lists every tag of a node as its class: ``ConstraintTag`` (``IKChain``, ``TrackTag``, ``LandmarkTag``), ``RigidBody`` /
``SoftBody``, node ``Graph`` tags and, on audio-bearing clips, ``AudioFX`` chains. Tags are snapshots (``data`` is the
native describe entry; fields read as attributes); edits are one native command (one undo step) under the session's
state guard and return the fresh tag or the created one. ``TagOwner`` is the ``Node`` side: adding tags, rigid bodies,
3D, masks, bindings and library saves on one node (``NodeSet`` has the multi-target forms).
"""
from .errors import Refused
from .records import Entity, Record, node_id
from .values import Choice, Color


def plain(value):
    """A plain native value (constraint/audio/physics members): enum tokens, colours as colour objects, node IDs."""
    if isinstance(value, Choice):
        return value.value
    if isinstance(value, Color):
        return {"type": "color", "encoding": "srgb", "rgba": list(value.rgba)}
    if isinstance(value, Entity):
        return value.id
    return value


class Tag(Entity):
    """A tag on ``owner``: ``id``, ``data`` (native describe entry) and its fields as attributes."""

    def __init__(self, owner, id: str, data: dict | None = None):
        super().__init__(owner.document, id)
        object.__setattr__(self, "owner", owner)
        object.__setattr__(self, "data", data or {})

    def __getattr__(self, name):
        if name.startswith("_") or name in ("owner", "data"):
            raise AttributeError(name)
        try:
            return self.data[name]
        except KeyError:
            raise AttributeError(f"{type(self).__name__} has no field {name!r}") from None

    @property
    def _rpc(self):
        return self.session.rpc.document

    def _mutate(self, operation, *args, **kwargs) -> dict:
        return self.session.mutate(operation, *args, **kwargs)

    def _siblings(self) -> list:
        """The owner's tags of this tag's family (re-read)."""
        return self.owner.tags

    def refresh(self) -> "Tag":
        """This tag re-read from its owner (``Refused`` ``not_found`` once removed)."""
        for tag in self._siblings():
            if tag.id == self.id:
                return tag
        raise Refused("not_found", f"{self!r} is no longer on {self.owner!r}")


class MaterialTag(Tag):
    """Material assignment: command-edited Material/Surface and animated Enabled."""

    def set_enabled(self, enabled: bool):
        self.owner.set({self.data["enabled_property"]: enabled})
        return self.refresh()

    def rename(self, name: str):
        self._mutate(self._rpc.constraints.rename, self.id, name)
        return self.refresh()

    def remove(self):
        self._mutate(self._rpc.constraints.remove, [self.id])

    def relink(self, material: str | None):
        self._mutate(self._rpc.materials.relink, [self.id], material)
        return self.refresh()

    def set_surface(self, surface: dict | None):
        self._mutate(self._rpc.materials.set_surface, [self.id], surface)
        return self.refresh()

    def make_unique(self):
        receipt = self._mutate(self._rpc.materials.make_unique, self.id)
        return self.document.materials[receipt["created"][0]]


# Constraint tags (API-026; Track tags of API-028 are constraint tags of kind "track").
class ConstraintTag(Tag):
    """A constraint tag: ``kind``, ``name``, ``index``, ``enabled``, ``strength``, ``space``, ``channels``,
    ``targets`` (entries with their own IDs), ``values`` and the last frame's ``diagnostic``."""

    @property
    def _c(self):
        return self._rpc.constraints

    def _siblings(self) -> list:
        return self.owner.constraints

    def remove(self):
        self._mutate(self._c.remove, [self.id])

    def move(self, index: int):
        self._mutate(self._c.move, self.id, index)
        return self.refresh()

    def transfer(self, destination, *, copy: bool = False) -> "ConstraintTag":
        """Move (or ``copy``) to the end of ``destination``'s stack; returns the tag there."""
        receipt = self._mutate(self._c.transfer, self.id, node_id(destination), copy=copy)
        target = self.document.node(node_id(destination))
        created = (receipt.get("created") or [self.id])[0]
        return next(tag for tag in target.constraints if tag.id == created)

    def rename(self, name: str):
        self._mutate(self._c.rename, self.id, name)
        return self.refresh()

    def set_target(self, entry: str, object):
        """Retarget one entry (``None`` clears), capturing offsets that hold the pose."""
        self._mutate(self._c.set_target, self.id, entry, None if object is None else node_id(object))
        return self.refresh()

    def add_target(self, object):
        self._mutate(self._c.add_target, self.id, node_id(object))
        return self.refresh()

    def remove_target(self, entry: str):
        self._mutate(self._c.remove_target, self.id, entry)
        return self.refresh()

    def set_target_selection(self, entry: str, selection: str | None):
        """Attach: pin an entry to a Point Selection tag of its target Curve (``None``: the nearest point)."""
        self._mutate(self._c.set_target_selection, self.id, entry, selection)
        return self.refresh()

    def switch(self, on: bool):
        """Switch a Transform/Parent tag fully on or off without a jump."""
        self._mutate(self._c.switch, [self.id], on)
        return self.refresh()

    def switch_target(self, entry: str):
        self._mutate(self._c.switch_target, self.id, entry)
        return self.refresh()

    def switch_space(self, entry: str | None):
        """Parent space switching: follow ``entry``, or the owner's own parent with ``None``."""
        self._mutate(self._c.switch_space, self.id, entry)
        return self.refresh()

    def set_offsets(self):
        self._mutate(self._c.set_offsets, [self.id])
        return self.refresh()

    def reset_offsets(self):
        self._mutate(self._c.reset_offsets, [self.id])
        return self.refresh()

    def set(self, values: dict | None = None, /, **members):
        """Members from ``values`` (``enabled``, ``strength``, ``target.<entry>.weight``, kind settings …) in one
        step; dotted members go in ``values``."""
        edits = [{"tag": self.id, "member": m, "value": plain(v)} for m, v in {**(values or {}), **members}.items()]
        if not edits:
            raise ValueError("Name at least one member")
        self._mutate(self._c.set_values, edits)
        return self.refresh()


class IKChain(ConstraintTag):
    """An IK Chain tag (``ik``: end bone, end/bend targets)."""

    @property
    def _rigs(self):
        return self._rpc.rigs

    def set_ik_target(self, role: str, object):
        """The chain's ``end`` or ``bend`` target (``None`` clears)."""
        self._mutate(self._c.set_ik_target, self.id, role, None if object is None else node_id(object))
        return self.refresh()

    def set_chain_end(self, bone):
        self._mutate(self._c.set_chain_end, self.id, None if bone is None else node_id(bone))
        return self.refresh()

    def create_ik_target(self, role: str = "end"):
        """A Null for the chain's ``end`` or ``bend`` target, placed so the pose holds; returns it."""
        receipt = self._mutate(self._rigs.create_ik_target, self.id, role)
        return self.document.node(receipt["created"][0])

    def switch_ik(self, mode: str):
        """``ik`` or ``fk`` without a pop."""
        self._mutate(self._rigs.switch_ik, [self.id], mode)
        return self.refresh()

    def match(self, direction: str):
        """``fk_to_ik`` (Bones take the IK pose) or ``ik_to_fk`` (targets move to the FK tip)."""
        self._mutate(self._rigs.match, [self.id], direction)
        return self.refresh()


class TrackTag(ConstraintTag):
    """A Track tag (API-028): the owner follows Motion Tracker tracks."""


class LandmarkTag(ConstraintTag):
    """A Landmark tag (API-045): its 3-D owner sits on Motion Tracker tracks' solved landmarks; ``landmark.distance``
    places a rotation-only solve's landmarks."""


class PosesTag(ConstraintTag):
    """A Poses tag (API-042): Neutral and named poses of its owner's hierarchy. ``pose_list`` describes the poses;
    each edit is one Poses-controls command. ``setup``/``mirror_bones``/``mirror_posing`` keywords set the desktop's
    rig session state for edits that write the rig (capture, update, apply, reset to Neutral)."""

    @property
    def _p(self):
        return self._rpc.poses

    @property
    def pose_list(self) -> list:
        """``[{id, name, weight, value_count, values}]`` in order (re-read)."""
        tags = self.session.call(self._p.describe, [self.id])["tags"]
        return tags[0]["poses"] if tags else []

    def pose(self, name: str) -> dict:
        """The pose named ``name`` (``KeyError`` without one)."""
        found = next((p for p in self.pose_list if p["name"] == name), None)
        if found is None:
            raise KeyError(name)
        return found

    def _pose_id(self, pose) -> str:
        return pose["id"] if isinstance(pose, dict) else pose

    def capture_pose(self, name: str | None = None, **flags) -> dict:
        """Capture: the rig's values that differ from Neutral become a new pose; returns it."""
        receipt = self._mutate(self._p.capture, self.id, name, **flags)
        return next(p for p in self.pose_list if p["id"] == receipt["created"][0])

    def update_pose(self, pose, **flags):
        self._mutate(self._p.update, self.id, self._pose_id(pose), **flags)
        return self

    def apply_pose(self, pose, amount: float = 1.0, **flags):
        """Add ``amount`` of the pose's change from Neutral to the rig (the animator's one-shot apply)."""
        self._mutate(self._p.apply, self.id, self._pose_id(pose), amount, **flags)
        return self

    def reset_to_neutral(self, **flags):
        self._mutate(self._p.reset_neutral, self.id, **flags)
        return self

    def set_neutral(self):
        self._mutate(self._p.set_neutral, self.id)
        return self

    def duplicate_pose(self, pose) -> dict:
        receipt = self._mutate(self._p.duplicate, self.id, self._pose_id(pose))
        return next(p for p in self.pose_list if p["id"] == receipt["created"][0])

    def mirror_pose(self, pose) -> dict:
        """A new pose for the other side (values move to their L/R partners by name); returns it."""
        receipt = self._mutate(self._p.mirror, self.id, self._pose_id(pose))
        return next(p for p in self.pose_list if p["id"] == receipt["created"][0])

    def add_pose_slider(self, pose):
        """A Slider control driving the pose's weight; returns the Slider node."""
        receipt = self._mutate(self._p.add_slider, self.id, self._pose_id(pose))
        return self.document.node(receipt["created"][0])

    def rename_pose(self, pose, name: str):
        self._mutate(self._p.rename, self.id, self._pose_id(pose), name)
        return self

    def move_pose(self, pose, index: int):
        self._mutate(self._p.move, self.id, self._pose_id(pose), index)
        return self

    def remove_pose(self, pose):
        self._mutate(self._p.remove, self.id, self._pose_id(pose))
        return self

    def set_pose_weight(self, pose, weight: float):
        """The keyable weight (0..1) with the inspector's keying rule (explicit frames: ``document.timeline``)."""
        return self.set({f"pose.{self._pose_id(pose)}.weight": weight})

    def save_pose(self, pose, name: str, **organization):
        """Save Pose to Library; returns the ``Asset`` (``asset.apply_pose(*nodes, mirrored=...)``)."""
        return self.document.libraries.save_pose(self, self._pose_id(pose), name, **organization)


def constraint_tag(owner, data: dict) -> ConstraintTag:
    cls = (IKChain if data.get("ik") else TrackTag if data.get("kind") == "track"
           else LandmarkTag if data.get("kind") == "landmark" else PosesTag if data.get("kind") == "poses"
           else ConstraintTag)
    return cls(owner, data["id"], data)


# Physics bodies (API-027): owner-keyed, so a body's ID is its owner's.
class RigidBody(Tag):
    """A Rigid Body (or Static Collider) tag: ``mode``, ``collision_shape``, flags, ``numbers``, ``breakable`` and
    ``bake`` (first, last, stale)."""

    @property
    def _p(self):
        return self._rpc.physics

    def _siblings(self) -> list:
        body = self.owner.body
        return [body] if body else []

    def set(self, values: dict | None = None, /, **named):
        """``physics.*`` values in one step; short names get the ``physics.`` prefix (``friction=0.6``)."""
        merged = {(k if "." in k else "physics." + k): plain(v) for k, v in {**(values or {}), **named}.items()}
        self._mutate(self._p.set_body, [self.owner.id], merged)
        return self.owner.body

    def remove(self):
        self._mutate(self._p.remove_bodies, [self.owner.id])

    def bake(self, first: int, last: int, *, replace: bool = False):
        """Bake Physics to Transform Keys over ``first..last`` as a ``Job``."""
        return self.owner.document.nodes(self.owner).bake_physics(first, last, replace=replace)

    def unbake(self):
        self._mutate(self._p.unbake, [self.owner.id])
        return self.owner.body


class SoftBody(RigidBody):
    """A Soft Body (a body whose collision shape is ``soft_body``)."""


def body_tag(owner, data: dict) -> RigidBody:
    return (SoftBody if data.get("collision_shape") == "soft_body" else RigidBody)(owner, owner.id, data)


# Rope, FLIP Fluid and Granular tags (API-041): owner-keyed like bodies.
def _prefixed(values: dict, named: dict, prefix: str) -> dict:
    return {(k if "." in k else prefix + k): plain(v) for k, v in {**(values or {}), **named}.items()}


class Rope(Tag):
    """A Rope tag on an open Curve or Point Loom: ``enabled``, ``self_collision``, ``numbers`` (``rope.*``),
    ``pins`` (``points/<tag>`` or ``generated/<output>``), ``attachments`` and ``settings_link``."""

    @property
    def _p(self):
        return self._rpc.physics

    def _siblings(self) -> list:
        rope = self.owner.rope
        return [rope] if rope else []

    def set(self, values: dict | None = None, /, **named):
        """``rope.*`` settings in one step; short names get the ``rope.`` prefix (``diameter=6``)."""
        self._mutate(self._p.set_rope, [self.owner.id], _prefixed(values, named, "rope."))
        return self.owner.rope

    def use_stroke_thickness(self):
        """Use Current Stroke Thickness as the physical diameter."""
        self._mutate(self._p.rope_stroke_thickness, [self.owner.id])
        return self.owner.rope

    def create_endpoint_pins(self):
        """Create Rope Endpoint Pin Set (World pins at both ends)."""
        self._mutate(self._p.rope_endpoint_pins, [self.owner.id])
        return self.owner.rope

    def set_pins(self, *pins):
        """Replace the World pin sets: ``points/<id>`` / ``generated/<output>`` keys or Point Selection tags."""
        keys = [p if isinstance(p, str) else "points/" + p.id for p in pins]
        self._mutate(self._p.set_rope_pins, self.owner.id, keys)
        return self.owner.rope

    def attach(self, source, body, *, location=None, side: str = "both", each_member: bool = False):
        """Attach the Curve's Point Selection tag ``source`` to the Rigid Body ``body`` (pivot, or ``location``: its
        Point Selection tag or child Null); returns the new attachment record."""
        before = {a["id"] for a in self.attachments}
        self._mutate(self._p.attach_rope, self.owner.id, node_id(source), node_id(body),
                     location=None if location is None else node_id(location), side=side, each_member=each_member)
        rope = self.owner.rope
        return next(a for a in rope.attachments if a["id"] not in before)

    def detach(self, *attachments):
        ids = [a if isinstance(a, str) else a["id"] for a in attachments]
        self._mutate(self._p.detach_rope, self.owner.id, ids)
        return self.owner.rope

    def set_attachment_offset(self, attachment, x: float, y: float):
        attachment = attachment if isinstance(attachment, str) else attachment["id"]
        self._mutate(self._p.set_rope_attachment_offset, self.owner.id, attachment, x, y)
        return self.owner.rope

    def remove(self):
        self._mutate(self._p.remove_ropes, [self.owner.id])


class Fluid(Tag):
    """A FLIP Fluid tag (``material`` liquid): ``enabled``, ``display``, ``record_data``, ``source``, ``numbers``
    (``fluid.*``). Its settings are properties of the owner, so ``set`` is the owner's generic property edit."""

    def _siblings(self) -> list:
        fluid = self.owner.fluid
        return [fluid] if fluid else []

    def set(self, values: dict | None = None, /, **named):
        """``fluid.*`` settings in one inspector edit; short names get the ``fluid.`` prefix (``cell_size=20``)."""
        self.owner.set(_prefixed(values, named, "fluid."))
        return self.owner.fluid

    def remove(self):
        self._mutate(self._rpc.physics.remove_fluids, [self.owner.id])


class Granular(Fluid):
    """A Granular tag (a fluid tag whose material is ``granular``)."""


def fluid_tag(owner, data: dict) -> Fluid:
    return (Granular if data.get("material") == "granular" else Fluid)(owner, owner.id, data)


# Audio FX (API-030): chains on audio-bearing clips, their effects, Field layers and Curve Probes.
class AudioFX(Tag):
    """An Audio FX tag (FX Chain) on a clip: ``name``, ``enabled``, shared ``definition``, ``linked`` clips and
    ``effects`` (``AudioEffect`` records in signal order)."""

    @property
    def _a(self):
        return self._rpc.audio

    def _siblings(self) -> list:
        return self.owner.audio_fx

    @property
    def effects(self) -> list:
        return [AudioEffect(self.owner, e, self) for e in self.data.get("effects") or ()]

    def add_effect(self, kind: str) -> "AudioEffect":
        """Append an effect (``doc.audio_catalog()`` kinds: gain, filter, eq, …); returns it."""
        receipt = self._mutate(self._a.add_effect, [self.id], kind)
        created = set(receipt.get("created") or ())
        chain = self.refresh()
        return next((e for e in chain.effects if e.id in created), chain.effects[-1])

    def rename(self, name: str):
        self._mutate(self._a.rename_chain, [self.id], name)
        return self.refresh()

    def set_enabled(self, enabled: bool):
        self._mutate(self._a.set, [self.id], "enabled", bool(enabled))
        return self.refresh()

    def make_unique(self):
        self._mutate(self._a.make_unique, [self.id])
        return self.refresh()

    def transfer(self, clip, *, before=None, copy: bool = False, linked: bool = False) -> "AudioFX":
        """Move (or copy; ``linked`` shares the definition) to ``clip`` before chain ``before`` (default last)."""
        receipt = self._mutate(self._a.transfer_chain, self.id, node_id(clip),
                               before=None if before is None else node_id(before), copy=copy, linked=linked)
        target = self.document.node(node_id(clip))
        created = (receipt.get("created") or [self.id])[0]
        return next(chain for chain in target.audio_fx if chain.id == created)

    def remove(self):
        self._mutate(self._a.remove_chains, [self.id])


class AudioEffect(Record):
    """One effect of a chain: ``id``, ``kind``, ``enabled``, ``values`` by member, ``keyed`` members and ``fields``
    (``AudioFieldLayer`` records via ``field_layers``)."""

    def __init__(self, node, data: dict, chain: AudioFX | None = None):
        super().__init__(node, data)
        self.chain = chain

    @property
    def _a(self):
        return self.node.session.rpc.document.audio

    def _mutate(self, operation, *args, **kwargs):
        return self.node.session.mutate(operation, *args, **kwargs)

    def _fresh(self, id: str | None = None, *, node=None) -> "AudioEffect":
        id = id or self.data["id"]
        node = self.node if node is None else node
        for chain in node.audio_fx:
            for effect in chain.effects:
                if effect.id == id:
                    return effect
        raise Refused("not_found", f"No audio effect {id} on {node!r}")

    @property
    def field_layers(self) -> list:
        return [AudioFieldLayer(self.node, layer) for layer in self.data.get("fields") or ()]

    def set(self, member: str, value):
        """One member (``catalog()`` members, ``mode`` by index or choice label, ``enabled``); keys per the
        inspector's rule."""
        self._mutate(self._a.set, [self.data["id"]], member, plain(value))
        return self._fresh()

    def set_enabled(self, enabled: bool):
        return self.set("enabled", bool(enabled))

    def remove(self):
        self._mutate(self._a.remove_effects, [self.data["id"]])

    def duplicate(self) -> "AudioEffect":
        receipt = self._mutate(self._a.duplicate_effects, [self.data["id"]])
        return self._fresh((receipt.get("created") or [self.data["id"]])[0])

    def move(self, direction: int):
        """Move Up (``-1``) / Move Down (``1``) in signal order."""
        self._mutate(self._a.move_effects, [self.data["id"]], direction)
        return self._fresh()

    def transfer(self, *, chain=None, before=None, copy: bool = False) -> "AudioEffect":
        receipt = self._mutate(self._a.transfer_effect, self.data["id"],
                               chain=None if chain is None else node_id(chain),
                               before=None if before is None else (before.id if isinstance(before, Record)
                                                                   else before), copy=copy)
        target = self.node.document.node(receipt["destination_owner"])
        return self._fresh((receipt.get("created") or [self.data["id"]])[0], node=target)

    def apply_preset(self, preset: str):
        """A Chorus / Flanger preset (``doc.audio_catalog()["chorus_presets"]``)."""
        self._mutate(self._a.apply_preset, [self.data["id"]], preset)
        return self._fresh()

    def add_field(self, parameter: str, field) -> "AudioFieldLayer":
        """Drive numeric ``parameter`` with Field ``field`` sampled along the clip's Curve Probe."""
        receipt = self._mutate(self._a.add_field, [self.data["id"]], parameter, node_id(field))
        created = set(receipt.get("created") or ())
        layers = self._fresh().field_layers
        return next((layer for layer in layers if layer.id in created), layers[-1])


class AudioFieldLayer(Record):
    """A Field layer driving an audio effect parameter (``strength``, ``probe_position``, ``enabled``, …)."""

    def set(self, member: str, value):
        self.node.session.mutate(self.node.session.rpc.document.audio.set, [self.data["id"]], member, plain(value))

    def remove(self):
        self.node.session.mutate(self.node.session.rpc.document.audio.remove_fields, [self.data["id"]])


class AudioProbe(Record):
    """A Curve Probe of a clip: ``curve``, ``beat_source``, ``values``, ``keyed``."""

    @property
    def _a(self):
        return self.node.session.rpc.document.audio

    def _mutate(self, operation, *args, **kwargs):
        self.node.session.mutate(operation, *args, **kwargs)
        return self

    def set(self, member: str, value):
        return self._mutate(self._a.set, [self.data["id"]], member, plain(value))

    def rename(self, name: str):
        return self._mutate(self._a.rename_probes, [self.data["id"]], name)

    def reorder(self, position: int):
        return self._mutate(self._a.reorder_probes, [self.data["id"]], position)

    def duplicate(self):
        return self._mutate(self._a.duplicate_probes, [self.data["id"]])

    def set_curve(self, curve):
        """Point at a single-contour curve (``None`` clears)."""
        return self._mutate(self._a.set_curve, [self.data["id"]], None if curve is None else node_id(curve))

    def set_beat_source(self, source):
        """Tempo timing's Beat Map: a Sound object or an audio clip (``None``: the probe's own clip)."""
        return self._mutate(self._a.set_beat_source, [self.data["id"]], None if source is None else node_id(source))

    def remove(self):
        self.node.session.mutate(self._a.remove_probes, [self.data["id"]])


# Rig Bindings (API-026).
class RigBinding(Record):
    """A Rig Binding: ``id``, ``artwork``, ``method``, ``influence``, ``bones`` (``bone``, ``influence``)."""

    @property
    def _r(self):
        return self.node.session.rpc.document.rigs

    def _mutate(self, operation, *args, **kwargs):
        self.node.session.mutate(operation, *args, **kwargs)
        for binding in self.node.document.node(self.data["artwork"]).rig_bindings:
            if binding.id == self.data["id"]:
                return binding
        return self

    def rebind(self):
        return self._mutate(self._r.rebind, [self.data["id"]])

    def set_method(self, method: str):
        """``curve_follow``, ``weighted`` or ``mesh``."""
        return self._mutate(self._r.set_method, [self.data["id"]], method)

    def reset_weights(self):
        return self._mutate(self._r.reset_weights, [self.data["id"]])

    def mirror_weights(self, direction: str = "left_to_right"):
        """Copy weights across the root Bone's vertical line: ``left_to_right`` or ``right_to_left``."""
        return self._mutate(self._r.mirror_weights, [self.data["id"]], direction)

    def set_bones(self, *bones):
        return self._mutate(self._r.set_bones, self.data["id"], [node_id(b) for b in bones])

    def set_influence(self, bone, value: float):
        """Bone Influence (0..1); keys at the playhead per the native rule."""
        return self._mutate(self._r.set_influence, [{"binding": self.data["id"], "bone": node_id(bone)}], value)


class TagOwner:
    """Tag, body, 3D, mask, binding and library behaviour shared by every ``Node``."""

    def _read_or_empty(self, operation, *args, **kwargs):
        try:
            return self.session.call(operation, *args, **kwargs)
        except Refused:
            return None  # This node cannot carry that tag family.

    @property
    def tags(self) -> list:
        """Every tag of this node as its class (constraints incl. IK/Track, physics body/Rope/fluid, node graphs,
        Audio FX)."""
        constraints = self.constraints
        materials = self.document.materials.describe(owners=[self.id])["tags"]
        return [*constraints, *(MaterialTag(self, tag["id"], tag) for tag in materials),
                *self._physics_tags(), *self.graphs, *self.audio_fx]

    # Constraints.
    @property
    def constraints(self) -> list:
        described = self._read_or_empty(self.session.rpc.document.constraints.describe, [self.id])
        tags = next((o["tags"] for o in (described or {}).get("owners", ()) if o["owner"] == self.id), [])
        return [constraint_tag(self, tag) for tag in tags]

    def add_constraint(self, kind: str, *targets) -> ConstraintTag:
        """Add a ``transform``, ``parent``, ``aim``, ``limit``, ``distance``, ``path_follow``, ``attach``,
        ``spring``, ``delay``, ``spring_chain`` or ``poses`` tag with ``targets`` in order; returns it."""
        return self.document.nodes(self).add_constraint(kind, *targets)[0]

    # Physics body, Rope and fluid tags (API-027, API-041).
    def _physics_tags(self, only: str | None = None) -> list:
        described = self._read_or_empty(self.session.rpc.document.physics.describe, [self.id]) or {}
        tags = []
        for key, make in (("bodies", body_tag), ("ropes", lambda o, d: Rope(o, o.id, d)), ("fluids", fluid_tag)):
            if only in (None, key):
                tags += [make(self, d) for d in described.get(key, ()) if d["owner"] == self.id]
        return tags

    @property
    def body(self) -> RigidBody | None:
        """The Rigid/Soft Body tag (``None`` without one)."""
        return next(iter(self._physics_tags("bodies")), None)

    @property
    def rope(self) -> Rope | None:
        """The Rope tag (``None`` without one)."""
        return next(iter(self._physics_tags("ropes")), None)

    @property
    def fluid(self) -> Fluid | None:
        """The FLIP Fluid or Granular tag (``None`` without one)."""
        return next(iter(self._physics_tags("fluids")), None)

    def add_rope(self) -> Rope:
        """Physics › Add Rope (open Curves, Point Looms)."""
        self.document.nodes(self).add_ropes()
        return self.rope

    def add_fluid(self, *, granular: bool = False) -> Fluid:
        """Physics › Add FLIP Fluid (``granular``: Add Granular)."""
        self.document.nodes(self).add_fluids(granular=granular)
        return self.fluid

    def add_rigid_body(self, *, static: bool = False) -> RigidBody:
        """Add Rigid Body (``static``: Make Static Collider)."""
        self.document.nodes(self).add_rigid_bodies(static=static)
        return self.body

    def add_soft_body(self) -> SoftBody:
        self.document.nodes(self).add_soft_bodies()
        return self.body

    # Node graph tags (API-020).
    @property
    def graphs(self) -> list:
        from .graph import Graph  # noqa: PLC0415
        described = self._read_or_empty(self.session.rpc.document.graphs.describe, [self.id])
        target = next((t for t in (described or {}).get("targets", ()) if t["id"] == self.id), None)
        return [Graph(self, g) for g in (target or {}).get("graphs", ())]

    def add_graph(self):
        """Attach the default graph (Vector2 -> Write Property on Position); returns it."""
        return self.document.nodes(self).add_graph()[0]

    def link_property(self, *properties) -> list:
        """Link Property on this node's addresses: one link ``Graph`` per address."""
        from .graph import Graph  # noqa: PLC0415
        addresses = [{"target": self.id, "property": self.address(p)} for p in properties]
        receipt = self.session.mutate(self.session.rpc.document.graphs.link, addresses)
        created = set(receipt.get("created") or ())
        return [g for g in self.graphs if g.id in created] or [Graph(self, {"owner": self.id, "graph": id, "id": id})
                                                                 for id in receipt.get("created") or ()]

    def link_data(self, source, *properties, column: str | None = None, row: float = 0, row_by: str = "index",
                  key_column: str | None = None, key: str | None = None, path: str | None = None,
                  interpolate: bool = False, remap: bool = False, **settings) -> list:
        """Link to Data Source (DATA-001): each property reads one cell of ``source`` (a ``DataSource``, ID or
        name) in ``column``, at Row Index ``row`` or by ``key`` in ``key_column``;
        ``row_by="path"`` reads the single value at ``path`` of a JSON source instead. One link ``Graph`` each.
        ``rows="per_clone"`` (Fixed Row off, DATA-002b) adds a Data Source Field instead, so each clone reads its
        own row; it returns no Graph."""
        from .graph import Graph  # noqa: PLC0415
        source = getattr(source, "id", source)
        addresses = [{"target": self.id, "property": self.address(p)} for p in properties]
        receipt = self.session.mutate(self.session.rpc.document.graphs.link_data, addresses, source, column=column,
                                      row=row, row_by=row_by, key_column=key_column, key=key, path=path,
                                      interpolate=interpolate, remap=remap, **settings)
        created = set(receipt.get("created") or ())
        return [g for g in self.graphs if g.id in created] or [Graph(self, {"owner": self.id, "graph": id, "id": id})
                                                                 for id in receipt.get("created") or ()]

    def apply_graph_preset(self, preset: str, *properties, component_only: bool = False):
        """A Node FX preset on Number/Vec2D addresses of this node."""
        addresses = [{"target": self.id, "property": self.address(p)} for p in properties]
        self.session.mutate(self.session.rpc.document.graphs.apply_preset, addresses, preset,
                            component_only=component_only)
        return self.graphs

    # 3D (API-025).
    @property
    def spatial_info(self) -> Record | None:
        """``roles``, ``spatial``, ``local`` pose, ``artboard_origin`` and camera/light/catcher/3D Layer/solid
        summaries (``None`` when the node is not spatial)."""
        described = self._read_or_empty(self.session.rpc.document.scene.describe, [self.id])
        item = next((i for i in (described or {}).get("items", ()) if i["id"] == self.id), None)
        return None if item is None else Record(self, item)

    def make_3d(self):
        self.document.nodes(self).make_3d()
        return self

    def remove_3d(self):
        self.document.nodes(self).remove_3d()
        return self

    def move_3d(self, x: float = 0.0, y: float = 0.0, z: float = 0.0):
        """Move by artboard-space pixels (a z move needs the 3D switch on)."""
        self.document.nodes(self).move_3d(x, y, z)
        return self

    def rotate_3d(self, degrees: float, axis=(0.0, 0.0, 1.0), *, pivot=None):
        """Rotate by ``degrees`` about an artboard-space axis through ``pivot`` (default: this node's origin)."""
        self.document.nodes(self).rotate_3d(degrees, axis, pivot=pivot)
        return self

    def scale_3d(self, x: float = 1.0, y: float = 1.0, z: float = 1.0, *, pivot=None):
        """Scale by positive factors along the artboard axes about ``pivot`` (default: this node's origin)."""
        self.document.nodes(self).scale_3d(x, y, z, pivot=pivot)
        return self

    # Masks (API-021).
    def create_mask(self):
        """Create Mask with this node as the source: an Alpha Mask sibling below it; returns the Mask."""
        return self.document.nodes(self).create_masks()[0]

    def add_mask(self, *, component: str | None = None):
        """Add an unassigned Mask (or one on a Styles ``component``); returns it."""
        return self.document.nodes(self).add_masks(component=component)[0]

    # Rig Bindings (API-026).
    @property
    def rig_bindings(self) -> list:
        """Rig Bindings bound under this artwork (``RigBinding`` records)."""
        described = self._read_or_empty(self.session.rpc.document.rigs.describe, [self.id])
        return [RigBinding(self, b) for b in (described or {}).get("bindings", ())]

    def bind_to_bones(self, *bones, method: str | None = None, hierarchy: bool = False) -> list:
        return self.document.nodes(self).bind_to_bones(*bones, method=method, hierarchy=hierarchy)

    # Audio FX (only audio-bearing clips carry chains).
    @property
    def audio_fx(self) -> list:
        return []

    # Library (API-019).
    def save_to_library(self, name: str, **organization):
        """Save this node as an editable native asset; returns the ``Asset``."""
        return self.document.nodes(self).save_to_library(name, **organization)

    def set_fill_reference(self, value: bool = True):
        """Mark (or clear) as Fill Reference line art (tool targeting state, not animated)."""
        self.document.nodes(self).set_fill_reference(value)
        return self


__all__ = ["AudioEffect", "AudioFX", "AudioFieldLayer", "AudioProbe", "ConstraintTag", "IKChain", "LandmarkTag", "PosesTag", "RigBinding",
           "RigidBody", "Rope", "Fluid", "Granular", "SoftBody", "Tag", "TagOwner", "TrackTag", "body_tag",
           "constraint_tag", "fluid_tag", "plain"]
