# Flip

`flip_h` mirrors the whole character horizontally about the node's origin, `flip_v`
vertically. Use it to make one character face both ways.

<!-- snippet: godot/examples/flip/flip.gd -->
```gdscript
func _process(delta: float) -> void:
	$Arm.position.x += direction * 120.0 * delta
	if $Arm.position.x > 700.0 or $Arm.position.x < 260.0:
		direction = -direction
	# Mirror the whole character about its origin while it moves to the left.
	$Arm.flip_h = direction < 0.0
```

What a flip changes:

- Drawing, bounds, hit tests and every node-space query are mirrored.
- Targets you set are in node space, which the flip mirrors: a flipped IK arm still reaches
  the node-space point you give it. A target rotation is mirrored too.
- Secondary motion swings in the mirrored direction. Changing the flip restarts it at rest.
- Local transforms (a Bone relative to its parent) are the same flipped and unflipped.

The mirror is about the node's origin, which is the pivot of the character's root in Vecto.
Put that pivot on the character's centre line in Vecto, or the flipped character jumps to the
other side of it.
