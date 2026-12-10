"""API-026 rig and constraint tools, registered on the stdio server by ``register``."""


def register(server, attached, invoke, read, edit):
    def constraints():
        return attached().document.constraints

    def rigs():
        return attached().document.rigs

    def point_tags():
        return attached().document.point_tags

    @server.tool(annotations=read)
    def vecto_constraint_describe(owners: list[str]) -> dict:
        """Constraint tags of explicit objects, in evaluation order: kind, enabled, strength, space, channels, targets
        {id, object, weight, offset}, IK targets, every authored member with its base value, last published
        diagnostic."""
        return invoke(constraints().describe, owners)

    @server.tool(annotations=edit)
    def vecto_constraint_add(owners: list[str], kind: str, expected: dict, targets: list[str] | None = None,
                             operation_id: str | None = None) -> dict:
        """Add a transform, parent, aim, limit, distance, path_follow, attach, spring, delay, spring_chain or poses tag
        to each owner, assigning the target objects (offsets hold the pose); one undo step; created = tag IDs."""
        return invoke(constraints().add, owners, kind, targets=targets, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_constraint_remove(tags: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """Remove Constraint or Material tags without deleting their owners; one undo step."""
        return invoke(constraints().remove, tags, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_constraint_move(tag: str, index: int, expected: dict, operation_id: str | None = None) -> dict:
        """Reorder a tag within its owner's stack (evaluated top to bottom)."""
        return invoke(constraints().move, tag, index, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_constraint_transfer(tag: str, destination: str, expected: dict, copy: bool = False,
                                  operation_id: str | None = None) -> dict:
        """Move or copy a tag to the end of another object's stack."""
        return invoke(constraints().transfer, tag, destination, copy=copy, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_constraint_rename(tag: str, name: str, expected: dict, operation_id: str | None = None) -> dict:
        """Rename a constraint tag."""
        return invoke(constraints().rename, tag, name, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_constraint_target(action: str, tag: str, expected: dict, entry: str | None = None,
                                object: str | None = None, role: str = "end", operation_id: str | None = None) -> dict:
        """Targets: action set (entry, object|null), add (object), remove (entry), selection (entry, object = Point
        Selection tag of the target Curve, Attach), ik (role end|bend, object|null) or chain_end (object = Bone)."""
        c = constraints()
        calls = {"set": lambda: invoke(c.set_target, tag, entry, object, expected=expected, operation_id=operation_id),
                 "add": lambda: invoke(c.add_target, tag, object, expected=expected, operation_id=operation_id),
                 "remove": lambda: invoke(c.remove_target, tag, entry, expected=expected, operation_id=operation_id),
                 "selection": lambda: invoke(c.set_target_selection, tag, entry, object, expected=expected,
                                             operation_id=operation_id),
                 "ik": lambda: invoke(c.set_ik_target, tag, role, object, expected=expected, operation_id=operation_id),
                 "chain_end": lambda: invoke(c.set_chain_end, tag, object, expected=expected,
                                             operation_id=operation_id)}
        if action not in calls:
            return {"status": "error", "error": {"code": "invalid_request", "message": "Unknown target action"}}
        return calls[action]()

    @server.tool(annotations=edit)
    def vecto_constraint_switch(mode: str, tags: list[str], expected: dict, entry: str | None = None,
                                operation_id: str | None = None) -> dict:
        """Switch without a jump: mode on|off (Transform/Parent tags), target (tags[0] to its entry) or space
        (Parent tags[0] to entry, null = the owner's own parent)."""
        c = constraints()
        if mode in ("on", "off"):
            return invoke(c.switch, tags, mode == "on", expected=expected, operation_id=operation_id)
        if mode == "target" and tags:
            return invoke(c.switch_target, tags[0], entry, expected=expected, operation_id=operation_id)
        if mode == "space" and tags:
            return invoke(c.switch_space, tags[0], entry, expected=expected, operation_id=operation_id)
        return {"status": "error", "error": {"code": "invalid_request", "message": "Unknown switch mode"}}

    @server.tool(annotations=edit)
    def vecto_constraint_offsets(action: str, tags: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """Offsets: set (capture so the owners hold their current pose) or reset."""
        c = constraints()
        call = c.set_offsets if action == "set" else c.reset_offsets if action == "reset" else None
        if call is None:
            return {"status": "error", "error": {"code": "invalid_request", "message": "Unknown offsets action"}}
        return invoke(call, tags, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_constraint_set_values(edits: list[dict], expected: dict, operation_id: str | None = None) -> dict:
        """Edit tag values [{tag, member, value}] (members from describe); keys at the playhead where the track is
        enabled or Auto Key is on, otherwise the base."""
        return invoke(constraints().set_values, edits, expected=expected, operation_id=operation_id)

    @server.tool(annotations=read)
    def vecto_rig_describe(targets: list[str]) -> dict:
        """Rig Bindings (targets or bound under target artwork: method, influence, Bones) and Bones (length, stretch,
        IK Chain tags)."""
        return invoke(rigs().describe, targets)

    @server.tool(annotations=edit)
    def vecto_rig_add_ik(root: str, end: str, expected: dict, operation_id: str | None = None) -> dict:
        """IK Chain from a root Bone to an end Bone below it, with an End Target Null; created = [tag, end_target]."""
        return invoke(rigs().add_ik, root, end, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_rig_create_ik_target(tag: str, expected: dict, role: str = "end", operation_id: str | None = None) -> dict:
        """Create the End or Bend Target Null of an IK Chain tag so the pose holds."""
        return invoke(rigs().create_ik_target, tag, role, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_rig_switch_ik(tags: list[str], mode: str, expected: dict, operation_id: str | None = None) -> dict:
        """Switch IK Chains to ik or fk without a pop."""
        return invoke(rigs().switch_ik, tags, mode, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_rig_match(tags: list[str], direction: str, expected: dict, operation_id: str | None = None) -> dict:
        """Match fk_to_ik (Bones take the IK pose) or ik_to_fk (targets move to the FK tip)."""
        return invoke(rigs().match, tags, direction, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_rig_bind(artwork: list[str], bones: list[str], expected: dict, method: str | None = None,
                       hierarchy: bool = False, operation_id: str | None = None) -> dict:
        """Bind artwork to Bones (curve_follow, weighted or mesh; default the desktop's choice)."""
        return invoke(rigs().bind, artwork, bones, method=method, hierarchy=hierarchy, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_rig_binding(action: str, bindings: list[str], expected: dict, method: str | None = None,
                          direction: str = "left_to_right", operation_id: str | None = None) -> dict:
        """Rig Binding commands: rebind, method (curve_follow|weighted|mesh), reset_weights or
        mirror_weights (direction left_to_right|right_to_left)."""
        r = rigs()
        if action == "rebind":
            return invoke(r.rebind, bindings, expected=expected, operation_id=operation_id)
        if action == "method":
            return invoke(r.set_method, bindings, method, expected=expected, operation_id=operation_id)
        if action == "reset_weights":
            return invoke(r.reset_weights, bindings, expected=expected, operation_id=operation_id)
        if action == "mirror_weights":
            return invoke(r.mirror_weights, bindings, direction, expected=expected, operation_id=operation_id)
        return {"status": "error", "error": {"code": "invalid_request", "message": "Unknown binding action"}}

    @server.tool(annotations=edit)
    def vecto_rig_set_bones(binding: str, bones: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """Replace the Bones a Rig Binding follows (recaptured at the displayed pose)."""
        return invoke(rigs().set_bones, binding, bones, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_rig_set_influence(pairs: list[dict], value: float, expected: dict,
                                operation_id: str | None = None) -> dict:
        """Bone Influence 0..1 of [{binding, bone}] pairs (keys at the playhead per the native rule)."""
        return invoke(rigs().set_influence, pairs, value, expected=expected, operation_id=operation_id)

    @server.tool(annotations=read)
    def vecto_point_tag_describe(curves: list[str]) -> dict:
        """Point Selection tags {id, name, members (anchor IDs)} of authored Curves."""
        return invoke(point_tags().describe, curves)

    @server.tool(annotations=edit)
    def vecto_point_tag_edit(action: str, curve: str, expected: dict, tag: str | None = None, name: str | None = None,
                             anchors: list[str] | None = None, membership: str = "replace",
                             operation_id: str | None = None) -> dict:
        """Point Selection tags: action create (anchors, name), rename (tag, name), delete (tag) or members (tag,
        membership replace|add|subtract|toggle|clear|invert, anchors)."""
        p = point_tags()
        if action == "create":
            return invoke(p.create, curve, anchors or [], name=name or "Point Selection", expected=expected,
                          operation_id=operation_id)
        if action == "rename":
            return invoke(p.rename, curve, tag, name, expected=expected, operation_id=operation_id)
        if action == "delete":
            return invoke(p.delete, curve, tag, expected=expected, operation_id=operation_id)
        if action == "members":
            return invoke(p.edit_members, curve, tag, membership, anchors, expected=expected,
                          operation_id=operation_id)
        return {"status": "error", "error": {"code": "invalid_request", "message": "Unknown point tag action"}}
