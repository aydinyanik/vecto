"""Timeline, keys and tracks through the desktop's own timeline commands (API-016)."""


def _keys(keys):
    """Key references ``{"track", "key"}`` or ``{"track", "frame"}`` from dicts or ``(track, key_or_frame)``."""
    result = []
    for item in keys:
        if isinstance(item, dict):
            result.append(dict(item))
        else:
            track, at = item
            result.append({"track": track, "frame": at} if isinstance(at, (int, float)) else {"track": track, "key": at})
    return result


def _layers(layer):
    """``{"layer": id}`` for one layer, ``{"layers": [...]}`` for several, edited in one undo step."""
    return {"layer": layer} if isinstance(layer, str) else {"layers": list(layer)}


def _clips(clip):
    """``{"clip": id}`` for one clip, ``{"clips": [...]}`` for several, edited in one undo step."""
    return {"clip": clip} if isinstance(clip, str) else {"clips": list(clip)}


def _set(params, **values):
    params.update({name: value for name, value in values.items() if value is not None})
    return params


class Timeline:
    """The playhead, timeline settings, tracks and keys (API-016).

    Keys are addressed by ``{"track", "key"}`` (IDs from ``tracks``) or ``{"track", "frame"}``. Document edits
    record at most one undo step; seek/play/stop, Auto Key, default interpolation, loop and preview range are
    editor session state without undo steps. Refusals change nothing; the object and key selection never change.
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def _edit(self, method, kind, params, expected, options):
        params.update(kind=kind, expected=self._state(expected))
        return self.connection.mutate(method, params, **options)

    def status(self):
        """``frame``, ``playing``, ``loop``, ``auto_key``, ``default_interpolation``, ``scene`` and ``preview``
        ranges (fps/start/end/shutter_angle), ``selected_keys``, the latest ``published`` frame (no waiting) and
        ``gpu_memory`` (null until a GPU budget is read): ``waiting`` is true while GPU memory is too full, so cache
        filling and 3D/particle rendering are paused until ``free_bytes`` is back above ``resume_free_bytes``."""
        return self.connection.call("timeline_status")

    def tracks(self, targets: list[str], *, prefix: str | None = None):
        """Tracks affecting the targets (their own and their Style definitions'), optionally only addresses
        starting with ``prefix``: ``id``, ``owner``, ``property``, ``type``, ``enabled``, extrapolation and
        ``keys`` (``id``, ``frame``, ``value``, ``interpolation``, ``tangents``, ``procedural``)."""
        params = {"targets": list(targets)}
        if prefix:
            params["prefix"] = prefix
        return self.connection.call("timeline_describe", params)

    # Transport: no undo step; guarded by the document, its history and the artboard, not the frame.
    def seek(self, frame: int, *, expected: dict | None = None, **options):
        """Move the playhead to an integer frame inside the scene range."""
        return self._edit("timeline_transport", "seek", {"frame": frame}, expected, options)

    def play(self, *, expected: dict | None = None, **options):
        return self._edit("timeline_transport", "play", {}, expected, options)

    def stop(self, *, expected: dict | None = None, **options):
        """Pause at the exact frame shown; the receipt's ``frame`` is where playback stopped."""
        return self._edit("timeline_transport", "stop", {}, expected, options)

    # Settings.
    def set_range(self, start: int, end: int, *, fps: float | None = None, shutter_angle: float | None = None,
                  expected: dict | None = None, **options):
        """The active artboard's scene range (and fps/shutter): one ``Edit Timeline`` undo step."""
        return self._edit("timeline_settings", "range", _set({"start": start, "end": end}, fps=fps,
                                                             shutter_angle=shutter_angle), expected, options)

    def set_auto_key(self, enabled: bool, *, expected: dict | None = None, **options):
        return self._edit("timeline_settings", "auto_key", {"enabled": enabled}, expected, options)

    def set_default_interpolation(self, interpolation: str, *, expected: dict | None = None, **options):
        """``step``, ``linear`` or ``spline`` for new keys."""
        return self._edit("timeline_settings", "interpolation", {"interpolation": interpolation}, expected, options)

    def set_loop(self, enabled: bool, *, expected: dict | None = None, **options):
        return self._edit("timeline_settings", "loop", {"enabled": enabled}, expected, options)

    def set_preview_range(self, enabled: bool, *, start: int | None = None, end: int | None = None,
                          expected: dict | None = None, **options):
        """Enable/disable playback of the preview range, optionally setting it inside the scene range."""
        return self._edit("timeline_settings", "preview", _set({"enabled": enabled}, start=start, end=end),
                          expected, options)

    def set_render_range_to_preview(self, *, expected: dict | None = None, **options):
        """Copy the preview range once into the artboard Start/End and the active render setting (Custom frames, every frame);
        later preview edits leave it alone. Render Settings undo, like Set Render Range to Preview Range."""
        return self._edit("timeline_settings", "render_range_from_preview", {}, expected, options)

    # Keys.
    def set_keys(self, keys: list[dict], *, expected: dict | None = None, **options):
        """Insert or update keys ``{owner, property, frame, value, interpolation?}`` at explicit frames, for any
        typed address the native key validation accepts (owner: object, artboard or Style definition;
        ``drawing.show`` takes one of the Drawing Layer's drawing IDs, or ``""`` for Follow Timing). Never
        moves the playhead or base intent; ``keys`` lists ``{track, key}`` per entry."""
        return self._edit("timeline_key_edit", "set", {"keys": [dict(key) for key in keys]}, expected, options)

    def delete_keys(self, keys, *, expected: dict | None = None, **options):
        return self._edit("timeline_key_edit", "delete", {"keys": _keys(keys)}, expected, options)

    def move_keys(self, keys, frames: int, *, duplicate: bool = False, expected: dict | None = None, **options):
        """Move (or duplicate) keys by whole frames; ``keys`` lists the resulting keys."""
        return self._edit("timeline_key_edit", "move", {"keys": _keys(keys), "frames": frames, "duplicate": duplicate},
                          expected, options)

    def set_interpolation(self, keys, interpolation: str, *, expected: dict | None = None, **options):
        """The outgoing interpolation of keys: ``step``, ``linear`` or ``spline``."""
        return self._edit("timeline_key_edit", "interpolation", {"keys": _keys(keys), "interpolation": interpolation},
                          expected, options)

    def set_tangents(self, keys, mode: str, *, incoming: float | None = None, outgoing: float | None = None,
                     incoming_weight: float | None = None, outgoing_weight: float | None = None,
                     expected: dict | None = None, **options):
        """Tangent ``mode`` ``automatic``/``unified``/``broken`` with optional slopes (value per frame) and
        weights of numeric keys."""
        params = _set({"keys": _keys(keys), "mode": mode}, incoming=incoming, outgoing=outgoing,
                      incoming_weight=incoming_weight, outgoing_weight=outgoing_weight)
        return self._edit("timeline_key_edit", "tangents", params, expected, options)

    def retime_keys(self, keys, *, scale: float = 1, offset: float = 0, pivot: float = 0, duplicate: bool = False,
                    expected: dict | None = None, **options):
        """Frame = pivot + (frame - pivot) * scale + offset for each key; ``keys`` lists the resulting keys."""
        params = {"keys": _keys(keys), "scale": scale, "offset": offset, "pivot": pivot, "duplicate": duplicate}
        return self._edit("timeline_key_edit", "retime", params, expected, options)

    # Animation layers.
    def add_layer(self, root: str, *, name: str | None = None, expected: dict | None = None, **options):
        """Add an additive animation layer for secondary Position, Rotation and Scale on ``root`` and its descendants;
        ``layer`` is the new ID. Key it through ``set_keys`` with ``layer`` on a key, or select it with ``set_record_layer``.
        A channel's first key also adds zero keys at the object's nearest Base keys, so the motion around it stays."""
        return self._edit("timeline_layer_edit", "add", _set({"root": root}, name=name), expected, options)

    def delete_layer(self, layer, *, expected: dict | None = None, **options):
        """Delete one layer, or a list of layers in one step, with their keys."""
        return self._edit("timeline_layer_edit", "delete", _layers(layer), expected, options)

    def rename_layer(self, layer: str, name: str, *, expected: dict | None = None, **options):
        return self._edit("timeline_layer_edit", "rename", {"layer": layer, "name": name}, expected, options)

    def set_layer_weight(self, layer, weight: float, *, expected: dict | None = None, **options):
        """Weight 0 to 1. Keys at the playhead when the weight is keyed or Auto Key is on."""
        return self._edit("timeline_layer_edit", "weight", _set(_layers(layer), weight=weight), expected, options)

    def set_layer_enabled(self, layer, enabled: bool, *, expected: dict | None = None, **options):
        """Mute (False) or enable a layer, or a list of layers. Keys at the playhead when Enabled is keyed or Auto Key
        is on."""
        return self._edit("timeline_layer_edit", "enabled", _set(_layers(layer), enabled=enabled), expected, options)

    def set_layer_blend(self, layer, blend: str, *, expected: dict | None = None, **options):
        """Set Mode to ``"additive"`` or ``"override"`` on a layer or a list of layers. Keys at the playhead (Step)
        when Mode is keyed or Auto Key is on; otherwise switching to Additive measures each channel from its first
        key. On Additive, Scale multiplies what arrives by its sample over its reference."""
        return self._edit("timeline_layer_edit", "blend", _set(_layers(layer), blend=blend), expected, options)

    def set_layer_mask(self, layer: str, mask: list, *, expected: dict | None = None, **options):
        """Replace the layer's Mask: entries ``{"owner", "children", "families"}`` with families from
        ``position``, ``rotation`` and ``scale``. Channels outside it neither record nor play; their keys stay."""
        return self._edit("timeline_layer_edit", "mask", {"layer": layer, "mask": mask}, expected, options)

    def move_layer(self, layer: str, direction: str, *, expected: dict | None = None, **options):
        """Move the layer ``"up"`` or ``"down"`` one place among the layers on its root."""
        return self._edit("timeline_layer_edit", "move", {"layer": layer, "direction": direction}, expected, options)

    def merge_layer_down(self, layer: str, *, expected: dict | None = None, **options):
        """Fold the layer into the next layer down that holds its root (``merge_target`` in ``layers``), or into
        Base, keeping the composed result, and delete it."""
        return self._edit("timeline_layer_edit", "merge", {"layer": layer}, expected, options)

    def set_record_layer(self, layer: str | None, *, expected: dict | None = None, **options):
        """Select ``layer`` as the key target, or return to Base with None: edits to Position and Rotation inside its
        root key the layer whatever Auto Key says, and edits to anything else are refused. Editor state, no undo step."""
        return self._edit("timeline_layer_edit", "record", _set({}, layer=layer), expected, options)

    def zero_layer(self, layer, *, expected: dict | None = None, **options):
        """Key every channel of an Additive layer, or a list of them, so it adds nothing at the current frame."""
        return self._edit("timeline_layer_edit", "zero", _layers(layer), expected, options)

    def set_solo_layer(self, layer: str | None, *, expected: dict | None = None, **options):
        """Audition ``layer`` alone over Base, or end Solo with None. Editor state, never rendered."""
        return self._edit("timeline_layer_edit", "solo", _set({}, layer=layer), expected, options)

    # Animation clips.
    def create_clip(self, objects: list[str], *, expected: dict | None = None, **options):
        """Move every key of ``objects`` and everything inside them on Base (rig controls and Drawing Layer
        exposures included), or their
        Position, Rotation and Scale keys on the record layer, into one new source placed as one clip that plays
        exactly as the keys did.
        ``clips`` holds the new clip ID; a whole rig fits in one clip."""
        return self._edit("timeline_clip_edit", "create", {"objects": list(objects)}, expected, options)

    def flatten_clip(self, clip, *, expected: dict | None = None, **options):
        """Turn a clip, or a list of clips, back into keys on its container, keeping the output; the source stays."""
        return self._edit("timeline_clip_edit", "flatten", _clips(clip), expected, options)

    def delete_clip(self, clip, *, expected: dict | None = None, **options):
        """Remove a clip or a list of clips; their sources stay."""
        return self._edit("timeline_clip_edit", "delete", _clips(clip), expected, options)

    def rename_clip(self, clip: str, name: str, *, expected: dict | None = None, **options):
        """Rename the clip's source, which every clip sharing it shows."""
        return self._edit("timeline_clip_edit", "rename", {"clip": clip, "name": name}, expected, options)

    def edit_clip_source(self, clip: str | None, *, expected: dict | None = None, **options):
        """Open the clip's source so keys on its channels go into the source (Edit Source), or go Back with None.
        Editor state, no undo step."""
        return self._edit("timeline_clip_edit", "edit_source", _set({}, clip=clip), expected, options)

    def edit_clip_timing(self, clip, *, move: float | None = None, stretch: float | None = None,
                         start: float | None = None, end: float | None = None, cycle_length: float | None = None,
                         repeat: bool | None = None, before: str | None = None, after: str | None = None,
                         blend_in: float | None = None, blend_out: float | None = None,
                         expected: dict | None = None, **options):
        """Retime a clip or a list of clips in one step, in scene frames: ``move`` shifts it, ``stretch`` scales
        its cycle and length about its start, ``start``/``end`` trim, ``cycle_length`` sets one pass's length,
        ``repeat`` loops the source range (and sets before/after to none), ``before``/``after`` are ``inherit`` or
        ``none``. A third clip overlapping one channel is refused. ``blend_in``/``blend_out`` (frames) fade the clip
        against what lies below, keyed at the playhead when already keyed or Auto Key is on; send them in their own
        call. Overlapping two clips crossfades them."""
        params = _set(_clips(clip), move=move, stretch=stretch, start=start, end=end, cycle_length=cycle_length,
                      repeat=repeat, before=before, after=after, blend_in=blend_in, blend_out=blend_out)
        return self._edit("timeline_clip_edit", "timing", params, expected, options)

    def split_clip(self, clip, *, frame: float | None = None, expected: dict | None = None, **options):
        """Cut a clip, or each listed clip the frame lies in, at ``frame`` (default the playhead). Both pieces
        share the source and mapping, so nothing moves; ``clips`` holds the new right-hand pieces."""
        return self._edit("timeline_clip_edit", "split", _set(_clips(clip), frame=frame), expected, options)

    def duplicate_clip(self, clip, *, offset: float | None = None, expected: dict | None = None, **options):
        """Copy a clip or a list of clips, sharing their sources, with before/after none: moved by ``offset``
        frames, or each placed right after itself. ``clips`` holds the copies."""
        return self._edit("timeline_clip_edit", "duplicate", _set(_clips(clip), offset=offset), expected, options)

    def make_clip_unique(self, clip, *, expected: dict | None = None, **options):
        """Give a clip, or each listed clip, its own copy of its source."""
        return self._edit("timeline_clip_edit", "make_unique", _clips(clip), expected, options)

    def place_clip(self, source: str, *, start: float | None = None, layer: str | None = None,
                   expected: dict | None = None, **options):
        """Place a source again on Base, or on ``layer``, starting at ``start`` (default the playhead), bound to the
        objects it was captured from. A source captured at another frame rate keeps its speed."""
        params = _set({"source": source}, start=start, layer=layer)
        return self._edit("timeline_clip_edit", "place", params, expected, options)

    def preview_clip_binding(self, source: str, root: str, *, chosen: list[dict] | None = None):
        """Read-only binding preview for applying ``source`` to the character ``root``: one row per object the
        source animates (``slot``, ``name``, ``target``, ``status`` matched/chosen/missing/ambiguous/shared/deleted,
        ``candidates``), ``unresolved`` channels, the root's absolute ``root_channels``, ``ready`` and the
        ``refusal``. ``chosen`` is a list of ``{slot, target}`` picks overriding the name matches."""
        binding = {"source": source, "root": root}
        if chosen:
            binding["chosen"] = list(chosen)
        return self.connection.call("timeline_describe", {"targets": [root], "clip_binding": binding})["clip_binding"]

    def apply_clip(self, source: str, root: str, *, start: float | None = None, layer: str | None = None,
                   chosen: list[dict] | None = None, root_motion: str | None = None,
                   retarget_map: str | None = None, expected: dict | None = None, **options):
        """Apply Clip: place ``source`` on the character ``root`` (Base, or ``layer``) from ``start`` (default the
        playhead), sharing the source. Bound once through the binding preview with ``chosen`` ``{slot, target}``
        picks, or with ``retarget_map`` (a Retarget Map ID from the source's character to ``root``) through that
        map; refused whole while any row, channel or map item is unresolved. ``root_motion`` (``absolute``,
        ``in_place`` or ``relative``) overrides the map's default (Absolute without a map). The user's selection is
        not changed."""
        params = _set({"source": source, "root": root}, start=start, layer=layer, root_motion=root_motion,
                      retarget_map=retarget_map)
        if chosen:
            params["chosen"] = list(chosen)
        return self._edit("timeline_clip_edit", "apply", params, expected, options)

    def set_clip_root_motion(self, clip, root_motion: str | None, *, expected: dict | None = None, **options):
        """Root Motion of a clip, or each listed clip: ``absolute`` (where the source's root went), ``in_place``
        (no horizontal travel), ``relative`` (the source's travel since the clip start, scaled, from where the
        target stands), or ``None`` for the Retarget Map's default."""
        params = _clips(clip)
        params["root_motion"] = root_motion
        return self._edit("timeline_clip_edit", "root_motion", params, expected, options)

    # Actions (GAME-003): clip sources assigned to a character. Assignment and Loop are metadata, never keyed.
    def actions(self, characters: list[str]):
        """The Actions of 1 to 16 character roots: ``[{character, name, actions: [{source, name, loop, fps,
        range_start, range_end, clips}]}]``, one entry per listed character that has Actions."""
        return self.connection.call("timeline_describe", {"targets": list(characters)})["actions"]

    def assign_action(self, source, character: str | None, *, expected: dict | None = None, **options):
        """Make a clip source, or each listed source, an Action of the ``character`` root object, or of none with
        ``None``. One undo step."""
        params = {"source": source} if isinstance(source, str) else {"sources": list(source)}
        params["character"] = character
        return self._edit("timeline_clip_edit", "assign", params, expected, options)

    def set_action_loop(self, source, loop: bool, *, expected: dict | None = None, **options):
        """Loop of an Action, or each listed Action: whether it plays on repeat. One undo step."""
        params = {"source": source} if isinstance(source, str) else {"sources": list(source)}
        params["loop"] = bool(loop)
        return self._edit("timeline_clip_edit", "set_loop", params, expected, options)

    def rename_action(self, source: str, name: str, *, expected: dict | None = None, **options):
        """Rename an Action (a clip source), placed or not."""
        return self._edit("timeline_clip_edit", "rename", {"source": source, "name": name}, expected, options)

    def new_action_from_range(self, character: str, start: float, end: float, *, name: str | None = None,
                              loop: bool | None = None, expected: dict | None = None, **options):
        """New Action from Range: the character's keys between ``start`` and ``end`` (scene frames) become a new
        Action of ``character``, placed over that range; the keys are cut without changing the curves, so the
        motion does not change. Refused where a cut would change it. ``loop`` sets the Action's Loop in the same step.
        ``sources`` holds the Action, ``clips`` its clip."""
        params = _set({"character": character, "start": start, "end": end}, name=name, loop=loop)
        return self._edit("timeline_clip_edit", "create_from_range", params, expected, options)

    def new_action_from_keys(self, character: str, *, loop: bool | None = None, name: str | None = None,
                             expected: dict | None = None, **options):
        """New Action from Keys: the character's keyed frames, from its first to its last key outside its Actions,
        become a new Action of ``character``. With ``loop`` the last key frame repeats the first, so the cycle ends
        just before it; without, the Action includes it. ``loop`` defaults to whether every keyed channel ends where
        it starts. ``sources`` holds the Action, ``clips`` its clip."""
        params = _set({"character": character, "from_keys": True}, name=name, loop=loop)
        return self._edit("timeline_clip_edit", "create_from_range", params, expected, options)

    # Events of an Action (GAME-031): named moments in source frames with an integer, a number and a text that a
    # game receives when playback passes them. Time-located records like keys, never keyed themselves.
    def events(self, source: str, owner: str) -> list:
        """The events of an Action (a clip source), ordered by frame: ``[{id, name, frame, integer, number,
        text}]`` with ``frame`` in source frames. At most 256 are listed. ``owner`` is an object the Action plays
        on, such as its character's root: the timeline is described through objects, not sources."""
        described = self.connection.call("timeline_describe", {"targets": [owner]})["sources"]
        return next((entry["events"] for entry in described if entry["id"] == source), [])

    def add_event(self, source: str, name: str, frame: float, *, integer: int | None = None,
                  number: float | None = None, text: str | None = None, expected: dict | None = None, **options):
        """Add an event to an Action at ``frame`` (source frames, clamped into the Action's range). ``events``
        holds its ID. One undo step."""
        params = _set({"source": source, "name": name, "frame": frame}, integer=integer, number=number, text=text)
        return self._edit("timeline_clip_edit", "add_event", params, expected, options)

    def edit_events(self, source: str, event, *, name: str | None = None, frame: float | None = None,
                    integer: int | None = None, number: float | None = None, text: str | None = None,
                    expected: dict | None = None, **options):
        """Set the given fields on an event of the Action, or on each listed event. One undo step."""
        params = {"source": source, **({"event": event} if isinstance(event, str) else {"events": list(event)})}
        params = _set(params, name=name, frame=frame, integer=integer, number=number, text=text)
        return self._edit("timeline_clip_edit", "edit_event", params, expected, options)

    def delete_events(self, source: str, event, *, expected: dict | None = None, **options):
        """Delete an event of the Action, or each listed event. One undo step."""
        params = {"source": source, **({"event": event} if isinstance(event, str) else {"events": list(event)})}
        return self._edit("timeline_clip_edit", "delete_event", params, expected, options)

    def events_from_markers(self, clip: str, *, expected: dict | None = None, **options):
        """Events from Markers: every ruler marker inside the clip becomes an event of the clip's Action at the
        marker's source frame, named after the marker; the markers stay. ``events`` holds the new IDs (the first
        64; ``event_count`` how many). One undo step."""
        return self._edit("timeline_clip_edit", "events_from_markers", {"clip": clip}, expected, options)

    # Tracks.
    def set_track_enabled(self, track: str, enabled: bool, *, expected: dict | None = None, **options):
        """A disabled track shows its base value."""
        return self._edit("timeline_track_edit", "enable", {"track": track, "enabled": enabled}, expected, options)

    def delete_tracks(self, tracks: list[str], *, expected: dict | None = None, **options):
        return self._edit("timeline_track_edit", "delete", {"tracks": list(tracks)}, expected, options)

    def edit_tracks(self, tracks: list[str], *, before: str | None = None, after: str | None = None,
                    before_repetitions: int | None = None, after_repetitions: int | None = None,
                    start: float | None = None, duration: float | None = None, offset: float | None = None,
                    expected: dict | None = None, **options):
        """Animation Track attributes: extrapolation (``hold``, ``continue``, ``repeat``, ``offset_repeat``,
        ``oscillate``), repetitions (0 unlimited) and Start/Duration/Offset retiming every key."""
        params = _set({"tracks": list(tracks)}, before=before, after=after, before_repetitions=before_repetitions,
                      after_repetitions=after_repetitions, start=start, duration=duration, offset=offset)
        return self._edit("timeline_track_edit", "settings", params, expected, options)

    def paste(self, *, tracks: list[str] | None = None, keys=None, to_tracks: list[str] | None = None,
              to_owners: list[str] | None = None, expected: dict | None = None, **options):
        """Copy whole ``tracks`` or ``keys`` and paste them onto ``to_tracks`` or ``to_owners`` (same addresses)
        in one step; key pastes land at the current frame. The desktop's clipboards are untouched."""
        params = {}
        if tracks:
            params["tracks"] = list(tracks)
        if keys:
            params["keys"] = _keys(keys)
        if to_tracks:
            params["to_tracks"] = list(to_tracks)
        if to_owners:
            params["to_owners"] = list(to_owners)
        return self._edit("timeline_track_edit", "paste", params, expected, options)
