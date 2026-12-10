"""Constraint tags, IK chains, Rig Bindings and Point Selection tags through the desktop's own commands (API-026)."""


class _Edits:
    def __init__(self, connection, method):
        self.connection = connection
        self._method = method

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def _edit(self, kind, params, expected, options):
        params.update(kind=kind, expected=self._state(expected))
        return self.connection.mutate(self._method, params, **options)


class Constraints(_Edits):
    """Constraint tags of explicit objects (API-026).

    Tags are owner-keyed components with stable IDs; their target entries have their own IDs. Each edit is one
    desktop command and one undo step (``history``); refusals change nothing; the caller's selection never changes.
    Values use the inspector's rule (keys at the playhead where the track is enabled or Auto Key is on); explicit-frame
    keys on ``constraint_tag.<tag>.<member>`` addresses go through ``document.timeline``.
    """

    def __init__(self, connection):
        super().__init__(connection, "constraint_edit")

    def describe(self, owners: list[str]):
        """Each owner's ordered tags ``{id, name, kind, index, enabled, strength, space, channels, targets [{id, object,
        weight, offset, selection}], ik, values {member: base value}, diagnostic}`` (``diagnostic`` is the last
        published frame's state). Side-effect free."""
        return self.connection.call("constraint_describe", {"owners": list(owners)})

    def add(self, owners: list[str], kind: str, *, targets: list[str] | None = None, expected: dict | None = None,
            **options):
        """Add a ``transform``, ``parent``, ``aim``, ``limit``, ``distance``, ``path_follow``, ``attach``, ``spring``,
        ``delay``, ``spring_chain`` or ``poses`` (API-042) tag to each owner, assigning ``targets`` in order (offsets
        keep the owners in place). ``created`` lists the new tag IDs."""
        return self._edit("add", {"owners": list(owners), "constraint": kind, "targets": list(targets or [])},
                          expected, options)

    def remove(self, tags: list[str], *, expected: dict | None = None, **options):
        """Remove Constraint or Material tags through the shared tag Delete command."""
        return self._edit("remove", {"tags": list(tags)}, expected, options)

    def move(self, tag: str, index: int, *, expected: dict | None = None, **options):
        """Move a tag within its owner's stack (evaluated top to bottom)."""
        return self._edit("move", {"tag": tag, "index": index}, expected, options)

    def transfer(self, tag: str, destination: str, *, copy: bool = False, expected: dict | None = None, **options):
        """Move (or copy) a tag to the end of another object's stack."""
        return self._edit("transfer", {"tag": tag, "destination": destination, "copy": copy}, expected, options)

    def rename(self, tag: str, name: str, *, expected: dict | None = None, **options):
        """Rename a Constraint or Material tag."""
        return self._edit("rename", {"tag": tag, "name": name}, expected, options)

    def set_target(self, tag: str, entry: str, object: str | None, *, expected: dict | None = None, **options):
        """Retarget one entry (``None`` clears it), capturing offsets that hold the pose; weight and keys stay."""
        return self._edit("set_target", {"tag": tag, "entry": entry, "object": object}, expected, options)

    def add_target(self, tag: str, object: str, *, expected: dict | None = None, **options):
        return self._edit("add_target", {"tag": tag, "object": object}, expected, options)

    def remove_target(self, tag: str, entry: str, *, expected: dict | None = None, **options):
        return self._edit("remove_target", {"tag": tag, "entry": entry}, expected, options)

    def set_target_selection(self, tag: str, entry: str, selection: str | None, *, expected: dict | None = None,
                             **options):
        """Attach: pin an entry to a Point Selection tag of its target Curve (``None``: the nearest point)."""
        return self._edit("target_selection", {"tag": tag, "entry": entry, "selection": selection}, expected, options)

    def set_ik_target(self, tag: str, role: str, object: str | None, *, expected: dict | None = None, **options):
        """An IK Chain's ``end`` or ``bend`` target (``None`` clears)."""
        return self._edit("ik_target", {"tag": tag, "role": role, "object": object}, expected, options)

    def set_chain_end(self, tag: str, bone: str | None, *, expected: dict | None = None, **options):
        return self._edit("chain_end", {"tag": tag, "bone": bone}, expected, options)

    def switch(self, tags: list[str], on: bool, *, expected: dict | None = None, **options):
        """Switch Transform/Parent tags fully on or off without a jump (keys where tracks are active)."""
        return self._edit("switch", {"tags": list(tags), "on": bool(on)}, expected, options)

    def switch_target(self, tag: str, entry: str, *, expected: dict | None = None, **options):
        return self._edit("switch_target", {"tag": tag, "entry": entry}, expected, options)

    def switch_space(self, tag: str, entry: str | None, *, expected: dict | None = None, **options):
        """Parent space switching: follow ``entry``, or the owner's own parent with ``None``."""
        return self._edit("switch_space", {"tag": tag, "entry": entry}, expected, options)

    def set_offsets(self, tags: list[str], *, expected: dict | None = None, **options):
        return self._edit("set_offsets", {"tags": list(tags)}, expected, options)

    def reset_offsets(self, tags: list[str], *, expected: dict | None = None, **options):
        return self._edit("reset_offsets", {"tags": list(tags)}, expected, options)

    def set_values(self, edits: list[dict], *, expected: dict | None = None, **options):
        """``[{"tag", "member", "value"}]`` with members from ``describe`` (``enabled``, ``strength``,
        ``target.<entry>.weight``, kind settings …)."""
        return self._edit("values", {"edits": [dict(edit) for edit in edits]}, expected, options)


class Rigs(_Edits):
    """IK chains, FK/IK switching and Rig Bindings on explicit Bones and artwork (API-026)."""

    def __init__(self, connection):
        super().__init__(connection, "rig_edit")

    def describe(self, targets: list[str]):
        """Rig Bindings (the targets, or bound under target artwork) ``{id, artwork, method, influence, bones}`` and
        Bones ``{id, bone {length, stretch}, chains}``. Side-effect free."""
        return self.connection.call("rig_describe", {"targets": list(targets)})

    def add_ik(self, root: str, end: str, *, expected: dict | None = None, **options):
        """IK Chain from a root Bone to an end Bone below it; ``created`` is ``[tag, end_target]``."""
        return self._edit("add_ik", {"root": root, "end": end}, expected, options)

    def create_ik_target(self, tag: str, role: str = "end", *, expected: dict | None = None, **options):
        """A Null for the chain's ``end`` or ``bend`` target, placed so the pose holds."""
        return self._edit("ik_target", {"tag": tag, "role": role}, expected, options)

    def switch_ik(self, tags: list[str], mode: str, *, expected: dict | None = None, **options):
        """Switch IK Chain tags to ``ik`` or ``fk`` without a pop."""
        return self._edit("switch_ik", {"tags": list(tags), "mode": mode}, expected, options)

    def match(self, tags: list[str], direction: str, *, expected: dict | None = None, **options):
        """``fk_to_ik`` (Bones take the IK pose) or ``ik_to_fk`` (targets move to the FK tip)."""
        return self._edit("match", {"tags": list(tags), "direction": direction}, expected, options)

    def bind(self, artwork: list[str], bones: list[str], *, method: str | None = None, hierarchy: bool = False,
             expected: dict | None = None, **options):
        """Bind to Bones: ``curve_follow``, ``weighted`` or ``mesh`` (default: the desktop's choice)."""
        return self._edit("bind", {"artwork": list(artwork), "bones": list(bones), "method": method,
                                   "hierarchy": hierarchy}, expected, options)

    def rebind(self, bindings: list[str], *, expected: dict | None = None, **options):
        return self._edit("rebind", {"bindings": list(bindings)}, expected, options)

    def set_method(self, bindings: list[str], method: str, *, expected: dict | None = None, **options):
        return self._edit("method", {"bindings": list(bindings), "method": method}, expected, options)

    def reset_weights(self, bindings: list[str], *, expected: dict | None = None, **options):
        return self._edit("reset_weights", {"bindings": list(bindings)}, expected, options)

    def mirror_weights(self, bindings: list[str], direction: str = "left_to_right", *, expected: dict | None = None,
                       **options):
        """Copy weights across each binding's mirror line: ``left_to_right`` or ``right_to_left``, Bones onto partners."""
        return self._edit("mirror_weights", {"bindings": list(bindings), "direction": direction}, expected, options)

    def set_bones(self, binding: str, bones: list[str], *, expected: dict | None = None, **options):
        return self._edit("bones", {"binding": binding, "bones": list(bones)}, expected, options)

    def set_influence(self, pairs: list[dict], value: float, *, expected: dict | None = None, **options):
        """Bone Influence (0..1) of ``[{"binding", "bone"}]`` pairs; keys at the playhead per the native rule."""
        return self._edit("influence", {"pairs": [dict(pair) for pair in pairs], "value": value}, expected, options)


class PointTags(_Edits):
    """Point Selection tags of authored Curves from explicit anchor IDs (API-026)."""

    def __init__(self, connection):
        super().__init__(connection, "point_tag_edit")

    def describe(self, curves: list[str]):
        return self.connection.call("point_tag_describe", {"curves": list(curves)})

    def create(self, curve: str, anchors: list[str], *, name: str = "Point Selection", expected: dict | None = None,
               **options):
        return self._edit("create", {"curve": curve, "anchors": list(anchors), "name": name}, expected, options)

    def rename(self, curve: str, tag: str, name: str, *, expected: dict | None = None, **options):
        return self._edit("rename", {"curve": curve, "tag": tag, "name": name}, expected, options)

    def delete(self, curve: str, tag: str, *, expected: dict | None = None, **options):
        return self._edit("delete", {"curve": curve, "tag": tag}, expected, options)

    def edit_members(self, curve: str, tag: str, action: str, anchors: list[str] | None = None, *,
                     expected: dict | None = None, **options):
        """``replace``, ``add``, ``subtract``, ``toggle``, ``clear`` or ``invert`` membership."""
        return self._edit("members", {"curve": curve, "tag": tag, "action": action, "anchors": list(anchors or [])},
                          expected, options)
