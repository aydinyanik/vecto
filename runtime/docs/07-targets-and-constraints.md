# IK targets and other constraints

## What exports

These Vecto constraint tags export Live, and the runtime solves them every frame in the order
Vecto solves them: **Parent**, **Transform**, **IK Chain**, **Aim**, **Limit**, **Distance**,
and Bone limits. Soft reach, stretch, squash and keyed Strength behave as in Vecto. The rig
math is Vecto's own code, shared with the runtime.

A constraint whose target is outside the character in Vecto becomes an **external target**: a
node of the character that the game sets. Until the game sets it, it stays where it was at
export.

## Moving a target

Any node a constraint follows is a target the game can move:

| Method | Does |
|---|---|
| `set_target(node_name, position)` | Places the target at a position in node space. |
| `set_target_rotation(node_name, degrees)` | Gives the target a world rotation. |
| `clear_target(node_name)` / `clear_targets()` | Gives the target back to the Action. |
| `get_target_names()` | Lists the external targets and every node a constraint follows. |

A target keeps its game position until it is cleared, also across a character reload.
`set_target` returns `false` (and prints a warning) for a name the character does not have.

The example `ik_target` makes an arm reach for a point that moves in a circle:

<!-- snippet: godot/examples/ik_target/ik_target.gd -->
```gdscript
func _process(delta: float) -> void:
	elapsed += delta
	$Goal.position = Vector2(560, 270) + Vector2(cos(elapsed), sin(elapsed)) * 60.0
	# Targets are given in the character node's own space.
	$Arm.set_target("hand_ik", $Arm.to_local($Goal.global_position))
```

`to_local()` turns a canvas position into the node's space, so the target is right also when
the node is moved, rotated, scaled or flipped.

## Checking a pose outside Godot

`vchar pose <file> <action> <frame> --target <node> <x> <y>` prints the pose the runtime
computes with that target, in character space. The addon's checks compare the node against
it.

## Refused for now

The export refuses, with a reason: a constraint on a cutout or one that targets a cutout, an
IK chain with Groups between its Bones, a constraint Strength driven by a Field, and
constraint dependency cycles.
