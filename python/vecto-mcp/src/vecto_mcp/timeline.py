"""API-016 timeline, key and track tools, registered on the stdio server by ``register``."""
from typing import Literal


def register(server, attached, invoke, read, edit):
    def timeline():
        return attached().document.timeline

    @server.tool(annotations=read)
    def vecto_timeline_status() -> dict:
        """Playhead frame, playing, loop, auto_key, default_interpolation, scene and preview ranges (fps, start, end,
        shutter_angle), selected_keys, the latest published frame {frame, pending}, without waiting, and gpu_memory
        {waiting, free_bytes, pause_free_bytes, resume_free_bytes} (null until read): waiting means GPU memory is too
        full, so cache filling and 3D/particle rendering pause until free_bytes is back above resume_free_bytes."""
        return invoke(timeline().status)

    @server.tool(annotations=read)
    def vecto_timeline_tracks(targets: list[str], prefix: str | None = None) -> dict:
        """Tracks affecting up to 16 target objects per call (their own and their Style definitions'), optionally only addresses
        starting with prefix (e.g. "transform."): {id, owner, property, type, enabled, before, after, keys [{id,
        frame, value, interpolation, tangents, procedural}]}."""
        return invoke(timeline().tracks, targets, prefix=prefix)

    @server.tool(annotations=edit)
    def vecto_timeline_seek(frame: int, expected: dict, operation_id: str | None = None) -> dict:
        """Move the playhead to an integer frame inside the scene range (no undo step)."""
        return invoke(timeline().seek, frame, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_play(expected: dict, operation_id: str | None = None) -> dict:
        """Start playback (no undo step). The state's frame then moves: stop before other edits."""
        return invoke(timeline().play, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_stop(expected: dict, operation_id: str | None = None) -> dict:
        """Pause playback at the exact frame shown; the receipt's frame is where it stopped."""
        return invoke(timeline().stop, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_set_range(start: int, end: int, expected: dict, fps: float | None = None,
                                 shutter_angle: float | None = None, operation_id: str | None = None) -> dict:
        """Set the active artboard's scene range (and optionally fps/shutter angle); one undo step."""
        return invoke(timeline().set_range, start, end, fps=fps, shutter_angle=shutter_angle, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_set_auto_key(enabled: bool, expected: dict, operation_id: str | None = None) -> dict:
        """Turn Auto Key on or off (editor state, no undo step): edits then key at the playhead."""
        return invoke(timeline().set_auto_key, enabled, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_set_default_interpolation(interpolation: str, expected: dict,
                                                 operation_id: str | None = None) -> dict:
        """Default interpolation of new keys: step, linear or spline (editor state)."""
        return invoke(timeline().set_default_interpolation, interpolation, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_set_loop(enabled: bool, expected: dict, operation_id: str | None = None) -> dict:
        """Loop playback on or off (editor state)."""
        return invoke(timeline().set_loop, enabled, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_set_preview_range(enabled: bool, expected: dict, start: int | None = None,
                                         end: int | None = None, operation_id: str | None = None) -> dict:
        """Play only the preview range (optionally set inside the scene range); editor state."""
        return invoke(timeline().set_preview_range, enabled, start=start, end=end, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_set_render_range_to_preview(expected: dict, operation_id: str | None = None) -> dict:
        """Copy the preview range once into the active artboard's Start/End and active render setting (Custom frames, every
        frame); later preview edits do not follow. Undo through Render Settings history."""
        return invoke(timeline().set_render_range_to_preview, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_set_keys(keys: list[dict], expected: dict, operation_id: str | None = None) -> dict:
        """Insert or update keys [{owner, property, frame, value, interpolation?}] at explicit frames for any
        animatable address (owner: object, artboard or Style definition ID; e.g. transform.position.x,
        effect.<fx>.opacity on the Style definition). Values use the address type (numbers, Booleans, text,
        colour objects). drawing.show on a Drawing Layer takes one of its drawing IDs, or "" for Follow Timing
        (Step). The playhead and base values stay; one undo step; keys lists {track, key}."""
        return invoke(timeline().set_keys, keys, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_add_layer(root: str, expected: dict, name: str | None = None,
                                 operation_id: str | None = None) -> dict:
        """Add an Additive animation layer on an object for Position and Rotation on it and its descendants, over
        its base animation; the base keys never change. Returns layer. Add 'layer' to a set_keys entry to record
        through it: the value is the final result wanted, solved through the layers above and below. On Additive,
        a channel's first key also adds zero keys at the object's nearest Base keys, so the motion around it stays.
        On Additive, Scale multiplies instead of adding. Layers on an outer root compose first. List layers through vecto_timeline_describe."""
        return invoke(timeline().add_layer, root, name=name, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_edit_layer(layer: str | list[str], expected: dict, name: str | None = None,
                                  weight: float | None = None, enabled: bool | None = None, blend: str | None = None,
                                  mask: list[dict] | None = None, move: str | None = None, merge_down: bool = False,
                                  delete: bool = False, zero: bool = False,
                                  operation_id: str | None = None) -> dict:
        """Change a layer: rename; weight (0 to 1); enabled; blend 'additive' or 'override'; mask, a list of
        {owner, children, families} with families from position, rotation, scale (channels outside neither record
        nor play, their keys stay); move 'up' or 'down' among layers on its root; merge_down into the layer below
        or Base, keeping the result; zero (Additive only) at the playhead; or delete. One change per call; undoable.
        Weight, enabled, blend, zero and delete accept a list of layer IDs, edited in one step. Weight, enabled and
        blend key at the playhead when already keyed or Auto Key is on. On Additive, Scale multiplies what arrives
        by its sample over its reference."""
        many = layer if isinstance(layer, list) else None
        single = None if many is not None else layer
        if many is not None and (name is not None or mask is not None or move is not None or merge_down):
            raise ValueError("name, mask, move and merge_down take one layer")
        if merge_down:
            return invoke(timeline().merge_layer_down, single, expected=expected, operation_id=operation_id)
        if move is not None:
            return invoke(timeline().move_layer, single, move, expected=expected, operation_id=operation_id)
        if mask is not None:
            return invoke(timeline().set_layer_mask, single, mask, expected=expected, operation_id=operation_id)
        if blend is not None:
            return invoke(timeline().set_layer_blend, layer, blend, expected=expected, operation_id=operation_id)
        if zero:
            return invoke(timeline().zero_layer, layer, expected=expected, operation_id=operation_id)
        if delete:
            return invoke(timeline().delete_layer, layer, expected=expected, operation_id=operation_id)
        if name is not None:
            return invoke(timeline().rename_layer, layer, name, expected=expected, operation_id=operation_id)
        if weight is not None:
            return invoke(timeline().set_layer_weight, layer, weight, expected=expected, operation_id=operation_id)
        if enabled is not None:
            return invoke(timeline().set_layer_enabled, layer, enabled, expected=expected, operation_id=operation_id)
        raise ValueError("Name a change: name, weight, enabled, blend, mask, move, merge_down, zero or delete")

    @server.tool(annotations=edit)
    def vecto_timeline_create_clip(objects: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """Create Clip: move every key of these objects and everything inside them on Base (rig controls and Drawing
        Layer exposures included), or their Position, Rotation and Scale keys on the record layer, into one source
        placed as one clip that plays exactly as the keys did. A whole rig fits in one clip. Returns clips. List clips
        and sources (with their exposures under sheets) through vecto_timeline_describe."""
        return invoke(timeline().create_clip, objects, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_edit_clip(clip: str | list[str], expected: dict, name: str | None = None,
                                 move: float | None = None, stretch: float | None = None, start: float | None = None,
                                 end: float | None = None, cycle_length: float | None = None,
                                 repeat: bool | None = None, before: str | None = None, after: str | None = None,
                                 blend_in: float | None = None, blend_out: float | None = None,
                                 split_at: float | None = None, duplicate: bool = False,
                                 duplicate_offset: float | None = None, make_unique: bool = False,
                                 flatten: bool = False, delete: bool = False, open_source: bool = False,
                                 operation_id: str | None = None) -> dict:
        """Change a clip (scene frames): rename its source; retime with move, stretch, start/end (trim),
        cycle_length, repeat (sets before/after none), before/after 'inherit' or 'none'; blend_in/blend_out
        frames (keyed at the playhead when keyed or Auto Key is on; overlapping clips crossfade); split_at a frame;
        duplicate (after itself, or by duplicate_offset frames; shares the source); make_unique; flatten back to
        keys keeping the output; delete; or open_source so keys on its channels go into its source (close with
        vecto_timeline_close_clip_source). One change per call; undoable except open_source. A third clip
        overlapping one channel is refused. Lists of clips are edited in one step, except name and open_source."""
        many = clip if isinstance(clip, list) else None
        single = None if many is not None else clip
        if (name is not None or open_source) and single is None:
            raise ValueError("name and open_source take one clip")
        if open_source:
            return invoke(timeline().edit_clip_source, single, expected=expected, operation_id=operation_id)
        if name is not None:
            return invoke(timeline().rename_clip, single, name, expected=expected, operation_id=operation_id)
        if flatten:
            return invoke(timeline().flatten_clip, clip, expected=expected, operation_id=operation_id)
        if delete:
            return invoke(timeline().delete_clip, clip, expected=expected, operation_id=operation_id)
        if make_unique:
            return invoke(timeline().make_clip_unique, clip, expected=expected, operation_id=operation_id)
        if duplicate:
            return invoke(timeline().duplicate_clip, clip, offset=duplicate_offset, expected=expected,
                          operation_id=operation_id)
        if split_at is not None:
            return invoke(timeline().split_clip, clip, frame=split_at, expected=expected, operation_id=operation_id)
        if blend_in is not None or blend_out is not None:
            return invoke(timeline().edit_clip_timing, clip, blend_in=blend_in, blend_out=blend_out,
                          expected=expected, operation_id=operation_id)
        return invoke(timeline().edit_clip_timing, clip, move=move, stretch=stretch, start=start, end=end,
                      cycle_length=cycle_length, repeat=repeat, before=before, after=after, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_close_clip_source(expected: dict, operation_id: str | None = None) -> dict:
        """Go Back from an open clip source: keys go to Base or the record layer again. Editor state."""
        return invoke(timeline().edit_clip_source, None, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_place_clip(source: str, expected: dict, start: float | None = None, layer: str | None = None,
                                  operation_id: str | None = None) -> dict:
        """Place a clip source again on Base or a layer at a start frame (default the playhead), bound to the objects
        it was captured from; it shares the source. A source captured at another frame rate keeps its speed."""
        return invoke(timeline().place_clip, source, start=start, layer=layer, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=read)
    def vecto_timeline_preview_clip_binding(source: str, root: str, chosen: list[dict] | None = None) -> dict:
        """How a clip source would bind onto another character root (read-only): rows per animated object {slot,
        name, target, status matched/chosen/missing/ambiguous/shared/deleted, candidates}, unresolved channels,
        root_channels (absolute root Transform), ready and refusal. chosen: [{slot, target}] picks."""
        return invoke(timeline().preview_clip_binding, source, root, chosen=chosen)

    @server.tool(annotations=edit)
    def vecto_timeline_apply_clip(source: str, root: str, expected: dict, start: float | None = None,
                                  layer: str | None = None, chosen: list[dict] | None = None,
                                  root_motion: Literal["absolute", "in_place", "relative"] | None = None,
                                  retarget_map: str | None = None, operation_id: str | None = None) -> dict:
        """Apply Clip: play a clip source on a character root from a start frame (default the playhead), sharing the
        source; bound once by name/parent name with chosen [{slot, target}] picks, or through retarget_map (a
        Retarget Map ID from the source's character to root, see vecto_retarget_map_describe); refused whole while
        anything is unresolved. root_motion overrides the map's default (absolute without a map): absolute (where
        the source's root went), in_place (no horizontal travel), relative (the source's travel since the clip
        start, scaled, from where the target stands). Selection is unchanged."""
        return invoke(timeline().apply_clip, source, root, start=start, layer=layer, chosen=chosen,
                      root_motion=root_motion, retarget_map=retarget_map, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_set_clip_root_motion(clips: list[str], expected: dict,
                                            root_motion: Literal["absolute", "in_place", "relative"] | None = None,
                                            operation_id: str | None = None) -> dict:
        """Root Motion of the listed clips: absolute, in_place or relative; null takes the Retarget Map's default.
        One undo step."""
        return invoke(timeline().set_clip_root_motion, list(clips), root_motion, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=read)
    def vecto_timeline_actions(characters: list[str]) -> dict:
        """Actions of 1 to 16 character roots (clip sources assigned to a character root, e.g. idle, walk, attack):
        [{character, name, actions [{source, name, loop, fps, range_start, range_end, clips}]}], one entry per
        listed root that has Actions."""
        return {"characters": invoke(timeline().actions, characters)}

    @server.tool(annotations=edit)
    def vecto_timeline_edit_action(kind: Literal["assign", "set_loop", "rename", "create_from_range", "create_from_keys"],
                                   expected: dict,
                                   sources: list[str] | None = None, character: str | None = None,
                                   loop: bool | None = None, name: str | None = None, start: float | None = None,
                                   end: float | None = None, operation_id: str | None = None) -> dict:
        """Change Actions, one undo step each. assign: make the sources Actions of character (the root ID of a
        defined character; an object without Define Character is refused with invalid_target), or of none when
        character is null. set_loop: Loop of the sources (whether they play on repeat). rename: the one
        source gets name. create_from_range: New Action from Range, the keys of character (a defined character's
        root, as for assign) between start and end
        (scene frames) become a new Action (optional name) placed over that range, the keys cut without changing the
        motion; refused where a cut would change it (procedural motion or a colour blend across an edge,
        extrapolation other than Hold, a clip already playing there); optional loop sets its Loop.
        create_from_keys: New Action from Keys, the character's keyed frames (first to last key outside its
        Actions) become a new Action; with loop the last key frame repeats the first so the cycle ends just before
        it, without loop the Action includes it; loop defaults to whether every channel ends where it starts.
        Returns sources (the new Action) and clips. Assignment and Loop are metadata, never keyed."""
        options = {"expected": expected, "operation_id": operation_id}
        if kind == "create_from_range":
            if character is None or start is None or end is None:
                raise ValueError("create_from_range needs character, start and end")
            return invoke(timeline().new_action_from_range, character, start, end, name=name, loop=loop, **options)
        if kind == "create_from_keys":
            if character is None:
                raise ValueError("create_from_keys needs character")
            return invoke(timeline().new_action_from_keys, character, name=name, loop=loop, **options)
        if not sources:
            raise ValueError(f"{kind} needs sources")
        if kind == "assign":
            return invoke(timeline().assign_action, list(sources), character, **options)
        if kind == "set_loop":
            if loop is None:
                raise ValueError("set_loop needs loop")
            return invoke(timeline().set_action_loop, list(sources), loop, **options)
        if name is None or len(sources) != 1:
            raise ValueError("rename needs one source and a name")
        return invoke(timeline().rename_action, sources[0], name, **options)

    # Events of an Action (GAME-031).
    @server.tool(annotations=read)
    def vecto_timeline_action_events(source: str, owner: str) -> dict:
        """Events of an Action (a clip source ID): named moments a game receives when playback passes them (e.g. a
        footstep), ordered by frame: [{id, name, frame (source frames), integer, number, text}], at most 256.
        owner: an object the Action plays on, such as its character's root ID."""
        return {"events": invoke(timeline().events, source, owner)}

    @server.tool(annotations=edit)
    def vecto_timeline_edit_action_event(kind: Literal["add", "edit", "delete", "from_markers"], expected: dict,
                                         source: str | None = None, events: list[str] | None = None,
                                         clip: str | None = None, name: str | None = None,
                                         frame: float | None = None, integer: int | None = None,
                                         number: float | None = None, text: str | None = None,
                                         operation_id: str | None = None) -> dict:
        """Change the events of an Action, one undo step each. Events are time-located records, never keyed.
        add: a new event on source with name and frame (source frames, clamped into the Action's range) and
        optional integer, number, text; returns events [id]. edit: set the given fields on the listed events of
        source. delete: remove the listed events of source. from_markers: every ruler marker inside clip becomes an
        event of the clip's Action at the marker's source frame, named after the marker; the markers stay."""
        options = {"expected": expected, "operation_id": operation_id}
        if kind == "from_markers":
            if clip is None:
                raise ValueError("from_markers needs clip")
            return invoke(timeline().events_from_markers, clip, **options)
        if source is None:
            raise ValueError(f"{kind} needs source")
        if kind == "add":
            if name is None or frame is None:
                raise ValueError("add needs name and frame")
            return invoke(timeline().add_event, source, name, frame, integer=integer, number=number, text=text,
                          **options)
        if not events:
            raise ValueError(f"{kind} needs events")
        if kind == "delete":
            return invoke(timeline().delete_events, source, list(events), **options)
        return invoke(timeline().edit_events, source, list(events), name=name, frame=frame, integer=integer,
                      number=number, text=text, **options)

    @server.tool(annotations=edit)
    def vecto_timeline_set_record_layer(expected: dict, layer: str | None = None,
                                        operation_id: str | None = None) -> dict:
        """Select this layer as the key target, or return to Base with no layer. Position and Rotation edits inside
        its root key the layer whatever Auto Key says; edits to anything else are refused. Editor state, no undo step."""
        return invoke(timeline().set_record_layer, layer, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_set_solo_layer(expected: dict, layer: str | None = None,
                                      operation_id: str | None = None) -> dict:
        """Audition one layer over Base, or end Solo with no layer. Editor state, never saved or rendered."""
        return invoke(timeline().set_solo_layer, layer, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_delete_keys(keys: list[dict], expected: dict, operation_id: str | None = None) -> dict:
        """Delete keys [{track, key} or {track, frame}] (undoable)."""
        return invoke(timeline().delete_keys, keys, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_move_keys(keys: list[dict], frames: int, expected: dict, duplicate: bool = False,
                                 operation_id: str | None = None) -> dict:
        """Move (or duplicate) keys [{track, key} or {track, frame}] by whole frames."""
        return invoke(timeline().move_keys, keys, frames, duplicate=duplicate, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_set_interpolation(keys: list[dict], interpolation: str, expected: dict,
                                         operation_id: str | None = None) -> dict:
        """Set the outgoing interpolation (step, linear, spline) of keys [{track, key} or {track, frame}]."""
        return invoke(timeline().set_interpolation, keys, interpolation, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_set_tangents(keys: list[dict], mode: str, expected: dict, incoming: float | None = None,
                                    outgoing: float | None = None, incoming_weight: float | None = None,
                                    outgoing_weight: float | None = None, operation_id: str | None = None) -> dict:
        """Set the tangent mode (automatic, unified, broken) and optional slopes/weights of numeric keys."""
        return invoke(timeline().set_tangents, keys, mode, incoming=incoming, outgoing=outgoing,
                      incoming_weight=incoming_weight, outgoing_weight=outgoing_weight, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_retime_keys(keys: list[dict], expected: dict, scale: float = 1, offset: float = 0,
                                   pivot: float = 0, duplicate: bool = False, operation_id: str | None = None) -> dict:
        """Retime keys: frame = pivot + (frame - pivot) * scale + offset (scale > 0)."""
        return invoke(timeline().retime_keys, keys, scale=scale, offset=offset, pivot=pivot, duplicate=duplicate,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_enable_track(track: str, enabled: bool, expected: dict, operation_id: str | None = None) -> dict:
        """Enable or disable one track (a disabled track shows its base value)."""
        return invoke(timeline().set_track_enabled, track, enabled, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_delete_tracks(tracks: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """Delete whole tracks (undoable)."""
        return invoke(timeline().delete_tracks, tracks, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_edit_tracks(tracks: list[str], expected: dict, before: str | None = None,
                                   after: str | None = None, before_repetitions: int | None = None,
                                   after_repetitions: int | None = None, start: float | None = None,
                                   duration: float | None = None, offset: float | None = None,
                                   operation_id: str | None = None) -> dict:
        """Animation Track attributes: before/after extrapolation (hold, continue, repeat, offset_repeat,
        oscillate), repetitions (0 unlimited) and Start/Duration/Offset retiming of every key."""
        return invoke(timeline().edit_tracks, tracks, before=before, after=after, before_repetitions=before_repetitions,
                      after_repetitions=after_repetitions, start=start, duration=duration, offset=offset,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_timeline_paste(expected: dict, tracks: list[str] | None = None, keys: list[dict] | None = None,
                             to_tracks: list[str] | None = None, to_owners: list[str] | None = None,
                             operation_id: str | None = None) -> dict:
        """Copy whole tracks or keys and paste them onto to_tracks or to_owners (same addresses) in one undo
        step; key pastes land at the current frame. The desktop clipboards are untouched."""
        return invoke(timeline().paste, tracks=tracks, keys=keys, to_tracks=to_tracks, to_owners=to_owners,
                      expected=expected, operation_id=operation_id)
