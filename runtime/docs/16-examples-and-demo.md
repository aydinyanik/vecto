# The example project and the demo

`runtime/godot/examples` is a small Godot project with one scene per feature of this manual.
Each scene is as short as possible. The characters are the runtime's test samples
(`runtime/samples`): simple arms, a face and a stick figure, not finished artwork.

## Setting it up

The project needs the addon and the characters, which are not stored in it:

```sh
python runtime/godot/examples/run_examples.py --vchar <vchar> --addon <build>/addons/vecto_character --setup-only
```

This copies the addon into `examples/addons/vecto_character/` and converts the samples with
`vchar convert` into `examples/characters/`. Then open the project in Godot.

Without `--setup-only`, and with `--godot <editor binary>`, the script also imports the
project and runs every scene headless, and fails on any script error or missing node. The
addon's checks run it this way.

## The scenes

| Scene | Shows | Chapter |
|---|---|---|
| `getting_started` | A character placed in a scene, and one made from code. | [Importing](04-the-character-node.md) |
| `playback` | `play`, `stop`, `speed`, the end of a one-shot Action. | [Playing Actions](05-playing-actions.md#simple-playback) |
| `mixer` | Crossfade times, a queue, an additive track, fading a track out. | [Playing Actions](05-playing-actions.md#the-mixer) |
| `animation_player` | An AnimationPlayer playing the character's library. | [Playing Actions](05-playing-actions.md#animationplayer) |
| `animation_tree` | An AnimationTree blending two Actions with Blend2. | [Playing Actions](05-playing-actions.md#animationtree) |
| `events` | A footstep counter driven by the `event` signal. | [Events](06-events.md) |
| `ik_target` | An IK arm reaching for a moving point. | [IK targets](07-targets-and-constraints.md) |
| `secondary_motion` | Hair swinging as the game moves the head; a respawn reset. | [Secondary motion](08-secondary-motion.md) |
| `controls` | A face slider set from code, then cleared. | [Controls and poses](09-controls-and-poses.md) |
| `bone_queries` | A bone override, a marker on a Bone's tip, a hit test. | [Bone overrides and queries](10-bone-overrides-and-queries.md) |
| `flip` | A character facing the way it moves. | [Flip](11-flip.md) |
| `deformation` | One arm drawn with Live Mesh, Corrections and Skinning only. | [Deformation modes](12-deformation-modes.md) |
| `sequences` | A Drawing Layer's drawings swapping on their exposures. | [Drawing Layer sequences](13-drawing-layer-sequences.md) |
| `in_front` | A fold flipping from behind to in front during a crossfade. | [In Front](14-in-front.md) |
| `level_of_detail` | Mode and update interval by distance; a character paused off screen. | [Performance](15-performance-and-level-of-detail.md) |

## The demo

`demo/demo.tscn` puts the features together. **It is a technical demo with placeholder
characters**: the scene logic is final, the artwork is not.

- **The hero** draws with Live Mesh (`live_arm`). Its reaching arm (`ik_arm`) follows a moving
  point with an IK target. In the final demo both are one character.
- **The crowd**: 48 copies of an arm exported with Deformation Both (`both_arm`), drawn with
  corrections. Each poses every frame near the hero, every second frame further away and
  every fourth frame far away.
- **The walkers**: four stick figures whose `footstep` events drive the counter in the corner.

When the scene ends it prints its frame times. One headless run of 600 frames at a fixed 60
frames per second, on the Windows workstation of
[Deformation modes](12-deformation-modes.md#what-each-costs), with the debug build of the
extension that the checks use:

```text
Demo: 600 frames, 54 characters, 20010 poses, 84 footsteps.
Demo frame time (all nodes' processing): first 3.428 ms, then mean 1.961 ms, 95th percentile 3.366 ms, largest 3.907 ms.
```

The time covers the processing of every node in the scene, the characters' posing included.
Headless Godot draws nothing, so uploading the meshes to the GPU and drawing them are not in
these numbers. Treat them as an example of the printout, not as a benchmark.
