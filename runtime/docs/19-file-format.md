# The file format

This page is an overview. The normative definition, with every chunk, record and rule, is the
specification: [format.md](../spec/format.md). Where the two differ, the specification wins.

## Files

| File | Content |
|---|---|
| `name.vchar` | Binary form, little-endian. |
| `name.vchar.json` | JSON form of the same content. |
| `name@1x_0.png`, `_1`, … | Atlas pages, referred to by relative path. |

Binary and JSON are two encodings of one schema. `vchar convert` turns either into the other,
and a round trip reproduces the bytes exactly.

## Coordinate spaces and units

| Quantity | Definition |
|---|---|
| Character space | Origin at the root's pivot. X right, **Y down**. Vecto document units; at atlas scale 1 one unit is one texel. |
| Angles | Degrees. Positive turns +X toward +Y (clockwise on screen). Rotation interpolates as a plain number, without shortest-arc wrapping. |
| Node local space | Translate · rotate · scale relative to the parent's frame. A Bone points along its local +X; its joint is the local origin. |
| Atlas space | Page texels, origin top left, Y down. |
| Time | Action-local frames and the Action's frame rate. The node's API takes seconds. |
| Colours | Straight RGBA, 0 to 1, sRGB-encoded. Atlas pixels are premultiplied. |

## Layout of the binary file

- A 40-byte header, then a directory of chunks (24 bytes per entry), then the chunk
  payloads. Every chunk has a checksum.
- Chunks are named by four-letter tags. Required: `STRS` (strings), `INFO` (the character),
  `NODE` (Bones and Groups). Optional: `SLOT`, `REGN` (atlas regions), `ATCH` (attachments),
  `EVNT` (events), `ACTN` (Actions and their tracks), `MESH`, `WGHT` (weights), `CNST`
  (constraints), `SOLV` (Live Mesh), `SEQN` (sequences), `CORR` (corrections), `CTRL`
  (controls, pose sets, paths).
- An optional chunk is written only when the character uses it.
- **Feature bits** in the header name what a file needs. A runtime refuses a file that needs a
  feature it does not implement, and names the feature.

## Versions

The format is at version 0.1. Before 1.0 there is no compatibility promise in either direction:
a runtime reads only its own `0.minor`, and characters are exported again after an update.

## What the specification also defines

The order of work in each frame (Actions and the mixer, pose sets, forward kinematics,
constraints, secondary motion, deformation, In Front order), how tracks are sampled and
blended, when events fire, and the rules every engine binding follows for overrides, flip,
level of detail, bounds and hit tests. See its sections on
[mixing](../spec/format.md#12-mixing-game-030), [events](../spec/format.md#13-events-game-031),
[constraints](../spec/format.md#14-constraints-game-020) and
[game code overrides](../spec/format.md#19-game-code-overrides-flip-and-level-of-detail-game-052).
