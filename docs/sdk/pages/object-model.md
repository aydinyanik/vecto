# Objects, classes and the document hierarchy

## A rectangle in the document is a Python object

`board.create(vecto.Rectangle, width=160, height=90)` returns a `vecto.Rectangle`. It holds
the object's ID and reads everything else live from the desktop, so it always shows the
current document. Its attributes are the object's Inspector properties:

| You write | It reads or edits |
| --- | --- |
| `rect.width` | the authored base value of `primitive.width` |
| `rect.width = 200` | an Inspector edit (Auto Key and keyed tracks behave as on the desktop) |
| `rect.props["primitive.width"]` | the same property by its registry address |
| `rect.at(30).width` | the sampled value at frame 30, without moving the playhead |
| `rect.key("width", frame=30, value=200)` | one key at an explicit frame |

Every edit is one desktop command and one undo step. `doc.nodes(a, b).set(...)` edits
several objects in **one** command.

## Python inheritance

Each object is an instance of the most specific class the SDK knows:

```text
Entity                     an object with an ID in one document
└── Node                   name, hierarchy, transform, properties, keys, tags
    ├── Shape              fills, strokes, styles, effects
    │   ├── Primitive  ──  Rectangle, Star, Polygon, … (catalog classes)
    │   ├── Path
    │   └── Text
    ├── Group          ──  Null, Pattern; Layer3D
    ├── Generator      ──  Cloner, Blend, Layout, … (catalog classes)
    ├── Modifier / Deformer / Field / Effector / Particles  ──  catalog classes
    └── Media, Mask, Physics, Rig, MotionTracker, Instance, LiveBoolean
```

Family classes such as `Shape` and `Generator` are written by hand and carry each family's
behaviour (`shape.add_fill()`, `cloner.effectors`). The **catalog classes** below them
(`Rectangle`, `Cloner`, `LinearField`, …) are generated from the desktop's type catalog when
you connect: one class per creatable type with a typed attribute per property and a `Choice`
enum per mode (`vecto.Cloner.Distribution.GRID`). A new object type in the desktop appears as a
new class without an SDK update; an object outside the catalog falls back to its family class,
then to `Node`. The installed type stubs and this reference use a checked-in snapshot of the
same catalog. See the [class reference](reference/index.md) for the complete tree.

## The document hierarchy is different

This is a document hierarchy you can create:

```text
Cloner
└── Rectangle
```

It means the Cloner **contains** the rectangle (`rect.parent == cloner`). Wrapping or
reparenting changes where an object lives in the document; it never changes its Python class.
A generator consumes its nested children or explicit references: an unrelated object beside
it is not an input.

The script below shows both relationships against a running desktop:

<!-- example: object_model -->

## Errors

Edits refused by the desktop raise `vecto.Refused` (with a `code` and per-target
`refused_targets`) and change nothing. `vecto.StaleState` means the desktop document changed
since the Session last saw it; nothing was applied. Both inherit from `vecto.VectoError`.

## The low-level binding

`vecto.rpc` is the flat protocol binding underneath: string IDs in, native JSON receipts out.
The SDK and the MCP adapter use it; `session.rpc` is the connection of an SDK session. Its
classes are documented in their own [reference section](reference/rpc/index.md).
