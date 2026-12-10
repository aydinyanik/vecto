# Controls and poses

## Poses

A Vecto **Poses** tag holds named poses, for example the mouth shapes of a face, each with a
weight. They export Live as **pose sets** and blend as in Vecto:

- weights are clamped to 0..1 and scaled down when they add up to more than one;
- positions and rotations add, scale and Stretch multiply;
- visibility switches to the heaviest pose.

Poses may move Bones and Groups (position, rotation, scale, Stretch) and show or hide parts.
Keyed pose weights play with the Action.

## Controls

A **Slider** or **2D Region** controller Null inside the character exports as a **control**
named after the Null. When a Link Property maps the control's value onto a pose weight (for
example the one Add Slider makes), the game sets the pose through the control.

<!-- snippet: godot/examples/controls/controls.gd -->
```gdscript
	if elapsed < 1.5:
		# 0 is the neutral face, 1 the full squint; values are clamped to the range.
		$Face.set_control("squint", 0.5 + 0.5 * sin(elapsed * 3.0))
	elif not released:
		released = true
		$Face.clear_control("squint")  # back to what the Action plays
```

| Method | Does |
|---|---|
| `set_control(name, value)` | Sets a slider. The value is clamped to its range and replaces the Action's value until it is cleared. |
| `set_control_vector(name, Vector2)` | Sets a 2D region. |
| `get_control(name)`, `get_control_vector(name)` | Read the current value. |
| `clear_control(name)`, `clear_controls()` | Give the control back to the Action. |
| `get_control_names()` | Lists the controls. |
| `get_control_range(name)` | A Dictionary with `kind` (`"slider"` or `"region"`), `min`, `max`, `neutral` (Vector2) and `step`. |

A control set by the game survives a character reload. `vchar pose <file> <action> <frame>
--control <name> <x> [<y>]` prints the pose a control value gives.

## Path Follow

A Path Follow tag along a path inside the character exports Live, with its keyed progress,
when the path does not deform and its Group moves rigidly.

## Refused or baked

- A Link Property onto a pose weight from anything other than a control through a straight
  Curve Map is **Baked**: sampled at every Action frame.
- Refused: poses that change opacity, path points, drawings or custom properties; a Link
  Property that moves a Bone or Group; a Path Follow along a path that deforms or lies
  outside the character.
