# Vecto Python SDK, protocol binding and MCP adapter

Two layers over one running desktop (design:
[`vecto-python-sdk.md`](../docs/plans/vecto-python-sdk.md)):

- `vecto`: the object model (API-031 SDK-1, API-032 SDK-2a families): `Session`, `Document`, `Artboard`, typed
  `Node`s whose leaf classes (`vecto.Rectangle`, `vecto.Cloner`, …) are generated from the desktop's type catalog,
  family methods, `NodeSet` multi-target operations, typed values, exceptions and an automatic state guard.
- `vecto.rpc`: the flat protocol binding (API-001…030 namespaces under `connection.document.*`) that the SDK
  and `vecto-mcp` use; every feature section below documents it.

Both route through the same native commands: validation, one undo step per edit and refusals that change nothing.

## Install

From the checkout, using a Python 3.10+ virtual environment:

```sh
python -m pip install ./python/vecto
# Optional MCP adapter; the Linux CPython 3.13 qualification environment is pinned:
python -m pip install -r python/requirements-linux-py313.lock
python -m pip install ./python/vecto-mcp
```

`vecto` itself has no third-party runtime dependencies. The separate `vecto-mcp`
launcher uses the official MCP SDK 2.3.0 and communicates over stdio. Configure an
MCP client with the absolute path to the installed `vecto-mcp` executable; no
checkout working directory, endpoint path or credential argument is needed.

## Object model

Open Vecto and enable **Settings → Python & MCP**. `vecto.connect()` selects the sole
running desktop without a launch ID or PID. No reachable desktop raises `VectoError`
with code `instance_unavailable`; multiple running desktops raise `instance_ambiguous`. For an
explicit choice, pass an `Instance` from `vecto.instances()` or its launch ID to
`vecto.connect(launch)`. IDs change after restart. Stale advertisements with missing or
refused endpoints are ignored; other connection failures (including timeouts) propagate.
The low-level `vecto.rpc.connect(instance_id)` still requires an ID.

```python
import vecto

with vecto.connect() as session:   # automatically select the sole running desktop
    doc = session.document
    board = doc.active_artboard
    rect = board.create(vecto.Rectangle, {"appearance.base.fill.color": vecto.Color.srgb(0.2, 0.4, 0.8)},
                        width=120, height=80)
    rect.key("position.x", frame=0, value=10)
    rect.key("position.x", frame=20, value=110)
    cloner = rect.wrap(vecto.Cloner, distribution=vecto.Cloner.Distribution.GRID)
    doc.nodes(rect, cloner).set(opacity=0.8)          # one multi-target edit, one undo step
    png = doc.render(10, max_size=512).wait().png
    doc.undo()
```

- Classes: `doc.node(id)` returns the most specific class for the node's precise `type` token
  (`shape.rectangle`, `cloner`, `modifier.generate.trim`, `field.linear`, `particles.emitter`, …): the generated
  leaf class, else its family class (`vecto.Path`, `vecto.Generator`, …), else `vecto.Node`. Leaf classes are
  generated at connect time from the native `catalog` and reachable as `vecto.<Name>` (`vecto.Layer3D`,
  `vecto.LinearField`, `vecto.ParticleSystem3D`); family classes carry the family behaviour (below).
- Properties: generated attributes read the authored base and write through the inspector's edit command
  (`rect.width = 150`, Auto Key and keyed tracks behave as on the desktop). Names are the shortest unique address
  suffix (`width`, `opacity`, `position_x`, `cloner_opacity`); `node.props["primitive.width"]`, `node.set(...)`,
  `node.reset(...)` and `node.key(...)` also accept full addresses or dotted suffixes (`"position.x"`). Mode
  properties get a `Choice` enum per class (`vecto.Cloner.Distribution.GRID`); colors are `vecto.Color`
  (`srgb`, `linear`, `hex`), pairs `vecto.Vec2`.
- Time: `node.at(frame).width` reads the sampled value at any frame without moving the playhead;
  `node.transform.world` / `node.at(frame).world` read the document-world position, rotation and scale.
- Hierarchy: `name`, `parent`, `children`, `index`, `visible`, `enabled`, `locked`, `transform`
  (`position`/`rotation`/`scale`/`origin`, `set(..., space="world")`), `rename`, `duplicate`, `delete`,
  `move_to(parent_or_artboard, index)`, `move_before`/`move_after`, `wrap`/`create_child`/`create_sibling(Type,
  **values)`, `create_instance`, `lock(**scopes)`, `references()`/`set_reference`; `doc.find(name=, type=)`.
  `board.create` needs the active artboard; creation and its values are ONE undo step.
- Families (SDK-2a): shapes `fill`/`stroke`/`appearance`/`add_fill` (`AppearanceEntry.set/set_paint/set_gradient`),
  `styles`/`effects`/`add_effect` (`StyleTag`, `Effect`), `convert_to_path`; `Path` `contours`/`anchors`
  (`Anchor.move/apply`, `Contour.insert/close`), `node_op`, `clean_up`, `pressure`; `Text` `content`/`replace`/
  `style`; `Instance` `source`/`overrides`/`localize`/`make_master`; `Generator` `inputs`/`effectors`/`variants`/
  `collapse`/`release`; `Deformer` `deformer_info`/`reset_targets`/`edit_grid_warp`; `Field`/`Effector` `profiles`/
  `used_by`/`assign`, `field_layers` on every Fields-tab owner; `board.create_text`/`draw`/`resize`/`duplicate`.
- Multi-target: `doc.nodes(a, b)` is a `NodeSet` whose methods are ONE native call and one undo step (`set`,
  `align`, `distribute`, `mirror`, `set_fill`, `convert_to_path`, `merge`, `boolean`, `blend`, `collapse`, `localize`,
  …); `doc.selection` is a live view of the desktop selection (`replace`/`add`/`toggle`/`clear` plus every `NodeSet`
  method).
- State guard: the session passes the document state it last saw to every mutation. A desktop change in between
  (edit, Undo, selection, artboard, playhead, Auto Key) raises `vecto.StaleState` and nothing is applied or retried;
  `session.refresh()` adopts the current state. Refusals raise `vecto.Refused` (`code`, `refused_targets`); lost
  replies raise `vecto.OutcomeUnknown` with the operation ID. `session.rpc` is the underlying `vecto.rpc`
  connection; `vecto.Launch` is a discovery record (the `vecto.Instance` class is the Instance node family).
- Jobs: `doc.render(frame, max_size=)` returns a `vecto.Job` (`wait()`, `status`, `progress`, `cancel()`).
- Stubs and docs (API-034): the package ships PEP 561 stubs (`vecto/__init__.pyi`, `py.typed`) declaring every
  generated leaf class with typed attributes and `Choice` enums, so editors complete `vecto.Rectangle` before you
  connect; `board.create(vecto.Rectangle, …)` is typed as `Rectangle`. They come from the checked-in native catalog
  snapshot `vecto/catalog_snapshot.json`: after adding native kinds/properties or public SDK names, build
  `vecto-sdk-catalog` and run `python tools/python_sdk_stubs.py` (ctest `vecto.python.sdk_stubs` fails while stale).
  The class reference is the MkDocs site in [`docs/sdk/`](../docs/sdk/README.md).

## Animate and preview (vecto.rpc)

Build/launch Vecto first. Select an ID from `rpc.instances()` explicitly:

```python
from vecto import rpc

print([(i.id, i.pid) for i in rpc.instances()])
instance_id = "the-selected-launch-id"
steps = [{"kind": "create", "target": "rect"}]
for prop, number in [("primitive.width", 120), ("primitive.height", 80)]:
    steps.append({"kind": "set", "target": "rect", "property": prop,
                  "value": {"type": "number", "value": number}})
steps.append({"kind": "set", "target": "rect", "property": "appearance.base.fill.color",
              "value": {"type": "color", "encoding": "srgb", "rgba": [0.2, 0.4, 0.8, 1]}})
for frame, x, y in [(0, 10, 20), (20, 110, 70)]:
    for axis, number in [("x", x), ("y", y)]:
        steps.append({"kind": "key", "target": "rect", "property": f"transform.position.{axis}",
                      "frame": frame, "interpolation": "linear",
                      "value": {"type": "number", "value": number}})

with rpc.connect(instance_id) as connection:
    document = connection.document
    receipt = document.edit_rectangle_batch(steps, expected=document.context()["state"])
    if not receipt["committed"]:
        raise RuntimeError(receipt)
    owner = receipt["aliases"]["rect"]
    targets = [{"owner": owner, "properties": ["transform.position.x", "transform.position.y"]}]
    job = document.preview(10, targets, expected=receipt["state"])
    preview = connection.jobs.result(job["job_id"])
    with open("rectangle.png", "wb") as output:
        output.write(preview.png)
    print(preview.metadata["values"])  # (60, 45); the live playhead was not moved.
    undone = document.undo(receipt["state"])
    redone = document.redo(undone["state"])
```

Numbers use native document units; root-object positions are artboard-local.
Color components are straight floating sRGB with coverage alpha. The five exposed
properties all support explicit keys. `document.properties.describe()` gives their
native schema. Preview images use the production Final renderer and return
same-capture sampled values. Results expire after 60 seconds.

## Document lifecycle

`connection.documents` drives project tabs through the desktop's own File handlers;
it never opens a dialog. Paths are absolute, normalized `.vecto` files of
at most 4096 bytes.

```python
with rpc.connect(instance_id) as connection:
    documents = connection.documents
    status = documents.status()          # path, name, dirty, state, projects; no side effects
    saved = documents.save_as("/abs/path/scene.vecto", expected=status["state"])
    print(saved["file"]["path"], saved["document"]["dirty"])  # actual path, False
    added = documents.new(expected=saved["state"])      # a new Untitled tab; scene.vecto stays open
    back = documents.activate(saved["document"]["project"], expected=added["state"])
    documents.close(expected=back["state"])  # refuses unsaved edits unless unsaved="save"/"discard"
    opened = documents.open("/abs/path/scene.vecto", expected=documents.status()["state"])
```

Save As refuses an existing file (`file_exists`) unless `overwrite=True`; Save of an
untitled document, or `unsaved="save"` without a path, refuses with `path_required`.
New and Open add an active tab like File > New/Open; Open retires an untouched empty
Untitled tab (`previous.closed`) and refuses a file already open in any tab
(`already_open`). `status()["projects"]` lists every tab (`id`, `path`, `name`, `dirty`,
`active`) for `activate`. Only Close discards a project. Receipts report the written file
separately from the active document (`file`, `document`, `previous`). After the active
document changes, earlier state tokens fail with `stale_context`. Writes are synchronous on
the desktop's editor thread, so a committed receipt means the file is on disk. MCP
tools: `vecto_document_status`, `vecto_document_new`, `vecto_document_open`,
`vecto_document_activate`, `vecto_document_save`, `vecto_document_save_as`,
`vecto_document_close`.

## Inspect the document and select

Queries read authored intent without side effects; selection uses the desktop's own
gestures and refuses hidden, selection-locked or unknown targets individually.

```python
document = connection.document
boards = document.query("artboards")["items"]
page = document.query("children", parent=boards[0]["id"], limit=100)  # one page
everything = document.query_all(limit=500)  # follows next_cursor; stale_context if it changes
watermark = document.context()["state"]
# ... edits ...
feed = document.changes(watermark)  # {"changes": [{"id", "exists"}], "complete", "reason", "current"}
if not feed["complete"]:  # history_restored, document_replaced, log_gap or truncated
    everything = document.query_all()
ids = [item["id"] for item in page["items"][:3]]
receipt = document.selection.replace(ids[:2], primary=ids[0])
receipt = document.selection.add([ids[2]], expected=receipt["state"])
receipt = document.selection.toggle([ids[0]], expected=receipt["state"])
receipt = document.selection.set_primary(ids[1], expected=receipt["state"])
document.selection.clear(expected=receipt["state"])
```

Each node item carries `id, kind, type, family, name, parent, artboard, depth, children, enabled,
visibility, visible, locks, selection_locked, selected, primary`, and paths list their
`contours`. `type` is the precise creation-catalog token (`shape.rectangle`, `cloner`,
`modifier.generate.trim`, `field.linear`, `particles.emitter`; the coarse `kind` when no catalog names
the node) and `family` the SDK family. `document.catalog()` (MCP `vecto_catalog`) lists per type its
family, label, create method/kind and the properties the inspector applies to a default-created
instance, with each property's label, value type, range and enum choices. A page holds at most 500 items. A cursor is bound to the document and
selection state: after any edit or selection change, it fails with `stale_context`.
`changes` reads the document's bounded change log (at most 1000 records per call). It
cannot see across Undo/Redo, so it then says `history_restored` instead of guessing.
A selection call names at most 256 targets. If any target is refused, the whole call is
refused (`refused_targets`) and the error response lists each `refused` target with its
code (`hidden`, `locked`, `not_found`, `not_selected`). A changed selection is one
"Select Objects" step in the desktop undo stack (`history.recorded`). MCP tools:
`vecto_query`, `vecto_catalog`, `vecto_changes`, `vecto_selection_replace`, `vecto_selection_add`,
`vecto_selection_toggle`, `vecto_selection_clear`, `vecto_selection_primary`.

## Edit properties and transforms

```python
ids = [rect, circle, path]                      # any existing objects, mixed kinds
shared = document.properties.describe(ids, prefix="transform.")["properties"]
detail = document.properties.describe(ids, properties=["primitive.width"])  # per-target applicable/base/sampled
at_10 = document.properties.describe(ids, properties=["transform.position.x"], frame=10)  # sampled at frame 10
world = document.properties.describe(ids, properties=["transform.rotation"], space="world")  # per-target "world"

document.properties.add(ids, {"transform.position.x": 15})          # one "Set Properties" undo step
document.properties.multiply([rect, circle], {"primitive.width": 2})
document.properties.set([rect], {"appearance.base.fill.color": (1, 0.5, 0, 1)})  # straight sRGB
document.properties.reset([rect], ["transform.rotation"])
document.properties.set([circle], {"transform.position.y": 300}, frame=20)  # key; playhead stays

document.transforms.set([child], position=(500, 400), space="world")  # mapped through the parent
document.transforms.move(ids, 10, 0)                                  # local delta
document.transforms.align([rect, circle], "left")                     # or reference="artboard"
document.transforms.distribute(ids, "horizontal_centers")
document.transforms.mirror([circle], "horizontal")
document.transforms.rotate_90([path], "clockwise")
```

Edits run the inspector's own command, so a keyed track or Auto Key behaves as it does on
the desktop. `frame=` writes keys at that frame without moving the playhead or changing base
intent. A call names at most 64 targets and 16 edits. If any target is refused, nothing
changes; the error lists `refused[{target, property, code}]` (`not_applicable`, `locked`,
`out_of_range`, `invalid_type`, …). As in the inspector, targets that lack a partial-selection
property (such as `primitive.width` on a path) are skipped and reported as `skipped`. Pass
`inapplicable="refuse"` to refuse the call instead. Reset
covers transform channels only. Custom properties are not exposed yet. MCP tools:
`vecto_property_describe`, `vecto_property_edit`, `vecto_property_reset`,
`vecto_transform_set`, `vecto_transform_align`, `vecto_transform_distribute`,
`vecto_transform_mirror`, `vecto_transform_rotate_90`, `vecto_transform_tool_settings` (the canvas Keep Children in Place option).

## Edit objects and artboards

```python
objects, artboards = document.objects, document.artboards
objects.rename([rect], "Card")                         # one "Rename Object" undo step
copy = objects.duplicate([rect])                       # copies placed after the targets
copy["created"], copy["mapping"]                       # new roots; [{source, copy}] incl. children
objects.delete([copy["created"][0]])                   # Undo restores the same IDs
objects.set_enabled([cloner], False)                   # bypass: the Cloner shows its child sources
objects.set_enabled([cloner], True, frame=30)          # Step key; playhead and base unchanged
objects.set_visibility([rect], "off")                  # "inherit", "on" or "off"
objects.set_locks([path], selection=True, hierarchy=True)  # unnamed scopes keep their state
objects.create_instances([rect])                       # linked Instances

board = artboards.create()["artboard"]                 # after the active artboard; becomes active
artboards.rename(board, "Poster")
artboards.resize(board, 800, 600, anchor="top_left")
artboards.reorder(board, 0)
artboards.activate(artboards.list()[1]["id"])          # editing context: no undo step
artboards.set_page(board, transparent=False)
artboards.delete(board)
```

Each call runs the desktop's own Object Manager or artboard command and records at most one
undo step; `history.recorded` is false when nothing changed or for activation. Without
`frame=`, enabled and visibility follow Auto Key and keyed tracks at the current frame. A call
names at most 256 objects; names are nonblank and at most 256 bytes. If any target is refused,
nothing changes; the error lists `refused[{target, code}]` (`not_found`, `duplicate`,
`not_applicable`, `locked`, `not_animatable`, `track_disabled`). Deleting the final artboard
is refused (`final_artboard`). MCP tools: `vecto_object_rename`, `vecto_object_duplicate`,
`vecto_object_delete`, `vecto_object_set_enabled`, `vecto_object_set_visibility`,
`vecto_object_set_locks`, `vecto_object_create_instances`, `vecto_artboard_list`,
`vecto_artboard_create`, `vecto_artboard_duplicate`, `vecto_artboard_activate`,
`vecto_artboard_rename`, `vecto_artboard_resize`, `vecto_artboard_fit`, `vecto_artboard_reorder`,
`vecto_artboard_delete`, `vecto_artboard_set_page`.

## Create objects and edit the hierarchy

```python
create, hierarchy = document.create, document.hierarchy
catalog = create.catalog()                             # kinds, modes, animation choices, not_creatable
[k["id"] for k in catalog["kinds"]][:3]                # "shape.rectangle", "shape.circle", ...
star = create.shape("star")                            # normal: active artboard root
create.shape("star", mode="child", references=[rect])  # one child under each reference
create.shape("polygon", mode="sibling", references=[circle])
cloner = create.object("cloner", references=[rect, circle])  # selection-aware: wraps both
star = create.object("shape.star", mode="normal",              # values set in the same undo step
                     values=[{"property": "primitive.width", "value": {"type": "number", "value": 90}}])
cloner["created"], cloner["placements"]                # [{id, artboard, parent, index}, ...]
hierarchy.wrap([path], "group")                        # Alt-click creation: a new parent
hierarchy.reparent([path], rect)                       # keeps world appearance
hierarchy.reparent([path], None, index=0)              # active artboard root, first slot
hierarchy.reorder([path], before=child)                # or after=
```

Creation runs the desktop's own creation command and moves run the Object Manager's move;
each call records one undo step. References are explicit IDs, never the live selection; the
created nodes become the selection, as on the desktop. `mode` is `"selection_aware"`
(default: groups, 3D Layers, Patterns, Live Booleans, Cloners, Generate modifiers and
deformers wrap their references; shapes create normally), `"normal"` (no references), `"child"`, `"parent"` or `"sibling"`. When a move
affects transform animation, `animation=` picks `"preserve_current"` (default),
`"keep_local"`, `"move_to_parent"` or `"preserve_world"`; an ineligible choice is refused
(`animation_mode_unavailable`). Refusals change nothing: `refused[{target, code}]` with
`not_found`, `duplicate`, `locked` or `cycle`, or a call-level `unknown_kind`, `out_of_range`
or `operation_failed`. Paths, text and images need canvas gestures and are listed in
`not_creatable`. MCP tools: `vecto_create_catalog`, `vecto_create_object`,
`vecto_create_group`, `vecto_hierarchy_reparent`, `vecto_hierarchy_reorder`,
`vecto_hierarchy_wrap`.

## Edit references and Instances

```python
references = document.references
info = references.describe([cloner, instance])         # per target: references, Instance state
[r["property"] for r in info["targets"][0]["references"]]  # "cloner.area.reference", ...
references.set([cloner], "cloner.path.reference", path)    # the inspector picker's command
references.clear([cloner], "cloner.path.reference")
references.set([cloner], "cloner.path.reference", path, frame=24)  # Step key, playhead unmoved
references.set_instance_source([instance], circle)     # Reference / Master picker
references.localize([instance], ["primitive.width"])   # keep the value it shows now
references.unlocalize([instance])                      # follow the master again
references.reset_overrides([instance])                 # or clear_inactive_overrides
master = references.make_master(instance)["master"]    # the old source becomes an Instance
```

`describe` lists every reference-typed property of the shared inspector catalog that a target
has (Cloner/Point Generator, Halftone, Packing, Maze, Fluid, deformer, Effector, Field and Mask
references) and an Instance's required `instance.source`, each with `accepts` (the validation
rule), `value`/`sampled` (UUID or `None`), the referenced `name`, `keyed` and `animatable`.
References are discrete: keys are always Step keys. Without `frame`, a set follows the picker
(Auto Key or an enabled track keys at the current frame); with `frame` it keys there without
touching base intent. Each call records at most one undo step and never changes the selection,
except Make Master, which selects the new master as the desktop does. Refusals change nothing:
`refused[{target, property, code}]` with `not_found`, `duplicate`, `not_applicable`, `locked`,
`wrong_kind`, `cycle`, `required`, `track_disabled` or `not_overridable`, or a call-level
`not_found` (source), `unknown_property`, `keyed_source` or `has_overrides`. FX/fill component
references, external file links and list pickers are not covered here. MCP tools:
`vecto_reference_describe`, `vecto_reference_set`, `vecto_reference_make_master`,
`vecto_reference_localize`, `vecto_reference_unlocalize`, `vecto_reference_reset_overrides`.

## Generators

```python
generators = document.generators
generators.catalog()["kinds"]                         # blend, boolean.*, point_generator, layout, ...
blend = generators.blend([rect, circle])["created"][0]  # circle (the last) is the final source
cut = generators.boolean([rect, circle], "difference")["created"][0]
info = generators.describe([blend])                   # kind, mode, inputs, published output
generators.collapse([blend])                          # Collapse (Current Frame), ID kept
generators.release([cut])                             # children move up and become the selection
cloud = generators.make_editable_point_cloud(point_generator)["created"][0]
variant = generators.add_layout_variant(layout, "Wide")["variant"]
generators.rename_layout_variant(layout, variant, "Narrow")
generators.fit_layout_items([item])                   # Fit Item Frame to Content
```

The generator catalog holds the kinds `document.create` does not (Blend, the six Boolean
operations, Point Generator, Point Cloud, Layout and the generator modifiers outside the
Generate menu); `create` uses the same modes and receipt. Blend takes `selection_aware` and at
least two sources. `describe` reports `kind`, `mode`, `inputs.children` (nested, in order) and
`inputs.references` (set picker references), `output` (`items`, `bounds`, `points` from the
latest published frame, with `pending`) and which commands apply (`collapse.available`,
`releasable`, `editable_point_cloud`, `layout_item`, `layout.variants`). Generator parameters
are edited and keyed with `document.properties`, references with `document.references`.
Collapse, Release and Layout edits take the targets as the desktop command's context and leave
its resulting selection. Refusals change nothing: `not_found`, `duplicate`, `not_applicable`,
`not_collapsible`, `locked`, or a call-level `invalid_request`, `unknown_kind`,
`unknown_variant`. MCP tools: `vecto_generator_catalog`, `vecto_generator_describe`,
`vecto_generator_create`, `vecto_generator_collapse`, `vecto_generator_release`,
`vecto_generator_editable_point_cloud`, `vecto_generator_layout`.

## Deformers

```python
deformers = document.deformers
warp = document.create.object("modifier.deformer.grid-warp", references=[circle])["created"][0]
info = deformers.describe([warp])["targets"][0]     # scope, inputs/stack, affects, cage, output, knots
knot = info["grid_warp"]["knots"][5]
deformers.edit_grid_warp(warp, [{"id": knot["id"], "position": {"x": 0.4, "y": 0.3}}])
deformers.edit_grid_warp(warp, [{"id": knot["id"], "reset": True}])   # Reset Knot to Default
deformers.reset_targets([warp])                      # Reset Affects to the kind default
deformers.set_noise_remap([noise], [{"id": first, "value": -0.5}, {"id": last}])
deformers.set_envelope_coordinates([envelope], "destinations")
deformers.reset_envelope_corner([envelope], 0)       # 0..7: TL x, TL y, TR x, ... BL y
```

Add deformers with `document.create` (`modifier.deformer.<name>`; the default wraps the
references), reorder a parent's deformers with `document.hierarchy.reorder`, edit parameters,
cage and space with `document.properties` and Spline/cutter references with
`document.references`. `describe` reports `scope` (`children`: it deforms its nested `inputs`;
`parent`/`artboard`: a leaf modifier, with the parent's ordered deformer `stack` and `index`),
`affects` (targets, default, Material Mapping availability), `space_mode` (`along-curve`,
`field-2d` (Linear), `radial`, `angular`), `wave` (Waveform, Skew, Roundness, Fullness, Bias, Whole Cycles), `cage`, `output` of the
deformed branch from the latest published frame, and authored Grid Warp knots, Noise remap points
and Envelope corners. Knot and remap edits start from the current frame's values and key through
an enabled track or Auto Key as the desktop does. Unchanged edits commit with
`history.recorded` false. Refusals change nothing: `not_found`, `duplicate`, `not_applicable`,
`locked`, or a call-level `invalid_request`, `unknown_knot`, `unknown_point`. MCP tools:
`vecto_deformer_describe`, `vecto_deformer_reset_targets`, `vecto_deformer_grid_warp`,
`vecto_deformer_noise_remap`, `vecto_deformer_envelope`.

## Fields and Effectors

```python
fields = document.fields
fields.catalog()                                     # field.<name> / effector.<name> menu kinds
cloner = document.create.object("cloner", references=[circle])["created"][0]
effector = fields.create("effector.plain", references=[cloner], mode="child")["created"][0]
field = fields.create("field.linear", references=[effector], mode="child")["created"][0]
info = fields.describe([effector, cloner])["targets"]   # role, profiles, used_by, layers, effectors
layer = info[0]["layers"][0]["id"]
fields.set_layer_list(effector, [{"kind": "group", "key": "g"},
                                 {"id": layer, "parent": "g", "strength": 0.5},
                                 {"kind": "invert"}])
fields.assign(radial, [{"owner": effector, "index": 0}])   # another reference at the front
fields.set_effectors(cloner, [{"effector": effector, "strength": 0.25}])
fields.set_profile([field], "remap", [{"id": first, "value": 0.2}, {"id": last}])
```

`create` runs the desktop's Create › Field/Effector commands with API-006's modes (default:
the artboard root; `child` creates under each reference and assigns it there). `set_layers`
replaces owners' Field layer lists as the Fields tab does: listed `id`s keep unspecified
settings, layers without `id` are new (`key` lets later layers name a new group as `parent`),
omitted layers are removed. `assign` adds an existing Field (or a path/primitive/image, which
becomes a Path/Image Field) at a list gap and selects the owners. `set_effectors` replaces a
Cloner/Text/Blend/point generator's ordered Effector list. `set_profile` edits Field `remap`,
`along-remap`, `noise-remap` or Effector `step-remap`, `shader-remap`, `sampler-remap` curves.
Edits key through an enabled track or Auto Key as the desktop does; unchanged edits commit with
`history.recorded` false. Parameters stay `document.properties`, single references
`document.references`. Refusals change nothing: `not_found`, `duplicate`, `not_applicable`,
`locked`, or a call-level `invalid_request`, `unknown_layer`, `unknown_field`,
`unknown_effector`, `unknown_point`, `unknown_kind`. MCP tools: `vecto_field_catalog`,
`vecto_field_create`, `vecto_field_describe`, `vecto_field_layers`, `vecto_field_assign`,
`vecto_field_effectors`, `vecto_field_profile`.

## Paths

```python
paths = document.paths
paths.convert([star])                                 # Convert to Curves; the ID stays
curve = paths.describe([star], space="local")["targets"][0]
contour = curve["contours"][0]                        # id, closed, segments, anchors
anchor = {"contour": contour["id"], "anchor": contour["anchors"][0]["id"]}
paths.move(star, [{**anchor, "component": "anchor", "position": {"x": 10, "y": -40}}])
paths.move(star, [{**anchor, "component": "out", "position": {"x": 40, "y": -40}}], break_handles=True)
paths.node(star, [anchor], "smooth")                  # any Points bar operation
new = paths.insert(star, contour["id"], contour["segments"][0], 0.5)["created"][0]
paths.set_closed(star, contour["id"], False)
paths.select(star, [anchor])                          # anchor selection, no undo step
paths.key(star, [anchor])                             # Set Key on Point at the current frame
plan = paths.regions([a, b])                          # Shape Builder regions
paths.shape_builder([a, b], "create", regions=[plan["regions"][0]["key"]], revision=plan["revision"])
```

Anchors are owner-qualified (`owner` plus `{contour, anchor}` IDs) and positions are explicit:
`local` (the Curve's own coordinates) or `world`; handles are absolute endpoints (`in`/`out`).
`describe` reads the current frame's displayed pose. `move`, `node`, `insert`, `set_closed` and
`key` are the Node/Pen tool's commands; `convert`, `merge` (into the last target), `split`,
`restore` and `shape_builder` are the desktop's Curve commands, whose targets become the selection
as on the desktop. Point edits key through an enabled track or Auto Key. Curves are made by
converting an API-006 shape; creating one from explicit contours is not exposed. Refusals change
nothing: `not_found`, `duplicate`, `not_applicable`, `locked`, or a call-level `invalid_request`,
`unknown_contour`, `unknown_anchor`, `unknown_segment`, `unknown_region`, `stale_plan`,
`operation_failed`. MCP tools: `vecto_path_describe`, `vecto_path_regions`, `vecto_path_move`,
`vecto_path_node`, `vecto_path_insert`, `vecto_path_contour`, `vecto_path_select`,
`vecto_path_key`, `vecto_path_convert`, `vecto_path_merge`, `vecto_path_split`,
`vecto_path_restore`, `vecto_path_shape_builder`.

## Strokes and brushes

```python
strokes = document.strokes
names = [b["name"] for b in strokes.catalog()["brushes"]]    # built-in brushes
samples = [{"x": 100 + 10 * i, "y": 200, "pressure": 0.5, "time": 0.016 * i} for i in range(20)]
curve = strokes.draw(samples, brush={"preset": "Technical Pen", "width": 8})["created"][0]
strokes.draw(samples, close=True, space="artboard")       # plain Pencil stroke
strokes.apply_brush([rect], {"preset": "Technical Pen", "width": 30,
                             "settings": {"brush_taper_start": 0.25}})
strokes.describe([curve, rect])                           # pressure knots, Stroke brush settings
strokes.cleanup(curve, 80)                                # Clean Up Path
strokes.set_pressure(curve, [{"position": 0, "pressure": 0.2}, {"position": 1, "pressure": 1}])
strokes.recognize([curve])                                # Recognize Shapes
```

`draw` runs the Pencil's begin/append/commit as one undo step on 2-128 explicit samples (world or
artboard coordinates; optional pressure, tilt, roll, time); any failure cancels the stroke. Modes:
`pencil`, `sculpt` (continue a Curve after a split), `knife` (cut `targets`) and `blob` (Blob
Brush). The brush is explicit per call; the desktop's drawing brush is left untouched. `zoom` is
the screen scale the fit and `smoothing` work at; the canvas Stabilizer/StreamLine are not applied.
`apply_brush` is the Brushes panel's Apply on explicit targets (their topmost Stroke, or
`{"target", "entry"}`); brush settings key through an enabled track or Auto Key. Only the built-in
brushes are available (the user library lives in the desktop's Brushes panel). Refusals change
nothing: `not_found`, `duplicate`, `not_applicable`, `locked`, or a call-level `invalid_request`,
`unknown_brush`, `unknown_entry`, `unknown_contour`, `unknown_anchor`, `unknown_segment`,
`operation_failed`. MCP tools: `vecto_stroke_catalog`, `vecto_stroke_describe`,
`vecto_stroke_draw`, `vecto_stroke_apply_brush`, `vecto_stroke_cleanup`,
`vecto_stroke_recognize`, `vecto_stroke_pressure`.

## Text

```python
text = document.text
text.fonts("noto")["faces"]                               # installed faces, paged
label = text.create("Grüße ✓", position={"x": 60, "y": 160}, space="artboard",
                    font={"family": "Noto Sans"})["created"][0]
text.style(label, {"text.size": 120}, start=0, end=2)     # code points 0..2
text.style(label, {"text.alignment": "center", "text.tracking": 12})   # whole object
text.replace(label, 2, 3, "ue"); text.insert(label, 8, "!"); text.delete(label, 0, 1)
text.create("Along", kind="artistic", path=curve, start=0.1)
text.create("Area", kind="area", frame={"x": 0, "y": 0, "width": 300, "height": 120})
text.describe([label])                                    # content, font, spans, ranges, tracks
```

Indices are Unicode code points (Python `str` indices); the desktop stores UTF-8. `create` makes
point, area or Artistic Text with explicit content and an optional installed font (one `Edit Text`
step; the new Text is selected). `replace`/`insert`/`delete` run the in-place editing session;
`style` applies `catalog()` typography to a range (the in-place session, paragraph properties widen to
their paragraphs) or the whole object (the inspector), keying through Auto Key or enabled tracks at the
current frame as the desktop does; explicit-frame keys of whole-object typography use
`properties.edit(frame=...)`. Edits keep the caller's selection. Convert to curves is
`paths.convert`; retargeting a binding uses the `text.path.*` properties. Refusals change nothing:
`not_found`, `not_applicable`, `locked`, or a call-level `invalid_request`, `out_of_range`,
`unknown_property`, `unknown_font`, `unknown_contour`, `operation_failed`. MCP tools:
`vecto_text_catalog`, `vecto_text_fonts`, `vecto_text_describe`, `vecto_text_create`,
`vecto_text_replace`, `vecto_text_style`.

## Appearance

```python
look = document.appearance
red = {"type": "color", "encoding": "srgb", "rgba": [0.9, 0.1, 0.2, 1]}
entries = look.describe([rect])["targets"][0]["entries"]  # bottom to top
fill = next(e["id"] for e in entries if e["kind"] == "fill")
look.set([{"target": rect, "entry": fill}], color=red, opacity=0.8)
look.paint([(rect, fill)], "linear_gradient")
look.gradient([(rect, fill)], [{"offset": 0, "color": red}, {"offset": 1, "color": red | {"rgba": [0, 0, 1, 1]}}])
look.material([(rect, fill)], {"extend": "reflect", "ramp_scale": 2})
stroke = look.add(rect, "stroke")["created"][0]
look.set([(rect, stroke)], stroke_width=6, stroke_join="round", dash_pattern=[8, 4])
look.move(rect, stroke, 0)                                # to the bottom of the stack
look.component([(rect, fill)], "hue", 210)                # OKLCH lightness/chroma/hue or alpha
```

Entries are `{target, entry}` references (or `(target, entry)` tuples) with stable IDs from
`describe`, which reports each base fill/stroke's values, Stroke settings, fill material (type,
mapping, extend, interpolation, ramp window, stops, noise) and the entry animation tracks.
`add`/`duplicate`/`remove`/`move` edit one object's stack; `set`, `paint` (solid, linear/radial/
conic/diamond/SDF gradient, noise), `material` (gradient fields or, in their own call, `noise.<field>`),
`gradient` (2-256 stops) and `component` (entry or gradient-stop colours) take any mix of entries.
Colours are explicit colour objects in the persisted encodings (`srgb`, `display-p3`,
`cie-lab-d50`, `cmyk`, ...). Every call is one desktop command and undo step that keys through Auto
Key or enabled tracks at the current frame; the selection never changes. Refusals change nothing:
`not_found`, `not_applicable`, `locked`, or a call-level `invalid_request`, `out_of_range`,
`unknown_entry`, `unknown_stop`, `unknown_property`, `unsupported_value`, `operation_failed`. Style
definitions, swatches and FX are separate. MCP tools: `vecto_appearance_describe`, `_add`,
`_duplicate`, `_remove`, `_move`, `_set`, `_paint`, `_material`, `_gradient`, `_component`.

## Styles

```python
styles = document.styles
tags = styles.describe([rect])["targets"][0]["style_tags"]   # left to right
tag = styles.add(rect)["created"][0]                          # an empty Style tag
shared = styles.link(tag, circle)["created"][0]               # the circle shares the definition
styles.make_unique(shared)                                    # the circle gets its own copy
styles.set_enabled(shared, False)
styles.move(tag, rect, 0)                                     # reorder, or move to another object
```

Style tags hold fills, strokes and ordered FX; `describe` reports each tag's definition, name,
enabled state, owner count (`shared`) and fill/stroke/FX counts. `add`, `link`, `copy`, `move`,
`make_unique`, `remove` and `set_enabled` are the desktop's Style tag commands, one undo step each.
MCP tools: `vecto_style_describe`, `_add`, `_link`, `_copy`, `_move`, `_make_unique`, `_remove`,
`_enable`.

## Effects

```python
fx = document.effects
fx.catalog(["gaussian_blur"])["kinds"]            # every kind; parameters for the named ones
blur = fx.add(tag, "gaussian_blur")["created"][0]  # into a Style tag (an object target gets a new tag)
fx.set([{"style": tag, "effect": blur}], {"blur_radius": 30, "opacity": 0.8, "blend_mode": "screen"})
fx.move(tag, blur, 0)                             # 0 is the top of the stack (runs first)
fx.set_enabled(tag, blur, False)                  # bypass
stack = fx.describe([rect])["targets"][0]["style_tags"][0]["effects"]
```

FX are `{style, effect}` references (a Style tag or definition ID and a stable FX ID). Parameters
are the shared FX field table's fields (`catalog`: type, range, mode `choices`) in authored units
(opacity 0-1); colours are colour objects. `set` applies one patch to any mix of FX that all carry
the fields, through the desktop's FX command, so Auto Key and enabled tracks key at the current
frame; `describe` reports base values and `animated` fields. Curves, ramps, Levels channels, FX
source references and FX Field lists are not covered. Refusals change nothing: `not_found`,
`not_applicable`, `locked`, or a call-level `unknown_style`, `unknown_effect`, `unknown_kind`,
`unsupported_kind`, `unknown_property`, `out_of_range`, `invalid_request`, `operation_failed`.
MCP tools: `vecto_effect_catalog`, `_describe`, `_add`, `_duplicate`, `_remove`, `_move`, `_enable`,
`_set`.

A Lens Flare FX (`lens_flare`) takes its Light, Look and Output values (`lens_flare.strength`,
`lens_flare.position_x`, `lens_flare.source_mode`, `lens_flare.light_color`, `lens_flare.light_object`, the
lens-surface mask `lens_flare.dirt_source`, `lens_flare.dirt_dust` … `lens_flare.dirt_seed` and
`lens_flare.dirt_image` …) through `set`. Its ordered elements (stable IDs; Glow, Streak, Ghost Chain, Lens
Dirt) and starter looks use
`fx.lens_flare_describe([{"style": tag, "effect": flare}])`, `lens_flare_add_element`, `_remove_element`,
`_duplicate_element`, `_move_element`, `_rename_element`, `_set_element` (`{field: value}` and a Ghost
Chain `ramp`; another family's field refuses `not_applicable`) and `lens_flare_apply_look`, one undo
step each; the SDK's `LensFlare` effect exposes `elements`, `look`, `add_element` and `apply_look`.
No Lens Flare parameter is a Field target: occluders hide the light. Mask-object occluders use
`lens_flare_add_occluder`, `_remove_occluder` and `_set_occluder` (slot IDs, Step keys; SDK `occluders`,
`add_occluder`, `remove_occluder`, `set_occluder`); Field occluders are the FX's Field layers (target
`lens_flare.occlusion`, e.g. `flare.add_field(field)`). Each element's `occlusion_response` sets how it fades.
MCP tools: `vecto_lens_flare_describe`, `_add_element`, `_remove_element`, `_duplicate_element`,
`_move_element`, `_rename_element`, `_set_element`, `_apply_look`, `_add_occluder`, `_remove_occluder`,
`_set_occluder`.

## Timeline

```python
tl = document.timeline
tl.status()                                        # frame, playing, auto_key, scene/preview ranges, published frame
tl.set_keys([{"owner": rect, "property": "transform.position.x", "frame": 0, "value": 100},
             {"owner": rect, "property": "transform.position.x", "frame": 20, "value": 300,
              "interpolation": "linear"}])         # explicit frames; playhead and base values stay
track = tl.tracks([rect], prefix="transform.position.x")["tracks"][0]["id"]
tl.seek(20)                                        # no undo step
tl.set_interpolation([(track, 0)], "step")         # keys are (track, frame) or {"track", "key"}
tl.move_keys([(track, 20)], 10)                    # whole frames; duplicate=True copies
tl.retime_keys([(track, 0), (track, 30)], scale=2)
tl.set_tangents([(track, 0)], "unified", incoming=0, outgoing=0)
tl.delete_keys([(track, 0)])
tl.edit_tracks([track], after="repeat")            # extrapolation, repetitions, Start/Duration/Offset
tl.paste(tracks=[track], to_owners=[circle])       # copy + paste in one step
tl.set_auto_key(True); tl.set_range(0, 120, fps=24)
```

`set_keys` writes keys with explicit values for any address the native key validation accepts:
catalog properties, FX parameters (`effect.<fx>.<field>` with the Style definition as owner),
appearance entries, range typography and other typed addresses; values use the address type
(`tracks` reports it). Key, track and clipboard edits run the desktop's Timeline/F-curve commands
on the named keys; your object and key selection never change and the desktop clipboard is kept.
Seek/play/stop, Auto Key, default interpolation, loop and the preview range are editor state
without undo steps; `set_range` is one `Edit Timeline` step. Seek before a family command to edit
at a frame with Auto Key. Refusals change nothing: `not_found`, `not_animatable`, `not_editable`,
`track_disabled`, `invalid_type`, `out_of_range`, or a call-level `invalid_request`,
`limit_exceeded`, `out_of_range`, `operation_failed`. MCP tools: `vecto_timeline_status`, `_tracks`,
`_seek`, `_play`, `_stop`, `_set_range`, `_set_auto_key`, `_set_default_interpolation`, `_set_loop`,
`_set_preview_range`, `_set_keys`, `_delete_keys`, `_move_keys`, `_set_interpolation`,
`_set_tangents`, `_retime_keys`, `_enable_track`, `_delete_tracks`, `_edit_tracks`, `_paste`.

## Output

```python
out, export = document.output, document.export
board = out.describe()["artboards"][0]["id"]      # settings: preset, request, resolved size; named presets
out.set([board], format="jpeg", jpeg_quality=80)   # one render-settings history entry
out.set([board], preset="Draft preview")          # a desktop named preset, then explicit fields
out.undo(); out.redo()                             # the Output window's own history
export.preflight("still", board, "/tmp/out/a.png", scale=0.5)   # size, destinations; writes nothing
job = export.still(board, "/tmp/out/a.png", frame=0)            # format from the extension
export.wait(job["job_id"])                         # {"status": "completed", "files": [...]}
export.sequence(board, "/tmp/out/frame", 0, 23)    # /tmp/out/frame_0000.png ...
export.video(board, "/tmp/out/clip.webm", 0, 47, scale=0.5)     # AV1 .webm/.mp4
export.lottie(board, "/tmp/out/anim.json")
export.cancel(job["job_id"])
```

Settings edits change the chosen render setting (default: the active one) of each named artboard
and keep their other fields; they are delivery configuration, so the document revision, undo
history and automation `state` do not move. Exports take an absolute, normalized path in an
existing folder: `.png .jpg .tif .exr .svg .pdf` stills, `.webm/.mp4` AV1 video, `.json` Lottie
(output fields such as `format`, `scale`, `jpeg_quality` apply to that capture only). Existing
files are refused (`file_exists`) unless `overwrite=True`; nothing else is written (no report
files). The capture is taken at submit; rendering runs on the desktop's output thread as a job:
`connection.jobs.get`/`cancel` also work (one running, three waiting, 600 s retention). Limits:
8192-pixel long edge, 10000 frames per sequence job (a video is one file and has no frame limit). Refusals: `invalid_path`, `file_exists`,
`unsupported_format`, `unsupported_content`, `not_found`, `out_of_range`, `limit_exceeded`,
`stale_context`, `busy`. MCP tools: `vecto_output_describe`, `vecto_output_set`,
`vecto_output_history`, `vecto_export`, `vecto_export_preflight` (poll with `vecto_job`, stop with
`vecto_job_cancel`).

## Media

```python
media = document.media
placed = media.place("/tmp/in/photo.png")                 # waits; {"created": [...], "history": {...}}
media.place(["/tmp/in/a.png", "/tmp/in/clip.webm"], mode="child", references=[group])
media.place("/tmp/in/logo.svg")                           # Import SVG (one document per call)
media.place("/tmp/in/layers.psd")                         # Place Photoshop Layers
media.place("/tmp/in/photo.png", dry_run=True)            # validate only; no job
image = placed["created"][0]
media.describe([image])     # kind, source {path, exists}, size, native size, status, video {duration, fps}
media.relink([image], "/tmp/in/other.png")                # Relink Image; size and transform stay
media.update([image])                                     # Update Image: reread the current file
media.reset_native_size([image])                          # Reset Image to Native Size
```

Sources are absolute, normalized paths to existing regular files: stills `.png .jpg .jpeg .exr
.tga .dds`, video `.webm .mp4 .mov .mkv ...`, audio `.wav .flac .ogg .opus ...`, or one `.svg`,
`.psd` or `.psb`. Only the named files are read: SVG linking other files (any `href` that is not a
`#fragment` or `data:` URI) and compressed SVG are refused. Insertion follows the creation modes
(`normal` on the active artboard, or `child`/`parent`/`sibling` with explicit `references`;
`reference=True` is Place Reference). Place, import and relink prepare on the desktop's worker as
a job and commit one undo step only while the document state is still the submitted one
(`stale_context` otherwise); the methods wait by default and raise `VectoError` with the job's
code on failure (`wait=False` returns `job_id`; `media.wait`, `connection.jobs.get/cancel`).
One media job prepares at a time. Limits: 16 files per place, 64 targets, 1152 MiB per source (a multi-pass
EXR over 256 MiB is read from disk instead, with no size limit),
64 MiB per SVG, decoded pixels up to half of installed RAM (at least 2048 MiB;
`capabilities` reports `media_decoded_bytes`), 16384-pixel images. Image and video properties
(size, opacity, `video.*`, `retime.*`, `clip.*`) are edited through `document.properties`.
`media.interpret(targets, input_space=..., alpha=...)` sets a still image's Interpretation
and Alpha (`automatic`, `straight`, `premultiplied`, `ignore`) and re-decodes its source.
Placing a multichannel EXR with light passes builds a Render Passes group;
`media.single_pass(targets)` (SDK `Group.use_single_pass()`) turns it back into one beauty image.
Placing a frame of a numbered EXR series places every frame as one clip (`describe()`'s `sequence`
names its frames and the ones missing). `media.interpret(targets, sequence_rate=..., missing_frames=...)`
sets its rate and `hold`, `transparent` or `error`, and `media.single_frame(targets)` (SDK
`use_single_frame()`) turns it into a still of the frame at the playhead.
MCP tools: `vecto_media_describe`, `vecto_media_place`, `vecto_media_relink`,
`vecto_media_interpret`, `vecto_media_reset_size`, `vecto_media_single_pass`, `vecto_media_single_frame`.

## Libraries

```python
from vecto.rpc.appearance import color
swatches = document.swatches
brand = swatches.create("Brand", color=color(0.9, 0.1, 0.6))["created"][0]     # Global by default
swatches.apply(brand, [{"target": rect, "entry": fill}])   # Global/Spot link, Plain copies (mode=copy|link)
swatches.edit(brand, color=color(0.1, 0.8, 0.2))           # every linked use follows; keys like the picker
swatches.create("Fade", stops=[{"offset": 0, "color": color(1, 1, 1)}, {"offset": 1, "color": color(0, 0, 0)}])
swatches.make_unique([{"target": rect, "entry": fill}])    # unlink, keeping the current value
swatches.rename(brand, "Brand Pink"); swatches.sort("hue_then_luma")
swatches.export_ase("/tmp/out/palette.ase")                # colour swatches; no undo step
swatches.import_ase("/tmp/in/palette.ase")                 # Import ASE (one undo step)
swatches.describe()     # groups, swatches (type, kind, color/stops, uses, used_by, animated), recent, document_colors

libraries = document.libraries
asset = libraries.save([rect], "Stamp", tags=["logo"])["asset"]   # Save Selection to Library (undo removes it)
libraries.query("stamp", tags=["logo"], limit=20)          # ranked page: id, name, kind, file, tags, placeable
libraries.place(asset, mode="child", references=[group])   # Insert Native Asset
libraries.tag(asset, add=["brand"], remove=["logo"])       # library metadata, no undo step
```

Swatch edits run the Swatches panel's commands, one undo step each; apply/Make Unique take explicit
`{target, entry}` fill/stroke colours or `{target, entry, stop}` gradient stop colours (a gradient
swatch applies to gradient fills), never the panel's last active Fill/Stroke. ASE paths are absolute
and normalized (`.ase`, ≤ 16 MiB); export over an existing file needs `overwrite=True`. The asset
library is the Assets panel's folder (`$VECTO_ASSET_LIBRARY_PATH`, else the app data
`asset-library`); `query`, `save` and `place` run as desktop jobs and wait by default. Only native
selection assets are placed here: SVG/image assets go through `media.place(asset["file"])` and
templates through `documents.open`. Retagging an entry makes an earlier save's undo refuse (the
desktop's library revision guard). Limits: 64 swatches/entries per call, 2–256 stops, 512 described
swatches, 200 assets per page, 64 save roots, 32 tags. MCP tools: `vecto_swatch_describe`,
`vecto_swatch_create`, `vecto_swatch_organize`, `vecto_swatch_edit`, `vecto_swatch_apply`,
`vecto_swatch_ase`, `vecto_library_query`, `vecto_library_save`, `vecto_library_place`,
`vecto_library_tag`.

## Graphs

```python
graphs = document.graphs
ref = {"owner": rect, "graph": graphs.add(rect)["created"][0]}  # default Vector2 -> Write Position graph
graph = graphs.describe(graphs=[ref])["graphs"][0]           # nodes, typed ports, connections, parameters
vector = next(n for n in graph["nodes"] if n["kind"] == "vector2")
number = graphs.add_node(ref, "number", name="Driver")["created"][0]
graphs.connect(ref, [{"node": vector["id"], "port": 0, "source": number}])   # drives Position X
graphs.set_values([{"target": rect, "property": f"graph.{ref['graph']}.{number}.value"}], 160)
graphs.apply_preset([(circle, "transform.position.x")], graphs.catalog()["presets"][0]["id"])
link = {"owner": circle, "graph": graphs.link([(circle, "transform.position.y")])["created"][0]}
graphs.link_source(link, rect); graphs.link_mode(link, "add"); graphs.reset_link_offsets(link)
pair = {"owner": circle, "graph": graphs.link([(circle, "transform.position")])["created"][0]}   # whole X/Y pair
graphs.group(ref, [number], name="Driver"); graphs.delete_nodes(ref, [number])
```

Graph refs are `{owner, graph, path?}` (`path` enters group nodes); nodes are addressed by their
stable IDs, never the graph editor's current graph or selection. Nodes and wiring use the graph
editor's own route (one `Edit Node Graph` step per call); connections refuse `unknown_node`,
`unknown_port`, `unknown_socket`, `type_mismatch` (the canvas rule: Number and Vec2D accept each
other) and `cycle`. `set_values` takes the parameter addresses `describe` lists and keys like the
graph editor's fields (Auto Key or an existing enabled track); explicit-frame keys use
`timeline.set_keys` on the same addresses. `catalog()` lists creatable kinds (`type` for primitive,
modifier and field subtypes; `ports`/`parameters` for the kinds named) and the Node FX presets.
Limits: 16 objects/refs per call (64 value addresses), 64 graphs per object and 512 nodes per graph
described, 64 parameters per node, 64 connections and 256 nodes per edit. MCP tools:
`vecto_graph_catalog`, `vecto_graph_describe`, `vecto_graph_edit`, `vecto_graph_node`,
`vecto_graph_connect`, `vecto_graph_set`, `vecto_graph_link`.

## Paint and fill

```python
paint, masks = document.paint, document.masks
layer = paint.create()["created"][0]                              # an empty Paint Layer (insertion modes as create)
ring = [{"x": 560, "y": 260}, {"x": 700, "y": 260}, {"x": 700, "y": 400}, {"x": 560, "y": 400}, {"x": 560, "y": 260}]
paint.stroke(layer, ring, color=(1, 0, 0, 1), radius=6)          # or mode="erase", preset={"preset": "Technical Pen"}
paint.fill(layer, {"x": 630, "y": 330}, (0, 0, 1, 1), gap=4)      # the Fill tool: tolerance, expand, target, sample
paint.select(layer, "shape", points=[{"x": 0, "y": 0}, {"x": 300, "y": 300}]); paint.select(layer, "invert")
paint.live_fill({"x": 200, "y": 120}, (0, 1, 0, 1))              # Live Fill face (new group from line art)
mask = masks.create([circle])["created"][0]; masks.show_source([mask], True)
paint.describe([layer]); masks.describe([mask])
```

Edits name their layer/targets and their brush, colour and fill options explicitly (never the Brushes panel,
the shared paint colour or the Fill tool bar); stroke, fill and pixel-selection edits make the layer the
selection, as painting on the desktop does. Strokes take 2-128 samples (API-012's rules) and run inside the
canvas's stroke transaction (one `Paint`/`Erase Paint` step); the layer's pixel selection clips them and
Paint Layers inside a Pattern wrap seamlessly. Fill gaps are layer pixels (0-256); `sample` is `current`,
`all` or `references`. Mask settings and `live_paint.*` values are properties (API-004/016), a Mask's source a
reference (API-007). Limits: 16 targets per call, 128 samples/selection points, brush radius 512, 256
described Live Fill fills. MCP tools: `vecto_paint_describe`, `vecto_paint_create`, `vecto_paint_stroke`,
`vecto_paint_fill`, `vecto_paint_select`, `vecto_paint_modify_selection`, `vecto_paint_refine_edge`,
`vecto_paint_layers`, `vecto_paint_live`, `vecto_mask_describe`,
`vecto_mask_edit`.

## Drawings

```python
drawings = document.drawings
layer = drawings.create()["created"][0]                           # one empty Paint Layer cel on twos at the playhead
drawings.draw(layer, 0, ring, brush={"radius": 6, "color": {"encoding": "srgb", "rgba": [1, 0, 0, 1]}})
cel = drawings.new_cel(layer, 6)["created"][0]                    # frame 6 is the playhead for this call only
drawings.draw(layer, 6, ring, kind="vector")                      # a Pencil Curve into the cel shown at frame 6
drawings.set_length(layer, 0, 6)                                  # the exposure starting at 0 lasts 6 frames (ripples)
drawings.remove(layer, 10); drawings.expose(layer, 10, cel)       # Remove Assignment / Expose Drawing (Xsheet entry)
drawings.describe([layer], frame=3)                               # drawings, exposures [{start, end, drawing}], exposed
drawings.create_tween(layer, 0)                                   # Shape Tween: cel at 0 morphs into the next cel
drawings.set_tween(layer, [0], ease_out=0.5, step=2)              # Ease Out/In 0-1, Step 1-3; one step for all spans
drawings.remove_tween(layer, 0)
```

Every edit names one Drawing Layer. Cel commands (`new_cel`, `duplicate`, `clear`, `blank`, `remove`,
`make_unique`, `hold`, `insert_time`, `delete_time`, `draw`) take an explicit frame inside the scene range: it is
the playhead for that command only and the caller's playhead always returns; the layer becomes the selection, as
on the desktop. New cels and blanks cover the rest of the covering exposure, or `session_exposure` frames in a
gap. `move(layer, start, delta, copy=False)`, `merge`, `expose_on` and `set_length` are exposure timing.
Exposures are half-open `[start, end)` frames and timing structure, never animated (Show Drawing stays a
property). `draw` is API-021's raster stroke (`kind="raster"`, on the cel's Paint Layer) or API-012's Pencil
stroke (`kind="vector"`); on a blank or gap the session's Auto-create Cel makes a new cel. Limits: 16 described
layers, 256 drawings and 1024 exposures per layer, 1-10000 frames. Shape Tweens (API-038) name key cel A by its
exposure's `start`; both key cels must hold vector artwork and show different drawings. Describe adds `tweens`
`[{start, end, drawing_a, drawing_b, id, live, ease_out, ease_in, step}]` and the `inbetween` `{start, progress}` shown at the
frame. Tween settings are timing structure, never animated; 1-64 spans per settings edit. MCP tools:
`vecto_drawing_describe`, `vecto_drawing_create`, `vecto_drawing_cel`, `vecto_drawing_timing`, `vecto_drawing_draw`,
`vecto_drawing_tween`.

## Motion

```python
motion = document.motion
track = document.timeline.set_keys([{"owner": rect, "property": "transform.position.x", "frame": 0, "value": 100},
                                    {"owner": rect, "property": "transform.position.x", "frame": 20,
                                     "value": 300}])["keys"][0]["track"]
motion.catalog()                                                   # families, directions, parameters, curve presets
motion.apply([(track, 0)], {"family": "elastic", "direction": "out"}, side="outgoing")
motion.set_curve_preset([(track, 0)], "cubic_ease_in_out")         # or a procedure, or None (Linear)
motion.edit_profiles([{"track": track, "frame": 0, "arrival": {"amount": 2}, "connection": {"left": 0.3}}])
motion.offset_position_keys([(track, 0)], 40, 0)                   # world-space offset along the motion path
motion.bake([(track, 0)], side="outgoing")                         # editable keys; undo restores the procedure
motion.describe([rect], prefix="transform.")                       # arrival/departure/connection/dormant per key
```

Keys are API-016 references. A procedure is `{family, direction, departure_reach, arrival_reach, amount,
oscillations, return_crossing, peak_time, tail}`; omitted fields take the defaults (`apply`, curve presets) or the
key's current profile (`edit_profiles`). `side`: `incoming` (arrival of the interval ending at a key), `outgoing`
(departure of the interval starting there), `both`, `selected_intervals` (a lone key's following interval, else the
intervals between the named keys). `clear_dormant` removes profiles that final keys still store. Each edit is one
undo step through the desktop's motion commands; the object and key selection never change. Motion audition and
the motion path display range are view state and not exposed. Limits: 256 keys, 64 profile edits per call; bakes
use the native frame/key/sample budget. MCP tools: `vecto_motion_catalog`, `vecto_motion_describe`,
`vecto_motion_apply`, `vecto_motion_set_curve_preset`, `vecto_motion_edit_profiles`, `vecto_motion_clear_dormant`,
`vecto_motion_offset_position_keys`, `vecto_motion_bake`.

## Editorial

```python
editorial = document.editorial
marker = editorial.set_marker(12, duration=4, name="Beat")["marker"]   # active artboard, frames at its fps
editorial.set_marker(marker=marker, frame=30, color="RED")             # patch named fields
editorial.delete_marker(marker)
clip = document.media.place("/abs/clip.webm")["created"][0]
editorial.set_clip_timing([{"clip": clip, "start": 2.0, "in": 0.5}])  # seconds; one "Edit Clips" step
editorial.set_retime_mode([clip], "remap")                             # or "speed"
editorial.set_audio_output(ceiling=-6)                                 # or limiter=False; keyed with Auto Key
editorial.export_exposure_sheet("/abs/sheet.csv")                      # Drawing Layers, .csv or .xdts
editorial.export_otio("/abs/cut.otio")                                 # job; overwrite=True to replace
editorial.import_otio("/abs/cut.otio")                                 # job; a new active artboard
editorial.describe()                                                   # markers, clips, audio output
```

Markers, clip timing, Retime Mode, audio output, exposure sheets and OpenTimelineIO run through the desktop's own
editorial commands; each edit is one undo step, refusals change nothing and the selection never changes (the OTIO
import activates the new artboard and selects its first clip, as File › Import OpenTimelineIO does). Markers are
edited on the active artboard (activate another with `artboards.activate`). Paths are absolute and normalized;
existing files are replaced only with `overwrite=True`. Nested composition timing, relative trim-handle drags,
clip-level OTIO markers (read-only in describe), exposure sheet PDF and marker navigation are not exposed. Limits:
16 artboards per describe, 64 clip edits, 32 MiB OTIO files. MCP tools: `vecto_editorial_describe`,
`vecto_editorial_set_marker`, `vecto_editorial_delete_marker`, `vecto_editorial_set_clip_timing`,
`vecto_editorial_set_retime_mode`, `vecto_editorial_set_audio_output`, `vecto_editorial_export_exposure_sheet`,
`vecto_editorial_import_otio`, `vecto_editorial_export_otio`.

## Scene

```python
scene = document.scene
document.properties.set([circle], {"spatial.enabled": True})         # 3D switch (API-004 property)
scene.move([circle], {"z": -300})                                     # Move in 3D, artboard-space px
scene.rotate([circle], {"y": 1}, 30)                                  # Rotate in 3D about an artboard axis
scene.scale([circle], {"x": 2, "y": 2, "z": 2})                       # Scale in 3D along the artboard axes
camera = scene.create("camera", mode="normal")["created"][0]          # also area_light, shadow_catcher, perspective_*
scene.set_output_camera(camera)                                       # None: the implicit front camera
scene.make_3d([shape])                                                # solid tag; loose roots share a new 3D Layer
scene.remove_3d([shape])
scene.place_shadow_catchers([catcher], "under", around=[shape])      # under/behind/left/right/top
scene.set_environment_image([layer_3d], image)                        # a still image object, or None
scene.describe()                                                      # roles, poses, output camera, summaries
```

Spatial objects run through the desktop's Camera / 3D and Perspective commands; each edit is one undo step, refusals
change nothing and the caller's selection never changes (creation selects what it created, as on the desktop).
`local` poses are the authored base in parent space (pixels, degrees); `artboard_origin` and move deltas are
artboard 3D space. Camera, light, catcher, solid, 3D Layer and perspective parameters are ordinary properties
(describe, edit and key them with `document.properties`); 3D Layers are created with
`document.create.object("layer_3d")`. View navigation, the drawing plane, perspective guide display settings,
Alembic and 3D particles are not exposed. Limits: 64 targets, 16 artboards per describe, 256 described items. MCP
tools: `vecto_scene_describe`, `vecto_scene_create`, `vecto_scene_make_3d`, `vecto_scene_remove_3d`,
`vecto_scene_set_output_camera`, `vecto_scene_place_shadow_catchers`, `vecto_scene_set_environment_image`,
`vecto_scene_move`, `vecto_scene_rotate`, `vecto_scene_scale`. Rotate and Scale pivot on the first target's origin
unless `pivot` is given, as the 3D viewport's gizmo.

## Constraints and rigs

```python
constraints = document.constraints
tag = constraints.add([circle], "parent", targets=[rect])["created"][0]  # also transform, aim, limit, distance, …
constraints.describe([circle])                       # ordered tags, targets, weights, offsets, values, diagnostic
constraints.set_values([{"tag": tag, "member": "strength", "value": 0.5}])  # inspector keying rule
constraints.move(tag, 0); constraints.rename(tag, "Follow"); constraints.remove([tag])
constraints.set_target(tag, entry, other); constraints.switch([tag], False)  # no-jump switch, keys where active
chain, end_target = document.rigs.add_ik(upper_bone, lower_bone)["created"]
document.rigs.switch_ik([chain], "fk"); document.rigs.match([chain], "ik_to_fk")
document.rigs.bind([artwork], [upper_bone, lower_bone], method="weighted")
document.point_tags.create(curve, [anchor_a, anchor_b], name="Ends")  # API-011 anchor IDs
```

Constraint tags, IK chains, Rig Bindings and Point Selection tags run through the desktop's commands; each edit is one
undo step (an add with targets included), refusals change nothing and the caller's selection never changes.
`constraint_tag.<tag>.<member>` values key at the playhead per the active-track/Auto Key rule; explicit-frame keys go
through `document.timeline`. Poses tags, the tracking kinds (Track, Stabilize, Landmark), handle drags, Setup Mode,
Mirror Rig, weight painting and rig bakes are not exposed. Limits: 64 owners/tags/IDs, 16 targets per add, 256
described tags, 64 value edits, 4096 anchors. MCP tools: `vecto_constraint_describe`, `_add`, `_remove`, `_move`,
`_transfer`, `_rename`, `_target`, `_switch`, `_offsets`, `_set_values`; `vecto_rig_describe`, `_add_ik`,
`_create_ik_target`, `_switch_ik`, `_match`, `_bind`, `_binding`, `_set_bones`, `_set_influence`;
`vecto_point_tag_describe`, `vecto_point_tag_edit`.

## Physics

```python
physics = document.physics
physics.add_bodies([ball]); physics.add_bodies([floor], static=True)   # Add Rigid Body / Make Static Collider
physics.set_body([ball], {"physics.restitution": 0.4, "physics.mode": "dynamic"})
physics.set_world({"physics.world.gravity_y": 9.81, "physics.world.wall_bottom": True})
wind = physics.create("force.wind", references=[ball])["created"][0]   # references become the force's targets
hinge = physics.create("joint.hinge", references=[ball, other])["created"][0]
physics.set_joint([hinge], {"joint.limits_enabled": True, "physics.motor.speed": 90})
physics.describe([ball, wind, hinge])           # worlds, bodies, forces, joints with base values and bake ranges
receipt = physics.bake([ball], 0, 120)          # job: waits; cancel a running one with physics.cancel(job_id)
physics.unbake([ball]); physics.reset()
```

Body tags, forces, joints, world settings, Reset Simulation, Unbake and bakes run through the desktop's Physics
commands; each edit is one undo step, refusals change nothing and the caller's selection never changes (creation
selects the new force or joint). Animatable values key at the playhead per the inspector's rule; explicit-frame keys on
`physics.*` addresses go through `document.timeline`. Final previews and still exports refuse live physics: bake
first. Force targets may be Rigid Bodies, 3D Particle Systems or Particle Groups. Ropes, FLIP fluids, Granular, 2D
particle systems, attachment roles and clone connections are not exposed. Limits:
64 targets, 32 values, 256 described items, bakes of ≤ 3600 frames, one running bake. MCP tools:
`vecto_physics_describe`, `_create`, `_bodies`, `_set_values`, `_set_world`, `_force_targets`, `_simulation`,
`_bake` (with `vecto_job` / `vecto_job_cancel`).

## Tracking

```python
tracking = document.tracking
tracker = tracking.create(video)["created"][0]                  # Motion Tracker, a child of the video
track = tracking.add_track(tracker, 141.5, 233.3, frame=0)["created"][0]   # source px on frame 0's plate
tracking.set_tracks(tracker, [track], {"key_smooth": 2, "pattern_x": 12, "pattern_y": 12})
receipt = tracking.track(tracker, 0, 19, tracks=[track])        # job: waits; cancel = the desktop's Stop
tracking.samples(tracker, track, 0, 19)                         # tracked position per timeline frame
tracking.bind(tracker, [track], [logo])                         # a Track tag: the logo follows the track
tracking.create_nulls(tracker, [track]); tracking.stabilize(tracker, [track])
tracking.describe([tracker])                                    # tracks, settings, coverage, status
```

Tracker creation, tracks, settings, runs and followers go through the desktop's tracking commands; each edit is one
undo step, refusals change nothing and the caller's selection never changes (creation selects the new tracker). A run
tracks forward (or backward when `last < first`) inside the playback range and is accepted as one `Accept Point
Tracking` step unless its inputs changed; a stopped run keeps its tracked prefix; with the desktop's Follow on, the
playhead follows the run. Track Enabled and attach offsets key at the playhead per the inspector's rule; explicit-frame
keys on `tracking.track.<id>.*` go through `document.timeline`. The isolated preview worker refuses video: use still
exports for pixels. Camera Track/Solve, surface tracks, masks, lens calibration and drag corrections are not exposed.
Limits: 16 trackers per describe, 256 described tracks, 64 tracks or targets and 8 values per edit, 240 sample
frames, 3600-frame runs, one running run. MCP tools: `vecto_tracking_describe`, `_samples`, `_create`, `_add_track`,
`_tracks`, `_set_tracks`, `_bind`, `_track` (with `vecto_job` / `vecto_job_cancel`).

## 3D particles

```python
particles = document.particles
system = particles.create("particles.system", mode="normal")["created"][0]   # with its default Emitter
emitter = particles.create("particles.emitter", references=[system])["created"][0]   # nested: mode "child"
document.properties.set([emitter], {"particles3d.rate": 2000, "particles3d.emission": "burst",
                                    "particles3d.look_color": (1, 0.6, 0.1, 1)})
document.timeline.set_keys([{"owner": emitter, "property": "particles3d.speed", "frame": 30, "value": 60}])
kill = particles.create("particles.kill", references=[system])["created"][0]
particles.create("particles.condition", references=[kill])     # wraps the operator
particles.set_gradient([emitter], [{"offset": 0, "color": {"type": "color", "encoding": "srgb", "rgba": [1, 1, 1, 1]}},
                                   {"offset": 1, "color": {"type": "color", "encoding": "srgb", "rgba": [1, 0, 0, 0]}}])
particles.set_profile([emitter], "particle-size-life", [{"position": 0, "value": 1}, {"position": 1, "value": 0}])
document.physics.create("force.turbulence", references=[system])   # the force targets the System
particles.describe()                                           # Systems depth first: roles, values, references, looks
```

Every role of Create › 3D Particles goes through the desktop's creation command with its insertion rules; settings
and the Event Source / Change Group references are `particles3d.*` properties (`document.properties`, keys through
`document.timeline`); Condition nesting, Shape sources and Follow Path paths are hierarchy moves. Each edit is one undo
step and refusals change nothing. The isolated preview worker refuses GPU particles: use still exports for pixels.
Linux only (as the menu). Limits: 64 targets, 256 described objects, 256 gradient stops. MCP tools:
`vecto_particles_describe`, `_create`, `_gradient`, `_curve`.

## Audio FX

```python
audio = document.audio
clip = document.media.place("/abs/voice.wav")["created"][0]
chain = audio.add_chain([clip])["created"][0]                  # Add FX Chain (an Audio FX tag)
gain = audio.add_effect([chain], "gain")["created"][0]          # kinds: audio.catalog()["kinds"]
filt = audio.add_effect([chain], "filter")["created"][0]
audio.set([gain], "gain", -12)                                  # keys at the playhead with Auto Key / an enabled track
audio.set([filt], "mode", "High-pass")                          # modes by index or choice label
audio.move_effects([filt], -1)                                  # Move Up; transfer_effect reorders/moves/copies
probe = audio.add_probe([clip])["created"][0]
audio.set_curve([probe], curve_id)                              # a single-contour path, line or circle
layer = audio.add_field([gain], "gain", field_id)["created"][0] # an audio-driven Field on the Gain
audio.set([layer], "strength", 0.5)
document.timeline.set_keys([{"owner": audio.describe([clip])["clips"][0]["chains"][0]["definition"],
                             "property": f"audio_fx.{gain}.gain", "frame": 48, "value": -24}])
audio.describe([clip])                                          # chains, effect stacks, values, layers, probes
```

FX Chains, effects, Curve Probes and audio-driven Fields go through the desktop's Audio FX commands with the explicit
IDs as their selection context (the caller's selection is kept); each edit is one undo step and refusals change
nothing. Effect and Field-layer members are owned by the chain's shared `definition`, chain Enabled and probe members
by the clip (for `document.timeline` keys). Full Field layer lists of an effect: `document.fields.set_layers` with the
effect ID as owner. Clip gain/mute and the artboard limiter are `document.editorial`. Limits: 64 targets, 64 described
clips. MCP tools: `vecto_audio_catalog`, `_describe`, `_chain`, `_effect`, `_set`, `_probe`, `_field`.

## Recovery and limits

Keep `operation_id` whenever `OutcomeUnknown` is raised. Reconnect to the **same
launch ID**, then call `connection.operations.get(operation_id)`. A retained
receipt is authoritative even after undo, document replacement or adapter restart.
Retry only the original operation ID with identical input; generating a new ID can
duplicate an edit. A desktop restart makes previous outcomes unavailable.

The native endpoint admits four authenticated clients, at most eight queued
operations per client and 32 total. Rectangle batches have at most 32 steps.
Inspection requires explicit targets (64 owners / 128 property values).
Previews have one worker plus one queued capture, a 4096-pixel maximum axis
(`max_size` defaults to 512), 32 MiB PNG maximum and four retained results.
Larger PNGs are fetched in chunks within the 4 MiB response limit. Busy edits and
stale context are refused rather than interrupting the user's gesture. Document
history and output render-setting history are separate.

Each preview renders in a fresh `vecto-preview-worker` process with a hard 1 GiB
memory cap for the whole process (Linux: a per-preview memory cgroup with swap
disabled). A worker that exceeds it is killed and reported as `limit_exceeded`;
where the cap cannot be enforced, previews are refused. `memory_accounting`
reports the worker's kernel-measured peak plus the editor's tracked capture and
retained-result charges. Captures containing video, audio or streamed sources
are not yet supported by the isolated worker.

MCP exposes matching tools, document/property resources, an animated-rectangle
prompt and `image/png` resources at `vecto://<instance>/previews/<job-id>`.
Credentials stay in private per-user discovery files and never appear in MCP
instance listings. Linux discovery uses `~/.cache/vecto/automation`, macOS uses
`~/Library/Caches/vecto/automation`, and Windows uses `%LOCALAPPDATA%/vecto/automation`.
The Microsoft Store version of Vecto may keep it in
`%LOCALAPPDATA%/Packages/<package>/LocalCache/Local/vecto/automation`; clients look in both.

The live acceptance runner is `tests/automation_live_test.py`; it requires an
explicit disposable desktop instance and leaves the final rectangle open.
