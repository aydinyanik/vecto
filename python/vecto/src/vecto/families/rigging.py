"""Bones and IK (API-026, API-042), Motion Trackers (API-028) and 3D Layers / spatial objects (API-025)."""
from ..jobs import submit
from ..node import Node, Record, node_id
from ..tags import IKChain
from .generator import Group
from .character import CharacterRoot
from .tracking_solve import CameraSolveMethods


class Rig(Node):
    """Rig objects (Bones)."""

    family = "rig"

    @property
    def rig_info(self) -> Record:
        """``bone`` (length, stretch) and the IK ``chains`` through it."""
        described = self.session.call(self.session.rpc.document.rigs.describe, [self.id])["bones"]
        return Record(self, next(b for b in described if b["id"] == self.id))


def _bones(document, receipt) -> list:
    return [document.node(id) for id in receipt.get("created") or ()]


class Bone(CharacterRoot, Rig):
    """A Bone (API-026, API-042). Bone commands take the desktop's rig session state as keywords: ``setup`` (Setup
    Mode: rest editing, never keys), ``mirror_bones`` (Mirror Bones), ``mirror_posing`` (Mirror Posing) and
    ``mirror_settings`` (``{axis, center, naming}``); the desktop's own state is restored afterwards."""

    type_token = "bone"

    @property
    def _b(self):
        return self.session.rpc.document.bones

    @property
    def geometry(self) -> Record:
        """``base``/``tip`` (authored) and ``shown_base``/``shown_tip`` (posed) in world space, ``local`` and ``rest``
        ``{x, y, rotation}``, ``length``, ``stretch``, ``parent``, ``joined``, ``partner``, ``chains``."""
        described = self.session.call(self._b.describe, [self.id])["bones"]
        return Record(self, next(b for b in described if b["id"] == self.id))

    @property
    def partner(self) -> "Bone | None":
        """The live-symmetry partner (``None`` without one)."""
        partner = self.geometry.partner
        return None if partner is None else self.document.node(partner)

    @property
    def bones_below(self) -> list:
        """The Bones under this one, in hierarchy order."""
        described = self.session.call(self._b.describe, [self.id])["bones"]
        return [self.document.node(b["id"]) for b in described if b["id"] != self.id]

    def extrude(self, *tips, at_base: bool = False, space: str = "world", **flags) -> list:
        """Alt-drag from this Bone's tip (``at_base``: its base): one child Bone per tip, each continuing from the
        previous one; returns the new Bones (mirrored partners included with ``mirror_bones``)."""
        receipt = self.session.mutate(self._b.extrude, self.id, list(tips), at_base=at_base, space=space, **flags)
        return _bones(self.document, receipt)

    def move_joint(self, joint: str, point, *, space: str = "world", **flags) -> "Bone":
        """Setup Mode joint placement of this Bone's ``tip`` or ``base``."""
        self.session.mutate(self._b.move_joint, self.id, joint, point, space=space, **flags)
        return self

    def _set(self, values: dict, **flags) -> "Bone":
        names = {"rotation": "transform.rotation", "x": "transform.position.x", "y": "transform.position.y",
                 "length": "bone.length", "stretch": "bone.stretch"}
        edits = [{"bone": self.id, "property": names.get(k, k), "value": v} for k, v in values.items() if v is not None]
        if not edits:
            raise ValueError("Name at least one value")
        self.session.mutate(self._b.set, edits, **flags)
        return self

    def set_rest(self, *, rotation=None, length=None, x=None, y=None, mirror_bones: bool = False, **flags) -> "Bone":
        """Rest (Setup Mode) edit: never keys, the rest follows, children keep their placement."""
        return self._set({"rotation": rotation, "length": length, "x": x, "y": y}, setup=True,
                         mirror_bones=mirror_bones, **flags)

    def pose(self, *, rotation=None, stretch=None, x=None, y=None, mirror_posing: bool = False, **flags) -> "Bone":
        """Posing edit with the inspector's keying rule; ``mirror_posing`` mirrors it onto the partner."""
        return self._set({"rotation": rotation, "stretch": stretch, "x": x, "y": y}, mirror_posing=mirror_posing,
                         **flags)

    def divide(self, **flags) -> list:
        """Divide into two halves; returns the new Bones."""
        return self.document.nodes(self).divide_bones(**flags)

    def dissolve(self, **flags):
        self.document.nodes(self).dissolve_bones(**flags)

    def reverse(self, **flags) -> "Bone":
        """Make this Bone the rig's root, reversing the chain above it."""
        self.session.mutate(self._b.reverse, [self.id], **flags)
        return self

    def mirror(self, *, hierarchy: bool = False, **flags) -> list:
        """Mirror (Hierarchy): a paired partner across the mirror line, or update the existing partner."""
        return self.document.nodes(self).mirror_bones(hierarchy=hierarchy, **flags)

    def capture_rest(self, **flags) -> "Bone":
        self.document.nodes(self).capture_rest(**flags)
        return self

    def reset_pose(self, **flags) -> "Bone":
        self.document.nodes(self).reset_pose(**flags)
        return self

    def add_poses(self):
        """Objects › Rig › Add Poses: a Poses tag on this rig root; returns the ``PosesTag``."""
        return self.add_constraint("poses")

    def add_ik(self, end) -> IKChain:
        """An IK Chain from this root Bone to ``end`` below it; returns the chain tag (its end target Null is
        ``chain.ik["end_target"]``)."""
        receipt = self.session.mutate(self.session.rpc.document.rigs.add_ik, self.id, node_id(end))
        tag = receipt["created"][0]
        for owner in (self, self.document.node(node_id(end))):
            for chain in owner.constraints:
                if chain.id == tag:
                    return chain
        return IKChain(self, tag)


class TrackPoint(Record):
    """One point track of a Motion Tracker: ``id``, ``name``, ``kind``, ``enabled``, ``locked``, ``key_smooth``,
    ``pattern``/``search`` half extents, ``attach``, ``keys`` and ``coverage``."""

    @property
    def tracker(self) -> "MotionTracker":
        return self.node

    def samples(self, first: int, last: int) -> list:
        """Tracked source-pixel ``{frame, x, y}`` per timeline frame (≤ 240 frames)."""
        return self.node.samples(self, first, last)

    def set(self, **values):
        self.node.set_tracks([self], **values)
        return self.node.track_point(self.data["id"])

    def rename(self, name: str):
        self.node.rename_tracks([self], name)
        return self.node.track_point(self.data["id"])

    def remove(self):
        self.node.remove_tracks(self)


class SurfaceTrack(TrackPoint):
    """A surface (planar) track (API-045): four tracked corners; ``samples`` carry ``corners`` per frame."""

    def set_surface(self, *, model: str | None = None, region=None, exclusion=None):
        """``model`` (``translation``…``perspective``) and the tracking ``region``/``exclusion`` in surface UV."""
        self.node.set_surfaces([self], model=model, region=region, exclusion=exclusion)
        return self.node.track_point(self.data["id"])


def _track_ids(tracks) -> list:
    return [t.id if isinstance(t, Record) else t for t in tracks]


class MotionTracker(CameraSolveMethods, Node):
    """A Motion Tracker (child of its video footage): point and surface ``tracks`` in source pixels,
    ``track(first, last)`` runs as a ``Job``; ``camera_track()`` / ``solve_camera()`` solve the camera (API-045);
    ``dense_point_cloud()`` builds the Dense Point Cloud from that solve."""

    family = "tracker"
    type_token = "motion_tracker"

    @property
    def _t(self):
        return self.session.rpc.document.tracking

    @property
    def tracker_info(self) -> Record:
        """``footage``, ``source`` size, ``status``, ``algorithm``, ``solved``, ``tracks``."""
        return Record(self, self.session.call(self._t.describe, [self.id])["trackers"][0])

    @property
    def footage(self):
        return self.document.node(self.tracker_info.footage)

    @property
    def tracks(self) -> list:
        return [(SurfaceTrack if t.get("kind") == "surface" else TrackPoint)(self, t) for t in self.tracker_info.tracks]

    def track_point(self, id_or_name: str) -> TrackPoint:
        for track in self.tracks:
            if id_or_name in (track.id, track.name):
                return track
        raise KeyError(f"{self!r} has no track {id_or_name!r}")

    def samples(self, track, first: int, last: int) -> list:
        track = track.id if isinstance(track, Record) else track
        return self.session.call(self._t.samples, self.id, track, first, last)["frames"]

    def add_track(self, x: float, y: float, *, frame: int) -> TrackPoint:
        """A Tracking Point at source pixel ``(x, y)`` on the footage frame shown at timeline ``frame``."""
        receipt = self.session.mutate(self._t.add_track, self.id, x, y, frame=frame)
        return self.track_point(receipt["created"][0])

    def remove_tracks(self, *tracks):
        self.session.mutate(self._t.remove_tracks, self.id, _track_ids(tracks))
        return self

    def rename_tracks(self, tracks, name: str):
        """One track takes ``name``; several take ``name 1..N``."""
        self.session.mutate(self._t.rename_tracks, self.id, _track_ids(tracks), name)
        return self

    def set_tracks(self, tracks, **values):
        """``enabled``, ``locked``, ``key_smooth``, ``pattern_x|y``, ``search_x|y``, ``attach_x|y`` in one step."""
        self.session.mutate(self._t.set_tracks, self.id, _track_ids(tracks), values)
        return self

    def bind(self, tracks, *targets) -> list:
        """A Track tag on each target following ``tracks`` (holding its pose); returns the tags."""
        receipt = self.session.mutate(self._t.bind, self.id, _track_ids(tracks), [node_id(t) for t in targets])
        created = set(receipt.get("created") or ())
        return [tag for t in targets for tag in self.document.node(node_id(t)).constraints if tag.id in created]

    def create_nulls(self, *tracks) -> list:
        """One Null per track under the tracker with a Track tag; returns the Nulls."""
        receipt = self.session.mutate(self._t.create_nulls, self.id, _track_ids(tracks))
        return [self.document.node(id) for id in receipt.get("created") or ()]

    def stabilize(self, *tracks):
        """The footage gets (or extends) a Stabilize tag following ``tracks``."""
        self.session.mutate(self._t.stabilize, self.id, _track_ids(tracks))
        return self

    def track(self, first: int, last: int, *tracks):
        """Track Forward (``last >= first``) or Backward as a ``Job`` (default: every unlocked enabled track)."""
        return submit(self.session, self._t.track, self.id, first, last,
                      tracks=_track_ids(tracks) if tracks else None)


class Layer3D(Group):
    """A 3D Layer (API-025): its 3D objects, lights, cameras and environment."""

    type_token = "layer_3d"

    def set_environment_image(self, image):
        """A still image object of the document as the environment (``None`` clears)."""
        self.session.mutate(self.session.rpc.document.scene.set_environment_image, [self.id],
                            None if image is None else node_id(image))
        return self

    @property
    def export_info(self) -> Record:
        """File > Export 3D Layer: the Export tab's ``settings`` and the last export's ``status``, ``path``,
        ``message``, ``warnings`` and ``progress``. Change settings with ``layer_3d_export.*`` properties."""
        return Record(self, self.session.call(self.session.rpc.document.scene.export_describe, self.id)["layer"])

    def export_alembic(self, path: str, *, wait: bool = True, timeout: float = 3600):
        """File > Export 3D Layer to the absolute ``.abc`` ``path`` with the Export tab's settings."""
        return self.session.call(self.session.rpc.document.scene.export_alembic, self.id, path, wait=wait,
                                 timeout=timeout)


class RigCreation:
    """``Artboard`` creation of Bones (Objects › Rig › Bone and its drag) and rig presets (API-042)."""

    def draw_bone(self, *tips, base=None, under=None, space: str = "world", **flags) -> list:
        """A Bone from ``base`` to the first tip (a chain with more tips); ``under`` makes it a child of that node (of a
        Bone: starting at its tip, no ``base``). Returns the new Bones (partners included with ``mirror_bones``)."""
        self._require_active()
        mode, references = ("child", [node_id(under)]) if under is not None else ("normal", [])
        receipt = self.session.mutate(self.session.rpc.document.bones.draw, list(tips), base=base, mode=mode,
                                      references=references, space=space, **flags)
        return _bones(self.document, receipt)

    def wrap_in_bone(self, *artwork) -> "Bone":
        """A Bone around the artwork (the menu's Bone with artwork selected): cutout artwork it carries."""
        self._require_active()
        receipt = self.session.mutate(self.session.rpc.document.bones.draw, [], mode="parent",
                                      references=[node_id(a) for a in artwork])
        return self.document.node(receipt["created"][0])

    def create_rig_preset(self, preset: str, *references, mode: str | None = None) -> list:
        """Rig › Presets (``smooth_limb``, ``structured_limb``, ``tail``, ``hair_strand``, ``biped``, ``quadruped``,
        ``creature``, ``face``); returns the created nodes."""
        self._require_active()
        receipt = self.session.mutate(self.session.rpc.document.bones.preset, preset,
                                      mode=mode or ("selection_aware" if references else "normal"),
                                      references=[node_id(r) for r in references])
        return _bones(self.document, receipt)

    @property
    def bones(self) -> list:
        """Every Bone on this artboard, in hierarchy order."""
        children = [c.id for c in self.children]
        if not children:
            return []
        described = self.session.call(self.session.rpc.document.bones.describe, children)["bones"]
        return [self.document.node(b["id"]) for b in described]


class SceneCreation:
    """``Artboard`` creation of cameras, lights, shadow catchers and perspective objects, and its output camera."""

    def create_scene_object(self, kind: str, *references, mode: str | None = None) -> Node:
        """``camera``, ``area_light``, ``shadow_catcher``, ``perspective_grid``, ``perspective_plane`` or
        ``perspective_assembly`` (3D Layers: ``create(vecto.Layer3D)``)."""
        self._require_active()
        receipt = self.session.mutate(self.session.rpc.document.scene.create, kind,
                                      mode=mode or ("selection_aware" if references else "normal"),
                                      references=[node_id(r) for r in references])
        return self.document.node(receipt["created"][0])

    @property
    def output_camera(self):
        described = self.session.call(self.session.rpc.document.scene.describe, artboards=[self.id])["artboards"]
        camera = next(a for a in described if a["id"] == self.id)["output_camera"]
        return None if camera is None else self.document.node(camera)

    @output_camera.setter
    def output_camera(self, camera):
        self.set_output_camera(camera)

    def set_output_camera(self, camera):
        """Make ``camera`` this artboard's output camera (``None``: the implicit front camera)."""
        self.session.mutate(self.session.rpc.document.scene.set_output_camera,
                            None if camera is None else node_id(camera), artboard=self.id)
        return self

    def place_shadow_catchers(self, catchers, placement: str, *, around=None):
        """Place catchers on the ``under``/``behind``/``left``/``right``/``top`` face of the box around ``around``
        (default every 3D object of the artboard)."""
        self.session.mutate(self.session.rpc.document.scene.place_shadow_catchers, [node_id(c) for c in catchers],
                            placement, around=None if around is None else [node_id(a) for a in around])
        return self


__all__ = ["Bone", "Layer3D", "MotionTracker", "Rig", "RigCreation", "SceneCreation", "TrackPoint"]
