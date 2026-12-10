"""Bones, Setup Mode and poses through the desktop's own rig commands (API-042).

Setup Mode, Mirror Bones, Mirror Posing and the Mirror Bones settings are the desktop's session state, not document
state: every edit names them (``setup``, ``mirror_bones``, ``mirror_posing``, ``mirror_settings``) and the desktop's own
state is restored afterwards. Drawing, extruding and joint moves always run in Setup Mode, as the desktop's gestures do.
An edit with ``setup=False`` is refused (``setup_mode_on``) while the desktop itself is in Setup Mode.
"""
from .constraints import _Edits


def _flags(params, setup, mirror_bones, mirror_posing, mirror_settings):
    params.update(setup=setup, mirror_bones=mirror_bones, mirror_posing=mirror_posing)
    if mirror_settings is not None:
        params["mirror_settings"] = dict(mirror_settings)
    return params


def _points(points):
    return [{"x": float(p["x"]), "y": float(p["y"])} if isinstance(p, dict) else {"x": float(p[0]), "y": float(p[1])}
            for p in points]


class Bones(_Edits):
    """Bones through Objects › Rig › Bone, the Bone quick bar and Objects › Rig (API-042).

    Each edit is one desktop command and one undo step (``history``); refusals change nothing; the caller's selection
    never changes except that drawing selects the drawn Bone, as on the desktop. ``created`` lists new nodes in
    hierarchy order (mirrored partners included). Points are ``{x, y}`` (or ``(x, y)``) in ``space`` ``world`` (the
    canvas) or ``artboard`` (the Bone's artboard).
    """

    def __init__(self, connection):
        super().__init__(connection, "bone_edit")

    def describe(self, targets: list[str], *, space: str = "world"):
        """The Bones of each target and below it, in hierarchy order: ``id``, ``name``, ``parent``, ``parent_bone``,
        ``joined`` (base on the parent Bone's tip), ``artboard``, ``length``, ``stretch``, ``local`` and ``rest``
        ``{x, y, rotation}`` (parent space), ``base``/``tip`` (authored) and ``shown_base``/``shown_tip`` (displayed,
        posed) in ``space``, ``partner`` (live symmetry) and ``chains``; plus ``session`` (``setup_mode``,
        ``mirror_bones``, ``mirror_posing``, ``mirror_settings``). At most 512 Bones (``truncated``). Side-effect free."""
        return self.connection.call("bone_describe", {"targets": list(targets), "space": space})

    def _bone_edit(self, kind, params, expected, options, setup=False, mirror_bones=False, mirror_posing=False,
                   mirror_settings=None):
        return self._edit(kind, _flags(params, setup, mirror_bones, mirror_posing, mirror_settings), expected, options)

    def draw(self, tips, *, base=None, mode: str = "selection_aware", references: list[str] | None = None,
             primary: str | None = None, space: str = "world", mirror_bones: bool = False, mirror_settings=None,
             expected: dict | None = None, **options):
        """Objects › Rig › Bone and its drag: a Bone from ``base`` to the first tip, then one child Bone per further tip
        (a chain), inserted with API-006's ``mode``/``references``. A Bone made under a Bone starts at its tip (omit
        ``base``). ``mode="parent"`` (or selection-aware around artwork) wraps the references instead and takes no
        points. With ``mirror_bones`` a Bone off the mirror line gets a mirrored, paired partner."""
        params = {"mode": mode, "references": list(references or []), "space": space}
        if primary is not None:
            params["primary"] = primary
        if base is not None:
            params["base"] = _points([base])[0]
        if tips:
            params["tips"] = _points(tips)
        return self._bone_edit("draw", params, expected, options, mirror_bones=mirror_bones,
                               mirror_settings=mirror_settings)

    def extrude(self, bone: str, tips, *, at_base: bool = False, space: str = "world", mirror_bones: bool = False,
                mirror_settings=None, expected: dict | None = None, **options):
        """Alt-drag from a joint: a child Bone of ``bone`` from its tip (``at_base``: a branch from its base) to the
        first tip, then one more per tip."""
        params = {"bone": bone, "tips": _points(tips), "at_base": at_base, "space": space}
        return self._bone_edit("extrude", params, expected, options, mirror_bones=mirror_bones,
                               mirror_settings=mirror_settings)

    def move_joint(self, bone: str, joint: str, point, *, space: str = "world", mirror_bones: bool = False,
                   mirror_settings=None, expected: dict | None = None, **options):
        """Setup Mode joint placement: ``joint`` ``tip`` turns and sizes the Bone (Bones joined there stay joined),
        ``base`` (a base not joined on a parent's tip) keeps the tip. The rest follows; the opposite side follows only
        with ``mirror_bones``."""
        params = {"bone": bone, "joint": joint, "point": _points([point])[0], "space": space}
        return self._bone_edit("move_joint", params, expected, options, mirror_bones=mirror_bones,
                               mirror_settings=mirror_settings)

    def set(self, values: list[dict], *, setup: bool = False, mirror_bones: bool = False, mirror_posing: bool = False,
            mirror_settings=None, expected: dict | None = None, **options):
        """Bone values ``[{bone, property, value}]`` (``transform.rotation``, ``transform.position.x``, ``bone.length``,
        ``bone.stretch`` …) through the inspector's command. ``setup``: rest editing (never keys, the rest follows,
        children keep their placement; the other side follows with ``mirror_bones``). Otherwise posing (keys where the
        track is enabled or Auto Key is on; ``mirror_posing`` mirrors paired transforms)."""
        return self._bone_edit("set", {"values": [dict(v) for v in values]}, expected, options, setup, mirror_bones,
                               mirror_posing, mirror_settings)

    def divide(self, bones: list[str], *, setup: bool = False, mirror_bones: bool = False,
                  mirror_posing: bool = False, mirror_settings=None, expected: dict | None = None, **options):
        """Divide: each Bone becomes two halves (with ``mirror_bones`` the partners too)."""
        return self._bone_edit("divide", {"bones": list(bones)}, expected, options, setup, mirror_bones,
                               mirror_posing, mirror_settings)

    def dissolve(self, bones: list[str], *, setup: bool = False, mirror_bones: bool = False,
                    mirror_posing: bool = False, mirror_settings=None, expected: dict | None = None, **options):
        """Dissolve: each Bone goes and its children move up (with ``mirror_bones`` the partners too)."""
        return self._bone_edit("dissolve", {"bones": list(bones)}, expected, options, setup, mirror_bones,
                               mirror_posing, mirror_settings)

    def reverse(self, bones: list[str], *, setup: bool = False, mirror_bones: bool = False,
                   mirror_posing: bool = False, mirror_settings=None, expected: dict | None = None, **options):
        """Reverse: the (deepest) Bone becomes the rig's root, reversing the chain above it."""
        return self._bone_edit("reverse", {"bones": list(bones)}, expected, options, setup, mirror_bones,
                               mirror_posing, mirror_settings)

    def capture_rest(self, bones: list[str], *, setup: bool = False, mirror_bones: bool = False,
                        mirror_posing: bool = False, mirror_settings=None, expected: dict | None = None, **options):
        """Capture Rest: the Bones' current FK pose becomes their rest."""
        return self._bone_edit("capture_rest", {"bones": list(bones)}, expected, options, setup, mirror_bones,
                               mirror_posing, mirror_settings)

    def reset_pose(self, bones: list[str], *, setup: bool = False, mirror_bones: bool = False,
                      mirror_posing: bool = False, mirror_settings=None, expected: dict | None = None, **options):
        """Reset Pose: the Bones return to rest (keys where animated or Auto Key is on)."""
        return self._bone_edit("reset_pose", {"bones": list(bones)}, expected, options, setup, mirror_bones,
                               mirror_posing, mirror_settings)

    def mirror(self, bones: list[str], *, hierarchy: bool = False, setup: bool = False, mirror_bones: bool = False,
               mirror_posing: bool = False, mirror_settings=None, expected: dict | None = None, **options):
        """Mirror (``hierarchy``: Mirror Hierarchy): a paired partner across the mirror line for each Bone off it; a
        Bone with a partner updates it."""
        return self._bone_edit("mirror", {"bones": list(bones), "hierarchy": hierarchy}, expected, options, setup,
                               mirror_bones, mirror_posing, mirror_settings)

    def mirror_rig(self, targets: list[str], *, in_place: bool = False, setup: bool = False,
                   mirror_bones: bool = False, mirror_posing: bool = False, expected: dict | None = None, **options):
        """Objects › Rig › Mirror Rig (``in_place``: Mirror Rig in Place): a mirrored, paired copy of the rig parts."""
        return self._bone_edit("mirror_rig", {"targets": list(targets), "in_place": in_place}, expected, options, setup,
                               mirror_bones, mirror_posing)

    def make_symmetric(self, targets: list[str], *, setup: bool = False, mirror_bones: bool = False,
                       mirror_posing: bool = False, expected: dict | None = None, **options):
        """Make Symmetric: pairs the rig parts with their L/R partners by name and mirrors the first one's side."""
        return self._bone_edit("make_symmetric", {"targets": list(targets)}, expected, options, setup, mirror_bones,
                               mirror_posing)

    def break_symmetry(self, targets: list[str], *, setup: bool = False, mirror_bones: bool = False,
                       mirror_posing: bool = False, expected: dict | None = None, **options):
        """Break Symmetry: unpairs the targets and everything under them."""
        return self._bone_edit("break_symmetry", {"targets": list(targets)}, expected, options, setup, mirror_bones,
                               mirror_posing)

    def behavior(self, targets: list[str], behavior: str, *, setup: bool = False, expected: dict | None = None,
                 **options):
        """Rig › Presets › Stretch Character (``stretch``) or Soft Character (``soft``) on the rigs of the targets."""
        return self._bone_edit("behavior", {"targets": list(targets), "behavior": behavior}, expected, options, setup)

    def preset(self, preset: str, *, mode: str = "selection_aware", references: list[str] | None = None,
               primary: str | None = None, expected: dict | None = None, **options):
        """Rig › Presets: ``smooth_limb``, ``structured_limb``, ``tail``, ``hair_strand`` (fit and bind selected
        artwork; ``mode="child"`` of a Bone hangs from its tip), ``biped``, ``quadruped``, ``creature``, ``face``
        (templates). One undo step; Setup Mode stays as the desktop had it (bind fitted templates with ``rigs.bind``)."""
        params = {"preset": preset, "mode": mode, "references": list(references or [])}
        if primary is not None:
            params["primary"] = primary
        return self._bone_edit("preset", params, expected, options)


class Poses(_Edits):
    """Poses tags' poses through the Poses controls (API-042). Add the tag with
    ``document.constraints.add(owners, "poses")``; pose weights are keyable ``constraint_tag.<tag>.pose.<pose>.weight``
    members (``constraints.set_values``, ``timeline.set_keys``)."""

    def __init__(self, connection):
        super().__init__(connection, "pose_edit")

    def describe(self, targets: list[str]):
        """Poses tags of objects (or by tag ID): ``id``, ``owner``, ``name``, ``neutral_count`` and ``poses`` (``id``,
        ``name``, ``weight``, ``value_count``, the first 64 ``values`` ``{owner, property, value}``). Side-effect free."""
        return self.connection.call("pose_describe", {"targets": list(targets)})

    def _pose_edit(self, kind, tag, params, expected, options, setup, mirror_bones, mirror_posing):
        params["tag"] = tag
        return self._edit(kind, _flags(params, setup, mirror_bones, mirror_posing, None), expected, options)

    def capture(self, tag: str, name: str | None = None, *, setup: bool = False, mirror_bones: bool = False,
                mirror_posing: bool = False, expected: dict | None = None, **options):
        """Capture: the values that differ from Neutral become a new pose (``created``); the rig returns to Neutral."""
        params = {} if name is None else {"name": name}
        return self._pose_edit("capture", tag, params, expected, options, setup, mirror_bones, mirror_posing)

    def apply(self, tag: str, pose: str, amount: float = 1.0, *, setup: bool = False, mirror_bones: bool = False,
              mirror_posing: bool = False, expected: dict | None = None, **options):
        """Apply: adds ``amount`` (0..1) of the pose's change from Neutral to the rig's values (keys per the inspector
        rule; ``mirror_posing`` mirrors paired transforms)."""
        return self._pose_edit("apply", tag, {"pose": pose, "amount": amount}, expected, options, setup, mirror_bones,
                               mirror_posing)

    def update(self, tag: str, pose: str, *, setup: bool = False, mirror_bones: bool = False,
               mirror_posing: bool = False, expected: dict | None = None, **options):
        """Update: folds the rig's offsets from Neutral into the pose (its weight must be above 0), then returns the
        rig to Neutral."""
        return self._pose_edit("update", tag, {"pose": pose}, expected, options, setup, mirror_bones, mirror_posing)

    def reset_neutral(self, tag: str, *, setup: bool = False, mirror_bones: bool = False, mirror_posing: bool = False,
                      expected: dict | None = None, **options):
        """Return the rig to Neutral."""
        return self._pose_edit("reset_neutral", tag, {}, expected, options, setup, mirror_bones, mirror_posing)

    def set_neutral(self, tag: str, *, expected: dict | None = None, **options):
        """Recapture Neutral from the rig's current values (poses keep theirs)."""
        return self._pose_edit("set_neutral", tag, {}, expected, options, False, False, False)

    def duplicate(self, tag: str, pose: str, *, expected: dict | None = None, **options):
        """Duplicate the pose (``created``)."""
        return self._pose_edit("duplicate", tag, {"pose": pose}, expected, options, False, False, False)

    def mirror(self, tag: str, pose: str, *, expected: dict | None = None, **options):
        """Mirror Pose: a new pose for the other side; values move to their L/R partners by name (``created``)."""
        return self._pose_edit("mirror", tag, {"pose": pose}, expected, options, False, False, False)

    def add_slider(self, tag: str, pose: str, *, expected: dict | None = None, **options):
        """A Slider control driving the pose's weight through Link Property (``created``: the Slider)."""
        return self._pose_edit("add_slider", tag, {"pose": pose}, expected, options, False, False, False)

    def remove(self, tag: str, pose: str, *, expected: dict | None = None, **options):
        """Remove the pose."""
        return self._pose_edit("remove", tag, {"pose": pose}, expected, options, False, False, False)

    def rename(self, tag: str, pose: str, name: str, *, expected: dict | None = None, **options):
        return self._pose_edit("rename", tag, {"pose": pose, "name": name}, expected, options, False, False, False)

    def move(self, tag: str, pose: str, index: int, *, expected: dict | None = None, **options):
        return self._pose_edit("move", tag, {"pose": pose, "index": index}, expected, options, False, False, False)
