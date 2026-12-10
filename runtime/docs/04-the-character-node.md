# Importing and the VectoCharacter node

## Importing

Copy the exported `.vchar` file and its atlas page (`name@1x_0.png`) into your project,
side by side. Godot imports the `.vchar` as a **VectoCharacterData** resource. The importer
also turns off **Fix Alpha Border** on the page, because the page is premultiplied.

When you export again from Vecto into the same place, Godot reimports the file and every
`VectoCharacter` that uses it updates, also while a scene is open in the editor.

## Placing a character

1. Add a **VectoCharacter** node (it is a `Node2D`).
2. Drag the imported `.vchar` onto its **Character** property.
3. Pick an Action in **Action** (a drop-down of the file's Actions). Without one the node
   shows the setup pose: the rest pose with the setup values of every slot.
4. Optionally pick a **Skin**, set **Time** (where the Action starts, in seconds, up to its
   length) and turn on **Playing** so the Action plays when the game starts.

Action, Skin, Playing and Time are what the game starts with, and the scene saves them. In
the editor, Playing does not animate the node; use the Preview group below.

The character's origin is the pivot its root had in Vecto. The node's position, rotation
and scale place the whole character; one character unit is one pixel at scale 1.

The example scene `getting_started` plays the node that is placed in the scene, and makes a
second one from code:

<!-- snippet: godot/examples/getting_started/getting_started.gd -->
```gdscript
func _ready() -> void:
	# The Hero node in the scene has its character and action set in the inspector.
	$Hero.play()

	# The same character from code: load the imported file and give it to a new node.
	var data: VectoCharacterData = load("res://characters/cutout_minimal.vchar")
	var friend := VectoCharacter.new()
	friend.character = data
	friend.position = Vector2(276, -213)
	friend.scale = Vector2(3, 3)
	add_child(friend)
	friend.play("walk")
```

Several nodes can share one `VectoCharacterData`. Each node keeps its own pose, time, mixer,
targets, controls and secondary motion; the character data, the atlas textures and the
Live Mesh factorizations are shared.

## In the editor

All of it is in the node's inspector; hover a property for its description.

- **Preview** (editor only, never saved, never used by the game): **Action**, **Skin**,
  **Time** and **Playing** show another Action, Skin and moment in the viewport without
  changing what the game starts with. Empty Action or Skin shows the game's. Playing plays
  the previewed Action at Speed (a one-shot stops at its end) and fires no events; Time is
  its scrub bar. Changing the game's Action, Skin or Time ends the Preview. Godot marks the
  scene as changed after a Preview edit, but saving writes the same file.
- **Mixing**: Default Mix Time and Mix Times rows, crossfades without code
  ([Playing Actions](05-playing-actions.md#mix-times-without-code)).
- **Animation Player**: gives an AnimationPlayer or AnimationTree the Actions without a
  script line ([Playing Actions](05-playing-actions.md#animationplayer)).
- **Debug**: **Bones**, **Bounds**, **Meshes**, **Clips** and **Points** draw the
  character's Bones (as Godot draws Bone2D), Bounds shapes (Debug > Shapes > Collision >
  Shape Color), mesh triangle edges (Debug > Shapes > Paths > Geometry Color), Clip shapes
  (dashed, Debug > Shapes > Navigation > 2D > Geometry Edge Color) and attach points (a
  Marker2D cross that turns with the point). They draw in the editor and in debug runs,
  never in release exports.

## The resource

`VectoCharacterData` tells you what a file contains:

| Method | Returns |
|---|---|
| `is_valid()` | `true` when the file loaded and passed the runtime's validation. |
| `get_load_error()` | Why it did not, otherwise an empty string. |
| `get_character_name()` | The character's name. |
| `get_action_names()` | The Actions. |
| `get_node_names()` | The character's nodes (Bones and Groups). |
| `get_rest_bounds()` | The rest bounds the export wrote, in character space. |
| `get_animation_library()` | An `AnimationLibrary` for AnimationPlayer and AnimationTree ([Playing Actions](05-playing-actions.md#animationplayer)). |

## Spaces

Every query takes an optional space (a `VectoCharacter.SPACE_*` constant):

| Constant | Space |
|---|---|
| `SPACE_CHARACTER` | Where the runtime poses: X right, Y down, document units. |
| `SPACE_NODE` (the default) | The node's local space: character space mirrored by `flip_h` and `flip_v`. Use `to_local()` and `to_global()` with it. |
| `SPACE_GLOBAL` | Godot's canvas space: the node's global transform times node space. |
| `SPACE_LOCAL` | A Bone's transform relative to its parent (only `get_bone_transform` and `get_bone_tip`). |

Targets and hit tests take node space.
