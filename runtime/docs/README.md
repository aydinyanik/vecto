# Vecto Character for Godot: manual

This manual is for game developers who play characters made in Vecto inside a Godot 4
game. It assumes you know Godot. It does not assume you know Vecto's code.

The addon is part of the Vecto character runtime. The runtime is MIT licensed (see
[LICENSE](../LICENSE)).

## Contents

1. [What the addon is](01-introduction.md)
2. [Installing the addon](02-installing.md)
3. [Exporting a character from Vecto](03-exporting-from-vecto.md)
4. [Importing and the VectoCharacter node](04-the-character-node.md)
5. [Playing Actions](05-playing-actions.md): simple playback, the mixer, AnimationPlayer and AnimationTree
6. [Events](06-events.md)
7. [IK targets and other constraints](07-targets-and-constraints.md)
8. [Secondary motion](08-secondary-motion.md)
9. [Controls and poses](09-controls-and-poses.md)
10. [Bone overrides and queries](10-bone-overrides-and-queries.md)
11. [Flip](11-flip.md)
12. [Deformation modes](12-deformation-modes.md)
13. [Drawing Layer sequences](13-drawing-layer-sequences.md)
14. [In Front](14-in-front.md)
15. [Performance and level of detail](15-performance-and-level-of-detail.md)
16. [The example project and the demo](16-examples-and-demo.md)
17. [Troubleshooting](17-troubleshooting.md)
18. [Not yet available](18-not-yet-available.md)
19. [The file format](19-file-format.md)
20. [The C API](20-c-api.md)
21. [Bounds, clips and attach points](21-bounds-clips-and-points.md)
22. [Draw Order](22-draw-order.md)

## Conventions

- **Character space** is where the runtime poses a character: X to the right, **Y down**,
  in Vecto document units. Its origin is the pivot of the character's root in Vecto.
- **Node space** is the local space of the `VectoCharacter` node. It equals character space
  unless the node is flipped ([Flip](11-flip.md)).
- Angles are degrees. A positive angle turns clockwise on screen.
- Every GDScript snippet in this manual is copied from a script of the example project
  (`runtime/godot/examples`). The project runs headless in the addon's checks, so the
  snippets run as printed. `check_manual.py` in this folder checks that they still match.
