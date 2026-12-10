# Secondary motion

Vecto's **Spring**, **Delay** and **Spring Chain** tags export Live. In the game they swing
from the Action and from the game: when the game moves the node, hair, tails and antennae
follow, also while no Action plays.

## How it steps

- The runtime steps them forward on a fixed step of at most 1/240 s, with Vecto's own step
  functions. Vecto replays their history from the start of playback; the game only steps
  forward.
- Each node keeps its own state. It starts at rest the first time it poses (a Spring Chain
  after its Pre-roll).
- The node passes its global transform each frame, so springs react to movement, rotation and
  scale in the game world.

## Teleports and resets

After you move a character somewhere new in one jump (a respawn, a level change), start its
springs at rest. Otherwise the hair swings as if the character had flown there.

<!-- snippet: godot/examples/secondary_motion/secondary_motion.gd -->
```gdscript
# After placing a character somewhere new, start its springs at rest. A jump longer than
# teleport_distance in one frame (set in the scene: 200) does this by itself.
func respawn(where: Vector2) -> void:
	$Head.position = where
	$Head.reset_secondary_motion()
```

| Member | Does |
|---|---|
| `reset_secondary_motion()` | Starts every spring at rest (after the Pre-roll). |
| `teleport_distance` | A move longer than this in one frame resets by itself. 0, the default, never. |
| `secondary_preroll` | Seconds a Spring Chain hangs still on a reset or spawn; -1 keeps each chain's own Pre-roll. |
| `world_gravity` | Spring Chain gravity points down in the game world instead of turning with a rotated node. |
| `advance_secondary_motion(seconds)` | Steps the springs by hand. |
| `has_secondary_motion()` | Whether the character has any. |

Changing `flip_h` or `flip_v` also restarts the springs at rest: a mirrored character is a
jump.

## Frame rate

At the Action's frame rate (the artboard's frame rate in Vecto), a game that advances one
frame per pose takes the same steps as Vecto, and the export's check compares them that way.
At other frame rates the result differs only by how the incoming pose moves between frames.

## Refused for now

A Spring or Spring Chain with Loop on (a game has no playback cycle to warm up on), one that
Vecto steps differently from a game at the artboard's frame rate (a frame rate that does not
divide 240, or a Frequency above 9.5 Hz at 30 fps), and a Delay that moves with another
Spring, Delay or Spring Chain.
