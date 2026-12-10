"""Physics forces and joints (API-027) and 3D GPU Particles (API-029). Rigid/Soft Body tags are ``vecto.tags``;
the world settings and Reset Simulation are ``Document`` methods; bodies and bakes on several nodes are ``NodeSet``
methods."""
from ..node import Node, Record, node_id
from ..tags import plain
from ..values import Color


def prefixed(values: dict, prefix: str) -> dict:
    """Short value names get ``prefix`` (``magnitude`` -> ``physics.force.magnitude``); dotted names stay."""
    return {(k if "." in k else prefix + k): plain(v) for k, v in values.items()}


class Physics(Node):
    """Physics forces and joints."""

    family = "physics"

    @property
    def _p(self):
        return self.session.rpc.document.physics

    def _describe(self, key: str) -> Record:
        return Record(self, self.session.call(self._p.describe, [self.id])[key][0])


class PhysicsForce(Physics):
    """A force (directional, acceleration, wind, drag, torque, turbulence, attractor, vortex, impulse)."""

    type_token = "physics_force"

    @property
    def force_info(self) -> Record:
        """``kind``, ``enabled``, ``all_bodies``, ``local_direction``, ``numbers``, ``targets``, ``exclusions``."""
        return self._describe("forces")

    @property
    def targets(self) -> list:
        return [self.document.node(t["owner"]) for t in self.force_info.targets]

    def set_values(self, values: dict | None = None, /, **named):
        """``physics.force.*`` values (numbers, ``kind`` token, ``all_bodies``, ``local_direction``) in one physics
        edit; short names get the ``physics.force.`` prefix (``set`` stays the generic property edit)."""
        self.session.mutate(self._p.set_force, [self.id], prefixed({**(values or {}), **named}, "physics.force."))
        return self

    def set_targets(self, *bodies):
        """Replace the targets (Rigid Bodies, 3D Particle Systems or Particle Groups; none clears)."""
        self.session.mutate(self._p.set_force_targets, self.id, [node_id(b) for b in bodies])
        return self


class PhysicsJoint(Physics):
    """A joint (hinge, distance, spring, tether, slider, weld, suspension, target_spring)."""

    type_token = "physics_joint"

    @property
    def joint_info(self) -> Record:
        """``kind``, ``enabled``, ``a``, ``b`` (``None`` = World), ``cloner`` and ``values``."""
        return self._describe("joints")

    def set_values(self, values: dict | None = None, /, **named):
        """``physics.motor.*``, ``physics.target.*``, ``physics.break.*`` and ``joint.*`` values (full names) in
        one physics edit (``set`` stays the generic property edit)."""
        self.session.mutate(self._p.set_joint, [self.id], {k: plain(v) for k, v in {**(values or {}), **named}.items()})
        return self


class PhysicsCreation:
    """``Artboard`` creation of forces and joints (the artboard must be active)."""

    def create_force(self, kind: str, *targets) -> PhysicsForce:
        """``directional``, ``acceleration``, ``wind``, … targeting ``targets`` (none: the kind's default)."""
        return self._create_physics("force." + kind.removeprefix("force."), targets)

    def create_joint(self, kind: str, *bodies) -> PhysicsJoint:
        """``hinge``, ``distance``, … between one body and World, two bodies in endpoint order, or one Cloner."""
        return self._create_physics("joint." + kind.removeprefix("joint."), bodies)

    def _create_physics(self, kind: str, references) -> Physics:
        self._require_active()
        receipt = self.session.mutate(self.session.rpc.document.physics.create, kind,
                                      mode="selection_aware" if references else "normal",
                                      references=[node_id(r) for r in references])
        return self.document.node(receipt["created"][0])


def _stop(stop) -> dict:
    if isinstance(stop, dict):
        return {k: ({"type": "color", "encoding": "srgb", "rgba": list(v.rgba)} if isinstance(v, Color) else v)
                for k, v in stop.items()}
    offset, color = stop[0], stop[1]
    rgba = list(color.rgba) if isinstance(color, Color) else list(color)
    item = {"offset": offset, "color": {"type": "color", "encoding": "srgb", "rgba": rgba}}
    if len(stop) > 2:
        item["id"] = stop[2]
    return item


def gradient_stops(stops) -> list:
    """Particle gradient stops from dicts or ``(offset, Color | rgba[, id])`` tuples."""
    return [_stop(s) for s in stops]


class Particles(Node):
    """3D GPU particle objects (Systems, Emitters, Groups, operators). Settings are generated attributes
    (``particles3d.*``); Color over Life and the life/trail curves have their own edits."""

    family = "particles"

    @property
    def particle_info(self) -> Record:
        """``role``, ``system``, ``depth``, ``values``, ``conditions``, ``sources``, ``avoid_objects``,
        ``surface_objects``, ``form_objects``, ``profiles``, ``gradient``, ``forces``, ``material`` and
        ``material_tag`` (the resolved Material and its tag, ``None`` without one)."""
        described = self.session.call(self.session.rpc.document.particles.describe, [self.id])["objects"]
        return Record(self, next(o for o in described if o["id"] == self.id))

    @property
    def system(self):
        system = self.particle_info.system
        return None if system is None else self.document.node(system)

    @property
    def material(self):
        """The Material this Emitter, Group or System shades its particles with: its own Material tag, else a
        parent's (Emitter, then Group, then System), or ``None``. Read-only; assign one with
        ``document.materials.add_tag([node.id], material)``."""
        material = self.particle_info.material
        return None if material is None else self.document.materials[material]

    def set_gradient(self, stops, *, trail: bool = False, replace_values: bool = False):
        """Color over Life (``trail``: Color along Trail): 2-256 stops ``(offset, Color[, id])`` or dicts (which may
        add ``interpolation`` and ``midpoint``); IDs keep a stop and its keys."""
        self.document.nodes(self).set_particle_gradient(stops, trail=trail, replace_values=replace_values)
        return self

    def set_avoid_objects(self, objects):
        """An Avoid's Objects list: the Solids and glTF models (nodes or IDs, at most 8) its particles avoid; an
        empty list clears it. ``particle_info.avoid_objects`` reads it."""
        self.document.nodes(self).set_particle_avoid_objects(objects)
        return self

    def set_surface_objects(self, objects):
        """A Follow Surface's Surfaces list: the Solids and glTF models (nodes or IDs, at most 8) its particles flow
        over; an empty list clears it. ``particle_info.surface_objects`` reads it."""
        self.document.nodes(self).set_particle_surface_objects(objects)
        return self

    def set_form_objects(self, objects):
        """A Form's Objects list: the Solids and glTF models (nodes or IDs, at most 8) its particles form beside the
        nested shapes; an empty list clears it. ``particle_info.form_objects`` reads it."""
        self.document.nodes(self).set_particle_form_objects(objects)
        return self

    def set_profile(self, profile: str, points: list, *, replace_values: bool = False):
        """``particle-size-life``/``particle-opacity-life`` (Emitters, Groups) or ``particle-trail-width``/
        ``particle-trail-opacity`` (Trails): points ``{"id"?, "position"?, "value"?, "in_handle"?, …}``."""
        self.document.nodes(self).set_particle_profile(profile, points, replace_values=replace_values)
        return self

    @property
    def cache_info(self) -> Record:
        """A System's disk cache: ``status``, ``use_cache``, ``frames``, ``first_frame``, ``last_frame``,
        ``disk_bytes``, ``max_particles``, ``path``, ``progress``, ``message``."""
        described = self.session.call(self.session.rpc.document.particles.cache_describe, [self.id])["systems"]
        return Record(self, described[0])

    def bake_cache(self, *, wait: bool = True, timeout: float = 3600):
        """Bake Cache for this System (the inspector's command): Use Cache turns on when it finishes."""
        return self.session.call(self.session.rpc.document.particles.bake_cache, [self.id], wait=wait, timeout=timeout)

    def export_alembic(self, path: str, *, wait: bool = True, timeout: float = 3600):
        """Export Alembic points of this System's baked particles to the absolute ``.abc`` ``path``."""
        return self.session.call(self.session.rpc.document.particles.export_alembic, self.id, path, wait=wait,
                                 timeout=timeout)

    def clear_cache(self):
        """Clear Cache: delete this System's cache file (not undoable)."""
        self.session.call(self.session.rpc.document.particles.clear_cache, [self.id])
        return self


__all__ = ["Particles", "Physics", "PhysicsCreation", "PhysicsForce", "PhysicsJoint", "gradient_stops", "prefixed"]
