# What can I create?

Pick a class, then create it on the active artboard or around an existing object. Every
creation runs the desktop's own creation command, returns the new node as its class, and
sets the values you pass in the **same** undo step.

[**Browse every catalog class →**](../reference/catalog/index.md)

The catalog classes are generated from the desktop's type catalog: each page lists the
class's typed attributes, units, ranges and choices.

## Choose the creation call

| What you want | Call | Classes |
| --- | --- | --- |
| Rectangle, Star, Polygon and other primitives | `board.create(vecto.Rectangle, width=120)` | [Primitives](../reference/catalog/index.md#primitives) |
| Null, Pattern, 3D Layer around existing objects | `shape.wrap(vecto.Null)` | [Groups](../reference/catalog/index.md#groups) |
| Cloner, Blend, Layout, Packing and other generators | `shape.wrap(vecto.Cloner)` | [Generators](../reference/catalog/index.md#generators) |
| Trim, Path Offset, Subdivide and other Generate modifiers | `shape.wrap(vecto.Trim)` | [Generate modifiers](../reference/catalog/index.md#generate-modifiers) |
| Bend, Twist, Grid Warp and other deformers | `shape.create_child(vecto.Bend)` | [Deformers](../reference/catalog/index.md#deformers) |
| Fields for a generator, Effector or modifier | `cloner.create_child(vecto.LinearField)` | [Fields](../reference/catalog/index.md#fields) |
| Effectors for a generator | `cloner.create_child(vecto.RandomEffector)` | [Effectors](../reference/catalog/index.md#effectors) |
| 3D particle systems and their emitters/operators | `board.create(vecto.ParticleSystem3D)` | [3D particles](../reference/catalog/index.md#3d-particles) |

`wrap` makes the new object the parent of the node (an Alt-click creation), `create_child`
creates it under the node (a Shift-click creation: Fields and Effectors are added to the
owner's lists), `create_sibling` creates it beside the node and `board.create` at the
artboard root. A generator consumes its nested children or explicit references, never
neighboring siblings.

## Create, group and clone a shape

This script opens a new project, makes an orange square, groups it in a Null, clones the
group on a grid and drives the clones with a Random Effector shaped by a Linear Field:

<!-- example: create_objects -->

Values accept attribute names (`width`), dotted suffixes (`"position.x"`), full registry
addresses (`"appearance.base.fill.color"`) and `(x, y)` pairs (`position=(200, 180)`).

## Other creation routes

These objects are not in the type catalog; they have their own calls:

| Object | Call |
| --- | --- |
| Text | `board.create_text("Hello", position=(40, 40))` (point, area or on a path) |
| Freehand strokes | `board.draw(samples, brush=...)` |
| Images, video, audio, SVG, Photoshop layers | `board.place([path], ...)` |
| Paint and Drawing Layers | `board.create_paint_layer()`, `board.create_drawing_layer()` |
| Camera, lights, shadow catchers, perspective grids | `board.create_scene_object("camera")` |
| Physics forces and joints | `board.create_force("wind", target)`, `board.create_joint("hinge", a, b)` |
| Masks | `source.create_mask()` |
| Instances | `node.create_instance()` |
| Motion Trackers | `video.create_tracker()` |
| Artboards | `doc.create_artboard()` |

Tags (constraints, physics bodies, node graphs, Audio FX) attach to an existing node:
see `node.add_constraint`, `node.add_rigid_body`, `node.add_graph` and `clip.add_audio_fx`.

## Ask your running desktop for its catalog

The desktop you attach to is authoritative: its catalog may be newer than this reference.

```python
import vecto

with vecto.connect() as session:
    for token, cls in sorted(session.catalog.classes.items()):
        print(f"{token:32} vecto.{cls.__name__} ({cls.__mro__[1].__name__})")
```
