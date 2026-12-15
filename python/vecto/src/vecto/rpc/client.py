"""Typed conveniences over the versioned native protocol; no automatic mutation retries."""
import base64
import os
from dataclasses import dataclass
import threading
import time
import uuid
from .appearance import Appearance
from .deformers import Deformers
from .effects import Effects, Styles
from .fields import Fields
from .paths import Paths
from .strokes import Strokes
from .text import Text
from .timeline import Timeline
from .output import Export, Output
from .printing import Printing
from .media import Media
from .libraries import Libraries, Swatches
from .graphs import Graphs
from .paint import Masks, Paint
from .drawings import Drawings
from .motion import Motion
from .editorial import Editorial
from .scene import Scene
from .interfaces import Interfaces
from .constraints import Constraints, PointTags, Rigs
from .particles import Particles
from .audio import Audio
from .physics import Physics
from .tracking import Tracking
from .color import ColorManagement
from .bones import Bones, Poses
from .characters import Characters
from .retarget import RetargetMaps
from .creation import Dimensions, SelectionObjects
from .discovery import Instance, instances
from .transport import Transport

class VectoError(RuntimeError):
    def __init__(self, code: str, message: str, response: dict | None = None):
        super().__init__(message)
        self.code, self.response = code, response

class OutcomeUnknown(VectoError):
    def __init__(self, operation_id, method, params, cause):
        super().__init__("outcome_unknown", f"Recover operation {operation_id} before retrying: {cause}")
        self.operation_id, self.method, self.params = operation_id, method, params


@dataclass(frozen=True)
class Preview:
    png: bytes
    metadata: dict


class Connection:
    def __init__(self, instance: Instance, timeout: float = 5):
        self.instance = instance
        self._transport = Transport(instance.endpoint, timeout)
        self._lock = threading.Lock()
        self.admission_window = None
        self.document = Document(self)
        self.documents = Documents(self)
        self.jobs = Jobs(self)
        self.operations = Operations(self)
        try:
            self.capabilities = self.call("hello")["capabilities"]
        except BaseException:
            self.close()
            raise

    def close(self):
        self._transport.close()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()

    def call(self, method: str, params: dict | None = None, *, operation_id: str | None = None) -> dict:
        request = {"protocol": 1, "instance": self.instance.id, "credential": self.instance.credential,
                   "method": method, "params": params or {}}
        if operation_id is not None:
            request["operation_id"] = operation_id
        try:
            with self._lock:
                result = self._transport.exchange(request)
        except (OSError, ConnectionError, ValueError) as error:
            self.close()  # A truncated/late reply cannot be mistaken for the next request.
            if operation_id:
                raise OutcomeUnknown(operation_id, method, params, error) from error
            raise
        if result.get("instance") != self.instance.id or result.get("protocol") != 1:
            self.close()
            raise VectoError("protocol_error", "Response does not identify the attached native instance")
        self.admission_window = result["admission_window"]
        if "error" in result:
            error = result["error"]
            raise VectoError(error["code"], error["message"], result)
        return result

    def operation_id(self) -> str:
        self.call("hello")  # Refresh admission only before the first send, never after ambiguity.
        return f"{self.instance.id}:{self.admission_window}:{uuid.uuid4().hex}"

    def mutate(self, method: str, params: dict, *, operation_id: str | None = None,
               wait: bool = True, timeout: float = 35) -> dict:
        op = operation_id or self.operation_id()
        result = self.call(method, params, operation_id=op)
        deadline = time.monotonic() + timeout
        while wait and result["status"] in ("queued", "executing"):
            if time.monotonic() >= deadline:
                raise OutcomeUnknown(op, method, params, "native operation is still pending")
            time.sleep(0.01)
            try:
                result = self.operations.get(op)
            except (OSError, ConnectionError) as error:
                raise OutcomeUnknown(op, method, params, error) from error
        return result


def _value(value):
    """Wrap a plain Python value in the native typed-value encoding (dicts pass through)."""
    if isinstance(value, dict):
        return value
    if isinstance(value, bool):
        return {"type": "boolean", "value": value}
    if isinstance(value, (int, float)):
        return {"type": "number", "value": float(value)}
    if isinstance(value, str):
        return {"type": "string", "value": value}
    if isinstance(value, (tuple, list)) and len(value) == 4:
        return {"type": "color", "encoding": "srgb", "rgba": [float(c) for c in value]}
    raise TypeError("Use a number, bool, str, (r, g, b, a) sRGB tuple or a typed value dict")


class Properties:
    """Shared inspector properties of existing objects (API-004).

    ``describe()`` without targets returns the API-001 new-rectangle schema. With targets it
    describes the shared catalog for those objects as the inspector does; naming
    ``properties`` adds per-target applicability, authored base and sampled values.
    Edits run the inspector's own command: one undo step, Auto Key and keyed tracks behave as
    on the desktop. ``frame=`` keys at that frame without moving the playhead.
    """

    def __init__(self, connection):
        self.connection = connection

    def describe(self, targets: list[str] | None = None, *, properties: list[str] | None = None,
                 prefix: str | None = None, frame: float | None = None, space: str | None = None):
        """``frame`` samples the named properties at that frame without moving the playhead; ``space="world"``
        adds each transform channel's document-world ``world`` value per target."""
        if targets is None:
            return self.connection.call("properties")["properties"]
        params = {"targets": list(targets)}
        if properties:
            params["properties"] = list(properties)
        if prefix:
            params["prefix"] = prefix
        if frame is not None:
            params["frame"] = frame
        if space is not None:
            params["space"] = space
        return self.connection.call("properties", params)

    def edit(self, targets: list[str], edits: list[dict], *, frame: float | None = None,
             interpolation: str = "linear", inapplicable: str = "skip", space: str = "local",
             expected: dict | None = None, **options):
        params = {"targets": list(targets), "edits": edits, "interpolation": interpolation,
                  "inapplicable": inapplicable, "space": space}
        if frame is not None:
            params["frame"] = frame
        params["expected"] = expected if expected is not None else self.connection.call("document")["state"]
        return self.connection.mutate("property_edit", params, **options)

    def _values(self, targets, values, mode, **kwargs):
        edits = [{"property": key, "value": _value(value), "mode": mode} for key, value in values.items()]
        return self.edit(targets, edits, **kwargs)

    def set(self, targets: list[str], values: dict, **kwargs):
        return self._values(targets, values, "absolute", **kwargs)

    def add(self, targets: list[str], deltas: dict, **kwargs):
        return self._values(targets, deltas, "add", **kwargs)

    def multiply(self, targets: list[str], factors: dict, **kwargs):
        return self._values(targets, factors, "multiply", **kwargs)

    def reset(self, targets: list[str], properties: list[str], **kwargs):
        return self.edit(targets, [{"property": p, "reset": True} for p in properties], **kwargs)


class Transforms:
    """Position/rotation/scale/origin through the inspector's transform channels, plus the
    desktop's Align, Distribute, Mirror and Rotate 90 commands (API-004).

    ``space="local"`` edits the parent-local channels; ``space="world"`` maps a document-world
    position (or delta, with ``mode="add"``) through each target's parent matrix.
    """

    _CHANNELS = {"position": ("transform.position.x", "transform.position.y"),
                 "scale": ("transform.scale.x", "transform.scale.y"),
                 "origin": ("transform.origin.x", "transform.origin.y")}

    def __init__(self, connection, properties):
        self.connection = connection
        self.properties = properties

    def set(self, targets: list[str], *, position=None, rotation=None, scale=None, origin=None,
            mode: str = "absolute", space: str = "local", **kwargs):
        edits = []
        for name, pair in (("position", position), ("scale", scale), ("origin", origin)):
            if pair is not None:
                x, y = pair
                edits += [{"property": self._CHANNELS[name][0], "value": _value(x), "mode": mode},
                          {"property": self._CHANNELS[name][1], "value": _value(y), "mode": mode}]
        if rotation is not None:
            edits.append({"property": "transform.rotation", "value": _value(rotation), "mode": mode})
        if not edits:
            raise ValueError("Pass position, rotation, scale or origin")
        return self.properties.edit(targets, edits, space=space, **kwargs)

    def move(self, targets: list[str], dx: float, dy: float, *, space: str = "local", **kwargs):
        return self.set(targets, position=(dx, dy), mode="add", space=space, **kwargs)

    def _arrange(self, targets, params, expected, options):
        params["targets"] = list(targets)
        params["expected"] = expected if expected is not None else self.connection.call("document")["state"]
        return self.connection.mutate("transform_arrange", params, **options)

    def align(self, targets: list[str], edge: str, *, reference: str = "selection",
              expected: dict | None = None, **options):
        return self._arrange(targets, {"kind": "align", "edge": edge, "reference": reference}, expected, options)

    def distribute(self, targets: list[str], distribution: str, *, expected: dict | None = None, **options):
        return self._arrange(targets, {"kind": "distribute", "distribution": distribution}, expected, options)

    def mirror(self, targets: list[str], axis: str = "horizontal", *, expected: dict | None = None, **options):
        return self._arrange(targets, {"kind": "transform", "operation": f"mirror_{axis}"}, expected, options)

    def rotate_90(self, targets: list[str], direction: str = "clockwise", *, expected: dict | None = None, **options):
        return self._arrange(targets, {"kind": "transform", "operation": f"rotate_{direction}_90"}, expected, options)

    def tool_settings(self) -> dict:
        """The canvas Move/Rotate/Scale tool options: ``keep_children_in_place`` (bool)."""
        return self.connection.call("tool_settings", {})

    def set_keep_children_in_place(self, enabled: bool) -> dict:
        """Turn the Keep Children in Place checkbox (beside the canvas mode switch) on or off: while on, canvas
        Move, Rotate and Scale gestures leave the transformed objects' unselected children where they are. A tool
        option, not a document change (no undo step); scripted transform edits are not affected. Returns
        ``tool_settings()``."""
        return self.connection.call("tool_settings", {"keep_children_in_place": bool(enabled)})


class Selection:
    """Desktop selection gestures (Replace, Shift-add, Ctrl-toggle, Clear, primary).

    Each call is one queued operation guarded by ``expected`` (defaults to the current state).
    Unknown, hidden or selection-locked targets refuse the whole call (``refused_targets``)
    with a per-target ``refused`` list in the error response. A changed selection records
    the desktop's own "Select Objects" undo step; the receipt reports ``history.recorded``.
    """

    def __init__(self, connection):
        self.connection = connection

    def _edit(self, method, params, expected, options):
        params["expected"] = expected if expected is not None else self.connection.call("document")["state"]
        return self.connection.mutate(method, params, **options)

    def replace(self, targets: list[str], *, primary: str | None = None, expected: dict | None = None, **options):
        params = {"targets": list(targets)}
        if primary is not None:
            params["primary"] = primary
        return self._edit("selection_replace", params, expected, options)

    def add(self, targets: list[str], *, expected: dict | None = None, **options):
        return self._edit("selection_add", {"targets": list(targets)}, expected, options)

    def toggle(self, targets: list[str], *, expected: dict | None = None, **options):
        return self._edit("selection_toggle", {"targets": list(targets)}, expected, options)

    def clear(self, *, expected: dict | None = None, **options):
        return self._edit("selection_clear", {}, expected, options)

    def set_primary(self, target: str, *, expected: dict | None = None, **options):
        return self._edit("selection_primary", {"target": target}, expected, options)


class Objects:
    """Object Manager edits over explicit object IDs (API-005).

    Each call runs the desktop's own hierarchy command as one queued operation guarded by
    ``expected`` (defaults to the current state) and records at most one undo step. A refused
    target refuses the whole call (``refused_targets`` with a per-target ``refused`` list) and
    nothing changes. ``set_enabled`` bypasses generators and modifiers as the Object Manager
    does; ``set_enabled``/``set_visibility`` follow Auto Key and keyed tracks at the current
    frame, or key at ``frame=`` (Step) without moving the playhead.
    """

    def __init__(self, connection):
        self.connection = connection

    def _edit(self, kind, targets, params, expected, options):
        params.update({"kind": kind, "targets": list(targets)})
        params["expected"] = expected if expected is not None else self.connection.call("document")["state"]
        return self.connection.mutate("object_edit", params, **options)

    def rename(self, targets: list[str], name: str, *, expected: dict | None = None, **options):
        return self._edit("rename", targets, {"name": name}, expected, options)

    def duplicate(self, targets: list[str], *, expected: dict | None = None, **options):
        """Copies placed after the targets; returns ``created`` and a source->copy ``mapping``."""
        return self._edit("duplicate", targets, {}, expected, options)

    def delete(self, targets: list[str], *, expected: dict | None = None, **options):
        return self._edit("delete", targets, {}, expected, options)

    def create_instances(self, targets: list[str], *, expected: dict | None = None, **options):
        """Linked Instances of the targets (Create Instance); ``mapping`` pairs source -> Instance."""
        return self._edit("instance", targets, {}, expected, options)

    def set_enabled(self, targets: list[str], enabled: bool, *, frame: float | None = None,
                    expected: dict | None = None, **options):
        return self._edit("enabled", targets, {"enabled": bool(enabled), "frame": frame}, expected, options)

    def set_visibility(self, targets: list[str], visibility: str, *, frame: float | None = None,
                       expected: dict | None = None, **options):
        """``visibility`` is ``"inherit"``, ``"on"`` or ``"off"``."""
        return self._edit("visibility", targets, {"visibility": visibility, "frame": frame}, expected, options)

    def set_locks(self, targets: list[str], *, expected: dict | None = None, **scopes):
        """Set named lock scopes (``selection``, ``transform``, ``hierarchy``, ``full_branch``, and ``alpha`` =
        Protect Alpha on Paint Layers and Drawing Layers); unnamed scopes keep their current state."""
        options = {key: scopes.pop(key) for key in ("operation_id", "wait", "timeout") if key in scopes}
        return self._edit("locks", targets, {"locks": {k: bool(v) for k, v in scopes.items()}}, expected, options)


class Artboards:
    """Artboards through the desktop's own artboard commands (API-005).

    Every edit is one undo step, except ``activate``: the desktop treats the active artboard
    as editing context, so activation records no undo step (``history.recorded`` is false).
    """

    def __init__(self, connection):
        self.connection = connection

    def _edit(self, kind, params, expected, options):
        params["kind"] = kind
        params["expected"] = expected if expected is not None else self.connection.call("document")["state"]
        return self.connection.mutate("artboard_edit", params, **options)

    def list(self):
        return self.connection.document.query_all("artboards")["items"]

    def create(self, *, expected: dict | None = None, **options):
        """A new artboard after the active one; it becomes active. Returns its ID as ``artboard``."""
        return self._edit("create", {}, expected, options)

    def duplicate(self, target: str, *, expected: dict | None = None, **options):
        return self._edit("duplicate", {"target": target}, expected, options)

    def activate(self, target: str, *, expected: dict | None = None, **options):
        return self._edit("activate", {"target": target}, expected, options)

    def rename(self, target: str, name: str, *, expected: dict | None = None, **options):
        return self._edit("rename", {"target": target, "name": name}, expected, options)

    def resize(self, target: str, width: float, height: float, *, anchor: str = "center",
               expected: dict | None = None, **options):
        return self._edit("resize", {"target": target, "width": float(width), "height": float(height),
                                     "anchor": anchor}, expected, options)

    def fit(self, target: str, objects=None, *, expected: dict | None = None, **options):
        """Edit › Resize Artboard: the artboard takes the selection box of ``objects`` at the current
        frame, or of everything it shows when omitted. The artwork stays on the canvas."""
        params = {"target": target}
        if objects:
            params["objects"] = list(objects)
        return self._edit("fit", params, expected, options)

    def reorder(self, target: str, index: int, *, expected: dict | None = None, **options):
        return self._edit("reorder", {"target": target, "index": int(index)}, expected, options)

    def set_columns(self, columns: int, *, expected: dict | None = None, **options):
        """Artboards per row of the document's artboard grid (1-64); the artboards lay out again."""
        return self._edit("columns", {"columns": int(columns)}, expected, options)

    def move(self, artboards, index: int | None = None, *, expected: dict | None = None, **options):
        """Move ``artboards`` (kept in list order) to grid position ``index`` among the others, as a
        canvas drag does; omitted ``index`` moves them to the end (one undo step)."""
        params = {"artboards": list(artboards)}
        if index is not None:
            params["index"] = int(index)
        return self._edit("move", params, expected, options)

    def delete(self, target: str, *, expected: dict | None = None, **options):
        return self._edit("delete", {"target": target}, expected, options)

    def set_page(self, target: str, *, transparent: bool | None = None, seamless: str | None = None,
                 expected: dict | None = None, **options):
        """One page setting per call (one undo step): the transparent background toggle, or
        ``seamless`` (off|both|horizontal|vertical), the edges the artboard tiles across."""
        params: dict = {"target": target}
        if transparent is not None:
            params["transparent"] = bool(transparent)
        if seamless is not None:
            params["seamless"] = str(seamless)
        return self._edit("page", params, expected, options)

    # Placement and storyboard shots (Stage 12b). A board's shots are its top-level Artboard Instances in
    # play order (Parent In). ``index`` None appends. Each edit is one undo step; ``created`` lists the
    # new Artboard Instances (which the desktop selects).
    def place(self, target: str, source: str, *, parent: str | None = None, index: int | None = None,
              expected: dict | None = None, **options):
        """Place ``source`` as an Artboard Instance on ``target`` under ``parent`` (a node on ``target``; None:
        the artboard root) at child ``index``, timed like Place Artboard."""
        params: dict = {"target": target, "source": source}
        if parent is not None:
            params["parent"] = parent
        if index is not None:
            params["index"] = int(index)
        return self._edit("place", params, expected, options)

    def shots(self, board: str):
        """The board's shots: ``id``, ``name``, ``source``, ``source_name``, ``in_seconds``/``out_seconds``/``length``
        (seconds), ``action``, ``dialogue``, ``voice`` (a voice id or ``""``), ``voice_state`` (``none``,
        ``missing``, ``current`` or ``stale``), ``voice_clip`` (the generated audio clip or ``None``), ``details``
        (set groups: group token to choice token), ``camera`` (the card's camera line) and ``locked``; at most 256 (``truncated``, ``shot_count``). ``vocabulary``
        lists the detail groups (``token``, ``label``) and their ``choices`` (``token``, ``label``,
        ``abbreviation``, ``description``)."""
        return self.connection.call("storyboard_describe", {"board": board})

    def storyboard_pdf(self, board: str, path, *, page: str = "a4", orientation: str = "portrait", per_row: int = 3,
                       timing: bool = True, camera: bool = True, notes: bool = True, overwrite: bool = False):
        """Save the board's shot cards as a PDF at an absolute ``.pdf`` path, as the Storyboard's Print Storyboard
        dialog does: ``page`` a4/a3/letter/tabloid, ``orientation`` portrait/landscape, ``per_row`` 1-6 cards, and
        whether cards show ``timing``, the ``camera`` line and Action/Dialogue (``notes``). Pages carry the board
        name, date and page numbers. No document change; returns ``path``, ``pages``, ``shots`` and ``bytes``."""
        return self.connection.call("storyboard_pdf", {
            "board": board, "path": os.fspath(path), "page": page, "orientation": orientation,
            "per_row": int(per_row), "show": {"timing": bool(timing), "camera": bool(camera), "notes": bool(notes)},
            "overwrite": bool(overwrite)})

    def storyboard_html(self, board: str, folder, *, shots: str = "videos", size: str = "1280", sound: bool = True,
                        open: bool = False):
        """Export the board as an interactive web page, as the Print Storyboard dialog's Export HTML does: into the
        absolute ``folder`` (created when missing) write ``shots/NN.mp4`` per shot (``shots="videos"``; a held
        shot is a still), ``posters/NN.jpg`` (the middle frame; a transparent artboard on its video's matte) and ``index.html``
        last. ``size`` is ``full`` (the shot artboard's size), ``half`` or ``1280`` (at most 1280 px wide);
        ``sound`` keeps each shot's audio; ``open`` opens the page in the system browser. Existing files of these
        names are replaced, others are kept. No document change; returns a receipt whose ``job_id`` the ``job``,
        ``job_result`` and ``job_cancel`` methods follow (``files``, ``index``, ``approximate_shots``)."""
        return self.connection.call("storyboard_html", {
            "board": board, "folder": os.fspath(folder), "shots": shots, "size": str(size), "sound": bool(sound),
            "open": bool(open)})

    def storyboard_voice(self, board: str, shots=None):
        """Generate voice-over, as the Storyboard's Generate Voice does: each shot's ``dialogue`` spoken by its
        ``voice`` (Kokoro, a separate download in the AI model manager; refused with ``not_available`` until it is
        installed), fitted to the shot's length by speaking faster or slower. ``shots`` lists shot IDs (default: every
        shot of the board; shots without a voice or dialogue are skipped). Finished clips replace each shot's previous
        voice clip as one undo step ("Generate Voice"). Returns a receipt whose ``job_id`` the ``job``, ``job_result``
        and ``job_cancel`` methods follow; the result's ``notes`` name lines too long for their shot and words
        spelled out because no dictionary had them."""
        params: dict = {"board": board}
        if shots is not None:
            params["shots"] = list(shots)
        return self.connection.call("storyboard_voice", params)

    def add_shots(self, target: str, sources, *, index: int | None = None, expected: dict | None = None, **options):
        """Add the artboards ``sources`` as shots at shot position ``index``; each lasts its source's playback range."""
        params: dict = {"target": target, "sources": list(sources)}
        if index is not None:
            params["index"] = int(index)
        return self._edit("add_shots", params, expected, options)

    def new_shot(self, target: str, *, index: int | None = None, expected: dict | None = None, **options):
        """A new artboard "Shot N" (the previous shot's settings and length, or 3 s) added as a shot at ``index``.
        Returns the new artboard as ``artboard`` and its shot in ``created``."""
        params: dict = {"target": target}
        if index is not None:
            params["index"] = int(index)
        return self._edit("new_shot", params, expected, options)

    def reorder_shots(self, target: str, shots, *, expected: dict | None = None, **options):
        """Play every shot of ``target`` once, in ``shots`` order, end to end from the earliest Parent In."""
        return self._edit("reorder_shots", {"target": target, "shots": list(shots)}, expected, options)

    def set_shot(self, target: str, shot: str, *, name: str | None = None, action: str | None = None,
                 dialogue: str | None = None, details: dict | None = None, start: float | None = None,
                 length: float | None = None, voice: str | None = None, expected: dict | None = None, **options):
        """Edit one shot; every given field changes in one undo step ("Edit Shot").

        ``name`` (nonblank, at most 256 bytes); ``action``/``dialogue`` (at most 4096 bytes each); ``voice`` (a
        Kokoro voice id such as ``af_heart``, or ``""`` for none);
        ``details`` maps detail group tokens to choice tokens (``None`` clears that group; groups not
        named keep their choice; ``shots()['vocabulary']`` lists them); ``start`` in seconds rolls the
        cut with the shot before (the first shot moves with every later shot); ``length`` in seconds
        ripples the later shots."""
        params: dict = {"target": target, "shot": shot}
        if name is not None:
            params["name"] = str(name)
        if action is not None:
            params["action"] = str(action)
        if dialogue is not None:
            params["dialogue"] = str(dialogue)
        if voice is not None:
            params["voice"] = str(voice)
        if details is not None:
            params["details"] = {str(group): None if choice is None else str(choice) for group, choice in details.items()}
        if start is not None:
            params["start"] = float(start)
        if length is not None:
            params["length"] = float(length)
        return self._edit("shot", params, expected, options)


class Create:
    """Object creation through the desktop's own creation commands (API-006).

    ``catalog()`` lists the creatable kinds (every shape primitive with its shared-catalog
    parameter properties, Null groups, 3D Layer, Pattern, Live Boolean, Cloner, the Generate
    modifiers and the deformers) and the kinds that need a canvas gesture. ``mode`` mirrors the
    modifier-key workflow: ``"selection_aware"`` (default: every non-shape kind wraps the
    references; shapes create normally), ``"normal"`` (no references), ``"child"``, ``"parent"`` (wrap) and
    ``"sibling"``. References are always explicit IDs, never the live selection; the created
    nodes replace the selection as on the desktop. One undo step per call; refusals change nothing.
    """

    def __init__(self, connection):
        self.connection = connection

    def catalog(self):
        return self.connection.call("creation_catalog")

    def object(self, kind: str, *, mode: str = "selection_aware", references: list[str] | None = None,
               primary: str | None = None, animation: str = "preserve_current", values: list[dict] | None = None,
               expected: dict | None = None, **options):
        """Create one catalog ``kind``; returns ``created`` IDs and their ``placements``. ``values`` are
        ``properties.edit`` edit objects applied to the created nodes in the same undo step."""
        params = {"kind": kind, "mode": mode, "references": list(references or []), "primary": primary,
                  "animation": animation,
                  "expected": expected if expected is not None else self.connection.call("document")["state"]}
        if values:
            params["values"] = list(values)
        return self.connection.mutate("create", params, **options)

    def group(self, references: list[str] | None = None, *, mode: str = "selection_aware", **options):
        return self.object("group", mode=mode, references=references, **options)

    def shape(self, primitive: str, *, mode: str = "normal", references: list[str] | None = None, **options):
        """``primitive`` is a catalog shape id without its prefix, e.g. ``"star"``."""
        return self.object("shape." + primitive, mode=mode, references=references, **options)


class Hierarchy:
    """Object Manager moves over explicit IDs (API-006): one ``Move Hierarchy`` undo step.

    Moves keep each object's world appearance. When a move affects transform animation,
    ``animation`` answers the desktop's parenting menu: ``"preserve_current"`` (default),
    ``"keep_local"``, ``"move_to_parent"`` or ``"preserve_world"``; an ineligible choice is
    refused with ``animation_mode_unavailable``. Cycles and locked hierarchies are refused.
    """

    def __init__(self, connection, create):
        self.connection = connection
        self.create = create

    def _move(self, targets, params, expected, options):
        params["targets"] = list(targets)
        params["expected"] = expected if expected is not None else self.connection.call("document")["state"]
        return self.connection.mutate("hierarchy_move", params, **options)

    def reparent(self, targets: list[str], parent: str | None, *, index: int | None = None,
                 artboard: str | None = None, animation: str = "preserve_current",
                 expected: dict | None = None, **options):
        """Move under ``parent`` (or an ``artboard`` root when ``parent`` is None) at the
        destination's current child slot ``index`` (default: last)."""
        params = {"parent": parent, "index": index, "animation": animation}
        if parent is None:
            params["artboard"] = artboard if artboard is not None else self.connection.call("document")["state"]["artboard"]
        elif artboard is not None:
            params["artboard"] = artboard
        return self._move(targets, params, expected, options)

    def reorder(self, targets: list[str], *, before: str | None = None, after: str | None = None,
                animation: str = "preserve_current", expected: dict | None = None, **options):
        """Place the targets directly before or after a sibling reference (any parent)."""
        return self._move(targets, {"before": before, "after": after, "animation": animation}, expected, options)

    def wrap(self, targets: list[str], kind: str = "group", *, animation: str = "preserve_current", **options):
        """Wrap the targets in a new parent (Alt-click creation), e.g. ``"group"`` or ``"cloner"``."""
        return self.create.object(kind, mode="parent", references=targets, animation=animation, **options)


class References:
    """Object references over explicit IDs through the desktop's own commands (API-007).

    ``describe`` lists each target's reference properties (the inspector pickers' Cloner,
    generator, deformer, Effector/Field and Mask references, plus an Instance's required
    ``instance.source``) with their validation rule (``accepts``), base and sampled values and
    keyed state, and for Instances their overrides, overridable fields and Make Master state.
    References are discrete: keys are always Step keys. Without ``frame`` a set follows the
    picker (Auto Key or an enabled track keys at the current frame); with ``frame`` it keys there
    without moving the playhead. Each call records at most one undo step; refusals change
    nothing (``not_found``, ``wrong_kind``, ``cycle``, ``required``, ``not_applicable``, ...).
    """

    def __init__(self, connection):
        self.connection = connection

    def describe(self, targets: list[str]):
        return self.connection.call("reference_describe", {"targets": list(targets)})

    def _edit(self, kind, targets, params, expected, options):
        params.update(kind=kind, targets=list(targets),
                      expected=expected if expected is not None else self.connection.call("document")["state"])
        return self.connection.mutate("reference_edit", params, **options)

    def set(self, targets: list[str], property: str, source: str | None, *, frame: float | None = None,
            expected: dict | None = None, **options):
        """Point ``property`` of every target at ``source`` (None clears an optional reference)."""
        return self._edit("set", targets, {"property": property, "source": source, "frame": frame}, expected, options)

    def clear(self, targets: list[str], property: str, **options):
        return self.set(targets, property, None, **options)

    def set_instance_source(self, instances: list[str], source: str, **options):
        """Swap the Instances' source (the Instance inspector's Reference / Master picker)."""
        return self.set(instances, "instance.source", source, **options)

    def make_master(self, instance: str, *, expected: dict | None = None, **options):
        """Exchange roles: the result's ``master`` is the new editable master at the Instance's
        place; the old source keeps its ID and becomes an Instance of it."""
        return self._edit("make_master", [instance], {}, expected, options)

    def localize(self, instances: list[str], properties: list[str], *, expected: dict | None = None, **options):
        """Give each Instance its own value (the value it shows now) for the source's fields."""
        return self._edit("localize", instances, {"properties": list(properties)}, expected, options)

    def unlocalize(self, instances: list[str], properties: list[str] | None = None, *,
                   expected: dict | None = None, **options):
        """Follow the master again for ``properties`` (every localized field when None)."""
        return self._edit("unlocalize", instances, {"properties": list(properties or [])}, expected, options)

    def reset_overrides(self, instances: list[str], *, expected: dict | None = None, **options):
        return self._edit("reset_overrides", instances, {}, expected, options)

    def clear_inactive_overrides(self, instances: list[str], *, expected: dict | None = None, **options):
        return self._edit("clear_inactive", instances, {}, expected, options)


class Generators:
    """Generators over explicit IDs through the desktop's own commands (API-008).

    ``catalog()`` lists the generator kinds outside ``create.catalog()`` (Blend, the Boolean
    operations, Point Generator/Cloud, Layout and the generator modifiers outside the Generate
    menu); ``create`` runs them with API-006's modes. ``describe`` reports each target's kind,
    mode, nested children and set references (its inputs), the latest published output and
    which commands apply. Parameters are ordinary properties (``document.properties``). Each
    call records at most one undo step; refusals change nothing.
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def catalog(self):
        return self.connection.call("generator_catalog")

    def describe(self, targets: list[str]):
        return self.connection.call("generator_describe", {"targets": list(targets)})

    def create(self, kind: str, *, references: list[str] | None = None, mode: str = "selection_aware",
               primary: str | None = None, animation: str = "preserve_current", values: list[dict] | None = None,
               expected: dict | None = None, **options):
        """Create one generator ``kind``; returns ``created`` IDs and their ``placements`` (``values`` as
        ``create.object``)."""
        params = {"kind": kind, "mode": mode, "references": list(references or []), "primary": primary,
                  "animation": animation, "expected": self._state(expected)}
        if values:
            params["values"] = list(values)
        return self.connection.mutate("generator_create", params, **options)

    def blend(self, sources: list[str], *, primary: str | None = None, **options):
        """Blend two or more geometry sources; ``primary`` (default: the last) is the final source."""
        return self.create("blend", references=sources, primary=primary, **options)

    def boolean(self, sources: list[str], operation: str = "union", **options):
        """Wrap the sources in a Live Boolean: union, difference, intersection, xor, compound or punch."""
        return self.create("boolean." + operation, references=sources, mode="parent", **options)

    def _edit(self, kind, targets, params, expected, options):
        params.update(kind=kind, targets=list(targets), expected=self._state(expected))
        return self.connection.mutate("generator_edit", params, **options)

    def collapse(self, targets: list[str], *, expected: dict | None = None, **options):
        """Collapse the current frame's result into editable curves or a point cloud (IDs kept)."""
        return self._edit("collapse", targets, {}, expected, options)

    def release(self, targets: list[str], *, preserve_animation: bool = True, expected: dict | None = None, **options):
        """Release the generators/groups: their children move up and become the selection."""
        return self._edit("release", targets, {"preserve_animation": preserve_animation}, expected, options)

    def make_editable_point_cloud(self, generator: str, *, expected: dict | None = None, **options):
        """Copy a Point Generator's evaluated points into a new editable Point Cloud (``created``)."""
        return self._edit("editable_point_cloud", [generator], {}, expected, options)

    def fit_layout_items(self, targets: list[str], *, expected: dict | None = None, **options):
        return self._edit("layout_fit", targets, {}, expected, options)

    def add_layout_variant(self, layout: str, name: str | None = None, *, expected: dict | None = None, **options):
        """Returns the new ``variant`` ID."""
        return self._edit("add_variant", [layout], {"name": name}, expected, options)

    def duplicate_layout_variant(self, layout: str, variant: str, *, expected: dict | None = None, **options):
        return self._edit("duplicate_variant", [layout], {"variant": variant}, expected, options)

    def rename_layout_variant(self, layout: str, variant: str, name: str, *, expected: dict | None = None, **options):
        return self._edit("rename_variant", [layout], {"variant": variant, "name": name}, expected, options)

    def remove_layout_variant(self, layout: str, variant: str, *, expected: dict | None = None, **options):
        return self._edit("remove_variant", [layout], {"variant": variant}, expected, options)


class Document:
    def __init__(self, connection):
        self.connection = connection
        self.properties = Properties(connection)
        self.transforms = Transforms(connection, self.properties)
        self.selection = Selection(connection)
        self.objects = Objects(connection)
        self.artboards = Artboards(connection)
        self.create = Create(connection)
        self.hierarchy = Hierarchy(connection, self.create)
        self.references = References(connection)
        self.generators = Generators(connection)
        self.deformers = Deformers(connection)
        self.fields = Fields(connection)
        self.paths = Paths(connection)
        self.strokes = Strokes(connection)
        self.text = Text(connection)
        self.appearance = Appearance(connection)
        self.styles = Styles(connection)
        self.effects = Effects(connection)
        self.timeline = Timeline(connection)
        self.output = Output(connection)
        self.printing = Printing(connection)
        self.export = Export(connection)
        self.media = Media(connection)
        from .materials import Materials
        self.materials = Materials(connection)
        self.swatches = Swatches(connection)
        from .data_sources import DataSources
        self.data_sources = DataSources(connection)
        self.libraries = Libraries(connection)
        self.graphs = Graphs(connection)
        self.paint, self.masks = Paint(connection), Masks(connection)
        self.drawings = Drawings(connection)
        self.motion = Motion(connection)
        self.editorial = Editorial(connection)
        self.scene = Scene(connection)
        self.interfaces = Interfaces(connection)
        self.constraints, self.rigs, self.point_tags = Constraints(connection), Rigs(connection), PointTags(connection)
        self.physics = Physics(connection)
        self.particles = Particles(connection)
        self.audio = Audio(connection)
        self.tracking = Tracking(connection)
        self.color = ColorManagement(connection)
        self.bones, self.poses = Bones(connection), Poses(connection)  # API-042
        self.characters = Characters(connection)  # retargeting R1
        self.retarget_maps = RetargetMaps(connection)  # retargeting R2
        self.dimensions, self.selection_objects = Dimensions(connection), SelectionObjects(connection)  # API-043

    def context(self):
        return self.connection.call("document")

    def catalog(self):
        """Read-only type catalog (SDK-1): per type token its ``family``, ``label``, ``create`` method/kind and the
        inspector-applicable property addresses of a default-created instance; ``properties`` describes each address
        (label, type, unit, range, enum ``choices``)."""
        return self.connection.call("catalog")

    def query(self, scope: str = "subtree", *, parent: str | None = None, limit: int = 100,
              cursor: str | None = None):
        """One side-effect-free page of authored artboards or hierarchy nodes.

        ``scope`` is ``"artboards"``, ``"children"`` (direct children of ``parent``) or
        ``"subtree"`` (preorder descendants of ``parent``, or the whole document). Pass the
        returned ``next_cursor`` to continue; it is refused with ``stale_context`` once the
        document or selection changed.
        """
        params = {"scope": scope, "limit": limit}
        if parent is not None:
            params["parent"] = parent
        if cursor is not None:
            params["cursor"] = cursor
        return self.connection.call("query", params)

    def query_all(self, scope: str = "subtree", *, parent: str | None = None, limit: int = 500):
        """All items of one consistent snapshot; raises ``stale_context`` if it changes mid-walk."""
        page = self.query(scope, parent=parent, limit=limit)
        items, state = list(page["items"]), page["state"]
        while page["next_cursor"]:
            page = self.query(scope, parent=parent, limit=limit, cursor=page["next_cursor"])
            items.extend(page["items"])
        return {"state": state, "items": items}

    def changes(self, since: dict, *, limit: int = 500):
        """Nodes changed since a state-token watermark. ``complete`` is false (with a
        ``reason``) when the bounded change log cannot answer; resynchronize with query()."""
        return self.connection.call("changes", {"since": since, "limit": limit})

    def edit_rectangle_batch(self, steps: list[dict], *, expected: dict | None = None, **options):
        return self.connection.mutate("rectangle_batch", {
            "expected": expected if expected is not None else self.context()["state"], "steps": steps}, **options)

    def inspect(self, targets: list[dict], *, consistency: str = "authored"):
        return self.connection.call("inspect", {"targets": targets, "consistency": consistency})

    def undo(self, expected: dict, **options):
        return self.connection.mutate("undo", {"expected": expected}, **options)

    def redo(self, expected: dict, **options):
        return self.connection.mutate("redo", {"expected": expected}, **options)

    def preview(self, frame: int, targets: list[dict], *, max_size: int = 512, expected: dict | None = None, **options):
        return self.connection.mutate("preview", {"frame": frame, "targets": targets, "max_size": max_size,
            "expected": expected if expected is not None else self.context()["state"]}, **options)


class Documents:
    """Project tabs through the desktop's own File handlers, without prompts.

    New and Open add an active project tab, as File > New/Open do (Open retires an untouched
    Untitled tab); ``activate`` switches tabs by the IDs that ``status()["projects"]`` lists.
    Only Close discards a project: with unsaved edits it refuses unless ``unsaved`` is
    ``"save"`` (save first) or ``"discard"``. Each mutation is guarded by ``expected``
    (defaults to the current state) and carries an operation ID.
    """

    def __init__(self, connection):
        self.connection = connection

    def status(self):
        """Side-effect-free path, name, dirty state, ``storage`` (``single_file``/``folder``, null while unsaved) and
        state token of the active document, plus every open tab (``projects``: id, path, name, dirty, active,
        storage)."""
        return self.connection.call("document_status")

    def backups(self, *, project: int | None = None, current_only: bool = False, limit: int | None = None):
        """What File > Restore from Backup lists: ``folders`` searched and ``backups`` newest first (path, document,
        UTC ``time``, size, ``current``: a backup of tab ``project``, default the active one). Side-effect free."""
        params = {"current_only": current_only, **({} if project is None else {"project": project}),
                  **({} if limit is None else {"limit": limit})}
        return self.connection.call("document_backups", params)

    def restore_backup(self, path, *, expected: dict | None = None, **options):
        """Open a listed backup as a new unsaved project tab; the backup and its document stay untouched."""
        return self._mutate("document_restore_backup", {"path": os.fspath(path)}, expected, options)

    def _mutate(self, method, params, expected, options):
        params["expected"] = expected if expected is not None else self.status()["state"]
        return self.connection.mutate(method, params, **options)

    def new(self, *, expected: dict | None = None, **options):
        return self._mutate("document_new", {}, expected, options)

    def open(self, path, *, expected: dict | None = None, **options):
        return self._mutate("document_open", {"path": os.fspath(path)}, expected, options)

    def activate(self, project: int, *, expected: dict | None = None, **options):
        return self._mutate("document_activate", {"project": project}, expected, options)

    def save(self, *, expected: dict | None = None, **options):
        return self._mutate("document_save", {}, expected, options)

    def save_as(self, path, *, overwrite: bool = False, storage: str | None = None, expected: dict | None = None,
                **options):
        """``storage`` ``"single_file"`` (a .vecto) or ``"folder"`` (``path`` names a new .vectoproject folder that
        receives Project.vecto); omitted, a new path is a single file and an existing folder project stays one."""
        params = {"path": os.fspath(path), "overwrite": overwrite, **({} if storage is None else {"storage": storage})}
        return self._mutate("document_save_as", params, expected, options)

    def close(self, *, unsaved: str = "refuse", expected: dict | None = None, **options):
        return self._mutate("document_close", {"unsaved": unsaved}, expected, options)


class Operations:
    def __init__(self, connection):
        self.connection = connection

    def get(self, operation_id: str):
        return self.connection.call("operation", {"operation_id": operation_id})

    def cancel(self, target_id: str, **options):
        return self.connection.mutate("operation_cancel", {"operation_id": target_id}, **options)


class Jobs:
    def __init__(self, connection):
        self.connection = connection

    def get(self, job_id: str):
        return self.connection.call("job", {"job_id": job_id})

    def cancel(self, job_id: str, **options):
        return self.connection.mutate("job_cancel", {"job_id": job_id}, **options)

    def result(self, job_id: str, *, timeout: float = 60) -> Preview:
        deadline = time.monotonic() + timeout
        while True:
            result = self.get(job_id)
            if result["status"] == "completed":
                # Large previews arrive in chunks that fit the native response limit.
                chunks = []
                offset = 0
                while True:
                    result = self.connection.call("job_result", {"job_id": job_id, "offset": offset})
                    chunk = base64.b64decode(result.pop("png_base64"), validate=True)
                    size = int(result.pop("png_size"))
                    if result.pop("png_offset") != offset or not chunk and offset < size:
                        raise VectoError("invalid_image", "Native preview returned an inconsistent PNG chunk")
                    chunks.append(chunk)
                    offset += len(chunk)
                    if offset >= size:
                        break
                png = b"".join(chunks)
                if not png.startswith(b"\x89PNG\r\n\x1a\n"):
                    raise VectoError("invalid_image", "Native preview did not return PNG bytes")
                return Preview(png, result)
            if result["status"] in ("cancelled", "failed"):
                raise VectoError(result["status"], result.get("message", result["status"]), result)
            if time.monotonic() >= deadline:
                raise TimeoutError(f"Preview {job_id} is still pending; query the same job ID")
            time.sleep(0.025)


def connect(instance_id: str, *, timeout: float = 5) -> Connection:
    """Attach exactly this launch identity; never silently choose another desktop."""
    for instance in instances():
        if instance.id == instance_id:
            return Connection(instance, timeout)
    raise VectoError("instance_unavailable", "The selected launch is no longer advertised; previous outcomes are unknown")
