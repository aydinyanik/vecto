"""MCP 2.3 stdio server. All document work goes through the public Python client."""
import base64
import json
from mcp.server.mcpserver import MCPServer
from mcp.types import ImageContent, TextContent, ToolAnnotations
from vecto import rpc

from . import appearance
from . import effects
from . import fields
from . import paths
from . import strokes
from . import text
from . import timeline
from . import output
from . import media
from . import libraries, interfaces
from . import data_sources
from . import audio, bones, color, constraints, creation, documents, drawings, editorial, graphs, motion, paint, particles, physics, scene, tracking

server = MCPServer("Vecto", version="0.1.0", subscriptions=False,
    instructions="Choose an explicit running instance before editing. Recover unknown operation IDs before retrying.")
_connection: rpc.Connection | None = None
READ = ToolAnnotations(read_only_hint=True, destructive_hint=False, idempotent_hint=True, open_world_hint=False)
JOB = ToolAnnotations(read_only_hint=True, destructive_hint=False, idempotent_hint=False, open_world_hint=False)
EDIT = ToolAnnotations(read_only_hint=False, destructive_hint=False, idempotent_hint=False, open_world_hint=False)
# Replacing/closing can discard edits only when unsaved="discard" is passed explicitly.
DESTRUCTIVE = ToolAnnotations(read_only_hint=False, destructive_hint=True, idempotent_hint=False, open_world_hint=False)


def attached(instance: str | None = None) -> rpc.Connection:
    if _connection is None or instance is not None and _connection.instance.id != instance:
        raise ValueError("Attach the requested native instance first")
    return _connection


def invoke(function, *args, **kwargs) -> dict:
    try:
        return function(*args, **kwargs)
    except rpc.OutcomeUnknown as error:
        return {"status": "outcome_unknown", "committed": None, "operation_id": error.operation_id,
                "method": error.method, "params": error.params, "error": {"code": error.code, "message": str(error)}}
    except rpc.VectoError as error:
        return {"status": "error", "error": {"code": error.code, "message": str(error)}, "native": error.response}


@server.tool(annotations=READ)
def vecto_instances() -> dict:
    """List advertised launch identities without disclosing their local credentials.

    Empty when no Vecto desktop is running or its Settings > Python & MCP connections are turned off.
    """
    return {"instances": [{"instance": i.id, "pid": i.pid, "protocol": i.protocol} for i in rpc.instances()]}


@server.tool(annotations=READ)
def vecto_attach(instance: str) -> dict:
    """Attach exactly this launch identity and negotiate native capabilities."""
    global _connection
    candidate = rpc.connect(instance)
    if _connection:
        _connection.close()
    _connection = candidate
    return {"instance": instance, "capabilities": candidate.capabilities, "document": candidate.document.context()}


@server.tool(annotations=READ)
def vecto_detach() -> dict:
    """Close this adapter's connection. Admitted native operations continue."""
    global _connection
    if _connection:
        _connection.close()
        _connection = None
    return {"status": "detached"}


@server.tool(annotations=READ)
def vecto_document() -> dict:
    """Read the committed document, selection, busy state and guarded-history token."""
    return invoke(attached().document.context)


@server.tool(annotations=READ)
def vecto_document_status() -> dict:
    """Read the active document's path, name, dirty state, storage (single_file/folder) and state token, read-only.

    projects lists every open tab (id, path, name, dirty, active, storage) for vecto_document_activate."""
    return invoke(attached().documents.status)


@server.tool(annotations=EDIT)
def vecto_document_new(expected: dict, operation_id: str | None = None) -> dict:
    """Add a new Untitled project tab and make it active; other tabs stay open, edits intact.

    Old state tokens become stale for the new active document. Never prompts."""
    return invoke(attached().documents.new, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_document_open(path: str, expected: dict, operation_id: str | None = None) -> dict:
    """Open an absolute .vecto path in a new active tab, like File > Open.

    An untouched empty Untitled active tab is retired (previous.closed); other tabs stay open."""
    return invoke(attached().documents.open, path, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_document_activate(project: int, expected: dict, operation_id: str | None = None) -> dict:
    """Switch to the open project tab with this ID (from vecto_document_status projects)."""
    return invoke(attached().documents.activate, project, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_document_save(expected: dict, operation_id: str | None = None) -> dict:
    """Save the active document to its current path; untitled documents need Save As."""
    return invoke(attached().documents.save, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_document_save_as(path: str, expected: dict, overwrite: bool = False, storage: str | None = None,
                           operation_id: str | None = None) -> dict:
    """Save to an absolute, normalized .vecto path (existing files need overwrite=true), or with storage="folder"
    create the new .vectoproject folder path holding Project.vecto and Paint/. storage="single_file" forces one file.

    The receipt reports the actual written path, its storage and the resulting clean/dirty state."""
    return invoke(attached().documents.save_as, path, overwrite=overwrite, storage=storage, expected=expected,
                  operation_id=operation_id)


@server.tool(annotations=DESTRUCTIVE)
def vecto_document_close(expected: dict, unsaved: str = "refuse", operation_id: str | None = None) -> dict:
    """Close the active project tab. Closing the last opens a new Untitled.

    With unsaved edits this refuses (unsaved_changes) unless unsaved is "save" (save to the
    current path first) or "discard"."""
    return invoke(attached().documents.close, unsaved=unsaved, expected=expected, operation_id=operation_id)


@server.tool(annotations=READ)
def vecto_properties() -> dict:
    """Describe the native size, position and fill properties supported by this slice."""
    return {"properties": attached().document.properties.describe()}


@server.tool(annotations=READ)
def vecto_property_describe(targets: list[str], properties: list[str] | None = None, prefix: str | None = None,
                            frame: float | None = None, space: str | None = None) -> dict:
    """Describe the inspector's shared properties of existing objects (1-64 node IDs).

    Without `properties` lists what the inspector shares for these targets (optionally only ids
    starting with `prefix`, e.g. "transform."); naming up to 64 properties adds per-target
    applicability, authored base and latest evaluated values, keyed and track-enabled state.
    Reports type, unit, range, choices, mixed/common value, animatable and keyed counts.
    frame: sampled values at that frame (the playhead does not move). space "world": transform
    channels add a per-target document-world `world` value.
    """
    return invoke(attached().document.properties.describe, targets, properties=properties, prefix=prefix,
                  frame=frame, space=space)


@server.tool(annotations=EDIT)
def vecto_property_edit(targets: list[str], edits: list[dict], expected: dict, frame: float | None = None,
                        interpolation: str = "linear", inapplicable: str = "skip", space: str = "local",
                        operation_id: str | None = None) -> dict:
    """Edit properties of 1-64 existing objects in one undo step, through the inspector's command.

    Each edit is {property, value, mode} with mode absolute/add/multiply, or {property, reset: true}.
    Values: {type:number,value}, {type:boolean,value}, {type:string,value} or
    {type:color,encoding:srgb,rgba:[r,g,b,a]}. Without `frame` the edit applies at the live
    frame exactly as the inspector does (Auto Key keys, keyed tracks, base edits); with `frame`
    it writes keys there without moving the playhead or touching base intent. As in the inspector,
    targets lacking a partial-selection property (primitive.*, stroke, opacity, ...) are skipped
    and reported (inapplicable="refuse" refuses instead); any other refused target refuses the
    whole call with per-target `refused` codes. space="world" maps transform.position.x/y.
    """
    return invoke(attached().document.properties.edit, targets, edits, frame=frame, interpolation=interpolation,
                  inapplicable=inapplicable, space=space, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_property_reset(targets: list[str], properties: list[str], expected: dict, frame: float | None = None,
                         operation_id: str | None = None) -> dict:
    """Reset properties that have a catalog default (transform channels) to that default in one undo step."""
    return invoke(attached().document.properties.reset, targets, properties, frame=frame, expected=expected,
                  operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_transform_set(targets: list[str], expected: dict, position: list[float] | None = None,
                        rotation: float | None = None, scale: list[float] | None = None,
                        origin: list[float] | None = None, mode: str = "absolute", space: str = "local",
                        frame: float | None = None, operation_id: str | None = None) -> dict:
    """Set (mode=absolute) or offset (mode=add) position [x,y], rotation (degrees), scale [x,y]
    and origin [x,y]. space="local" edits parent-local channels; space="world" accepts only
    position and maps a document-world point or delta through each target's parent."""
    return invoke(attached().document.transforms.set, targets, position=position, rotation=rotation, scale=scale,
                  origin=origin, mode=mode, space=space, frame=frame, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_transform_align(targets: list[str], edge: str, expected: dict, reference: str = "selection",
                          operation_id: str | None = None) -> dict:
    """Align targets' edges (left/horizontal_center/right/top/vertical_center/bottom) to their
    combined bounds (reference=selection, 2+ targets) or the active artboard, as one desktop step."""
    return invoke(attached().document.transforms.align, targets, edge, reference=reference, expected=expected,
                  operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_transform_distribute(targets: list[str], distribution: str, expected: dict,
                               operation_id: str | None = None) -> dict:
    """Distribute horizontal_centers/vertical_centers/horizontal_gaps/vertical_gaps across 3+ targets."""
    return invoke(attached().document.transforms.distribute, targets, distribution, expected=expected,
                  operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_transform_tool_settings(keep_children_in_place: bool | None = None) -> dict:
    """Read the canvas Move/Rotate/Scale tool options, or set keep_children_in_place (the checkbox beside the
    canvas mode switch): while true, canvas Move, Rotate and Scale gestures leave the transformed objects'
    unselected children where they are. A tool option, not a document change (no undo, no expected state);
    scripted transform edits are not affected. Returns {keep_children_in_place}."""
    transforms = attached().document.transforms
    if keep_children_in_place is None:
        return invoke(transforms.tool_settings)
    return invoke(transforms.set_keep_children_in_place, keep_children_in_place)


@server.tool(annotations=EDIT)
def vecto_transform_mirror(targets: list[str], expected: dict, axis: str = "horizontal",
                           operation_id: str | None = None) -> dict:
    """Mirror targets horizontally or vertically about their combined center, as the desktop does."""
    return invoke(attached().document.transforms.mirror, targets, axis, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_transform_rotate_90(targets: list[str], expected: dict, direction: str = "clockwise",
                              operation_id: str | None = None) -> dict:
    """Rotate targets 90 degrees clockwise or counterclockwise about their combined center."""
    return invoke(attached().document.transforms.rotate_90, targets, direction, expected=expected,
                  operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_rectangle_batch(steps: list[dict], expected: dict, operation_id: str | None = None) -> dict:
    """Create one root rectangle, set base properties and author explicit keys in one undo entry.

    Begin with {kind:create,target:alias}; set/key steps refer to that alias. Values are
    {type:number,value:...} or {type:color,encoding:srgb,rgba:[r,g,b,a]}. Keys include
    frame and interpolation (linear/step/spline). Pass the current document state token.
    Reuse operation_id and identical input to recover an ambiguous attempt.
    """
    return invoke(attached().document.edit_rectangle_batch, steps, expected=expected, operation_id=operation_id)


@server.tool(annotations=READ)
def vecto_inspect(targets: list[dict], consistency: str = "authored") -> dict:
    """Read explicit owner/property targets from authored or latest_published intent without seeking."""
    return invoke(attached().document.inspect, targets, consistency=consistency)


@server.tool(annotations=READ)
def vecto_query(scope: str = "subtree", parent: str | None = None, limit: int = 100, cursor: str | None = None) -> dict:
    """List artboards or hierarchy nodes (id, kind, precise type, family, name, parent, visibility, locks, selection)
    one page at a time; vecto_catalog describes each type.

    scope: "artboards", "children" (of parent) or "subtree" (of parent, or the whole document).
    limit is at most 500. Continue with next_cursor; a cursor from an older document or
    selection state is refused with stale_context. Never changes selection or the playhead."""
    return invoke(attached().document.query, scope, parent=parent, limit=limit, cursor=cursor)


@server.tool(annotations=READ)
def vecto_catalog(types: list[str] | None = None) -> dict:
    """Object types by precise type token (the vecto_query item "type"): families maps every token to its family.
    For the named types, types lists label, create method/kind and applicable property addresses, and properties
    describes those addresses (label, type, unit, range, enum choices)."""
    catalog = invoke(attached().document.catalog)
    if "error" in catalog:
        return catalog
    entries = {entry["type"]: entry for entry in catalog["types"]}
    chosen = {name: entries[name] for name in types or [] if name in entries}
    addresses = {address for entry in chosen.values() for address in entry["properties"]}
    return {"families": {name: entry["family"] for name, entry in entries.items()}, "types": chosen,
            "properties": {address: catalog["properties"][address] for address in sorted(addresses)}}


@server.tool(annotations=READ)
def vecto_changes(since: dict, limit: int = 500) -> dict:
    """Node IDs changed since a state token (from vecto_document or a receipt), newest first.

    complete=false with a reason (history_restored, document_replaced, future_watermark, log_gap),
    or with truncated=true, means the bounded change log cannot answer fully: resynchronize
    with vecto_query and continue from the returned current token."""
    return invoke(attached().document.changes, since, limit=limit)


@server.tool(annotations=EDIT)
def vecto_selection_replace(targets: list[str], expected: dict, primary: str | None = None,
                            operation_id: str | None = None) -> dict:
    """Select exactly these node IDs (at most 256), like a plain click; primary defaults to the last.

    Unknown, hidden or selection-locked targets refuse the whole call with a per-target list.
    A changed selection is one "Select Objects" step in the desktop undo stack."""
    return invoke(attached().document.selection.replace, targets, primary=primary, expected=expected,
                  operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_selection_add(targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
    """Add node IDs to the selection, like Shift-click; the last one becomes primary."""
    return invoke(attached().document.selection.add, targets, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_selection_toggle(targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
    """Toggle node IDs in order, like Ctrl-click: selected ones are removed, others added."""
    return invoke(attached().document.selection.toggle, targets, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_selection_clear(expected: dict, operation_id: str | None = None) -> dict:
    """Deselect everything (Select None)."""
    return invoke(attached().document.selection.clear, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_selection_primary(target: str, expected: dict, operation_id: str | None = None) -> dict:
    """Make an already-selected node the primary (the one the inspector and gizmo follow)."""
    return invoke(attached().document.selection.set_primary, target, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_object_rename(targets: list[str], name: str, expected: dict, operation_id: str | None = None) -> dict:
    """Rename objects (nonblank, at most 256 bytes) as one Object Manager undo step."""
    return invoke(attached().document.objects.rename, targets, name, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_object_duplicate(targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
    """Duplicate objects with their children, placed after the targets (Duplicate Objects).

    Returns created root IDs and a source->copy mapping (roots, then descendants; bounded);
    the copies become the selection, as on the desktop."""
    return invoke(attached().document.objects.duplicate, targets, expected=expected, operation_id=operation_id)


@server.tool(annotations=DESTRUCTIVE)
def vecto_object_delete(targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
    """Delete objects and their children as one undo step; hierarchy-locked targets are refused."""
    return invoke(attached().document.objects.delete, targets, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_object_create_instances(targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
    """Create linked Instances of the targets after them (Create Linked Instances, one undo step).

    An Instance renders its source live; mapping pairs each source root with its Instance."""
    return invoke(attached().document.objects.create_instances, targets, expected=expected,
                  operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_object_set_enabled(targets: list[str], enabled: bool, expected: dict, frame: float | None = None,
                             operation_id: str | None = None) -> dict:
    """Enable or bypass objects; a bypassed generator or modifier shows its child sources.

    Without frame this follows Auto Key and keyed tracks at the current frame; with frame it
    keys (Step) at that frame without moving the playhead or changing the base value."""
    return invoke(attached().document.objects.set_enabled, targets, enabled, frame=frame, expected=expected,
                  operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_object_set_visibility(targets: list[str], visibility: str, expected: dict, frame: float | None = None,
                                operation_id: str | None = None) -> dict:
    """Set visibility to inherit/on/off; keying follows the same rules as vecto_object_set_enabled."""
    return invoke(attached().document.objects.set_visibility, targets, visibility, frame=frame, expected=expected,
                  operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_object_set_locks(targets: list[str], expected: dict, selection: bool | None = None,
                           transform: bool | None = None, hierarchy: bool | None = None,
                           full_branch: bool | None = None, alpha: bool | None = None,
                           operation_id: str | None = None) -> dict:
    """Set the named lock scopes on objects; omitted scopes keep their state. A selection lock
    makes canvas and API selection refuse the object; a hierarchy lock blocks deletion. ``alpha``
    is Protect Alpha (Paint Layers and Drawing Layers only): painting and fills change only the
    color of pixels that already show, and erasing, deleting or moving pixels is refused."""
    scopes = {k: v for k, v in {"selection": selection, "transform": transform, "hierarchy": hierarchy,
                                "full_branch": full_branch, "alpha": alpha}.items() if v is not None}
    return invoke(attached().document.objects.set_locks, targets, expected=expected, operation_id=operation_id, **scopes)


@server.tool(annotations=READ)
def vecto_create_catalog() -> dict:
    """Creatable kinds (shape.<primitive> with their parameter properties, material, group, layer_3d, pattern,
    live_boolean, cloner, modifier.generate.<name>, modifier.deformer.<name>), each kind's
    selection-aware default, the insertion modes,
    the animation-parenting choices, and kinds that need a canvas gesture (not creatable here)."""
    return invoke(attached().document.create.catalog)


@server.tool(annotations=EDIT)
def vecto_create_object(kind: str, expected: dict, mode: str = "selection_aware",
                        references: list[str] | None = None, primary: str | None = None,
                        animation: str = "preserve_current", values: list[dict] | None = None,
                        operation_id: str | None = None) -> dict:
    """Create one catalog kind as one undo step through the desktop's creation command; values
    (vecto_property_edit edit objects) are set on the created nodes in the same step.

    mode: selection_aware (wraps references for every non-shape kind; shapes create normally), normal (no references; active artboard root), child (one under each reference),
    parent (one wrapper around the references), sibling (one after each reference). References
    are explicit IDs, never the live selection. Returns created IDs and placements
    (artboard, parent, index); the created nodes become the selection."""
    return invoke(attached().document.create.object, kind, mode=mode, references=references, primary=primary,
                  animation=animation, values=values, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_create_group(expected: dict, references: list[str] | None = None, mode: str = "selection_aware",
                       operation_id: str | None = None) -> dict:
    """Create a Null group; with references (selection-aware or parent) it wraps them, keeping
    their world appearance."""
    return invoke(attached().document.create.group, references, mode=mode, expected=expected,
                  operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_hierarchy_reparent(targets: list[str], expected: dict, parent: str | None = None,
                             index: int | None = None, artboard: str | None = None,
                             animation: str = "preserve_current", operation_id: str | None = None) -> dict:
    """Move objects under parent (or the artboard root when parent is null) at the destination's
    current child slot index (default last), keeping world appearance (Move Hierarchy).
    Cycles and locked hierarchies are refused; animation answers the parenting choice."""
    return invoke(attached().document.hierarchy.reparent, targets, parent, index=index, artboard=artboard,
                  animation=animation, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_hierarchy_reorder(targets: list[str], expected: dict, before: str | None = None,
                            after: str | None = None, operation_id: str | None = None) -> dict:
    """Place objects directly before or after a sibling reference (exactly one of before/after)."""
    return invoke(attached().document.hierarchy.reorder, targets, before=before, after=after,
                  expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_hierarchy_wrap(targets: list[str], expected: dict, kind: str = "group",
                         animation: str = "preserve_current", operation_id: str | None = None) -> dict:
    """Wrap objects in one new parent of a catalog kind (group, cloner, live_boolean,
    modifier.deformer.*), as Alt-click creation does."""
    return invoke(attached().document.hierarchy.wrap, targets, kind, animation=animation, expected=expected,
                  operation_id=operation_id)


@server.tool(annotations=READ)
def vecto_reference_describe(targets: list[str]) -> dict:
    """Each target's object references: property, label, accepts (validation rule), required,
    value/sampled (UUID or null), referenced name, keyed, animatable (Step keys only); for
    Instances also source, overrides, overridable fields and whether Make Master is available."""
    return invoke(attached().document.references.describe, targets)


@server.tool(annotations=EDIT)
def vecto_reference_set(targets: list[str], property: str, expected: dict, source: str | None = None,
                        frame: float | None = None, operation_id: str | None = None) -> dict:
    """Set (or clear with source=null) one reference property of every target as one undo step,
    through the inspector picker's command. property is a reference from vecto_reference_describe
    or instance.source (required, cannot be cleared). Without frame it follows Auto Key/existing
    tracks at the current frame; with frame it adds a Step key there. Refuses wrong_kind, cycle,
    not_found, not_applicable."""
    return invoke(attached().document.references.set, targets, property, source, frame=frame,
                  expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_reference_make_master(instance: str, expected: dict, operation_id: str | None = None) -> dict:
    """Make an Instance the editable master (Make Instance Master): returns master, the new ID at the
    Instance's place; the old source keeps its ID and becomes an Instance. Refuses keyed_source and
    has_overrides."""
    return invoke(attached().document.references.make_master, instance, expected=expected,
                  operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_reference_localize(instances: list[str], properties: list[str], expected: dict,
                             operation_id: str | None = None) -> dict:
    """Localize source fields on Instances: each keeps the value it shows now as its own override
    (reference fields are not overridable)."""
    return invoke(attached().document.references.localize, instances, properties, expected=expected,
                  operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_reference_unlocalize(instances: list[str], expected: dict, properties: list[str] | None = None,
                               operation_id: str | None = None) -> dict:
    """Unlocalize: the Instances follow the master again for properties (every localized field when null)."""
    return invoke(attached().document.references.unlocalize, instances, properties, expected=expected,
                  operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_reference_reset_overrides(instances: list[str], expected: dict, inactive_only: bool = False,
                                    operation_id: str | None = None) -> dict:
    """Remove every override of the Instances (Reset All Overrides), or with inactive_only only the
    dormant ones whose node left the source (Clear Inactive Overrides)."""
    references = attached().document.references
    function = references.clear_inactive_overrides if inactive_only else references.reset_overrides
    return invoke(function, instances, expected=expected, operation_id=operation_id)


@server.tool(annotations=READ)
def vecto_generator_catalog() -> dict:
    """Generator kinds not in vecto_create_catalog: blend, boolean.<union|difference|intersection|xor|
    compound|punch>, point_generator, point_cloud, layout and modifier.generate.<name> generators."""
    return invoke(attached().document.generators.catalog)


@server.tool(annotations=READ)
def vecto_generator_describe(targets: list[str]) -> dict:
    """Each target's generator kind and mode, inputs (nested children in order, set picker
    references), output from the latest published frame (items, bounds, points, pending) and which
    commands apply (collapse, releasable, editable_point_cloud, layout_item, layout variants)."""
    return invoke(attached().document.generators.describe, targets)


@server.tool(annotations=EDIT)
def vecto_generator_create(kind: str, expected: dict, references: list[str] | None = None,
                           mode: str = "selection_aware", primary: str | None = None,
                           animation: str = "preserve_current", operation_id: str | None = None) -> dict:
    """Create a vecto_generator_catalog kind over explicit references as one undo step (modes as
    vecto_create_object). blend needs selection_aware and 2+ geometry references; primary (default
    the last) is the final source."""
    return invoke(attached().document.generators.create, kind, references=references, mode=mode, primary=primary,
                  animation=animation, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_generator_collapse(targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
    """Collapse (Current Frame): replace each generator's live result at the current frame with
    editable curves or a point cloud, keeping its ID. Refuses not_collapsible with the reason."""
    return invoke(attached().document.generators.collapse, targets, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_generator_release(targets: list[str], expected: dict, preserve_animation: bool = True,
                            operation_id: str | None = None) -> dict:
    """Release generators/groups: their children move up a level and become the selection."""
    return invoke(attached().document.generators.release, targets, preserve_animation=preserve_animation,
                  expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_generator_editable_point_cloud(generator: str, expected: dict, operation_id: str | None = None) -> dict:
    """Copy a Point Generator's evaluated points into a new editable Point Cloud (created); the generator stays."""
    return invoke(attached().document.generators.make_editable_point_cloud, generator, expected=expected,
                  operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_generator_layout(action: str, targets: list[str], expected: dict, variant: str | None = None,
                           name: str | None = None, operation_id: str | None = None) -> dict:
    """Layout commands. action: fit_items (Layout item targets), or on one Layout target add_variant
    (optional name; returns variant), duplicate_variant, rename_variant (name) or remove_variant (variant ID)."""
    generators = attached().document.generators
    options = {"expected": expected, "operation_id": operation_id}
    if action == "fit_items":
        return invoke(generators.fit_layout_items, targets, **options)
    if action not in ("add_variant", "duplicate_variant", "rename_variant", "remove_variant") or len(targets) != 1:
        return {"status": "error", "error": {"code": "invalid_request",
                                             "message": "Use a known action; variant actions take one Layout"}}
    layout = targets[0]
    if action == "add_variant":
        return invoke(generators.add_layout_variant, layout, name, **options)
    if action == "rename_variant":
        return invoke(generators.rename_layout_variant, layout, variant, name, **options)
    function = generators.duplicate_layout_variant if action == "duplicate_variant" else generators.remove_layout_variant
    return invoke(function, layout, variant, **options)


@server.tool(annotations=READ)
def vecto_deformer_describe(targets: list[str]) -> dict:
    """Each deformer's kind, Affects (targets, default, Material Mapping availability), space, cage,
    scope (children = nested inputs; parent/artboard = leaf modifier, with the ordered deformer stack
    and index), the deformed branch's latest published output, Grid Warp knots, Noise remap points
    and Envelope corners. Add with vecto_create_object kind modifier.deformer.<name>, reorder with
    vecto_hierarchy_reorder, edit parameters with vecto_property_edit and references with vecto_reference_set."""
    return invoke(attached().document.deformers.describe, targets)


@server.tool(annotations=EDIT)
def vecto_deformer_reset_targets(targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
    """Reset Affects of the deformers to each kind's default (keys through Auto Key/an enabled track)."""
    return invoke(attached().document.deformers.reset_targets, targets, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_deformer_grid_warp(deformer: str, knots: list[dict], expected: dict, operation_id: str | None = None) -> dict:
    """Move/reshape one Grid Warp's knots: each {id, position?, handle_u?, handle_v?, linked?, reset?}
    with {x, y} normalized cage points (ids from vecto_deformer_describe). Omitted knots and fields keep
    their current-frame values; reset restores the identity knot. Keys follow Auto Key/enabled tracks."""
    return invoke(attached().document.deformers.edit_grid_warp, deformer, knots, expected=expected,
                  operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_deformer_noise_remap(targets: list[str], points: list[dict], expected: dict, replace_values: bool = False,
                               operation_id: str | None = None) -> dict:
    """Edit the Noise value remap (first target primary): points {id?, position?, value?, in_handle?,
    out_handle?, linked?}; ids are the primary's point IDs, a point without id is new."""
    return invoke(attached().document.deformers.set_noise_remap, targets, points, replace_values=replace_values,
                  expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_deformer_envelope(action: str, targets: list[str], expected: dict, mode: str | None = None,
                            component: int | None = None, operation_id: str | None = None) -> dict:
    """Envelope commands. action: coordinates (mode normalized|destinations; content stays in place,
    kept counts keyed Envelopes) or reset_corner (component 0..7: TL x, TL y, TR x, TR y, BR x, BR y, BL x, BL y)."""
    deformers = attached().document.deformers
    options = {"expected": expected, "operation_id": operation_id}
    if action == "coordinates" and mode is not None:
        return invoke(deformers.set_envelope_coordinates, targets, mode, **options)
    if action == "reset_corner" and component is not None:
        return invoke(deformers.reset_envelope_corner, targets, component, **options)
    return {"status": "error", "error": {"code": "invalid_request",
                                         "message": "Use coordinates with mode or reset_corner with component"}}


@server.tool(annotations=READ)
def vecto_artboard_list() -> dict:
    """The document's artboards in order (id, name, size via vecto_query scope=artboards)."""
    return invoke(lambda: {"artboards": attached().document.artboards.list()})


@server.tool(annotations=EDIT)
def vecto_artboard_create(expected: dict, operation_id: str | None = None) -> dict:
    """Create an artboard after the active one and make it active; returns its ID as artboard."""
    return invoke(attached().document.artboards.create, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_artboard_duplicate(target: str, expected: dict, operation_id: str | None = None) -> dict:
    """Duplicate an artboard with its contents; the copy becomes active."""
    return invoke(attached().document.artboards.duplicate, target, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_artboard_activate(target: str, expected: dict, operation_id: str | None = None) -> dict:
    """Make an artboard the active editing context. This records no undo step (history.recorded false)."""
    return invoke(attached().document.artboards.activate, target, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_artboard_rename(target: str, name: str, expected: dict, operation_id: str | None = None) -> dict:
    """Rename an artboard (nonblank, at most 256 bytes)."""
    return invoke(attached().document.artboards.rename, target, name, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_artboard_resize(target: str, width: float, height: float, expected: dict, anchor: str = "center",
                          operation_id: str | None = None) -> dict:
    """Resize an artboard (document units, 0 < size <= 1e6) about an anchor
    (top_left ... bottom_right); contents keep their document position as on the desktop."""
    return invoke(attached().document.artboards.resize, target, width, height, anchor=anchor, expected=expected,
                  operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_artboard_fit(target: str, expected: dict, objects: list[str] | None = None,
                       operation_id: str | None = None) -> dict:
    """Edit > Resize Artboard: the artboard takes the selection box of objects at the current frame,
    or of everything it shows when objects is omitted. The artwork stays on the canvas."""
    return invoke(attached().document.artboards.fit, target, objects, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_artboard_reorder(target: str, index: int, expected: dict, operation_id: str | None = None) -> dict:
    """Move an artboard to a zero-based position in the artboard order."""
    return invoke(attached().document.artboards.reorder, target, index, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_artboard_set_columns(columns: int, expected: dict, operation_id: str | None = None) -> dict:
    """Set how many artboards go in each row of the document's artboard grid (1-64). Artboards always
    lie in this grid in their list order, so they never overlap; one undo step."""
    return invoke(attached().document.artboards.set_columns, columns, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_artboard_move(artboards: list[str], expected: dict, index: int | None = None,
                        operation_id: str | None = None) -> dict:
    """Move artboards (kept in list order) to grid position ``index`` among the other artboards, as
    dragging them on the canvas does; without ``index`` they go to the end. One undo step."""
    return invoke(attached().document.artboards.move, artboards, index, expected=expected, operation_id=operation_id)


@server.tool(annotations=DESTRUCTIVE)
def vecto_artboard_delete(target: str, expected: dict, operation_id: str | None = None) -> dict:
    """Delete an artboard and its contents as one undo step; the final artboard is refused."""
    return invoke(attached().document.artboards.delete, target, expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_artboard_set_page(target: str, expected: dict, transparent: bool | None = None,
                            seamless: str | None = None, operation_id: str | None = None) -> dict:
    """Page settings, one per call: toggle the artboard's transparent background (the retained color is
    kept), or set seamless (off|both|horizontal|vertical): the edges across which the artboard tiles."""
    return invoke(attached().document.artboards.set_page, target, transparent=transparent, seamless=seamless,
                  expected=expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_artboard_place(target: str, source: str, expected: dict, parent: str | None = None,
                         index: int | None = None, operation_id: str | None = None) -> dict:
    """Place the artboard source as an Artboard Instance on target under parent (a node on target; omitted:
    the artboard root) at child index (omitted: last), timed like Place Artboard. created holds the new
    instance, which becomes selected. Refusals: not_found, invalid_request (parent on another artboard),
    out_of_range (index), locked, cycle (an artboard placed into itself or a composition dependency cycle)."""
    return invoke(attached().document.artboards.place, target, source, parent=parent, index=index,
                  expected=expected, operation_id=operation_id)


@server.tool(annotations=READ)
def vecto_artboard_shots(board: str) -> dict:
    """A storyboard board's shots (its top-level Artboard Instances) in play order: id, name, source and
    source_name (the shot's artboard), in_seconds, out_seconds, length, action, dialogue, voice, voice_state
    (none/missing/current/stale), voice_clip, details (set
    detail groups: group token to choice token), camera (the card's camera line), locked; at most 256.
    vocabulary lists every detail group (token, label) with its choices (token, label, abbreviation,
    description)."""
    return invoke(attached().document.artboards.shots, board)


@server.tool(annotations=JOB)
def vecto_artboard_storyboard_pdf(board: str, path: str, page: str = "a4", orientation: str = "portrait",
                                  per_row: int = 3, timing: bool = True, camera: bool = True, notes: bool = True,
                                  overwrite: bool = False) -> dict:
    """Save a storyboard board's shot cards as a PDF at an absolute .pdf path, as Print Storyboard does: page
    a4|a3|letter|tabloid, orientation portrait|landscape, per_row 1-6 cards per row, and whether cards show
    timing, the camera line and Action/Dialogue (notes). Pages carry the board name, date and page numbers.
    No document change. Refusals: not_found, invalid_path, file_exists (pass overwrite), not_applicable (no
    shots), out_of_range (per_row)."""
    return invoke(attached().document.artboards.storyboard_pdf, board, path, page=page, orientation=orientation,
                  per_row=per_row, timing=timing, camera=camera, notes=notes, overwrite=overwrite)


@server.tool(annotations=JOB)
def vecto_artboard_storyboard_html(board: str, folder: str, shots: str = "videos", size: str = "1280",
                                   sound: bool = True, open: bool = False) -> dict:
    """Export a storyboard board as an interactive web page into an absolute folder, as Print Storyboard ›
    Export HTML does: shots/NN.mp4 per shot (shots videos|stills; a held shot is a still), posters/NN.jpg (the
    middle frame) and index.html written last. size full|half|1280 (at most 1280 px wide); sound keeps each
    shot's audio; open opens the page in the system browser. Existing files of these names are replaced. No
    document change; returns job_id (follow with vecto_job / vecto_job_cancel). Refusals: not_found,
    invalid_path, not_applicable (no shots), busy (an export is running)."""
    return invoke(attached().document.artboards.storyboard_html, board, folder, shots=shots, size=size,
                  sound=sound, open=open)


@server.tool(annotations=EDIT)
def vecto_artboard_storyboard_voice(board: str, shots: list[str] | None = None) -> dict:
    """Generate storyboard voice-over, as the Storyboard's Generate Voice does: each shot's dialogue spoken by its
    voice (set with vecto_artboard_set_shot voice), fitted to the shot's length by speaking faster or slower. shots
    lists shot IDs (default: every shot of the board; shots without voice or dialogue are skipped). Finished clips
    replace the shots' previous voice clips as one undo step ("Generate Voice"). Returns job_id (follow with
    vecto_job / vecto_job_cancel); the result's notes name lines too long for their shot and spelled-out words.
    Refusals: not_found, not_available (the Kokoro voice model is not installed: the user installs it in the AI
    model manager), not_applicable (no shot has a voice and dialogue), busy (voices are being generated)."""
    return invoke(attached().document.artboards.storyboard_voice, board, shots)


@server.tool(annotations=EDIT)
def vecto_artboard_add_shots(target: str, sources: list[str], expected: dict, index: int | None = None,
                             operation_id: str | None = None) -> dict:
    """Add 1-256 artboards as shots of the board target at shot position index (omitted: last; clamped).
    Each lasts its source's playback range and the shots play end to end. created holds the new shots."""
    return invoke(attached().document.artboards.add_shots, target, sources, index=index, expected=expected,
                  operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_artboard_new_shot(target: str, expected: dict, index: int | None = None,
                            operation_id: str | None = None) -> dict:
    """Create an artboard "Shot N" (the previous shot's settings and length, or 3 seconds) and add it as a
    shot of target at index (omitted: last). artboard is the new artboard; created holds its shot."""
    return invoke(attached().document.artboards.new_shot, target, index=index, expected=expected,
                  operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_artboard_reorder_shots(target: str, shots: list[str], expected: dict,
                                 operation_id: str | None = None) -> dict:
    """Play every shot of target once in this order (shot IDs from vecto_artboard_shots), end to end from
    the earliest Parent In."""
    return invoke(attached().document.artboards.reorder_shots, target, shots, expected=expected,
                  operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_artboard_set_shot(target: str, shot: str, expected: dict, name: str | None = None,
                            action: str | None = None, dialogue: str | None = None,
                            details: dict | None = None, start: float | None = None,
                            length: float | None = None, voice: str | None = None,
                            operation_id: str | None = None) -> dict:
    """Edit one shot of the board target; every given field changes in one undo step ("Edit Shot").

    name: nonblank, at most 256 bytes. action, dialogue: at most 4096 bytes each. voice: the Kokoro voice
    that speaks the dialogue (af_heart, am_michael, bf_emma, bm_george, ... ; "" for none). details: detail group
    token to choice token (null clears that group; groups not named keep theirs; vecto_artboard_shots
    lists the vocabulary). start: seconds; rolls the cut with the shot before (that shot ends there;
    this shot keeps the source time of every frame it still covers); on the first shot it moves the shot
    and every later shot by the change. length: seconds, 0 < length <= 1e6; later shots move by the change."""
    return invoke(attached().document.artboards.set_shot, target, shot, name=name, action=action,
                  dialogue=dialogue, details=details, start=start, length=length, voice=voice,
                  expected=expected, operation_id=operation_id)


@server.tool(annotations=JOB)
def vecto_preview(frame: int, targets: list[dict], expected: dict, max_size: int = 512,
                  operation_id: str | None = None) -> dict:
    """Capture a requested-frame Final PNG job and sampled values without changing the live playhead.

    targets are 1 to 64 entries naming objects to sample, and need at least one even for a whole-frame look.
    A document holding video, audio or streamed sources is refused (unsupported_content): use vecto_export with
    kind "still" and its frame instead. max_size bounds the long edge in pixels (1..4096); larger images cost more
    image tokens."""
    return invoke(attached().document.preview, frame, targets, expected=expected, max_size=max_size, operation_id=operation_id)


@server.tool(annotations=READ)
def vecto_job(job_id: str) -> dict:
    """Read native preview progress and original provenance, including context_changed."""
    return invoke(attached().jobs.get, job_id)


@server.tool(annotations=READ)
def vecto_preview_image(job_id: str) -> list[TextContent | ImageContent]:
    """Return actual PNG image content and same-capture metadata. Results expire after 60 seconds."""
    preview = attached().jobs.result(job_id)
    uri = f"vecto://{attached().instance.id}/previews/{job_id}"
    return [TextContent(text=json.dumps({**preview.metadata, "uri": uri})),
            ImageContent(data=base64.b64encode(preview.png).decode("ascii"), mime_type="image/png")]


@server.tool(annotations=EDIT)
def vecto_job_cancel(job_id: str, operation_id: str | None = None) -> dict:
    """Request native job cancellation; a completed result stays completed."""
    return invoke(attached().jobs.cancel, job_id, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_undo(expected: dict, operation_id: str | None = None) -> dict:
    """Undo only at the expected document/history/context token."""
    return invoke(attached().document.undo, expected, operation_id=operation_id)


@server.tool(annotations=EDIT)
def vecto_redo(expected: dict, operation_id: str | None = None) -> dict:
    """Redo only at the expected document/history/context token, preserving object IDs."""
    return invoke(attached().document.redo, expected, operation_id=operation_id)


@server.tool(annotations=READ)
def vecto_operation(operation_id: str) -> dict:
    """Recover a native receipt after disconnect or adapter restart; unknown is never proof of no commit."""
    return invoke(attached().operations.get, operation_id)


@server.tool(annotations=EDIT)
def vecto_operation_cancel(target_id: str, operation_id: str | None = None) -> dict:
    """Cancel a still-queued native operation, or return its already-terminal truth."""
    return invoke(attached().operations.cancel, target_id, operation_id=operation_id)


@server.resource("vecto://{instance}/document", mime_type="application/json")
def document_resource(instance: str) -> str:
    return json.dumps(attached(instance).document.context())


@server.resource("vecto://{instance}/properties", mime_type="application/json")
def properties_resource(instance: str) -> str:
    return json.dumps(attached(instance).document.properties.describe())


@server.resource("vecto://{instance}/previews/{job_id}", mime_type="image/png")
def preview_resource(instance: str, job_id: str) -> bytes:
    return attached(instance).jobs.result(job_id).png


@server.prompt()
def animated_rectangle() -> str:
    """Guide an atomic, explicitly attached animated-rectangle edit and snapshot preview."""
    return ("List instances and attach the user's chosen launch. Read its document state and property schema. "
            "Create one rectangle in a batch, set primitive.width=120 and primitive.height=80, and set an explicit sRGB fill. "
            "Key transform.position.x/y to (10,20) at frame 0 and (110,70) at frame 20 with linear interpolation. "
            "Use the receipt's UUID to preview frame 10: position must be (60,45). Show the actual PNG. "
            "Preserve the live editing context. Guard undo/redo with the latest state, and recover any unknown operation ID before retrying.")


# API-010 Field and Effector tools live in their own module.
fields.register(server, attached, invoke, READ, EDIT)
# API-011 path tools.
paths.register(server, attached, invoke, READ, EDIT)
# API-012 stroke and brush tools.
strokes.register(server, attached, invoke, READ, EDIT)
# API-013 text and typography tools.
text.register(server, attached, invoke, READ, EDIT)
# API-014 appearance entry tools.
appearance.register(server, attached, invoke, READ, EDIT)
# API-015 Style tag and FX tools.
effects.register(server, attached, invoke, READ, EDIT)
# API-016 timeline, key and track tools.
timeline.register(server, attached, invoke, READ, EDIT)
# API-017 output settings and delivery tools.
output.register(server, attached, invoke, READ, EDIT)
# API-018 images and media tools.
media.register(server, attached, invoke, READ, EDIT)
# API-019 swatch and asset library tools.
libraries.register(server, attached, invoke, READ, EDIT)
data_sources.register(server, attached, invoke, READ, EDIT)
# API-020 node graph tools.
graphs.register(server, attached, invoke, READ, EDIT)
paint.register(server, attached, invoke, READ, EDIT)
drawings.register(server, attached, invoke, READ, EDIT)
motion.register(server, attached, invoke, READ, EDIT)
editorial.register(server, attached, invoke, READ, EDIT)
scene.register(server, attached, invoke, READ, EDIT)
interfaces.register(server, attached, invoke, READ, EDIT)
constraints.register(server, attached, invoke, READ, EDIT)
physics.register(server, attached, invoke, READ, EDIT)
tracking.register(server, attached, invoke, READ, EDIT)
# API-029 3D GPU particle tools.
particles.register(server, attached, invoke, READ, EDIT)
# API-030 Audio FX tools.
audio.register(server, attached, invoke, READ, EDIT)
for module in (documents, color, bones, creation): module.register(server, attached, invoke, READ, EDIT)  # API-039..043


def main():
    try:
        server.run(transport="stdio")
    finally:
        if _connection:
            _connection.close()


if __name__ == "__main__":
    main()
