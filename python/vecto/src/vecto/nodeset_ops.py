"""SDK-2b ``NodeSet`` operations: media, masks, Paint Layers, 3D, physics bodies, bakes, ropes and fluids,
constraints, node graphs, library saves, Rig Bindings, particle gradients/profiles, Audio FX chains and clip retiming.
Each method is ONE native multi-target command (one undo step) on the set's nodes."""
import os

from .jobs import submit
from .records import node_id


class SceneOps:
    """Mixed into ``NodeSet`` (``self.ids``, ``self.document``, ``_session``, ``_rpc``, ``_mutate``, ``_created``)."""

    # Media (API-018).
    def relink(self, path, *, wait: bool = True):
        """Point every node's source at ``path`` (Relink); returns the nodes (``wait=False``: the ``Job``)."""
        job = submit(self._session, self._rpc.media.relink, self.ids, os.fspath(path), adopt=lambda _: self.nodes)
        return job.wait() if wait else job

    def update_media(self, *, wait: bool = True):
        """Reread each node's source file (Update Image)."""
        job = submit(self._session, self._rpc.media.update, self.ids, adopt=lambda _: self.nodes)
        return job.wait() if wait else job

    def interpret_media(self, *, input_space: str | None = None, alpha: str | None = None,
                        pass_name: str | None = None, sequence_rate: float | None = None,
                        missing_frames: str | None = None, wait: bool = True):
        """Set the still images' Interpretation, Alpha and/or EXR render Pass (re-decodes their sources); returns
        the nodes."""
        job = submit(self._session, self._rpc.media.interpret, self.ids, input_space=input_space, alpha=alpha,
                     pass_name=pass_name, sequence_rate=sequence_rate, missing_frames=missing_frames,
                     adopt=lambda _: self.nodes)
        return job.wait() if wait else job

    def use_single_frame(self, *, wait: bool = True):
        """Single Frame: each image sequence, or sequence image of a group, becomes a still of the frame at the
        playhead. Returns the nodes."""
        job = submit(self._session, self._rpc.media.single_frame, self.ids, adopt=lambda _: self.nodes)
        return job.wait() if wait else job

    def use_single_pass(self, *, pass_name: str | None = None) -> list:
        """Beauty Pass Only: each Render Passes group becomes one image of its EXR's beauty pass (or
        ``pass_name``); returns the images."""
        return self._created(self._mutate(self._rpc.media.single_pass, pass_name=pass_name), "changed")

    def reset_native_size(self):
        self._mutate(self._rpc.media.reset_native_size)
        return self

    # Masks and Paint Layers (API-021).
    def create_masks(self) -> list:
        """Create Mask: one Alpha Mask per source node, the sibling below it; returns the Masks."""
        return self._created(self._mutate(self._rpc.masks.create))

    def add_masks(self, *, component: str | None = None) -> list:
        """An unassigned Mask on each node (or on a Styles ``component``); returns the Masks."""
        return self._created(self._mutate(self._rpc.masks.add, component=component))

    def clear_paint(self):
        self._mutate(self._rpc.paint.clear)
        return self

    def paint_settings(self, *, format: str | None = None, resampling: str | None = None,
                       density: float | None = None):
        self._mutate(self._rpc.paint.settings, format=format, resampling=resampling, density=density)
        return self

    def set_fill_reference(self, value: bool = True):
        self._mutate(self._rpc.paint.fill_reference, value)
        return self

    def expand_live_paint(self) -> list:
        """Expand Live Fill groups: their fills become paths (returned)."""
        return self._created(self._mutate(self._rpc.paint.expand_live_paint))

    def rasterize_images(self) -> list:
        """Rasterize Image on every image/video node in one undo step (API-037): each becomes a Paint Layer of its
        pixels under the same ID; returns the layers."""
        self._mutate(self._rpc.paint.rasterize_images)
        return [self.document.node(id) for id in self.ids]

    def trim(self, to: str = "artboard") -> dict:
        """Edit › Trim on these images and Paint Layers: clear pixels past their artboard or bleed edge at the
        current frame (``to`` is ``"artboard"`` or ``"bleed"``), in one undo step. Returns the receipt, whose
        ``trimmed`` and ``skipped`` list what changed and what was left, with a reason code."""
        return self._mutate(self._rpc.paint.trim, to=to)

    def apply_scale(self) -> list:
        """Edit › Apply Scale on every image/Paint Layer node in one undo step: each bakes its Transform scale into
        its pixels and returns to 100% (images become Paint Layers under the same ID); returns the nodes."""
        self._mutate(self._rpc.paint.apply_scale)
        return [self.document.node(id) for id in self.ids]

    def rasterize_objects(self, *, keep_source: bool = False) -> list:
        """Edit › Rasterize (``keep_source``: Rasterize Copy) in one undo step (API-043): each root's branch at the
        current frame, effects baked, becomes a new Paint Layer in its place (above it when kept); returns the
        layers."""
        return self._created(self._mutate(self._rpc.paint.rasterize, keep_source=keep_source))

    def merge_paint_layers(self):
        """Convert › Merge Paint Layers in one undo step: these 2-16 sibling Paint Layers, as they look at the
        current frame (compositing, Styles and FX baked; hidden layers dropped), become one Paint Layer in the top
        layer's slot; returns it."""
        return self._created(self._mutate(self._rpc.paint.merge_layers))[0]

    # 3D (API-025).
    def make_3d(self):
        """Make 3D: solid tags on filled objects (loose roots share one new 3D Layer)."""
        self._mutate(self._rpc.scene.make_3d)
        return self

    def remove_3d(self):
        self._mutate(self._rpc.scene.remove_3d)
        return self

    def move_3d(self, x: float = 0.0, y: float = 0.0, z: float = 0.0):
        """Move in 3D by artboard-space pixels (the 3D viewport's Move gesture)."""
        self._mutate(self._rpc.scene.move, {"x": x, "y": y, "z": z})
        return self

    def rotate_3d(self, degrees: float, axis=(0.0, 0.0, 1.0), *, pivot=None):
        """Rotate in 3D by ``degrees`` about an artboard-space ``axis`` (x, y, z) through ``pivot`` (default: the
        first node's origin), as the 3D viewport's rotation rings."""
        x, y, z = axis
        kwargs = {} if pivot is None else {"pivot": dict(zip("xyz", pivot))}
        self._mutate(self._rpc.scene.rotate, {"x": x, "y": y, "z": z}, degrees, **kwargs)
        return self

    def scale_3d(self, x: float = 1.0, y: float = 1.0, z: float = 1.0, *, pivot=None):
        """Scale in 3D by positive factors along the artboard axes about ``pivot`` (default: the first node's
        origin), as the 3D viewport's scale handles."""
        kwargs = {} if pivot is None else {"pivot": dict(zip("xyz", pivot))}
        self._mutate(self._rpc.scene.scale, {"x": x, "y": y, "z": z}, **kwargs)
        return self

    # Physics (API-027).
    def add_rigid_bodies(self, *, static: bool = False):
        self._mutate(self._rpc.physics.add_bodies, static=static)
        return self

    def add_soft_bodies(self):
        self._mutate(self._rpc.physics.add_soft_bodies)
        return self

    def remove_bodies(self):
        self._mutate(self._rpc.physics.remove_bodies)
        return self

    def set_body(self, values: dict | None = None, /, **named):
        """``physics.*`` body values on every node (short names get the ``physics.`` prefix)."""
        from .families.physics import prefixed  # noqa: PLC0415
        self._mutate(self._rpc.physics.set_body, prefixed({**(values or {}), **named}, "physics."))
        return self

    def bake_physics(self, first: int, last: int, *, replace: bool = False):
        """Bake Physics to Transform Keys over ``first..last`` as a ``Job``."""
        return submit(self._session, self._rpc.physics.bake, self.ids, first, last, replace=replace)

    def unbake_physics(self):
        self._mutate(self._rpc.physics.unbake)
        return self

    # Rope, FLIP Fluid and Granular tags (API-041).
    def add_ropes(self):
        """Physics › Add Rope on every node (open Curves, Point Looms)."""
        self._mutate(self._rpc.physics.add_ropes)
        return self

    def remove_ropes(self):
        self._mutate(self._rpc.physics.remove_ropes)
        return self

    def set_rope(self, values: dict | None = None, /, **named):
        """``rope.*`` values on every Rope (short names get the ``rope.`` prefix)."""
        from .families.physics import prefixed  # noqa: PLC0415
        self._mutate(self._rpc.physics.set_rope, prefixed({**(values or {}), **named}, "rope."))
        return self

    def add_fluids(self, *, granular: bool = False):
        """Physics › Add FLIP Fluid (``granular``: Add Granular) on every node."""
        self._mutate(self._rpc.physics.add_fluids, material="granular" if granular else "liquid")
        return self

    def remove_fluids(self):
        self._mutate(self._rpc.physics.remove_fluids)
        return self

    # Constraints, graphs, bindings (API-026, API-020).
    def add_constraint(self, kind: str, *targets) -> list:
        """One ``kind`` tag per node, ``targets`` assigned in order; returns the tags."""
        receipt = self._mutate(self._rpc.constraints.add, kind, targets=[node_id(t) for t in targets])
        created = set(receipt.get("created") or ())
        return [tag for node in self.nodes for tag in node.constraints if tag.id in created]

    def add_graph(self) -> list:
        """Attach the default node graph to each node; returns the ``Graph`` tags."""
        created = set(self._mutate(self._rpc.graphs.add).get("created") or ())
        return [graph for node in self.nodes for graph in node.graphs if graph.id in created]

    def bind_to_bones(self, *bones, method: str | None = None, hierarchy: bool = False) -> list:
        """Bind to Bones (``curve_follow``, ``weighted`` or ``mesh``); returns the ``RigBinding`` records."""
        receipt = self._mutate(self._rpc.rigs.bind, [node_id(b) for b in bones], method=method, hierarchy=hierarchy)
        created = set(receipt.get("created") or ())
        return [b for node in self.nodes for b in node.rig_bindings if b.id in created]

    def save_to_library(self, name: str, *, tags=(), categories=(), collection: str | None = None):
        """Save these hierarchy roots as one editable native asset; returns the ``Asset``."""
        return self.document.libraries.save(self.nodes, name, tags=tags, categories=categories, collection=collection)

    # Particles (API-029).
    def set_particle_gradient(self, stops, *, trail: bool = False, replace_values: bool = False):
        from .families.physics import gradient_stops  # noqa: PLC0415
        self._mutate(self._rpc.particles.set_gradient, gradient_stops(stops), trail=trail,
                     replace_values=replace_values)
        return self

    def set_particle_avoid_objects(self, objects):
        self._mutate(self._rpc.particles.set_avoid_objects, [getattr(o, "id", o) for o in objects])
        return self

    def set_particle_surface_objects(self, objects):
        self._mutate(self._rpc.particles.set_surface_objects, [getattr(o, "id", o) for o in objects])
        return self

    def set_particle_form_objects(self, objects):
        self._mutate(self._rpc.particles.set_form_objects, [getattr(o, "id", o) for o in objects])
        return self

    def set_particle_profile(self, profile: str, points: list, *, replace_values: bool = False):
        self._mutate(self._rpc.particles.set_profile, profile, [dict(p) for p in points],
                     replace_values=replace_values)
        return self

    # Clips and Audio FX (API-024, API-030).
    def set_retime_mode(self, mode: str):
        """``speed`` or ``remap`` on every clip."""
        self._mutate(self._rpc.editorial.set_retime_mode, mode)
        return self

    def add_audio_fx(self) -> list:
        """Add FX Chain to each clip; returns the ``AudioFX`` tags."""
        created = set(self._mutate(self._rpc.audio.add_chain).get("created") or ())
        return [chain for node in self.nodes for chain in node.audio_fx if chain.id in created]

    # Bones and rigs (API-042): ``setup``, ``mirror_bones``, ``mirror_posing`` are the desktop's rig session state.
    def divide_bones(self, **flags) -> list:
        """Divide every Bone (Bone quick bar); returns the new Bones."""
        return self._created(self._mutate(self._rpc.bones.divide, **flags))

    def dissolve_bones(self, **flags):
        """Dissolve every Bone; their children move up."""
        self._mutate(self._rpc.bones.dissolve, **flags)
        return self

    def mirror_bones(self, *, hierarchy: bool = False, **flags) -> list:
        """Mirror (Hierarchy): paired partners across the mirror line; returns the new Bones."""
        return self._created(self._mutate(self._rpc.bones.mirror, hierarchy=hierarchy, **flags))

    def capture_rest(self, **flags):
        """Capture Rest: the Bones' current FK pose becomes their rest."""
        self._mutate(self._rpc.bones.capture_rest, **flags)
        return self

    def reset_pose(self, **flags):
        """Reset Pose: the Bones return to rest (keys where animated or Auto Key is on)."""
        self._mutate(self._rpc.bones.reset_pose, **flags)
        return self

    def mirror_rig(self, *, in_place: bool = False, **flags) -> list:
        """Objects › Rig › Mirror Rig (in Place): a mirrored, paired copy; returns the new nodes."""
        return self._created(self._mutate(self._rpc.bones.mirror_rig, in_place=in_place, **flags))

    def make_symmetric(self, **flags):
        """Make Symmetric: pair with L/R partners by name; the first node's side is mirrored onto the other."""
        self._mutate(self._rpc.bones.make_symmetric, **flags)
        return self

    def break_symmetry(self, **flags):
        self._mutate(self._rpc.bones.break_symmetry, **flags)
        return self

    def rig_behavior(self, behavior: str, **flags):
        """Stretch Character (``stretch``) or Soft Character (``soft``) on the rigs of the nodes."""
        self._mutate(self._rpc.bones.behavior, behavior, **flags)
        return self


__all__ = ["SceneOps"]
