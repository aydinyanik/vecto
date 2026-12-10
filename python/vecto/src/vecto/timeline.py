"""``doc.timeline``: the playhead, scene/preview ranges, tracks, keys and procedural motion (API-016, API-023).

Tracks and keys are objects: ``node.keys("width")`` / ``doc.timeline.tracks(node)`` return ``Track`` records whose
``keys`` are ``Key`` tuples (``id``, ``frame``, ``value``, ``interpolation``, ``track``). Every document edit is one
native command (one undo step) under the session's state guard; seek/play/stop, Auto Key, the default
interpolation, loop and the preview range are editor session state without undo steps.
"""
from .records import node_id
from .values import decode_plain, encode_plain


class Key(tuple):
    """One key: ``id``, ``frame``, ``value`` (decoded), ``interpolation`` and its ``track`` ID."""

    def __new__(cls, id, frame, value, interpolation, track=None):
        return super().__new__(cls, (id, frame, value, interpolation, track))

    id = property(lambda self: self[0])
    frame = property(lambda self: self[1])
    value = property(lambda self: self[2])
    interpolation = property(lambda self: self[3])
    track = property(lambda self: self[4])

    @property
    def ref(self) -> dict:
        return {"track": self.track, "key": self.id}


def key_refs(keys) -> list:
    """Native key references from ``Key``s, ``Track``s (all their keys), ``{"track", "key"|"frame"}`` dicts or
    ``(track, key_or_frame)`` tuples."""
    refs = []
    for item in keys if isinstance(keys, (list, tuple)) and not isinstance(keys, Key) else [keys]:
        if isinstance(item, Key):
            refs.append(item.ref)
        elif isinstance(item, Track):
            refs += [key.ref for key in item.keys]
        elif isinstance(item, dict):
            refs.append(dict(item))
        else:
            track, at = item
            track = track.id if isinstance(track, Track) else track
            refs.append({"track": track, "frame": at} if isinstance(at, (int, float)) else {"track": track, "key": at})
    return refs


class Track:
    """One property's animation track: ``id``, ``owner`` (Node), ``property``, ``enabled``, ``keys`` and
    ``data`` (the native ``timeline_describe`` entry: type, extrapolation, tangents, …)."""

    def __init__(self, node, track: dict):
        self.node, self.data = node, track
        self.id, self.property, self.enabled = track["id"], track["property"], track["enabled"]
        choices = node.choices_of(self.property)
        self.keys = [Key(key["id"], key["frame"], decode_plain(key["value"], choices), key.get("interpolation"),
                         track["id"]) for key in track["keys"]]

    owner = property(lambda self: self.node)

    def __repr__(self):
        return f"Track({self.property!r}, {[(k.frame, k.value) for k in self.keys]!r})"

    def __eq__(self, other):
        return isinstance(other, Track) and other.id == self.id

    def __hash__(self):
        return hash(self.id)

    @property
    def _session(self):
        return self.node.session

    @property
    def _rpc(self):
        return self.node.session.rpc.document.timeline

    def _keys(self, frames):
        return [key.ref for key in self.keys if frames is None or key.frame in frames]

    def refresh(self) -> "Track | None":
        """This track re-read from the desktop (``None`` once it is deleted)."""
        return self.node.keys(self.property)

    def key_at(self, frame) -> Key:
        for key in self.keys:
            if key.frame == frame:
                return key
        raise KeyError(f"{self!r} has no key at frame {frame}")

    def delete_keys(self, frames=None):
        """Delete keys at ``frames`` (default all) in one undo step."""
        self._session.mutate(self._rpc.delete_keys, self._keys(frames))

    def move_keys(self, offset: int, frames=None, *, duplicate: bool = False):
        """Move (or ``duplicate``) keys at ``frames`` (default all) by whole frames."""
        self._session.mutate(self._rpc.move_keys, self._keys(frames), offset, duplicate=duplicate)
        return self.refresh()

    def set_interpolation(self, interpolation: str, frames=None):
        """``step``, ``linear`` or ``spline`` for the outgoing interval of keys at ``frames`` (default all)."""
        self._session.mutate(self._rpc.set_interpolation, self._keys(frames), interpolation)
        return self.refresh()

    def set_tangents(self, mode: str, frames=None, **slopes):
        """``automatic``/``unified``/``broken`` with optional ``incoming``/``outgoing`` slopes and weights."""
        self._session.mutate(self._rpc.set_tangents, self._keys(frames), mode, **slopes)
        return self.refresh()

    def retime(self, *, scale: float = 1, offset: float = 0, pivot: float = 0, frames=None, duplicate: bool = False):
        self._session.mutate(self._rpc.retime_keys, self._keys(frames), scale=scale, offset=offset, pivot=pivot,
                             duplicate=duplicate)
        return self.refresh()

    def set_enabled(self, enabled: bool):
        """A disabled track shows its base value."""
        self._session.mutate(self._rpc.set_track_enabled, self.id, enabled)
        return self.refresh()

    def delete(self):
        self._session.mutate(self._rpc.delete_tracks, [self.id])

    def edit(self, **settings):
        """Track attributes: ``before``/``after`` extrapolation (hold, continue, repeat, offset_repeat, oscillate),
        ``before_repetitions``/``after_repetitions``, ``start``/``duration``/``offset`` retiming every key."""
        self._session.mutate(self._rpc.edit_tracks, [self.id], **settings)
        return self.refresh()

    def copy_to(self, *targets):
        """Paste this whole track onto other Tracks or onto Nodes (same address) in one step."""
        tracks = [t.id for t in targets if isinstance(t, Track)]
        owners = [t.id for t in targets if not isinstance(t, Track)]
        self._session.mutate(self._rpc.paste, tracks=[self.id], to_tracks=tracks or None, to_owners=owners or None)


class Timeline:
    """The document's timeline (``doc.timeline``)."""

    def __init__(self, document):
        self.document = document

    @property
    def _session(self):
        return self.document.session

    @property
    def _rpc(self):
        return self.document.session.rpc.document.timeline

    def _edit(self, operation, *args, **kwargs):
        return self._session.mutate(operation, *args, **kwargs)

    # Session state.
    @property
    def status(self) -> dict:
        """``frame``, ``playing``, ``loop``, ``auto_key``, ``default_interpolation``, ``scene``/``preview`` ranges,
        ``selected_keys`` and the latest ``published`` frame."""
        return self._session.call(self._rpc.status)

    frame = property(lambda self: self.status["frame"], lambda self, value: self.seek(value))
    playing = property(lambda self: self.status["playing"])
    auto_key = property(lambda self: self.status["auto_key"], lambda self, value: self.set_auto_key(value))
    loop = property(lambda self: self.status["loop"], lambda self, value: self.set_loop(value))
    default_interpolation = property(lambda self: self.status["default_interpolation"],
                                     lambda self, value: self.set_default_interpolation(value))

    @property
    def scene_range(self) -> tuple:
        scene = self.status["scene"]
        return scene["start"], scene["end"]

    @property
    def fps(self) -> float:
        return self.status["scene"]["fps"]

    def seek(self, frame: int):
        self._edit(self._rpc.seek, frame)
        return self

    def play(self):
        self._edit(self._rpc.play)
        return self

    def stop(self) -> int:
        """Pause; returns the frame playback stopped at."""
        return self._edit(self._rpc.stop).get("frame")

    def set_range(self, start: int, end: int, *, fps: float | None = None, shutter_angle: float | None = None):
        """The active artboard's scene range (one ``Edit Timeline`` undo step)."""
        self._edit(self._rpc.set_range, start, end, fps=fps, shutter_angle=shutter_angle)
        return self

    def set_auto_key(self, enabled: bool):
        self._edit(self._rpc.set_auto_key, bool(enabled))
        return self

    def set_default_interpolation(self, interpolation: str):
        self._edit(self._rpc.set_default_interpolation, interpolation)
        return self

    def set_loop(self, enabled: bool):
        self._edit(self._rpc.set_loop, bool(enabled))
        return self

    def set_preview_range(self, enabled: bool, start: int | None = None, end: int | None = None):
        self._edit(self._rpc.set_preview_range, enabled, start=start, end=end)
        return self

    def set_render_range_to_preview(self):
        """Copy the preview range once into the artboard Start/End and the active render setting (Custom frames, every frame)."""
        self._edit(self._rpc.set_render_range_to_preview)
        return self

    # Tracks and keys.
    def tracks(self, *nodes, prefix: str | None = None) -> list:
        """Tracks affecting ``nodes`` (their own and their Style definitions'), optionally only addresses starting
        with ``prefix``."""
        ids = [node_id(n) for n in nodes]
        described = self._session.call(self._rpc.tracks, ids, prefix=prefix)["tracks"]
        owners = {}
        result = []
        for track in described:
            owner = track["owner"]
            if owner not in owners:
                try:
                    owners[owner] = self.document.node(owner)
                except Exception:  # noqa: BLE001 - a Style definition or artboard owner: a plain Node view
                    from .node import Node  # noqa: PLC0415
                    owners[owner] = Node(self.document, owner)
            result.append(Track(owners[owner], track))
        return result

    def set_keys(self, keys: list) -> list:
        """Insert or update keys at explicit frames in one step: ``(node, property, frame, value[, interpolation])``
        tuples or native ``{owner, property, frame, value, interpolation?}`` dicts. Returns the key references."""
        from .node import Node  # noqa: PLC0415
        native = []
        for key in keys:
            if isinstance(key, dict):
                native.append(dict(key))
                continue
            node, name, frame, value, *rest = key
            address = node.address(name) if isinstance(node, Node) else name
            entry = {"owner": node_id(node), "property": address, "frame": frame, "value": encode_plain(value)}
            if rest:
                entry["interpolation"] = rest[0]
            native.append(entry)
        return self._edit(self._rpc.set_keys, native).get("keys") or []

    def delete_keys(self, keys):
        self._edit(self._rpc.delete_keys, key_refs(keys))

    def move_keys(self, keys, frames: int, *, duplicate: bool = False) -> list:
        """Move (or duplicate) keys by whole frames; returns the resulting key references."""
        return self._edit(self._rpc.move_keys, key_refs(keys), frames, duplicate=duplicate).get("keys") or []

    def set_interpolation(self, keys, interpolation: str):
        self._edit(self._rpc.set_interpolation, key_refs(keys), interpolation)
        return self

    def set_tangents(self, keys, mode: str, **slopes):
        self._edit(self._rpc.set_tangents, key_refs(keys), mode, **slopes)
        return self

    def retime_keys(self, keys, *, scale: float = 1, offset: float = 0, pivot: float = 0,
                    duplicate: bool = False) -> list:
        return self._edit(self._rpc.retime_keys, key_refs(keys), scale=scale, offset=offset, pivot=pivot,
                          duplicate=duplicate).get("keys") or []

    def delete_tracks(self, *tracks):
        self._edit(self._rpc.delete_tracks, [t.id if isinstance(t, Track) else t for t in tracks])

    def layers(self, *nodes) -> list:
        """Animation layers rooted at ``nodes``: id, root, name, enabled, weight, blend, mask, order (composition),
        merge_target, selected, record, solo, references and their tracks."""
        return self._session.call(self._rpc.tracks, [node_id(n) for n in nodes]).get("layers") or []

    def add_layer(self, root, name: str | None = None) -> str:
        """Add an Additive layer to ``root``, holding everything inside it; returns its ID."""
        return self._edit(self._rpc.add_layer, node_id(root), name=name).get("layer")

    def delete_layer(self, layer):
        """Delete one layer, or a list of layers in one step."""
        self._edit(self._rpc.delete_layer, layer)

    def rename_layer(self, layer: str, name: str):
        self._edit(self._rpc.rename_layer, layer, name)

    def set_layer_weight(self, layer, weight: float):
        self._edit(self._rpc.set_layer_weight, layer, weight)

    def set_layer_enabled(self, layer, enabled: bool):
        self._edit(self._rpc.set_layer_enabled, layer, enabled)

    def set_layer_blend(self, layer, blend: str):
        """Mode ``"additive"`` or ``"override"`` for a layer or a list of layers."""
        self._edit(self._rpc.set_layer_blend, layer, blend)

    def set_layer_mask(self, layer: str, mask: list):
        """Replace the Mask: ``{"owner", "children", "families"}`` entries (families: position, rotation, scale)."""
        self._edit(self._rpc.set_layer_mask, layer, mask)

    def move_layer(self, layer: str, direction: str):
        """Move the layer ``"up"`` or ``"down"`` among the layers on its root."""
        self._edit(self._rpc.move_layer, layer, direction)

    def merge_layer_down(self, layer: str):
        """Fold the layer into the one below it, or Base, keeping the result, and delete it."""
        self._edit(self._rpc.merge_layer_down, layer)

    def set_record_layer(self, layer: str | None):
        """Select ``layer`` as the key target, or return to Base with None."""
        self._edit(self._rpc.set_record_layer, layer)

    def zero_layer(self, layer):
        """Key every channel of an Additive layer, or a list of them, so it adds nothing at the current frame."""
        self._edit(self._rpc.zero_layer, layer)

    def set_solo_layer(self, layer: str | None):
        """Audition ``layer`` alone over Base, or end Solo with None."""
        self._edit(self._rpc.set_solo_layer, layer)

    def clips(self, *nodes) -> list:
        """Animation clips whose root or bound objects are among ``nodes`` (objects, or clip IDs): id, source, name,
        layer ("base" or a layer ID), root, bindings, cycle_start/cycle_end/origin/cycle_length mapping, start/end
        coverage, repeat, before, after, blend_in, blend_out, overlap_diagnostic."""
        return self._session.call(self._rpc.tracks, [node_id(n) for n in nodes]).get("clips") or []

    def clip_sources(self, *nodes) -> list:
        """Sources of the clips on ``nodes``, or named by source ID: id, name, capture_fps, range, clips using it,
        references, tracks and ``sheets`` (each Drawing Layer's exposures: layer, exposure_count and
        start/end/drawing/tween entries) in source frames."""
        return self._session.call(self._rpc.tracks, [node_id(n) for n in nodes]).get("sources") or []

    def create_clip(self, *objects) -> str:
        """Put the keys of ``objects`` and everything inside them into one clip, with their Drawing Layer exposures
        on Base; returns its ID."""
        return (self._edit(self._rpc.create_clip, [node_id(o) for o in objects]).get("clips") or [None])[0]

    def flatten_clip(self, clip):
        """Turn a clip, or a list of clips, back into keys, keeping the output."""
        self._edit(self._rpc.flatten_clip, clip)

    def delete_clip(self, clip):
        self._edit(self._rpc.delete_clip, clip)

    def rename_clip(self, clip: str, name: str):
        self._edit(self._rpc.rename_clip, clip, name)

    def edit_clip_source(self, clip: str | None):
        """Open the clip's source for keying, or go Back with None."""
        self._edit(self._rpc.edit_clip_source, clip)

    def edit_clip_timing(self, clip, **timing):
        """move, stretch, start, end, cycle_length, repeat, before, after; or blend_in, blend_out (see the rpc method)."""
        self._edit(self._rpc.edit_clip_timing, clip, **timing)

    def split_clip(self, clip, frame: float | None = None) -> list:
        return self._edit(self._rpc.split_clip, clip, frame=frame).get("clips") or []

    def duplicate_clip(self, clip, offset: float | None = None) -> list:
        return self._edit(self._rpc.duplicate_clip, clip, offset=offset).get("clips") or []

    def make_clip_unique(self, clip):
        self._edit(self._rpc.make_clip_unique, clip)

    def place_clip(self, source: str, start: float | None = None, layer: str | None = None) -> str:
        return (self._edit(self._rpc.place_clip, source, start=start, layer=layer).get("clips") or [None])[0]

    def preview_clip_binding(self, source: str, character, chosen: dict | None = None) -> dict:
        """How ``source`` would bind onto ``character``: rows per animated object with their match and status,
        unresolved channels, root channels and ``ready``. ``chosen`` maps slot IDs to objects."""
        picks = [{"slot": slot, "target": node_id(target)} for slot, target in (chosen or {}).items()]
        return self._session.call(self._rpc.preview_clip_binding, source, node_id(character), chosen=picks)

    def apply_clip(self, source: str, character, start: float | None = None, layer: str | None = None,
                   chosen: dict | None = None, root_motion: str | None = None,
                   retarget_map: str | None = None) -> str:
        """Play ``source`` on ``character`` from ``start`` (default the playhead), sharing the source; returns the
        new clip's ID. ``chosen`` maps slot IDs to objects where names do not decide; ``retarget_map`` (a Retarget
        Map ID) plays it through that map instead. ``root_motion`` is ``absolute``, ``in_place`` or ``relative``
        (default: the map's, Absolute without one)."""
        picks = [{"slot": slot, "target": node_id(target)} for slot, target in (chosen or {}).items()]
        return (self._edit(self._rpc.apply_clip, source, node_id(character), start=start, layer=layer, chosen=picks,
                           root_motion=root_motion, retarget_map=retarget_map).get("clips") or [None])[0]

    def set_clip_root_motion(self, clip, root_motion: str | None):
        """Root Motion of a clip or a list of clips: ``absolute``, ``in_place``, ``relative``, or ``None`` for the
        Retarget Map's default."""
        self._edit(self._rpc.set_clip_root_motion, clip, root_motion)

    def edit_tracks(self, tracks, **settings):
        self._edit(self._rpc.edit_tracks, [t.id if isinstance(t, Track) else t for t in tracks], **settings)
        return self

    def paste(self, *, tracks=None, keys=None, to_tracks=None, to_owners=None):
        """Copy whole ``tracks`` or ``keys`` onto ``to_tracks`` or ``to_owners`` (same addresses) in one step; key
        pastes land at the current frame. The desktop's clipboards are untouched."""
        def ids(items):
            return None if items is None else [i.id if isinstance(i, Track) else node_id(i) for i in items]
        self._edit(self._rpc.paste, tracks=ids(tracks), keys=None if keys is None else key_refs(keys),
                   to_tracks=ids(to_tracks), to_owners=ids(to_owners))
        return self

    # Procedural motion (API-023).
    @property
    def _motion(self):
        return self._session.rpc.document.motion

    def motion_catalog(self) -> dict:
        """Motion families, directions, sides, parameter ranges, curve presets and the bake tolerance range."""
        return self._session.call(self._motion.catalog)

    def motion(self, *nodes, prefix: str | None = None) -> dict:
        """Numeric tracks of ``nodes`` with each key's ``arrival``/``departure`` profile, handoff and dormant flag."""
        return self._session.call(self._motion.describe, [node_id(n) for n in nodes], prefix=prefix)

    def apply_motion(self, keys, procedure: dict | None, *, side: str = "selected_intervals"):
        """Apply (``None``: remove) a motion preset on ``side`` of the keys (one step)."""
        self._edit(self._motion.apply, key_refs(keys), procedure, side=side)
        return self

    def set_curve_preset(self, keys, preset):
        """Whole-interval easing: a curve preset ID, a procedure or ``None`` (Linear)."""
        self._edit(self._motion.set_curve_preset, key_refs(keys), preset)
        return self

    def edit_profiles(self, edits: list):
        """``[{"track", "key"|"frame", "arrival"?, "departure"?, "connection"?}]`` (``Key`` objects become refs via
        ``{**key.ref, ...}``) in one step."""
        self._edit(self._motion.edit_profiles, [dict(e) for e in edits])
        return self

    def clear_dormant(self, keys):
        self._edit(self._motion.clear_dormant, key_refs(keys))
        return self

    def offset_position_keys(self, keys, x: float, y: float):
        """Translate position keys by a world-space offset along the motion path (times stay fixed)."""
        self._edit(self._motion.offset_position_keys, key_refs(keys), x, y)
        return self

    def bake_motion(self, keys, *, side: str = "both", feature_aware: bool = True,
                    tolerance: float | None = None) -> dict:
        """Bake procedural intervals to editable keys; returns the receipt's per-track ``bake`` report."""
        return self._edit(self._motion.bake, key_refs(keys), side=side, feature_aware=feature_aware,
                          tolerance=tolerance).get("bake")


__all__ = ["Key", "Timeline", "Track", "key_refs"]
