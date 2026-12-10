# Performance and level of detail

## What the runtime does for you

- **One draw per atlas page and blend mode** for each character. Each pose rewrites the mesh's
  vertex buffer in place; the indices change only when In Front stacks a part again.
- **No allocation per frame** in the runtime core after a warm-up: an instance's first two
  poses and the first use of a mixer track, a queue or the crossfade table may allocate, nothing
  after that (the core tests count allocations). This is the core; Godot's own work is not
  counted.
- **Shared data.** Nodes of the same character share its data, textures and Live Mesh
  factorizations. Each node keeps only its own pose and state.
- **Live Mesh factors lazily**: on the first pose that shows a mesh, never while loading.

For what each deformation mode costs, see
[Deformation modes](12-deformation-modes.md#what-each-costs).

## Level of detail

| Member | Does |
|---|---|
| `deformation` | Live Mesh, Corrections or Skinning only ([Deformation modes](12-deformation-modes.md)). |
| `update_interval` | Poses on every N-th frame only (1: every frame). |
| `update_rate` | Poses at most this many times per second (0: off). Above 0 it replaces `update_interval`. |
| `pause_when_off_screen` | Does not pose while the character cannot be seen. Off by default. |

What keeps running every frame, whatever you set: play time, the mixer's tracks, queues and
crossfades, and events. Events are never lost or delayed. Only posing and drawing wait.

- Anything that changes the pose between two update frames (a time, an Action, a target, an
  override) is drawn on the next update frame. A node's first pose is never deferred.
- Queries and hit tests between update frames read the pose that is drawn, so they agree with
  what the player sees.
- Secondary motion collects the time between poses and steps it in the next pose, at most
  0.25 s per pose.
- When a paused character becomes visible again it poses at once and restarts its secondary
  motion at rest, as after a teleport. The time it was hidden is not simulated.

The example `level_of_detail` picks the mode and the interval by distance:

<!-- snippet: godot/examples/level_of_detail/level_of_detail.gd -->
```gdscript
	for arm in get_tree().get_nodes_in_group("crowd"):
		var distance: float = arm.position.distance_to(FOCUS)
		if distance < 200.0:
			set_detail(arm, VectoCharacter.DEFORMATION_LIVE_MESH, 1)  # every frame
		elif distance < 500.0:
			set_detail(arm, VectoCharacter.DEFORMATION_CORRECTIONS, 2)  # every second frame
		else:
			set_detail(arm, VectoCharacter.DEFORMATION_SKINNING, 4)  # every fourth frame
```

A change of level of detail starts a new pose. Setting a member to the value it already has
costs nothing, so a guard like this one is optional and only keeps the intent readable:

<!-- snippet: godot/examples/level_of_detail/level_of_detail.gd -->
```gdscript
# Assign only what changes: setting a level of detail starts a new pose.
func set_detail(arm: VectoCharacter, deformation: int, interval: int) -> void:
	if arm.deformation != deformation:
		arm.deformation = deformation
	if arm.update_interval != interval:
		arm.update_interval = interval
```

## Counting poses

`get_debug_pose_count()` returns how many poses a node has computed. In the example above, over
121 frames at 60 frames per second, the near arm posed 125 times, the middle one 65, the far one
35 and the one off screen 2 (its spawn).

## Culling

The node culls by a rectangle that covers every pose its Actions reach, grown by every target
position the game set and by every pose the node has drawn, plus a margin
(`get_culling_rect()`). It only grows until the character is reloaded, and it never culls a
pose that is drawn. `pause_when_off_screen` tests the same rectangle (`is_on_screen()`).
