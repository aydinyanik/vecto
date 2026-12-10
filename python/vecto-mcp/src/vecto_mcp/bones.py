"""API-042 Bone, Setup Mode and pose tools, registered on the stdio server by ``register``.

Setup Mode, Mirror Bones and Mirror Posing are the desktop's session state: every edit names them (setup, mirror_bones,
mirror_posing) and the desktop's own state is restored afterwards.
"""
from typing import Literal

Point = dict  # {x, y}


def register(server, attached, invoke, read, edit):
    def bone_api():
        return attached().document.bones

    def poses():
        return attached().document.poses

    def libraries():
        return attached().document.libraries

    def characters():
        return attached().document.characters

    def retarget_maps():
        return attached().document.retarget_maps

    @server.tool(annotations=read)
    def vecto_character_describe(roots: list[str]) -> dict:
        """Character Definitions of up to 64 roots (retargeting): root_part, size {measure, chain, value}, chains
        {id, name, parts, contact, length} and problem; undefined lists roots
        without one; templates lists the document's character templates (an empty roots list returns only them).
        Definitions are rig setup, never animated."""
        return invoke(characters().describe, roots)

    @server.tool(annotations=read)
    def vecto_character_suggest(root: str, template: str | None = None) -> dict:
        """Suggest Chains for a character root with the installed synonym list: a whole definition whose chains
        carry their source (ik_chain, names, structure, placement). With template (a character template ID) the
        chains take the template's names, order and contact; template chains the rig lacks stay empty. Nothing is
        stored; pass it to vecto_character_edit (define or set) to keep it."""
        return invoke(characters().suggest, root, template)

    @server.tool(annotations=edit)
    def vecto_character_edit(action: Literal["define", "set", "remove"], root: str, expected: dict,
                             definition: dict | None = None, operation_id: str | None = None) -> dict:
        """Define Character (empty or the given definition), set (replace the whole definition: chains {id?, name,
        parts root-to-end, contact}, root_part, size {measure rest_height|chain, chain id or name}) or
        remove. Validated: a part in one chain only, each part inside the one before, unique names. One undo step."""
        api, options = characters(), {"expected": expected, "operation_id": operation_id}
        if action == "define":
            return invoke(api.define, root, definition, **options)
        if action == "set":
            return invoke(api.set, root, definition or {}, **options)
        return invoke(api.remove, root, **options)

    @server.tool(annotations=edit)
    def vecto_character_pose(action: Literal["set_from_current", "reset_rig", "use_rest"], root: str, expected: dict,
                             operation_id: str | None = None) -> dict:
        """The character's stored retarget pose (the pose that lines characters up for transfer): set_from_current
        (store the pose shown at this frame, IK included, where it differs from rest), reset_rig (put the rig back
        in the stored pose like Attributes edits; keys only where tracks are active or Auto Key is on) or use_rest
        (the rest pose becomes the retarget pose; the rig does not move). One undo step each."""
        api, options = characters(), {"expected": expected, "operation_id": operation_id}
        if action == "set_from_current":
            return invoke(api.capture_pose, root, **options)
        if action == "reset_rig":
            return invoke(api.apply_pose, root, **options)
        return invoke(api.clear_pose, root, **options)

    @server.tool(annotations=edit)
    def vecto_character_template(action: Literal["save", "rename", "remove", "add"], expected: dict,
                                 root: str | None = None, template: str | dict | None = None,
                                 name: str | None = None, operation_id: str | None = None) -> dict:
        """The document's character templates (chain names, order, contact, size measure and part hints without
        object IDs; vecto_character_describe lists them): save (root's definition as a template named name), rename
        (template ID, name), remove (template ID) or add (a whole template dict, e.g. from another document; it
        gets a new ID and a free name). The receipt's template is the stored ID. One undo step each."""
        api, options = characters(), {"expected": expected, "operation_id": operation_id}
        if action == "save":
            return invoke(api.save_template, root, name, **options)
        if action == "rename":
            return invoke(api.rename_template, template, name, **options)
        if action == "remove":
            return invoke(api.remove_template, template, **options)
        return invoke(api.add_template, template or {}, **options)

    @server.tool(annotations=read)
    def vecto_retarget_map_describe(maps: list[str] | None = None, source: str | None = None,
                                    target: str | None = None, clip_source: str | None = None,
                                    suggest: bool = False) -> dict:
        """Retarget Maps (how one defined character's motion plays on another; one per direction): up to 64, by
        map ID or every map filtered by source/target character roots. Each map {id, source, target, pairs
        [{source_chain, target_chain, transfer rotation|ik|off, translation none|scaled|absolute, ratio (chain
        length ratio override or null)}], skipped, skip_later, root_motion absolute|in_place|relative, facing
        same|opposite, size_ratio (override or null), measured_size_ratio} plus report: pairs with chain names,
        part links, by_fraction (part counts differ), measured_ratio, played ratio, ratio_override,
        held_ik_tags, driven_ik_tags and problem (why the pair cannot play); unpaired rows {kind
        chain|part|later, item, name, skipped}; target_only_chains; the played size_ratio; problem and refusal
        (why Apply and playback refuse). clip_source (an animation source ID) adds what that source moves
        outside the paired chains; suggest adds Suggest Pairs suggestions (nothing stored)."""
        return invoke(retarget_maps().describe, maps, source=source, target=target, clip_source=clip_source,
                      suggest=suggest)

    @server.tool(annotations=edit)
    def vecto_retarget_map_edit(action: Literal["create", "set", "remove", "reverse", "mirror"], expected: dict,
                                map: str | dict | None = None, source: str | None = None,
                                target: str | None = None, operation_id: str | None = None) -> dict:
        """Edit Retarget Maps: create (source to target character roots, both defined; no pairs), set (map is the
        whole map as describe returns it, pairs required, each chain paired once; a pair's transfer defaults to
        rotation, translation to scaled, ratio to null = measured, else a number above 0), remove (map ID; refused while
        a clip plays through it), reverse (Make Reverse Map: the other direction, pairs swapped) or mirror (adds
        the mirrored partner of every pair). The receipt's map is the created or edited ID. One undo step; every
        clip playing through the map changes at once."""
        api, options = retarget_maps(), {"expected": expected, "operation_id": operation_id}
        if action == "create":
            return invoke(api.create, source, target, **options)
        if action == "set":
            return invoke(api.set, map if isinstance(map, dict) else {}, **options)
        if action == "remove":
            return invoke(api.remove, map, **options)
        if action == "reverse":
            return invoke(api.reverse, map, **options)
        return invoke(api.mirror, map, **options)

    @server.tool(annotations=read)
    def vecto_bone_describe(targets: list[str], space: Literal["world", "artboard"] = "world") -> dict:
        """Bones of each target and below (hierarchy order): parent, joined, length, stretch, local/rest {x, y,
        rotation}, base/tip (authored) and shown_base/shown_tip (posed) in space, partner (live symmetry), IK chains;
        plus the desktop session (setup_mode, mirror_bones, mirror_posing, mirror_settings)."""
        return invoke(bone_api().describe, targets, space=space)

    @server.tool(annotations=edit)
    def vecto_bone_draw(expected: dict, tips: list[Point] | None = None, base: Point | None = None,
                        mode: Literal["normal", "child", "parent", "sibling", "selection_aware"] = "selection_aware",
                        references: list[str] | None = None, space: Literal["world", "artboard"] = "world",
                        mirror_bones: bool = False, mirror_settings: dict | None = None,
                        operation_id: str | None = None) -> dict:
        """Objects > Rig > Bone and its drag, in Setup Mode: a Bone from base to the first tip, one child Bone per
        further tip (a chain). Under a Bone (mode child) it starts at that Bone's tip: omit base. mode parent wraps
        the references (no points). mirror_bones adds paired partners across the mirror line. One undo step;
        created = new Bones."""
        return invoke(bone_api().draw, tips or [], base=base, mode=mode, references=references, space=space,
                      mirror_bones=mirror_bones, mirror_settings=mirror_settings, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_bone_extrude(bone: str, tips: list[Point], expected: dict, at_base: bool = False,
                           space: Literal["world", "artboard"] = "world", mirror_bones: bool = False,
                           mirror_settings: dict | None = None, operation_id: str | None = None) -> dict:
        """Alt-drag from a Bone's tip (at_base: its base): child Bones through the tips. One undo step."""
        return invoke(bone_api().extrude, bone, tips, at_base=at_base, space=space, mirror_bones=mirror_bones,
                      mirror_settings=mirror_settings, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_bone_move_joint(bone: str, joint: Literal["base", "tip"], point: Point, expected: dict,
                              space: Literal["world", "artboard"] = "world", mirror_bones: bool = False,
                              operation_id: str | None = None) -> dict:
        """Setup Mode joint placement (rest pose): the tip turns and sizes the Bone, a free base keeps the tip. The
        partner's joint follows only with mirror_bones. One undo step."""
        return invoke(bone_api().move_joint, bone, joint, point, space=space, mirror_bones=mirror_bones,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_bone_set(values: list[dict], expected: dict, setup: bool = False, mirror_bones: bool = False,
                       mirror_posing: bool = False, operation_id: str | None = None) -> dict:
        """Bone values [{bone, property, value}] (transform.rotation, transform.position.x/y, bone.length,
        bone.stretch...). setup: rest editing (no keys, rest follows, children stay; partner follows with
        mirror_bones). Otherwise posing (keys per the inspector rule; mirror_posing mirrors the partner)."""
        return invoke(bone_api().set, values, setup=setup, mirror_bones=mirror_bones, mirror_posing=mirror_posing,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_bone_command(command: Literal["divide", "dissolve", "reverse", "mirror", "mirror_hierarchy",
                                            "capture_rest", "reset_pose"],
                           bones: list[str], expected: dict, setup: bool = False, mirror_bones: bool = False,
                           mirror_posing: bool = False, operation_id: str | None = None) -> dict:
        """Bone quick bar / Objects > Rig commands on explicit Bones: Divide, Dissolve, Reverse (make root),
        Mirror / Mirror Hierarchy, Capture Rest, Reset Pose. With mirror_bones Divide/Dissolve take the partners
        along; otherwise the other side stays. One undo step; created = new Bones."""
        api = bone_api()
        flags = {"setup": setup, "mirror_bones": mirror_bones, "mirror_posing": mirror_posing, "expected": expected,
                 "operation_id": operation_id}
        if command in ("mirror", "mirror_hierarchy"):
            return invoke(api.mirror, bones, hierarchy=command == "mirror_hierarchy", **flags)
        return invoke(getattr(api, command), bones, **flags)

    @server.tool(annotations=edit)
    def vecto_rig_command(command: Literal["mirror_rig", "mirror_rig_in_place", "make_symmetric", "break_symmetry",
                                           "stretch_character", "soft_character"],
                          targets: list[str], expected: dict, setup: bool = False,
                          operation_id: str | None = None) -> dict:
        """Objects > Rig: Mirror Rig (in Place) copies the parts mirrored and paired; Make Symmetric pairs L/R parts
        by name and mirrors the first; Break Symmetry unpairs; Stretch/Soft Character presets. One undo step."""
        api = bone_api()
        options = {"setup": setup, "expected": expected, "operation_id": operation_id}
        if command.startswith("mirror_rig"):
            return invoke(api.mirror_rig, targets, in_place=command.endswith("in_place"), **options)
        if command.endswith("_character"):
            return invoke(api.behavior, targets, command.removesuffix("_character"), **options)
        return invoke(getattr(api, command), targets, **options)

    @server.tool(annotations=edit)
    def vecto_rig_preset(preset: Literal["smooth_limb", "structured_limb", "tail", "hair_strand", "biped", "quadruped",
                                         "creature", "face"],
                         expected: dict, mode: Literal["normal", "child", "sibling", "selection_aware"] = "normal",
                         references: list[str] | None = None, operation_id: str | None = None) -> dict:
        """Objects > Rig > Presets: limbs, tails and strands fit (and bind) the referenced artwork or hang from a
        referenced Bone (mode child); templates sit at the artboard centre. One undo step; created = new nodes."""
        return invoke(bone_api().preset, preset, mode=mode, references=references, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=read)
    def vecto_pose_describe(targets: list[str]) -> dict:
        """Poses tags of objects (or by tag ID): neutral_count and poses {id, name, weight, value_count, values}."""
        return invoke(poses().describe, targets)

    @server.tool(annotations=edit)
    def vecto_pose_edit(action: Literal["capture", "update", "apply", "reset_neutral", "set_neutral", "duplicate",
                                        "mirror", "add_slider", "rename", "remove", "move"],
                        tag: str, expected: dict, pose: str | None = None, name: str | None = None,
                        amount: float = 1.0, index: int | None = None, setup: bool = False,
                        mirror_bones: bool = False, mirror_posing: bool = False,
                        operation_id: str | None = None) -> dict:
        """Poses controls on a Poses tag (add one with vecto_constraint_add kind poses): capture (name), update,
        apply (amount 0..1), reset_neutral, set_neutral, duplicate, mirror (other side by L/R names), add_slider,
        rename (name), remove, move (index). Weights: constraint_tag.<tag>.pose.<pose>.weight. One undo step."""
        api, options = poses(), {"expected": expected, "operation_id": operation_id}
        flags = {"setup": setup, "mirror_bones": mirror_bones, "mirror_posing": mirror_posing}
        if action == "capture":
            return invoke(api.capture, tag, name, **flags, **options)
        if action == "apply":
            return invoke(api.apply, tag, pose, amount, **flags, **options)
        if action in ("update", "reset_neutral"):
            args = (tag, pose) if action == "update" else (tag,)
            return invoke(getattr(api, action), *args, **flags, **options)
        if action == "set_neutral":
            return invoke(api.set_neutral, tag, **options)
        if action == "rename":
            return invoke(api.rename, tag, pose, name, **options)
        if action == "move":
            return invoke(api.move, tag, pose, index, **options)
        return invoke(getattr(api, action), tag, pose, **options)

    @server.tool(annotations=edit)
    def vecto_library_save_pose(tag: str, pose: str, name: str, expected: dict, tags: list[str] | None = None,
                                categories: list[str] | None = None, collection: str | None = None,
                                operation_id: str | None = None) -> dict:
        """Save Pose to Library: one pose of a Poses tag as a pose asset (tag Pose, category Poses). Waits for the
        library job; the result names the asset."""
        return invoke(libraries().save_pose, tag, pose, name, tags=tags, categories=categories, collection=collection,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_library_apply_pose(asset: str, targets: list[str], expected: dict, mirrored: bool = False,
                                 amount: float = 1.0, setup: bool = False, mirror_bones: bool = False,
                                 mirror_posing: bool = False, operation_id: str | None = None) -> dict:
        """Apply Pose (Mirrored) of a pose asset to rig objects and their descendants, matched by name (L/R swapped
        when mirrored), as changes on their current values. Waits for the library job; one undo step."""
        return invoke(libraries().apply_pose, asset, targets, mirrored=mirrored, amount=amount, setup=setup,
                      mirror_bones=mirror_bones, mirror_posing=mirror_posing, expected=expected,
                      operation_id=operation_id)
