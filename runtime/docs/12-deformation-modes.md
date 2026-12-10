# Deformation modes

Artwork bound to Bones in Vecto with a **Rig Binding** becomes a mesh attachment: a grid over
the part's atlas picture, cut to its outline. How the runtime moves that mesh depends on the
binding and on the export's **Deformation** setting.

| Mode | Data in the file | What the runtime does per frame |
|---|---|---|
| **Live Mesh** | The meshes Vecto solved at rest, their stiffness and pins (from a **Mesh** binding). | Solves each mesh with Vecto's own Mesh solver from the Bones' poses, then moves every render vertex as Vecto's binding moves that point. The solved mesh points equal Vecto's bit for bit on the same machine. |
| **Corrections** | Skinning weights (up to four Bones per vertex) and correction shapes, fitted at export. | Reads each Bone's angle (and stretch) from the final pose, blends the shapes for it, adds them to the rest vertices, then skins. |
| **Skinning only** | The weights alone (a **Weighted** binding, or the fitted weights of a Corrections file). | Linear skinning. No solve, no shapes. |

In Vecto, **Deformation** is Live Mesh (default), Corrections or Both. **Both** writes the Live
Mesh data and the corrections into one file, so a game can choose per node.

## What each costs

Measured on one Windows workstation (AMD Ryzen Threadripper 3970X), Release builds of the
runtime, on the `live_arm` / `corrected_arm` test arm: a two-Bone arm with one mesh of 298
solve vertices and 527 triangles, Refinement 12, drawn with 648 render vertices.

| Mode | Per frame | Once | Source |
|---|---|---|---|
| Live Mesh | 536 to 585 µs (clang-cl and MSVC builds) | 1.5 to 1.6 ms to factor the mesh, on the first pose that shows it; shared by every node of that character | slice reports GAME-011 and GAME-013 |
| Corrections | 13.0 to 14.4 µs | none | GAME-013 |
| Skinning only | not measured separately; it is the corrections path without the shapes | none | — |

So on this arm corrections cost about 40 times less than Live Mesh. No phone or other
platform has been measured. The plan's targets (0.1 ms for such a Live Mesh) are not reached
yet.

What corrections cost in accuracy, on the same arm: the largest difference from Live Mesh over
every Action frame, joint sweeps and random poses was **0.192 units**, and 95 % of the points
were within **0.0104 units** (GAME-013). The export states these two numbers for every
Corrections binding in its report row and in the file. The file grew from 55,096 bytes (Live
Mesh) to 140,936 bytes (corrections).

## Choosing

- **Live Mesh** for a hero or a close-up: the game matches Vecto exactly, under IK, blending
  and secondary motion.
- **Corrections** for crowds and characters further away: much cheaper, within the drift the
  report states. Because the shapes are driven by the final pose, not by time, they also work
  under game IK and blending.
- **Skinning only** for the far distance. Weighted bindings always use it: for them it is the
  Live result.

## Choosing per node

The node's `deformation` property picks the data set: `DEFORMATION_AUTOMATIC` (Live Mesh where
the file has it), `DEFORMATION_LIVE_MESH`, `DEFORMATION_CORRECTIONS` or `DEFORMATION_SKINNING`.
You may change it at any time, for example by distance
([Performance and level of detail](15-performance-and-level-of-detail.md)).

A mesh without the requested data uses the data it has. `get_deformation_in_effect()` tells you
what the character actually draws with:

<!-- snippet: godot/examples/deformation/deformation.gd -->
```gdscript
	for arm in [$LiveMesh, $Corrections, $Skinning]:
		arm.play("sweep")
		print(arm.name, " draws with ", names[arm.get_deformation_in_effect()])
```

For example, a Corrections-only file asked for Live Mesh reports Corrections, and a file with
only Weighted bindings reports Skinning in every mode.

## Known limits

- The game draws a fixed render mesh whose interior the GPU interpolates; Vecto deforms vector
  artwork as vectors. The report states the largest difference between the two outlines.
  Weighted and Mesh rows read Converted when it is above 0.5 px or the Tolerance, whichever is larger.
- Corrections do not yet fit two-driver grids, so a joint pair that interacts strongly (a
  shoulder with an elbow) may drift more. Crossfade poses are not in the measured pose set,
  so a crossfade could exceed the stated drift.
- Curve Follow bindings (tails, tentacles) play live: the runtime bends their mesh along the
  Bones with Vecto's own spine, joint-curve and width code, in every mode (they have no other
  data, so they add nothing to the mode in effect). On the five-Bone tail sample
  (`samples/tail_follow`) the render vertices match Vecto within 0.00001 units at every Action
  frame and the drawn outline within 0.13 units (Vecto's export check, slice report GAME-014).
- Delta Mush on a Weighted binding exports as Corrections fitted to Vecto's Delta Mush, in every
  mode: on a two-Bone test arm bent by 90° the largest drift is 0.05 px against a Tolerance
  of 0.25 (slice report GAME-014). The export report states the drift of each binding.
