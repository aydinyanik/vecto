# In Front

A Bone's **In Front** value in Vecto decides how the folds of a Live Mesh part stack: for
example whether a forearm folded back over the upper arm draws in front of it or behind it.

- The export stores each Live Mesh part's triangles in the order Vecto stacks them at rest,
  with Vecto's own code.
- A keyed In Front becomes a track. Whenever its value changes, the runtime stacks the
  triangles again the same way, so an arm can pass behind the body and then in front of it.
- Under the mixer (crossfades, several Actions, AnimationPlayer, AnimationTree) In Front blends
  as a number, as Vecto's clip crossfades blend it. The fold flips during a crossfade where
  Vecto's does.

The example `in_front` crossfades from an Action where the fold is behind to one where it is in
front:

<!-- snippet: godot/examples/in_front/in_front.gd -->
```gdscript
func _ready() -> void:
	$Arm.play("behind", 0, 0.0)
	$Arm.queue("front", 0, 0.3)
```

## Limits

- In Front changes nothing for Weighted bindings and plain pictures, in Vecto and in the game.
  Order between different parts is slot order, which [Draw Order](22-draw-order.md) can key.
- Stacking again costs time on every frame where an In Front value changes, also on each
  frame between two different keys: about 175 µs for the test arm (`fold_arm`, one 200 x 40
  part) on the workstation of [Deformation modes](12-deformation-modes.md#what-each-costs)
  (slice report GAME-012). Frames without a change cost nothing extra.
- `get_mesh_draw_indices(slot)` returns the triangle order a slot draws with now, for checks
  and debugging.
