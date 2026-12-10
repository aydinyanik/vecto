# Bone overrides and queries

## Overrides

Game code can override the local position, rotation and scale of any Bone or Group (not an
external target). A node argument is a name or an index in node order.

| Method | Overrides |
|---|---|
| `set_bone(node, position, degrees, scale, weight)` | All three. |
| `set_bone_position(node, position, weight)` | Position only. |
| `set_bone_rotation(node, degrees, weight)` | Rotation only. |
| `set_bone_scale(node, scale, weight)` | Scale only. |
| `clear_bone(node)`, `clear_bones()` | Remove overrides. |
| `is_bone_overridden(node)` | Whether a node has one. |

The weight runs from 0 to 1: the result is `(1 - weight) * value from the Action + weight *
your value`, per channel. Weight 1 replaces the Action's value; 0 changes nothing. Rotation
blends linearly in degrees. An override stays until it is cleared, also across a reload.

Overrides apply after the Actions, controls and pose sets, and before the constraints. So an
IK chain or a Limit at full Strength still wins over an override, and secondary motion swings
from the overridden pose.

<!-- snippet: godot/examples/bone_queries/bone_queries.gd -->
```gdscript
	if elapsed < 1.5:
		# Weight 1 replaces the Action's rotation of the arm; 0.5 would be halfway.
		$Hero.set_bone_rotation("arm", sin(elapsed * 2.0) * 45.0, 1.0)
	elif $Hero.is_bone_overridden("arm"):
		$Hero.clear_bones()  # the Action alone again
```

### Aiming a Bone at the mouse

Two ways, without any setup in Godot:

- **With an override.** Each frame, read `get_bone_transform("arm", VectoCharacter.SPACE_GLOBAL)`,
  take the angle from its origin to `get_global_mouse_position()`, turn it into the frame of
  the arm's parent (the override's rotation is local) and call `set_bone_rotation("arm",
  degrees)`.
- **With an Aim constraint.** If the rig in Vecto has an Aim constraint on the arm with an
  external target, one line per frame aims it, flip included:
  `hero.set_target("AimTarget", hero.to_local(get_global_mouse_position()))`.
  `get_target_names()` lists the names you can use
  ([Targets and constraints](07-targets-and-constraints.md)).

## Queries

Queries read the current pose. Each takes a space (default node space, see
[Spaces](04-the-character-node.md#spaces)).

| Method | Returns |
|---|---|
| `get_bone_transform(node, space)` | The Bone's or Group's frame: origin at the joint, X along the Bone. |
| `get_bone_tip(node, space)` | The Bone's tip: joint plus length times its current stretch. |
| `get_bone_length(node)` | The rest length. |
| `get_bone_names()`, `get_character_node_names()` | Bones only, or every node. |
| `get_character_node_index(name)`, `get_character_node_parent(node)`, `get_character_node_count()` | Node order. |
| `get_pose_bounds(space)`, `get_rest_bounds(space)` | Bounds of the drawn pose, or of the rest pose. |
| `character_to_node(point)`, `node_to_character(point)` | Converts between character space and node space. |

A marker on the arm's tip, in Godot's canvas space:

<!-- snippet: godot/examples/bone_queries/bone_queries.gd -->
```gdscript
	# Where the arm's tip is now, in the canvas space the marker lives in.
	$Spark.global_position = $Hero.get_bone_tip("arm", VectoCharacter.SPACE_GLOBAL)
```

## Hit tests

`hit_test(point, space)` returns the topmost part under a point as a Dictionary with `slot`,
`slot_index`, `attachment`, `attachment_index` and `kind` (`"drawn"`), or an empty Dictionary.
`hit_test_all(point, space)` returns every part under it, topmost first.

<!-- snippet: godot/examples/bone_queries/bone_queries.gd -->
```gdscript
	# Hit tests take a point in the node's own space.
	var hit: Dictionary = $Hero.hit_test($Hero.to_local($Probe.global_position))
	var slot: String = hit.get("slot", "")
```

A hit test uses the triangles the pose draws. Points on an edge count as inside. Texture
transparency is not read, so the transparent corners of a part's picture still hit; a
triangle whose three corners are fully transparent does not.
