# Vecto Character format — specification, version 0.1

Status: **normative** for format version 0.1 and for the runtime that reads it
(`runtime/core`). The design draft is
[`docs/plans/game-character-runtime/format.md`](../../docs/plans/game-character-runtime/format.md);
where the two differ, this document wins. Before format 1.0 there is no compatibility
promise in either direction: a runtime reads only its own `0.minor`, and characters are
re-exported after an update.

The words MUST, MUST NOT and MAY are used as in RFC 2119. "Reject" means the loader
fails with an error and the character is not usable.

## 1. Files

| File | Content |
|---|---|
| `name.vchar` | binary form (sections 3 to 6) |
| `name.vchar.json` | JSON form of the same content (section 7) |
| `name@1x_0.png`, `_1`, … | atlas pages; referred to by relative path from `REGN` |

Binary and JSON are two encodings of one schema. `vchar convert` turns either into the
other; JSON → binary → JSON reproduces the canonical JSON text byte for byte, and
binary → JSON → binary reproduces the canonical binary byte for byte.

## 2. Coordinate spaces and units

| Quantity | Definition |
|---|---|
| Character space | Origin at the export root's pivot. X right, **Y down**. Units are Vecto document units; at atlas scale 1 one unit is one texel. |
| Angles | Degrees. A positive angle turns +X toward +Y (clockwise on screen). Rotation interpolates as a plain number: no shortest-arc wrapping. |
| Node local space | Local transform = translate · rotate · scale relative to the parent's frame (section 9). A Bone points along local +X; its joint is the local origin. |
| Atlas space | Page texels, origin top-left, Y down. |
| Time | Action-local frames (32-bit float) and the action's frame rate in frames per second. The runtime API also takes seconds. An action covers `[0, duration]`. |
| Colors | Straight (not premultiplied) RGBA, each channel 0 to 1, sRGB-encoded. |
| Triangles | Counter-clockwise in the Y-up sense (clockwise as drawn on a Y-down screen). |

## 3. Primitive types

All values are little-endian. `u16`, `u32`, `u64`: unsigned integers. `i32`: two's
complement. `f32`: IEEE 754 binary32; every `f32` in a file MUST be finite. `f64`: IEEE 754
binary64 (GAME-011, `SOLV` only), at an offset within its record that is a multiple of 8;
every `f64` in a file MUST be finite.
`str`: a `u32` index into the string table. `ref`: a `u32` index of an element of the
named kind, or `0xFFFFFFFF` (**none**) where the field allows it. `bool32`: a `u32`
that is 0 or 1. Enumerations are `u32`.

## 4. Container

### 4.1 Header (40 bytes, offset 0)

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | u8[4] | magic | `V` `C` `H` `R` (`0x52484356` read as u32) |
| 4 | u16 | major | 0 |
| 6 | u16 | minor | 1 |
| 8 | u64 | required_features | section 5 |
| 16 | u64 | optional_features | section 5 |
| 24 | u32 | chunk_count | number of directory entries |
| 28 | u32 | total_size | size of the whole file in bytes |
| 32 | u32 | directory_crc | CRC-32 of the directory bytes |
| 36 | u32 | reserved | 0 |

### 4.2 Directory (offset 40, `chunk_count` entries of 24 bytes)

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | u8[4] | tag | four ASCII characters |
| 4 | u32 | flags | 0 |
| 8 | u32 | offset | from the start of the file |
| 12 | u32 | size | payload size in bytes |
| 16 | u32 | crc | CRC-32 of the payload |
| 20 | u32 | reserved | 0 |

CRC-32 is the IEEE 802.3 / zlib CRC: reflected polynomial `0xEDB88320`, initial value
`0xFFFFFFFF`, final XOR `0xFFFFFFFF`.

### 4.3 Placement

Payloads follow the directory in directory order. Each payload starts at the first
multiple of 8 at or after the end of the previous payload (the first one after the end
of the directory). Bytes between payloads, and after the last payload up to the next
multiple of 8, are zero. `total_size` is that final aligned end. There are no other
bytes. A tag appears at most once.

### 4.4 Chunk payload: tables

Every payload defined here is a list of tables:

| Offset | Type | Field |
|---|---|---|
| 0 | u32 | table_count |
| 4 | u32 | reserved (0) |
| 8 | 16 bytes × table_count | table descriptors |

Table descriptor:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | u32 | offset | from the start of the payload |
| 4 | u32 | count | number of records |
| 8 | u32 | stride | bytes per record |
| 12 | u32 | reserved | 0 |

Tables follow the descriptors in descriptor order, each starting at the first multiple
of 8 at or after the end of the previous table (the first one after the descriptors),
with zero padding between. The payload ends exactly where the last table ends.

A reader MUST accept a `stride` larger than the record size it knows and ignore the
extra trailing bytes of each record, and MUST accept more tables than it knows and
ignore the extra ones (this is how a minor version adds fields and tables). A stride
smaller than the known record size, or fewer tables than this version defines, is
rejected. Records are read in place from the caller's buffer.

### 4.5 Chunks of version 0.1

Required: `STRS`, `INFO`, `NODE`. Optional (absent means empty): `SLOT`, `REGN`, `ATCH`,
`EVNT`, `ACTN`, `MESH`, `WGHT`. A reader skips chunks with any other tag; their checksums are still
verified. The canonical writer emits all chunks in the order
`STRS INFO NODE SLOT REGN ATCH EVNT ACTN MESH WGHT`, empty ones included. `CNST` (section 14) is
optional as well; the canonical writer emits it after `WGHT`, and only when it holds at least
one entry. `SOLV` (section 6.11) is optional too; the canonical writer emits it after
`CNST` when present, and only when it holds at least one binding. `SEQN` (section 6.12) is
optional too; the canonical writer emits it last, after `CNST` and `SOLV` when present, and
only when it holds at least one sequence. `CORR` (section 17) is optional too; the canonical
writer emits it after all of these, and only when it holds at least one corrected mesh. `CTRL`
(section 18) is optional too; the canonical writer emits it last, after `CORR` when present,
and only when it holds a control, a pose set or a path, so files without them keep their bytes.
`CFOL` (section 20, GAME-014) is optional too; the canonical writer emits it after `CTRL` (after `CORR`
when there is no `CTRL`), and only when it holds at least one binding or followed mesh.
`CLIP` and `PNTS` (section 23, GAME-034) are optional too; the canonical writer emits them
in that order after `CTRL` and `CFOL` when present and before `SKNS`, each only when it
holds a record. `SKNS` (section 22, GAME-032) is optional too; the canonical writer emits it
after all of these and before `DORD`, and only when the character has at least one skin.
`DORD` (section 24, GAME-035) is optional too; the canonical writer emits it last, after `SKNS`
when present, and only when it holds at least one entry.

## 5. Feature bits

| Bit | Name | Set | Introduced |
|---|---|---|---|
| 0 | `region_attachments` | required, when any region attachment exists | 0.1 |
| 1 | `bezier_keys` | required, when any key uses bezier interpolation | 0.1 |
| 2 | `slot_tracks` | required, when any track targets a slot | 0.1 |
| 3 | `events` | optional, when `EVNT` holds at least one event | 0.1 |
| 4 | `mesh_attachments` | required, when any mesh attachment exists (section 6.9) | 0.1 (GAME-010) |
| 5 | `weights` | required, when `WGHT` holds at least one skin (section 6.10) | 0.1 (GAME-010) |
| 6 | `constraints` | required, when `CNST` holds at least one entry (section 14) | 0.1 (GAME-020) |
| 8 | `stateful_constraints` | required, when `CNST` holds a Spring, Delay or Spring Chain entry (section 14.6) | 0.1 (GAME-021) |
| 9 | `controls` | required, when `CTRL` holds any record or `CNST` a `path_follow` entry (section 18) | 0.1 (GAME-022) |
| 12 | `solve_mesh` | required, when `SOLV` holds at least one binding (section 6.11) | 0.1 (GAME-011) |
| 13 | `corrections` | required, when `CORR` holds at least one corrected mesh (section 17) | 0.1 (GAME-013) |
| 14 | `curve_follow` | required, when `CFOL` holds a binding or a followed mesh (section 20) | 0.1 (GAME-014) |
| 15 | `skins` | required, when `SKNS` holds at least one skin (section 22) | 0.1 (GAME-032) |
| 16 | `sequences` | required, when any sequence attachment or any `sequence_frame` track exists (section 6.12) | 0.1 (GAME-033) |
| 17 | `clips_and_bounds` | required, when `CLIP` holds a clip; optional, when it holds bounds only (section 23) | 0.1 (GAME-034) |
| 18 | `attach_points` | optional, when `PNTS` holds an attach point (section 23) | 0.1 (GAME-034) |
| 19 | `atlas_variants` | optional, when the pages have more than one `scale`: atlas Sizes (section 21) | 0.1 (GAME-044) |
| 20 | `draw_order` | required, when `DORD` holds an entry or any `draw_order` track exists (section 24) | 0.1 (GAME-035) |
| 7, 10, 11, 21–63 | unassigned | MUST be 0 in `required_features` | — |

A loader rejects a file whose `required_features` contains a bit it does not implement,
naming the bit. Unknown bits in `optional_features` are ignored. A file that uses a
required feature without listing it is rejected. Each later slice that adds a feature
appends a row here with the version that introduced it.

## 6. Records (version 0.1)

Sizes are the version 0.1 record sizes (the minimum stride).

### 6.1 `STRS` — string table (2 tables)

Table 0, entries, 8 bytes: `offset u32`, `length u32` (bytes, into table 1).
Table 1, bytes, stride 1: UTF-8 text. Each string is followed by one NUL byte not
counted in its length; a string contains no NUL and is valid UTF-8 (no overlong forms,
no surrogates). The canonical writer stores each distinct string once, in first-use
order of the record fields in chunk order (section 4.5) and field order.

### 6.2 `INFO` — character (1 table, exactly 1 record, 44 bytes)

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | str | name | not empty |
| 4 | str | exporter | |
| 8 | str | exporter_version | |
| 12 | str | source_hash | content hash of the source document, as text |
| 16 | f32 | frame_rate | > 0; the document's default frame rate |
| 20 | f32 | bounds_x | rest bounds, character space |
| 24 | f32 | bounds_y | |
| 28 | f32 | bounds_width | ≥ 0 |
| 32 | f32 | bounds_height | ≥ 0 |
| 36 | u32 | alpha_mode | 0 `premultiplied`, 1 `straight` (atlas pages) |
| 40 | u32 | export_mode | 0 `cutout`, 1 `live_mesh`, 2 `corrections`, 3 `both`; 1 is not written (Live Mesh files keep 0; `SOLV` marks them); 2 or 3 exactly when `CORR` holds a corrected mesh (section 17) |

### 6.3 `NODE` — nodes (1 table, 76 bytes, at least one record)

Nodes are stored parents first: `parent` is none or a smaller index.

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | str | id | not empty, unique among nodes |
| 4 | str | name | not empty, unique among nodes |
| 8 | ref | parent | node, none for a root |
| 12 | u32 | kind | 0 `bone`, 1 `group`, 2 `external_target`, 3 `control` |
| 16 | f32 | translate_x | rest (setup) transform |
| 20 | f32 | translate_y | |
| 24 | f32 | rotate | degrees |
| 28 | f32 | scale_x | |
| 32 | f32 | scale_y | |
| 36 | f32 | length | bone rest length, 0 to 1 000 000 |
| 40 | f32 | stretch | 0.01 to 100 |
| 44 | f32 | preserve_area | 0 to 2 |
| 48 | f32 | max_width_change | 0 to 10 |
| 52 | f32 | joint_sharpness | 0 to 1 |
| 56 | f32 | joint_bias | −1 to 1 |
| 60 | f32 | limit_min | −360 to 360, degrees relative to rest rotation |
| 64 | f32 | limit_max | −360 to 360, ≥ limit_min |
| 68 | f32 | in_front | −100 to 100 |
| 72 | u32 | flags | bit 0 `limit` (limit enabled); other bits 0 |

Offsets 36 to 72 are the **bone fields**. A node that is not a bone stores exactly the
defaults: length 0, stretch 1, preserve_area 0, max_width_change 1, joint_sharpness 0.5,
joint_bias 0, limit_min −180, limit_max 180, in_front 0, flags 0 (bit-exact; −0 is not 0).

In 0.1 the limit fields are applied by the constraint program (section 14); the joint
fields are stored for later slices; the pose of section 9 does not use them. A bone's
In Front orders the triangles of Live Mesh attachments (section 16); its rest value there
is the SOLV bone record's 64-bit `in_front`, and `in_front` here is that value rounded.

### 6.4 `SLOT` — slots (1 table, 36 bytes)

Slots are stored in rest draw order, back to front.

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | str | id | not empty, unique among slots |
| 4 | str | name | not empty, unique among slots |
| 8 | ref | node | node; never none |
| 12 | ref | attachment | default attachment, or none |
| 16 | f32 ×4 | color_r, color_g, color_b, color_a | 0 to 1 |
| 32 | u32 | blend | 0 `normal`, 1 `add`, 2 `multiply`, 3 `screen` |

### 6.5 `REGN` — atlas pages and regions (2 tables)

Table 0, pages, 20 bytes:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | str | path | not empty, relative (no leading `/` or `\`, no `:`), unique |
| 4 | u32 | width | ≥ 1, texels |
| 8 | u32 | height | ≥ 1 |
| 12 | f32 | scale | > 0; texels per character unit |
| 16 | u32 | filter | 0 `linear`, 1 `nearest` |

Table 1, regions, 56 bytes. All lengths are page texels.

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | str | id | not empty, unique among regions |
| 4 | str | name | not empty, unique among regions |
| 8 | u32 | page | page index |
| 12 | u32 | x | left of the stored rectangle |
| 16 | u32 | y | top of the stored rectangle |
| 20 | u32 | width | ≥ 1; trimmed image width before rotation |
| 24 | u32 | height | ≥ 1; trimmed image height before rotation |
| 28 | bool32 | rotated | stored a quarter turn clockwise |
| 32 | u32 | offset_x | trimmed image position inside the original image |
| 36 | u32 | offset_y | |
| 40 | u32 | original_width | offset_x + width ≤ original_width |
| 44 | u32 | original_height | offset_y + height ≤ original_height |
| 48 | f32 | pivot_x | attachment origin, in original image texels |
| 52 | f32 | pivot_y | |

The stored rectangle is `width × height` at `(x, y)`, or `height × width` when rotated,
and lies inside its page. Rotated means image texel `(ix, iy)` sits at page texel
`(x + height − iy, y + ix)`. Scale variants of an atlas are reserved for GAME-044.

### 6.6 `ATCH` — attachments (2 tables)

Table 0, attachments, 16 bytes:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | str | id | not empty, unique among attachments |
| 4 | str | name | not empty, unique among attachments |
| 8 | u32 | kind | 0 `region`, 1 `mesh` (section 6.9), 2 `sequence` (section 6.12), 6 `path` (section 18.2); 3 `clip`, 4 `bounds`, 5 `point`, 7 `vector` are reserved and rejected in 0.1 |
| 12 | u32 | data | index into the kind's table |

Table 1, region attachments, 40 bytes. The region attachments are used by the region
kind attachments in order: the n-th region attachment has `data = n`, and every record
is used exactly once.

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | ref | region | region |
| 4 | f32 | x | placement in the slot node's frame |
| 8 | f32 | y | |
| 12 | f32 | rotate | degrees |
| 16 | f32 | scale_x | |
| 20 | f32 | scale_y | |
| 24 | f32 ×4 | color_r, color_g, color_b, color_a | 0 to 1 |

### 6.7 `EVNT` — event definitions (1 table, 20 bytes)

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | str | id | not empty, unique among events |
| 4 | str | name | not empty, unique among events |
| 8 | i32 | integer | default integer payload |
| 12 | f32 | number | default number payload |
| 16 | str | text | default text payload (may be empty) |

### 6.8 `ACTN` — actions (4 tables)

Table 0, actions, 40 bytes:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | str | id | not empty, unique among actions |
| 4 | str | name | not empty, unique among actions |
| 8 | f32 | frame_rate | > 0, frames per second |
| 12 | f32 | duration | ≥ 0, frames |
| 16 | bool32 | loop | |
| 20 | ref | root_motion_node | node or none; stored, not applied in 0.1 |
| 24 | u32 | first_track | tracks of action n directly follow those of action n − 1 |
| 28 | u32 | track_count | |
| 32 | u32 | first_event_key | same rule for event keys |
| 36 | u32 | event_key_count | |

Table 1, tracks, 20 bytes. Within one action, no two tracks share target kind, target
and channel. Keys of track n directly follow those of track n − 1; every record of
tables 1 to 3 belongs to exactly one action.

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | u32 | target_kind | 0 `node`, 1 `slot`, 2 `constraint` (section 14.2), 3 `skin` (section 22), 8 `control`, 9 `pose` (section 18.4) |
| 4 | u32 | target | node or slot index |
| 8 | u32 | channel | table below; must belong to the target kind |
| 12 | u32 | first_key | |
| 16 | u32 | key_count | ≥ 1 |

| Value | Channel | Target | Values |
|---|---|---|---|
| 0 | `translate_x` | node | any |
| 1 | `translate_y` | node | any |
| 2 | `rotate` | node | degrees |
| 3 | `scale_x` | node | any |
| 4 | `scale_y` | node | any |
| 5 | `stretch` | bone node | 0.01 to 100 |
| 6 | `in_front` | bone node | −100 to 100 |
| 16 | `attachment` | slot | attachment index, or −1 for none; step only |
| 17–20 | `color_r`, `color_g`, `color_b`, `color_a` | slot | 0 to 1 |
| 21 | `visible` | slot | 0 or 1; step only |
| 23 | `sequence_frame` | slot | frame index of the slot's sequence attachment, or −1 for nothing; step only (section 6.12; GAME-033) |
| 22 | `draw_order` | node or slot with a `DORD` entry | whole numbers from −99 to 99; step only (section 24; GAME-035) |
| 24 | `active_skin` | skin (target kind 3, target 0) | skin index, or −1 for no skin; step only (section 22; GAME-032) |
| 32 | `strength` | constraint | 0 to 1 (section 14.2) |
| 40, 41 | `value_x`, `value_y` | control | any (section 18.4) |
| 48 | `weight` | pose | 0 to 1 (section 18.4) |
| 56 | `progress` | `path_follow` constraint | any (section 18.4) |

Table 2, keys, 28 bytes. Frames increase strictly within a track and lie in
`[0, duration]`.

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | f32 | frame | |
| 4 | f32 | value | |
| 8 | u32 | interpolation | of the interval to the next key: 0 `step`, 1 `linear`, 2 `bezier` |
| 12 | f32 | curve_x1 | bezier: 0 to 1; otherwise 0 |
| 16 | f32 | curve_y1 | bezier: any; otherwise 0 |
| 20 | f32 | curve_x2 | bezier: 0 to 1; otherwise 0 |
| 24 | f32 | curve_y2 | bezier: any; otherwise 0 |

Table 3, event keys, 24 bytes. Frames do not decrease within an action and lie in
`[0, duration]`.

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | f32 | frame | |
| 4 | ref | event | event |
| 8 | u32 | flags | bit 0 integer, bit 1 number, bit 2 text overridden; other bits 0 |
| 12 | i32 | integer | override, else 0 |
| 16 | f32 | number | override, else 0 |
| 20 | str | text | override, else none |

In 0.1 event keys are stored and exposed; section 13 gives the rules for firing them
during playback (GAME-031).

### 6.9 `MESH` — mesh attachments (3 tables; GAME-010)

A mesh attachment draws its region's image on a triangle mesh whose vertices move
(section 9, "Mesh attachments"). The mesh records are used by the mesh kind attachments
in order: the n-th mesh attachment has `data = n`, and every record is used exactly once.

Table 0, meshes, 40 bytes. A mesh's vertices and triangles follow those of the previous
mesh without gaps (the first mesh starts at 0), and the tables hold no others.

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | ref | region | region; the image the UVs address |
| 4 | ref | node | node; the **binding space** is this node's carried frame (section 9) |
| 8 | u32 | first_vertex | |
| 12 | u32 | vertex_count | ≥ 3 |
| 16 | u32 | first_triangle | |
| 20 | u32 | triangle_count | ≥ 1 |
| 24 | f32 ×4 | color_r, color_g, color_b, color_a | 0 to 1 |

Table 1, vertices, 16 bytes:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | f32 | x | rest position in the binding space; finite |
| 4 | f32 | y | |
| 8 | f32 | u | image texel of the region, 0 to the region's width |
| 12 | f32 | v | 0 to the region's height |

Table 2, triangles, 12 bytes: `a u32`, `b u32`, `c u32`, three different vertex indices
below the mesh's `vertex_count`, relative to its first vertex. Triangles are wound as
section 2 states; readers do not check it.

### 6.10 `WGHT` — weights of mesh attachments (3 tables; GAME-010)

A mesh with a skin moves with up to four weighted nodes per vertex; a mesh without one
moves with its binding space only.

Table 0, skins, 16 bytes. Skins are stored in increasing `mesh` order, at most one per
mesh. A skin's bones and weights follow those of the previous skin without gaps (the
first skin starts at 0), and the tables hold no others.

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | ref | mesh | mesh (`MESH` table 0) |
| 4 | u32 | first_bone | |
| 8 | u32 | bone_count | 1 to 255 |
| 12 | u32 | first_weight | the mesh's `vertex_count` weight records start here, one per vertex in vertex order |

Table 1, skin bones, 28 bytes:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | ref | node | node (usually a bone) |
| 4 | f32 ×6 | bind_a, bind_b, bind_c, bind_d, bind_tx, bind_ty | finite; the **inverse bind matrix**: maps a rest position of the binding space into this node's carried frame at rest (`x' = a·x + c·y + tx`, `y' = b·x + d·y + ty`) |

Table 2, vertex weights, 20 bytes:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | u32 | bones | byte k (bits 8k to 8k + 7) is the skin bone (index into the skin's bones) of influence k, or 255 for unused |
| 4 | f32 ×4 | weight_0 … weight_3 | 0 to 1; exactly 0 for an unused influence |

Used influences come first, name different bones below `bone_count`, and their weights
total at most 1.00001. The share below 1 stays with the binding space.

### 6.11 `SOLV` — Live Mesh solve meshes (9 tables; GAME-011)

A **Live Mesh binding** moves mesh attachments with Vecto's Mesh solver (section 15): the
chunk carries each binding's rest solve meshes, their per-triangle stiffness, the **pin
recipe** (pins placed at rest along the binding's bones) and, for every render vertex of
each mesh attachment it moves, where that vertex sits as a rest point of the binding
space. `f64` fields are IEEE 754 binary64, little-endian, every one finite; each record
keeps its `f64` fields at offsets that are multiples of 8. Each table's records follow
those of the previous owner without gaps (the first owner starts at 0), and the tables
hold no others.

Table 0, bindings, 88 bytes:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | ref | node | node; the **binding space** is this node's carried frame times `space` |
| 4 | u32 | engine | 0 `rigid`, 1 `flexible` |
| 8 | u32 | refinement | 0 to 64; rigid passes (as in Vecto, 0 runs one) |
| 12 | u32 | first_bone | into table 1 |
| 16 | u32 | bone_count | ≥ 1 |
| 20 | u32 | first_mesh | into table 2 |
| 24 | u32 | mesh_count | ≥ 1 |
| 28 | u32 | reserved | 0 |
| 32 | f64 | influence | 0 to 1; the binding's Influence |
| 40 | f64 ×6 | space_a, space_b, space_c, space_d, space_tx, space_ty | invertible; the binding space in the node's carried frame (`x' = a·x + c·y + tx`, `y' = b·x + d·y + ty`) |

Table 1, bones, 72 bytes:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | ref | node | node (usually a bone) |
| 4 | u32 | reserved | 0 |
| 8 | f64 | influence | 0 to 1; below 1 eases the bone's map toward rest |
| 16 | f64 | in_front | the bone's In Front at rest, given to its pins |
| 24 | f64 ×6 | bind_a … bind_ty | maps a point of the binding space at rest into this node's carried frame at rest |

Table 2, solve meshes, 48 bytes. A mesh's vertices, triangles, edges and pins follow
those of the previous mesh:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | u32 | first_vertex | into table 3 |
| 4 | u32 | vertex_count | ≥ 3 |
| 8 | u32 | first_triangle | into table 4 |
| 12 | u32 | triangle_count | ≥ 1 |
| 16 | u32 | first_edge | into table 5 |
| 20 | u32 | edge_count | |
| 24 | u32 | first_pin | into table 6 |
| 28 | u32 | pin_count | |
| 32 | u32 | components | ≥ 1; disconnected islands of the mesh |
| 36 | u32 | reserved | 0 |
| 40 | f64 | spacing | > 0; the mesh's edge spacing in units |

Table 3, solve vertices, 24 bytes: `x f64`, `y f64` (rest position in the binding space),
`component u32` (below the mesh's `components`), `reserved u32` (0).

Table 4, solve triangles, 16 bytes: `a u32`, `b u32`, `c u32` (three different vertex
indices of the mesh, relative to its first vertex, wound as section 2 states) and
`stiffness f32` (0 to 1: the binding's Stiffness Fields sampled at rest at the triangle's
centroid; all 0 means none).

Table 5, outline edges, 8 bytes: `a u32`, `b u32`, two different vertex indices of the
mesh, relative to its first vertex.

Table 6, pins, 56 bytes:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | u32 | bone | below the binding's `bone_count` (relative to its first bone) |
| 4 | u32 | type | 0 `position` (at a bone's joints), 3 `advanced` (position and turn, between them) |
| 8 | u32 | triangle | below the mesh's `triangle_count`: the triangle holding `rest` |
| 12 | u32 | reserved | 0 |
| 16 | f64 | rest_x | the pin's rest point in the binding space |
| 24 | f64 | rest_y | |
| 32 | f64 ×3 | weight_0, weight_1, weight_2 | barycentric weights of `rest` in `triangle` |

Table 7, solved meshes, 16 bytes, in increasing `mesh` order, each mesh at most once:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | ref | mesh | mesh (`MESH` table 0); a mesh with a skin MUST NOT be solved, unless `CORR` corrects it (export mode `both`, section 17) |
| 4 | ref | solve | solve mesh (table 2) |
| 8 | u32 | first_point | into table 8: the mesh's `vertex_count` points, one per vertex in vertex order |
| 12 | u32 | reserved | 0 |

Table 8, points, 16 bytes: `x f64`, `y f64`, the render vertex's rest point in the binding
space.

### 6.12 `SEQN` — sequence attachments (2 tables; GAME-033)

A sequence attachment (`ATCH` kind 2) is a list of frames, each one region placed in the
slot node's frame: drawing swaps such as mouth shapes, hand poses or frame-by-frame
effects. The slot's `sequence_frame` channel (section 6.8) chooses the frame; the timing
lives in the actions' step tracks, not in the attachment. Several frames may name the
same region (identical pictures are stored once). The sequence records are used by the
sequence kind attachments in order: the n-th sequence attachment has `data = n`, and
every record is used exactly once. The chunk has its own tag rather than a third `ATCH`
table so that attachment kinds of other slices can extend `ATCH` independently.

Table 0, sequences, 40 bytes. A sequence's frames follow those of the previous sequence
without gaps (the first sequence starts at 0), and the table holds no others.

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | f32 | rotate | degrees; finite; shared by every frame |
| 4 | f32 | scale_x | finite |
| 8 | f32 | scale_y | finite |
| 12 | f32 ×4 | color_r, color_g, color_b, color_a | 0 to 1 |
| 28 | ref | setup_frame | frame shown at rest (index below `frame_count`), or none: nothing at rest |
| 32 | u32 | first_frame | |
| 36 | u32 | frame_count | 1 to 65535 |

Table 1, frames, 12 bytes:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | ref | region | region, or none: the frame draws nothing |
| 4 | f32 | x | placement in the slot node's frame; finite |
| 8 | f32 | y | |

Keys of a `sequence_frame` track hold whole numbers from −1 to the largest `frame_count`
of the file's sequences minus one; −0 is rejected; a file with such a track and no
sequence attachment is rejected.

## 7. JSON form

One UTF-8 object. Member names are the snake_case field names of section 6; every member
listed below is required, unknown members are rejected, and references are by id
(pages by index). The canonical writer uses exactly this member order, two-space
indentation, one member per line, key and event-key objects on one line, number arrays
on one line, `\n` line ends and a final newline. Numbers are the shortest decimal text
that reads back to the same 32-bit float (integers for `u32`/`i32` fields).

| Key | Binary | Members |
|---|---|---|
| `info` | `INFO` | `format_version` (the string `"0.1"`), `name`, `exporter`, `exporter_version`, `source_hash`, `frame_rate`, `bounds_x`, `bounds_y`, `bounds_width`, `bounds_height`, `alpha_mode`, `export_mode` |
| `nodes` | `NODE` | `id`, `name`, `parent` (id or null), `kind`, `translate_x`, `translate_y`, `rotate`, `scale_x`, `scale_y`; bones only, and then all of: `length`, `stretch`, `preserve_area`, `max_width_change`, `joint_sharpness`, `joint_bias`, `limit` (bool), `limit_min`, `limit_max`, `in_front` |
| `slots` | `SLOT` | `id`, `name`, `node` (id), `attachment` (id or null), `color` ([r, g, b, a]), `blend` |
| `pages` | `REGN` table 0 | `path`, `width`, `height`, `scale`, `filter` |
| `regions` | `REGN` table 1 | `id`, `name`, `page` (index), `x`, `y`, `width`, `height`, `rotated` (bool), `offset_x`, `offset_y`, `original_width`, `original_height`, `pivot_x`, `pivot_y` |
| `attachments` | `ATCH` | `id`, `name`, `kind` (`"region"`), `region` (id), `x`, `y`, `rotate`, `scale_x`, `scale_y`, `color` ([r, g, b, a]) |
| mesh attachment (GAME-010) | `ATCH`, `MESH`, `WGHT` | `id`, `name`, `kind` (`"mesh"`), `region` (id), `node` (id), `color` ([r, g, b, a]), `vertices` ([[x, y, u, v], …]), `triangles` ([[a, b, c], …]), `bones` ([{"node": id, "bind": [a, b, c, d, tx, ty]}, …], on one line each; empty: no skin), `weights` (one row per vertex, [bone, weight, …] with 0 to 4 pairs, bone indexing `bones`; empty exactly when `bones` is) |
| sequence attachment (GAME-033) | `ATCH`, `SEQN` | `id`, `name`, `kind` (`"sequence"`), `rotate`, `scale_x`, `scale_y`, `color` ([r, g, b, a]), `setup_frame` (index or null), `frames` ([{"region": id or null, "x": x, "y": y}, …], one frame object per line). A key of the `sequence_frame` channel holds a number |
| `events` | `EVNT` | `id`, `name`, `integer`, `number`, `text` |
| `actions` | `ACTN` | `id`, `name`, `frame_rate`, `duration`, `loop` (bool), `root_motion_node` (id or null), `tracks`, `events` |
| track | `ACTN` table 1 | `node` (id) or `slot` (id), `channel`, `keys` |
| key | `ACTN` table 2 | `frame`, `value`, `interpolation`, and for bezier only `curve` ([x1, y1, x2, y2]) |
| event key | `ACTN` table 3 | `frame`, `event` (id), then each overridden payload: `integer`, `number`, `text` |
| `solve` (GAME-011, optional: written last, after `constraints` when present, only when `SOLV` holds a binding) | `SOLV` | one object per binding: `node` (id), `space` ([a, b, c, d, tx, ty]), `engine` (`"rigid"` or `"flexible"`), `refinement`, `influence`, `bones` ([{"node": id, "influence": i, "in_front": f, "bind": [a, b, c, d, tx, ty]}, …], on one line each), `meshes` (one object per solve mesh: `spacing`, `components`, `vertices` ([[x, y, component], …]), `triangles` ([[a, b, c, stiffness], …]), `edges` ([[a, b], …]), `pins` ([{"bone": k, "type": "position" or "advanced", "rest": [x, y], "triangle": t, "weights": [w0, w1, w2]}, …], on one line each), `attachments` ([{"attachment": id of a mesh attachment, "points": [[x, y], …]}, …])). `f64` values are the shortest decimal text that reads back to the same 64-bit float; `stiffness` is a 32-bit float |
| `clips`, `bounds`, `attach_points` (GAME-034, optional: after `curve_follow` when present and before `skins`, each only when it holds a record) | `CLIP`, `PNTS` | section 23.5 |
| `corrections` (GAME-013, optional: written last, after `solve` when present, only when `CORR` holds a corrected mesh) | `CORR` | an object: `drivers` ([{"kind": "rotation" or "stretch", "node": id, "reference": id or null, "rest": r}, …], one per line: table 2 in order) and `meshes` (one object per corrected mesh, in table 0 order: `attachment` (id of its mesh attachment), `tolerance`, `drift_max`, `drift_p95`, `sets` (one object per set: `drivers` ([k] or [k0, k1], indices into `drivers`), `samples` ([[s, …]] or [[s, …], [s, …]], one list per driver), `shapes` ([{"scale": s, "deltas": [[vertex, dx, dy], …]}, …], one shape per line))) |

Enumerations are written as their names from section 6 (`"bone"`, `"premultiplied"`,
`"linear"` …). A key of the `attachment` channel holds an attachment id or null; a key
of the `visible` channel holds `true` or `false`. The top-level members appear in the
order `info nodes slots pages regions attachments events actions`, then the optional
`constraints` (section 14.5), `solve` (section 6.11) and `corrections` (section 17) when present; empty arrays are
written as `[]`. The JSON form does not carry feature bits: the binary writer derives
them from the content.

## 8. Sampling

The value of a track at action-local frame `f`, with keys `k0 … kn`:

- `f ≤ k0.frame`, or a single key: `k0.value`. `f ≥ kn.frame`: `kn.value`.
- Otherwise, with `ki.frame ≤ f < ki+1.frame` and `u = (f − ki.frame) / (ki+1.frame − ki.frame)`:
  - `step`: `ki.value`;
  - `linear`: `ki.value + (ki+1.value − ki.value) · u`;
  - `bezier`: `ki.value + (ki+1.value − ki.value) · y`, where the cubic Bézier with
    points (0, 0), (curve_x1, curve_y1), (curve_x2, curve_y2), (1, 1) has `x(t) = u`
    and `y = y(t)`. Implementations solve for `t` to an error below 1e-9 in `x`.
    Values beyond the keys (overshoot) are kept.

Values are computed in double precision. The action-local frame comes from the play
position `p` (frames, unbounded): a looping action uses `p mod duration` in
`[0, duration)`; a one-shot action clamps `p` to `[0, duration]`; a zero duration gives
frame 0. Seconds convert to frames by multiplying with the action's frame rate.

A sampled `attachment` value below 0 means none; `visible` is true at 0.5 or more.

## 9. Pose (forward kinematics)

Every pose starts from the rest values of section 6 (slots: default attachment, slot
color, visible), then the current action's tracks replace their channels. One action
plays at a time.

For each node in stored order, with rest-or-sampled translate `(tx, ty)`, rotate `r`,
scale `(sx, sy)`: `L = T(tx, ty) · R(r) · S(sx, sy)`, where `R(r)` maps (1, 0) to
(cos r, sin r). For a bone with stretch `λ`, the **width response** is
`w = clamp(λ^(−preserve_area), 1 / (1 + max_width_change), 1 + max_width_change)`, and
`w = 1` when `λ ≤ 0`.

- Root node: `World = L`.
- Parent is a bone and the node is a bone: `World = World(parent) · T(λp · tx, wp · ty) · R(r) · S(sx, sy)`:
  the child joint moves with the parent's stretch, its own frame is not distorted.
- Otherwise: `World = Carried(parent) · L`.

`Carried(n) = World(n) · S(λ, w)` for a bone and `World(n)` for any other node. The
pose reports `World` of every node (the joint frame of a bone).

**Region quads.** For each slot in order that is visible and shows a region attachment:
`F = Carried(slot node) · T(x, y) · R(rotate) · S(scale_x, scale_y)` of the attachment.
With the region's page scale `s`: `left = (offset_x − pivot_x) / s`,
`top = (offset_y − pivot_y) / s`, `right = left + width / s`, `bottom = top + height / s`.
Four vertices, in this order, map the corners through `F`:
top-left `(left, top)`, bottom-left `(left, bottom)`, bottom-right `(right, bottom)`,
top-right `(right, top)`. Their UVs are the corresponding image texels
`(0, 0)`, `(0, height)`, `(width, height)`, `(width, 0)` placed on the page (section 6.5)
and divided by the page width and height. Vertex color = slot color × attachment color,
channel by channel. Indices `0 1 2, 0 2 3` relative to the quad's first vertex. Each quad
is one draw item with the slot's blend mode and the region's page.

**Mesh attachments (GAME-010).** Skinning runs after the world transforms. For each slot
in order that is visible and shows a mesh attachment (sections 6.9, 6.10), with
`B = Carried(mesh node)`, every vertex of the mesh with rest position `p = (x, y)` is
output, in vertex order, at

- `B · p` when the mesh has no skin;
- `Σk wk · Carried(nodek) · Bindk · p + max(0, 1 − Σk wk) · B · p` with a skin, over the
  vertex's used influences `k` (`nodek`, `Bindk`: the skin bone it names, `wk`: its weight).

Values are computed in double precision. The vertex's UV is its image texel `(u, v)`
placed on the page as for region quads and divided by the page width and height; its
color is slot color × mesh color, channel by channel. The triangles' indices follow,
relative to the mesh's first output vertex. Each mesh is one draw item with the slot's
blend mode and the region's page.

**Sequence attachments (GAME-033).** A slot's `sequence_frame` value `v` starts as
*setup* (the shown sequence's own `setup_frame`) in every pose; a track of the channel
replaces it. The shown frame of a slot's sequence attachment is its `setup_frame` while
`v` is *setup*, nothing for `v < 0`, otherwise `min(⌊v⌋, frame_count − 1)`. A visible
slot showing a sequence attachment whose shown frame has a region draws that frame
exactly as a region quad (above) of a region attachment with the frame's `region`, `x`
and `y` and the sequence's `rotate`, `scale_x`, `scale_y` and color, at the same place
in the slot order; otherwise it draws nothing. The frame value belongs to the slot, so
it applies to whichever sequence the slot's `attachment` channel shows.

## 10. Reserved for later slices

| Item | Slice |
|---|---|
| Chunk `EXTN` | any tool; runtimes ignore it |
| Attachment kinds 3–5, 7 | unassigned (GAME-034 uses the chunks `CLIP` and `PNTS`, section 23) |
| Channel 22 `draw_order` | GAME-035 |
| Applying joints; root motion; firing events; mixing actions | GAME-010, 030, 031 |

## 11. Validation summary

A loader MUST reject, before any pose: a buffer shorter than a structure it declares
(`truncated`); a wrong magic; another version; an unimplemented required feature bit;
any violation of sections 4.1 to 4.5 (sizes, placement, padding, reserved fields,
duplicate tags) or a checksum mismatch; a missing `STRS`, `INFO` or `NODE`; and any
violation of a rule in sections 5, 6, 14, 17, 18 and 20 (`invalid_data`). After a successful load,
accessors and posing perform no further checks and do not fail.

## 12. Mixing (GAME-030)

This section is normative for the runtime's mixer (`vecto_runtime::Mixer`, owned by every
`Instance`). The mixer is runtime state only: no chunk, field or feature bit of the file
carries it. While the mixer is **active** (driven mode, or a track that shows an action or
is fading one out), it replaces the single action of section 9: every pose starts from the
rest values, then the mixer writes the sampled local values, then section 9's forward
kinematics follows. The per-frame order is: advance the mixer, sample and blend its
layers, then the later stages (constraints, world transforms, attachments, vertex output).

### 12.1 Tracks

- Tracks are numbered from 0 (at most 64). They are applied in ascending order; each track
  is a **layer** over the result of the tracks below it (track 0 over the rest values).
- A track holds a **chain** of entries, oldest first; the last is the **current** entry. An
  entry is an action (or *empty*), a play position `p` in action frames, a loop flag, a
  mix time `m` in seconds and the seconds `e` since it started.
- `play(track, action, mix)` starts the action now at `p = 0` with the action's Loop and
  clears the track's queue. With `mix ≤ 0` the entry replaces the chain. Otherwise it is
  appended to the chain; on an empty track an empty entry is put in front of it, so it fades
  in from the layers below. A chain holds at most 8 entries; appending a 9th drops the
  oldest. Playing *empty* with a mix fades the track out (`clear_track`).
- A negative mix time means: the **crossfade table**'s time for the pair (current action,
  new action), where *empty* is a valid side; without a pair entry the default mix time
  (initially 0).
- `queue(track, action, mix)` appends to the track's queue; on a track that shows nothing
  (no entry, or an empty current entry) with an empty queue the action plays at once.
- **Advance** by `s` seconds, per track with time scale `k`: every entry's
  `p += s·k·frame_rate` and `e += |s·k|`. Then, when the queue is not empty, the first
  queued action starts (as `play` with its mix, but keeping the queue's rest) when the
  current entry is empty, or, with `s·k > 0`: a one-shot entry has `p ≥ duration`, or a
  looping entry's `⌊p/duration⌋` increased during this step (a zero duration counts as
  ended). The time past the end, in seconds, becomes the new entry's starting `e` and
  (times its frame rate) its `p`. At most one queued action starts per advance. Then, when
  the current entry's crossfade is complete (`m ≤ 0` or `e ≥ m`), every older entry is
  dropped; a chain left with only an empty entry becomes empty.
- An entry samples its action at the action-local frame of section 8 from `p`, using the
  entry's loop flag instead of the action's. `set_track_loop` changes the current entry's
  flag; `set_track_time` sets the current entry's `p` from seconds.
- A finished one-shot holds its last frame until something else plays.

### 12.2 Blending a layer

Values are per channel of section 6.8 (`draw_order` is a step channel, section 24; `in_front` blends as a
number, GAME-012, section 16, as Vecto's `animation_clip_mixed_value` blends it). For one
layer, let `u` be the value under it (the rest value, or the result of the lower tracks).
Only channels that some entry of the layer has a track for are touched.

1. The **crossfade weight** of entry `i > 0` is `x = smoothstep(e / m)` with
   `smoothstep(t) = t²(3 − 2t)` after clamping `t` to `[0, 1]`, and 1 when `m ≤ 0`. This
   is Vecto's clip crossfade curve (`animation_clip_mix`).
2. An entry's own value `a` is its sampled track value; an entry without a track for the
   channel (and an empty entry) gives `u` (0 on an additive layer).
3. Fold the chain from the oldest entry: `v = a₀`, then for each newer entry
   `v = (1 − x)·v + x·aᵢ` for numbers. For the **step channels** `attachment`,
   `visible`, `sequence_frame` (12.5) and `draw_order` (section 24), `v = aᵢ` when `x ≥ 0.5`, otherwise `v` stays: the switch happens where the
   incoming side reaches half the weight, and at exactly half the incoming side wins.
4. Apply with the track weight `w` in `[0, 1]` (a track of weight 0 is skipped):
   - override layer: `w = 1` gives `v`; numbers `(1 − w)·u + w·v`; step channels take `v`
     when `w ≥ 0.5` and keep `u` otherwise;
   - **additive** layer: only the node channels are touched. For `translate_x`,
     `translate_y` and `rotate` each entry's value is its sample minus the track's **first
     key value** (the reference), an entry without the channel gives 0, and the result is
     `u + w·v`. For `scale_x`, `scale_y` and `stretch` (owner decision D12, as Vecto's
     Additive layers compose Scale) each entry's value is its sample divided by the
     reference (1 when the reference is 0), an entry without the channel gives 1, and the
     result is `u · (1 + w·(v − 1))`. Colors and step channels of an additive layer are
     ignored.

The two-entry crossfade over `u` gives `(1 − x)·a + x·b`, which is Vecto's
`animation_clip_mixed_value` for two overlapping clips, including the case where only
one clip has the channel (the other's share goes to the value without clips).

**Rotation** blends as a plain number in degrees: halfway between 170 and −170 is 0, not
180. Vecto's `sample_track` interpolates numbers without any angle wrapping and
`animation_clip_mixed_value` sums weighted numbers, so this is how Vecto behaves.

### 12.3 Driven mode

`set_driven(layers)` replaces the tracks by a list of `(action, time, weight, additive)`
layers, applied in order, each a one-entry chain with `p = time · frame_rate` and the
action's Loop, blended by section 12.2. `advance` does not move them; the caller sets
the time itself. `clear_driven` returns to the tracks, which kept their state.

### 12.4 Events

Firing event keys during mixing arrives with GAME-031. Each entry's play position moves
in one place per advance (the step from `p` before to `p` after); that is where firing
attaches. Section 13 gives the rules.

### 12.5 Sequence frames (GAME-033)

`sequence_frame` (section 6.12) is a **step channel** of section 12.2, like `attachment`
and `visible`: during a crossfade the incoming entry's frame shows from crossfade weight
0.5 on, a track of weight below 0.5 keeps the frame under it, and additive layers ignore
it. The value under track 0 is *setup* (section 9, "Sequence attachments"). This is
Vecto's rule for Drawing Layer exposures in overlapping clips: a clip's exposures win a
frame from 50 % weight (`animation_clip_sheets.hpp`).

## 13. Events (GAME-031)

This section is normative for firing the event keys of section 6.8 (table 3) during
playback. Firing is runtime behaviour only: no chunk, field or feature bit changes.

### 13.1 When a key fires

A key fires when the play position **passes** its frame during an advance; it fires once per
pass. Positions are action frames and unbounded (sections 8 and 12.1). For one advance of a
position from `a` to `b`, with the action's duration `d` and a key at frame `f`:

| Case | The key fires when |
|---|---|
| Forward (`b > a`), looping, `d > 0` | `a ≤ c·d + f < b` for a whole number `c`; it fires once for each such `c` (each cycle the step passes) |
| Backward (`b < a`), looping, `d > 0` | `b < c·d + f ≤ a` for a whole number `c` |
| Forward, one-shot (or `d = 0`) | `a ≤ f < b`, or `f = d` and `a < d ≤ b` (the end key fires on reaching the end) |
| Backward, one-shot (or `d = 0`) | `b < f ≤ a`, or `f = 0` and `b ≤ 0 < a` (the start key fires on reaching the start) |
| `b = a` | never |

A key at the start of a looping action and one at its end both fire at the loop point: going
forward the end key first, going backward the start key first. A newly started action is at `p = 0`, so a key at frame 0 fires on its first
advance. A play position moved by a **seek** (`Instance::set_frame`, `set_time`,
`set_action`, `Mixer::set_track_time`) fires nothing; the next advance fires from the new
position, including a key exactly at it. Driven mode (12.3) fires nothing: its caller sets
the times itself.

### 13.2 Order and payload

Within one advance, events are delivered in this order: for the single action (section 9),
the keys in the order the position passes them (descending frames when going backward). For
the mixer, tracks in ascending order; within a track, entries oldest first, each with its
keys in the order its position passes them; then the keys of a queued action that started
in this advance (its carried-over time, from frame 0). Each fired event carries the event
definition, the key, the action, the track (none for the single action), the key's frame,
the entry's weight (13.3) and the payload: each of integer, number and text is the key's
override where its flag is set, otherwise the definition's default.

### 13.3 Weights and the threshold

The **weight** of a mixer entry is the track weight times the entry's share of the layer in
section 12.2's fold, both at the end of the step: the oldest entry's share is
`∏ (1 − xⱼ)` over the newer entries, entry `i`'s share is `xᵢ · ∏ (1 − xⱼ)` over the entries
newer than `i`. A queued action that just started has the share `x` of its own crossfade. The
single action has weight 1. An entry's keys fire only when its weight is above 0 and at least
the **event threshold**: by default 0.5, set per instance with
`Mixer::set_event_threshold(t)`, clamped to `[0, 1]`. With 0.5, during a crossfade the side that
carries at least half of the layer fires, which matches where step channels switch (12.2);
at exactly half both sides fire. With 0, every entry with a weight above 0 fires (both sides of
a crossfade); with 1, only an entry that is alone on a track of weight 1 fires. Additive
tracks fire like the others. A track of weight 0 fires nothing.

### 13.4 Delivery

Fired events go into the instance's event buffer (`Instance::events()`, the same buffer for
the single action and the mixer). It holds at most 256 events and is never grown, so firing
does not allocate. The engine binding drains it after advancing (`events().clear()`).
**Overflow:** an event that does not fit is dropped and the buffer's overflow flag is set
until the next clear; the events kept are the first 256 in delivery order. An advance that
passes more keys than fit (a very long step of a looping action) stops firing at the limit.

## 14. Constraints (GAME-020)

A character may carry a **constraint program**: a flat list of entries in evaluation order
that Vecto's exporter compiles from its constraint tags (Bone limits first, then each tag
after its owner's ancestors and its targets, top to bottom per owner). The runtime runs it
after the action or the mixer (section 12), the pose sets (section 18) and forward kinematics
(section 9), and before
skinning of mesh attachments (section 6.10), the Live Mesh solve (section 15), corrections
(section 17) and the region quads, so those read the constrained bones. Spring, Delay and
Spring Chain are stateful entries with per-instance state (section 14.6); Path Follow is an
entry on a path attachment (section 18.2). Poses tags are pose sets, not entries (section 18).
Kinds that the runtime does not evaluate (Attach, footage-driven kinds) are not in the
program; the exporter refuses them.

### 14.1 Chunk `CNST` (3 tables)

Optional; absent means an empty program. The canonical writer emits it after `WGHT`, and only
when the program holds at least one entry, so files without constraints keep their bytes
(section 4.5). Its strings follow the strings of `ACTN` in first-use order (section 6.1).

Table 0, entries, 96 bytes, in evaluation order:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | str | id | not empty, unique among entries |
| 4 | str | name | not empty |
| 8 | u32 | kind | 0 `bone_limit`, 1 `parent`, 2 `transform`, 3 `ik_chain`, 4 `aim`, 5 `limit`, 6 `distance`; 7 `path_follow` (section 18.2); 16 `spring`, 17 `delay`, 18 `spring_chain` (section 14.6); 8–15 and 19 on are not assigned |
| 12 | ref | owner | node |
| 16 | u32 | flags | bit 0 `local` (parent space; Transform and Limit), bits 1–5 the written channels `position_x`, `position_y`, `rotation`, `scale_x`, `scale_y`, bit 6 `stretch` (IK), bit 7 `flip_bend` (IK), bit 8 `distance_limit` (Distance: limit, else keep); other bits 0 |
| 20 | f32 | strength | 0 to 1; a constraint track replaces it |
| 24 | u32 | first_target | targets of entry n directly follow those of entry n − 1 |
| 28 | u32 | target_count | ≥ 1 for `parent`, `transform`, `aim`, `distance`; 0 otherwise |
| 32 | ref | end_bone | `ik_chain`: a bone below the owner, linked to it through bones only, 2 to 64 bones in all; none otherwise |
| 36 | ref | end_target | `ik_chain`: node not inside the owner; none otherwise |
| 40 | ref | bend_target | `ik_chain`: node not inside the owner, or none; none otherwise |
| 44 | u32 | axis | `aim`: 0 `x_positive`, 1 `x_negative`, 2 `y_positive`, 3 `y_negative`; 0 otherwise |
| 48 | f32 ×12 | params | by kind, below; finite |

`params`: `ik_chain` — soft_reach (0 to 1), max_stretch (1 to 100), stretch_distribution
(−1 to 1), min_compression (0.05 to 1), end_follow (0 to 1), end_offset (degrees), then 0;
`limit` — position_x_min, position_x_max, position_y_min, position_y_max, rotation_min,
rotation_max (degrees), scale_x_min, scale_x_max, scale_y_min, scale_y_max, then 0; positions
are character space for a world Limit and parent space for a local one; `distance` —
distance, minimum, maximum (≥ 0); other kinds unused. A `bone_limit` entry's owner is a bone
whose `limit` flag is set; it uses that node's `limit_min` and `limit_max`.

Table 1, targets, 28 bytes: `node` ref (not inside the entry's owner), `weight` f32 (0 to
1000; a weight of 0 is skipped), `offset_x`, `offset_y`, `offset_rotation` (degrees),
`offset_scale_x`, `offset_scale_y` (f32, finite). Transform adds the offsets to the copied
channels; Aim adds `offset_rotation` to the aimed angle; Parent uses them as the owner's
matrix relative to the target, translate · rotate · scale, with both pivots at their node
origins; Distance ignores them.

Table 2, bone rests, 4 bytes, exactly one f32 per node: a bone's captured **rest rotation**
(degrees, the winding of its rotation channel), which its limit range is relative to; 0 for
every other node (bit-exact).

Feature bit 6 `constraints` is required when table 0 holds at least one entry (section 5).

### 14.2 Tracks of a constraint

A track with `target_kind` 2 `constraint` targets an entry (`target` is its index) and has
channel 32 `strength`; key values lie in 0 to 1. In the JSON form the track names
`"constraint": <entry id>` instead of `node` or `slot`, and `"channel": "strength"`.

### 14.3 External targets and targets the game sets

A node of kind 2 `external_target` stands for an object outside the character that a
constraint follows. It has no parent; its rest transform is where the object was at export.
Without game input it holds that place.

The game may give any node a position (character space) and a world rotation:
`Instance::set_target(name, x, y)`, `set_target_rotation(name, degrees)`, `clear_target(name)`
and `clear_targets()`. A set target stays until it is cleared. After the action's tracks
and the Bone limits, each such node is moved, with everything below it, so that its pivot
lies at the position and its world rotation is the given one; the program then runs.

### 14.4 Evaluation

Every node has a **mapping** M, the identity at the start of each pose, between the frame
section 9 multiplies its local transform by (`P`: the parent's joint frame for a bone under a
bone, else the parent's carried frame, else the identity) and its local transform:
`World = P · M · L'`, where `L'` is section 9's `T · R · S` with the parent bone's stretch
already applied to the translation. When an entry changes a node, the world frames of the node
and its descendants are recomputed. Moving a node's world by a matrix D sets
`M ← P⁻¹ · D · P · M`. A node's **pivot** is its world origin; its **channels** are its world
matrix's position (the pivot), rotation `atan2(b, a)`, scale x `hypot(a, b)` and scale y
`det / hypot(a, b)`.

The kind math is the shared library `runtime/rig` (`vecto_runtime_rig`), the functions Vecto's
own constraint pass calls; this section names them.

- `bone_limit`: the owner's rotation channel becomes `limited_rotation` of it (when it moves
  by more than 1e-9 degrees).
- `parent`, `transform`, `aim`, `limit`, `distance`: with `from` the owner's channels (in its
  parent's world frame for a local entry, else in character space), each target of positive
  weight gives candidate channels — Parent: the channels of `target world · offset`;
  Transform: the target's channels (of its matrix relative to its parent's world for a local
  entry) plus the offsets; Aim: `from` with the rotation `aim_rotation(from pivot, target
  pivot, axis, scale y < 0) + offset_rotation` (none when they coincide); Distance: `from`
  at `distance_position`. Limit has one candidate, `limit_pose(from, flags, ranges,
  reference)`, with `reference` the owner's rotation channel plus, in world space, its
  parent's world rotation. Without candidates or at strength ≤ 0 the entry does nothing.
  Otherwise `to = apply_strength(from, blend(candidates), written channels, strength)` and
  the owner's world moves by `D = TRS(to) · TRS(from)⁻¹` (conjugated by the parent's world
  frame for a local entry), where `TRS(c) = T(position) · R(rotation) · S(scale)`.
- `ik_chain`: the chain is the owner to `end_bone`. At strength ≤ 0 each chain bone's
  rotation is limited as by `bone_limit`. Otherwise, in the root's parent frame `P`: two bones
  solve in closed form (`soft_reach`, `two_bone_stretch`, `two_bone_rest_side` or
  `bend_target_side`, `two_bone_squash`, `two_bone_root_angle`), three or more with
  `even_bend`; each bone's rotation is blended by strength along the shortest arc and limited,
  applied as a rotation about its pivot (`M ← R · M`), and its stretch is multiplied by
  `1 + strength · (factor − 1)`. Then each child bone of the end bone turns toward the end
  target's world rotation plus `end_offset` by `end_follow · strength` (`follow_rotation`).
  A chain root without a uniform scale, or a zero-length bone, leaves the chain unsolved.

Within the floating-point rules of the runtime (contraction off, no fast-math), the result
matches Vecto within the tolerances of the conformance suite (docs/plans/game-character-runtime.md
section 9).

### 14.5 JSON form

The optional top-level member `constraints` follows `actions` and is written only when the
program is not empty:

| Key | Binary | Members |
|---|---|---|
| `constraints` | `CNST` | `bone_rests`, `program` |
| bone rest | table 2 | `node` (id), `rest`; one object per bone, in node order; other nodes are 0 |
| entry | table 0 | `id`, `name`, `kind`, `owner` (id), `strength`, `space` (`"world"` or `"local"`), `channels` ([5 booleans]), `stretch`, `flip_bend`, `distance_mode` (`"keep"` or `"limit"`), `axis` (name), `end_bone`, `end_target`, `bend_target` (id or null), `params` ([12 numbers]), `targets` |
| target | table 1 | `node` (id), `weight`, `offset` ([x, y, rotation, scale_x, scale_y]); one line |

### 14.6 Stateful constraints: Spring, Delay, Spring Chain (GAME-021)

These three kinds remember motion, so each instance keeps their state between poses and the
game says how much time passed. They are program entries like the others and run at their
place in the order, so a
Spring Chain under a springy Group reacts to that Group's lag. Feature bit 8
`stateful_constraints` is required when table 0 holds one of them.

Entries (table 0 of `CNST`; JSON names in brackets). Kind numbers 7–15 are left to other kinds.

| Kind | Fields | `params` |
|---|---|---|
| 16 `spring` | `flags` bits 1–5: the springy channels; no targets, `end_bone` none | frequency (Hz, > 0, ≤ 1000), damping ratio (0 to 1000; 1 is critical), max_distance (≥ 0; 0 = none), max_angle (degrees, ≥ 0; 0 = none), then 0 |
| 17 `delay` | `flags` bits 1–5: the delayed channels; no targets, `end_bone` none | delay (seconds, 0 to 60), then 0 |
| 18 `spring_chain` | `flags` bit 0 `local`: simulate in the root's parent frame, else in the game world; `end_bone`: the owner bone or a bone below it through bones only, at most 64 bones; no targets | frequency root, frequency tip (Hz, > 0, ≤ 1000), damping root, damping tip (0 to 1000), gravity root, gravity tip (units/s²), max angle root, max angle tip (degrees, ≥ 0; 0 = none), gravity angle (degrees from +X toward +Y), drag (per second, ≥ 0), stretch (0 to 1), pre-roll (seconds, 0 to 60) |

`axis`, `end_target` and `bend_target` are 0, none and none. Root and tip values blend
linearly along the chain (segment i of n takes `i / (n − 1)`). In the JSON form these entries
use the members of section 14.5 unchanged (`space` gives bit 0, `channels` bits 1–5).

**Stepping.** The math is the shared library `runtime/rig` (`secondary_math.hpp`): the
substep functions Vecto's own history calls. Each stateful entry steps at a fixed rate,
`secondary_step_rate(ω) = 240 · max(1, ⌈ω / 60⌉)` steps per second, where ω is 2π times its
frequency (a chain's fastest segment), so a step is at most 1/240 s and ω · step ≤ 0.25. The
game gives elapsed time with `SecondaryMotion::advance(seconds)` (calls add up; one pose steps
at most 0.25 s and drops the rest). A pose takes every step that falls in the time since the
previous pose; the incoming pose (the entry's input, read where the entry runs in the
program) moves linearly from the previous pose's to this one's across them, with that motion's
velocity. When the pose's time lies between steps, the result comes from a partial step of
the remaining time on a copy of the state, so the state itself stays on the fixed steps.

- `spring`: per channel (world position x, y, rotation unwrapped in degrees, scale x, y), one
  `spring_substep`: a damped oscillator toward the incoming pose whose dashpot acts on the
  velocity relative to it; max_distance and max_angle clip the deviation and its outward
  relative velocity; channels without their bit follow the incoming pose. The result is the
  offset of the state from the incoming pose (scale as a ratio).
- `delay`: the incoming pose at every step goes into a ring of `⌈delay · rate⌉ + 2` slots; the
  result is the pose `delay` seconds ago (linear between steps, the oldest slot before that),
  per channel minus the pose now (rotation by `remainder(…, 360)`, scale as a ratio).
- `spring_chain`: point masses at the bones' pivots and the end bone's tip
  (`spring_chain_substep`): each joint springs toward the animated segment carried by its
  simulated parent segment, with gravity `gravity · down`, drag and implicit damping; then root
  to tip each segment keeps its length (as far as stretch allows) and its bend within max
  angle and the bone's limit range around its animated bend. The result per bone is the
  simulated minus the animated angle and the length factor (`spring_chain_offset`).

Spring and Delay results apply like section 14.4's other kinds with one candidate, `from`
plus the offset, and `apply_strength` keeping whole turns; a Spring Chain turns each bone, root
first, so its segment (to the next bone's pivot, or along the end bone) lies at its incoming
angle plus strength times the result, and multiplies its stretch by
`1 + strength · (factor − 1)` (Vecto's `offset_chain`).

**Spaces.** `SecondaryMotion::set_placement(a, b, c, d, tx, ty)` gives the character's
placement in the game world (character space to world; identity by default). Springs, Delays
and world chains simulate in the game world, so moving the character swings them; a local
chain simulates in its root's parent frame and reacts only to motion inside the character.
Gravity points along the gravity angle in character space (it turns with the character);
`set_world_gravity(true)` points it along the angle in the game world instead (scaled by
√|det| of the placement), for a character that rotates.

**Start, reset and teleport.** An instance starts every stateful entry at rest on its incoming
pose at its first pose, and again at the pose after `SecondaryMotion::reset()`. A Spring Chain
then holds that pose for its pre-roll (or `set_preroll(seconds)`; negative uses each chain's
own), stepping at its rate, so it starts hanging settled. A Delay before its first `delay`
seconds reads the oldest recorded pose. A placement whose translation moves farther than
`set_teleport_distance(distance)` (0, the default, never) in one call resets as well; a game
that moves the character by a jump either sets that distance or calls `reset()`, otherwise
the jump whips the hair like a very fast move.

**Equality with Vecto.** Vecto's history starts at rest at the playback start (after the
pre-roll) and steps whole frames of `1/fps` seconds, `secondary_substeps(1/fps, ω)` substeps
each, toward the frame's incoming pose moving linearly from the previous frame's. A game that
starts at rest at the same frame and advances `1/fps` seconds per pose takes the same steps
whenever `secondary_substeps(1/fps, ω) · fps = secondary_step_rate(ω)` (the exporter refuses
the other tags: frame rates that do not divide 240, frequencies above 9.5 Hz at 30 fps). The
conformance comparison (`vchar conform`) uses exactly that: a pose that follows the previous
reference pose of the same action at a later frame advances by the frame difference over the
action's frame rate; any other pose resets first. Under other frame times the result differs
only by how the incoming pose moves between poses (the runtime interpolates linearly between
the poses it is given), within the tolerance GAME-021's frame-rate test states.

## 15. Live Mesh (GAME-011)

A mesh attachment named by a solved-mesh record (section 6.11, table 7) is not skinned:
its vertices follow the solve mesh, with the same solver code Vecto runs (the library
`vecto_runtime_solver`, `runtime/solver`, compiled with floating-point contraction off and
no fast-math). In the pose order it runs where skinning runs: after the action or mixer
(section 12), forward kinematics (section 9) and the constraint program (section 14), on
the final world transforms, at vertex output. All values are computed in double precision.

**Factoring.** Each solve mesh is rebuilt from its records as the solver's mesh (rest
positions, triangles, outline edges, vertex components, spacing) and factored once per
loaded character (`build_puppet_system` with the binding's engine, the pins of its recipe
at rest and the triangles' stiffness, none when every stiffness is 0). A runtime does
this on the first pose that shows one of the binding's meshes, or earlier on request
(`Character::prepare_solve`); never while loading. Factors are shared by every instance of
the character. A mesh that cannot be factored holds its rest pose.

**Per pose**, the first time a pose emits a mesh of binding `B` (once per pose):

1. The posed binding space is `S = Carried(B.node) · space`.
2. For each bone `k` of `B`: `M_k = S⁻¹ · Carried(node_k) · Bind_k`, the bone's rest-to-posed
   map in the binding space. With `influence_k < 1` it eases toward rest:
   `M_k = [1 + (a − 1)·i, b·i, c·i, 1 + (d − 1)·i, tx·i, ty·i]`.
3. For each solve mesh of `B` and each of its pins, in stored order: the pin's rest point
   and its triangle and weights, with position, turn and size from `M_bone`
   (`pin_from`), In Front `in_front` of its bone, amount 0.5 and extent 24 (unused by
   position and advanced pins).
4. `pose_puppet_part` solves the mesh with the binding's engine and refinement and holds
   its placing pins exactly where they go.

Every vertex of the solved mesh attachment is then output at `S · q`, where for its rest
point `p` (table 8) `m = puppet_map_point(mesh, pose, p)` and
`q = p + (m − p) · B.influence`. UVs, colors, triangles and the draw item are those of
section 9, "Mesh attachments".

Results are bit-identical to Vecto's for the same bone maps on the same machine (the
exporter's conformance reference carries its maps and solved vertices, and the runtime
compares them bit for bit). Across platforms the solver is identical by construction but
compared with the position tolerance until every platform has run it.

## 16. In Front order (GAME-012)

A bone's In Front (−100 to 100, larger draws on top) orders the triangles **inside one mesh
attachment that a Live Mesh moves** (section 15), as Vecto stacks the folds of a Mesh
binding's artwork. It never orders attachments against each other (that is slot order),
and it changes nothing for cutouts or skinned (Weighted) meshes, as in Vecto. No feature
bit: a runtime that ignores `in_front` tracks draws the stored order, Vecto's at rest.

**Stored order.** An exporter writes the triangles of such a mesh (section 6.9, table 2) in
the order the rest In Front values give, computed as below.

**Depth of a solve mesh.** For solve mesh `m` with pins `0 … n−1` in stored order, `f_j` is
the In Front of pin `j`'s bone in this pose: the bone's `in_front` track value when the
playing action has one (section 8), otherwise its SOLV bone record's `in_front` (section
6.11, table 1). With `base = f_0` (0 without pins), using the library `vecto_runtime_solver`:

1. If all `f_j` are equal the per-vertex depth is empty; otherwise
   `puppet_part_depth(mesh, f, puppet_reach(mesh, pin rest points), base, depth)`.
2. `puppet_part_order(mesh, depth, base, puppet_spread(mesh), order)`: the depth plus the
   spread tie-break (0.9 times 0 at a mesh island's core to 1 at its farthest tip), which
   draws limbs and the outer side of a crease over what they fold onto.

**Order of a mesh attachment.** Each vertex `v` gets `a_v = puppet_value_at(mesh, order,
p_v)`, rounded to a 32-bit float, at its rest point `p_v` (table 8). Each triangle `t`
(corners `x, y, z`, in stored order) gets `puppet_stack_triangle(a_x, a_y, a_z, 0, t, range)`.
If `puppet_stack_varies(range)` is false the stored order is drawn; otherwise
`puppet_stack_sort(triangles, range, true, scratch)` gives the draw order, lowest depth first,
equal depths in stored order. The draw item's indices (section 9, "Mesh attachments") list
the triangles in that order. This is the function Vecto stacks a warped image with.

**When to compute.** A runtime compares each solve mesh's `f_j` with the values its current
order was computed from and recomputes only when one differs; when all `f_j` equal the rest
values it draws the stored order without computing. A pose without a change sorts and
allocates nothing.

**Mixer.** Under the mixer (section 12, including driven mode) `in_front` blends as a number
like `rotate`, as Vecto's clip crossfade blends it (section 12.2); `f_j` is then the blended
value. A crossfade therefore stacks again on the poses where the blended value changes. An
additive layer does not touch `in_front`.

**Conformance.** The optional reference pose member `order` (after `solve`, written only
for characters with Live Mesh attachments) holds per mesh slot the mesh's triangle indices
in the order the exporter stacks them in that pose, or null. The comparison is exact on
every tolerance.

## 17. Pose-driven corrections (GAME-013)

A **corrected mesh** is a mesh attachment with weights (section 6.10) and correction sets:
its rest vertices are moved by offsets blended from the current pose, then skinned. The
exporter fits the weights and the offsets so that the result follows Vecto's Mesh solver,
and states the drift it measured; the drift is not zero. A file exported with Deformation
Corrections has `export_mode` 2 and corrected meshes that are not solved; with Deformation
Both it has `export_mode` 3 and its corrected meshes are also solved (section 6.11), so a
runtime can draw either data set.

### 17.1 Chunk `CORR` (6 tables)

Each table's records follow those of the previous owner without gaps (the first owner starts
at 0), and the tables hold no others.

Table 0, corrected meshes, 32 bytes, in increasing `mesh` order, each mesh at most once:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | ref | mesh | mesh (`MESH` table 0); the mesh has a skin (`WGHT`) |
| 4 | u32 | first_set | into table 1 |
| 8 | u32 | set_count | 0 to 1024; 0: the weights alone move the mesh |
| 12 | u32 | reserved | 0 |
| 16 | f32 | tolerance | ≥ 0; the drift the export aimed for, in px (document pixels) |
| 20 | f32 | drift_max | ≥ 0; the largest drift the export measured, in px |
| 24 | f32 | drift_p95 | ≥ 0; 95 % of the measured vertex positions are within this distance, in px |
| 28 | u32 | reserved | 0 |

Table 1, correction sets, 24 bytes:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | u32 | driver_0 | into table 2 |
| 4 | u32 | driver_1 | into table 2, another driver than `driver_0`; none exactly when `count_1` is 0 |
| 8 | u32 | first_sample | into table 3: `count_0` values of driver 0, then `count_1` of driver 1 |
| 12 | u32 | count_0 | 2 to 256 |
| 16 | u32 | count_1 | 0 (one driver) or 2 to 256 (a grid of two drivers) |
| 20 | u32 | first_shape | into table 4: `count_0` shapes, or `count_0 × count_1` with driver 1 fastest |

Table 2, drivers, 16 bytes:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | u32 | kind | 0 `rotation`, 1 `stretch` |
| 4 | ref | node | node |
| 8 | ref | reference | node or none; none for a stretch |
| 12 | f32 | rest | finite; the raw value at rest |

Table 3, samples, 4 bytes: `value f32`, finite, strictly increasing within each driver's run.

Table 4, shapes, 16 bytes: `first_delta u32` (into table 5), `delta_count u32`, `scale f32`
(≥ 0, finite), `reserved u32` (0).

Table 5, deltas, 8 bytes: `vertex u32` (below the mesh's `vertex_count`, relative to its first
vertex, increasing within a shape), `dx i16`, `dy i16` (little-endian two's complement). The
offset of the vertex is `(dx, dy) · scale` in the mesh's binding space at rest.

### 17.2 Drivers

A driver reads the pose after the action or mixer (section 12), forward kinematics (section 9)
and the constraint program (section 14), in double precision, from the carried frames
`C(n) = (a, b, c, d, tx, ty)` and joint frames `J(n)` (section 9):

- rotation: `raw = (atan2(b, a) of C(node) − atan2(b, a) of C(reference)) · 180 / π`, the second
  term 0 when `reference` is none;
- stretch: `raw = |(a, b) of C(node)| / |(a, b) of J(node)|` (1 when the joint frame's length is 0).

The driver's value is `raw − rest`; a rotation's is wrapped to [−180, 180) degrees (`fmod` of
the value plus 180 by 360, plus 360 when negative, minus 180).

### 17.3 Blending, then skinning

In the pose order a corrected mesh is emitted where skinning and the mesh solve run (sections
9 and 15). For each set of the mesh, in stored order: with samples `s_0 < … < s_{n−1}` of a
driver and its value `v`, the interval is `i = 0, t = 0` for `v ≤ s_0`, `i = n − 2, t = 1` for
`v ≥ s_{n−1}`, otherwise the `i` with `s_i ≤ v < s_{i+1}` and `t = (v − s_i) / (s_{i+1} − s_i)`.
One driver blends shapes `i` and `i + 1` by `1 − t` and `t`; two drivers blend the four shapes
around `(i_0, i_1)` bilinearly (shape index `i_0 · count_1 + i_1`). The offsets of every set
are summed per vertex (vertices a shape does not name get 0), in double precision, and the
vertex is skinned from `p + offset` instead of its rest position `p` (section 9, "Mesh
attachments"). UVs, colors, triangles and the draw item are unchanged. A mesh drawn with
corrections keeps its stored triangle order: In Front (section 16) re-stacks only meshes drawn as
Live Mesh, so a keyed In Front does not change it (the exporter's report says so). A mesh of export
mode `both` drawn as Live Mesh follows section 16 unchanged.

A runtime MUST let the game choose, for a mesh that is both corrected and solved (export mode
`both`), which data set draws it; the reference runtime's `Instance::set_deformation` takes
`automatic` (Live Mesh, the default), `live_mesh` or `corrections`. A corrected mesh that is not
solved is always corrected. Blending allocates nothing per pose.

### 17.4 Drift and conformance

The exporter measures `drift_max` and `drift_p95` by posing the file it writes with this
section's rules over every Action frame, sweeps of each driver and random poses, as distances
in the plane from the Live Mesh result (Vecto's Mesh solver, section 15). The conformance
comparison (section 9 of the plan, `vchar conform`) compares a corrected mesh's render
vertices with Vecto's as distances, allowed `drift_max` plus the position tolerance; with
export mode `both` the default pose is compared exactly and a second pose with corrections
against the drift. The reference format gains no member for this.

## 18. Controls, poses and paths (GAME-022)

A character may carry **controls** (numbers or pairs the game sets, from Vecto's Slider and 2D
Region controller Nulls), **pose sets** (Vecto's Poses tags: poses blended by weight over the
animated values) and **path attachments** (polylines a Path Follow entry places its owner on).
Pose order: reset → the action or the mixer (section 12; control values and pose weights are
sampled there) → the game's control values → each pose's weight from its control → the pose
sets, in stored order, on the local values → forward kinematics (section 9) → the constraint
program in Vecto's order (section 14, Path Follow and the stateful kinds included) → skinning,
corrections or the Live Mesh solve (sections 6.10, 17, 15) → In Front order (section 16) →
vertex output. This is Vecto's order: its Poses tags blend after animation and graph writes
and before the constraint pass.

Feature bit 9 `controls` is required when `CTRL` holds any record or `CNST` holds a
`path_follow` entry (section 5).

### 18.1 Chunk `CTRL` (8 tables)

Optional; absent means empty. The canonical writer emits it last (section 4.5), and only when
it holds a control, a pose set or a path. Its strings follow the strings of `CNST` in
first-use order: controls, pose sets, poses.

Table 0, controls, 52 bytes: `id` str, `name` str (not empty, unique among controls; game code
finds a control by name), `node` ref (the controller node, or none), `kind` u32 (0 `slider`,
1 `region`), then f32: `value_x`, `value_y` (rest value), `minimum_x`, `maximum_x`,
`minimum_y`, `maximum_y`, `neutral_x`, `neutral_y`, `step` (≥ 0; a hint for editors). All
finite. A slider uses x only.

Table 1, pose sets, 28 bytes: `id` str, `name` str (not empty), `strength` f32 (0 to 1),
`first_pose`, `pose_count` (≥ 1), `first_target`, `target_count` (u32): poses and targets of
set n directly follow those of set n − 1, and every pose and target belongs to a set.

Table 2, poses, 56 bytes: `id` str, `name` str (not empty), `weight` f32 (0 to 1, the rest
weight), `first_value`, `value_count` (u32; values of pose n directly follow those of pose
n − 1), `control` ref (a control, or none), `axis` u32 (0 `x`, 1 `y`), `mode` u32 (0 `replace`,
1 `add`, 2 `multiply`), then f32 `input_min`, `input_max` (different), `curve_start`,
`curve_end`, `output_min`, `output_max`. Without a control, axis, mode and the six numbers are 0
(bit-exact). Ids are unique among pose sets and poses.

Table 3, pose targets, 20 bytes: `target_kind` u32 (0 `node`, 1 `slot`), `target` ref, `channel`
u32, `blend` u32, `neutral` f32 (finite). A node target names channel 0 to 5 (5 `stretch` for a
bone only) with blend 0 `add` for translate and rotate and 1 `multiply` for scale and stretch; a
slot target names channel 21 `visible` with blend 2 `step` and a neutral of 0 or 1. No two
targets of one set name the same channel of the same element. Translate values are in the
node's track convention (section 9's `tx`, `ty`), so they replace each other with tracks.

Table 4, pose values, 8 bytes: `target` u32 (a target of the pose's own set), `value` f32
(finite; 0 or 1 for a step target). No two values of a pose name the same target.

Table 5, paths, 16 bytes: `node` ref, `closed` bool32, `first_point`, `point_count` (≥ 2;
points of path n directly follow those of path n − 1). The n-th path is the data of the n-th
attachment of kind 6 `path` (`data = n`), and every path is used exactly once.

Table 6, path points, 20 bytes: `x`, `y` (in the frame of the path's node, its joint frame),
`length` (normalized arc length: exactly 0 at the first point, exactly 1 at the last,
strictly increasing), `tangent_x`, `tangent_y` (finite, not both 0). All f32.

Table 7, path follows, 8 bytes: `constraint_target` u32 (a target record of `CNST` table 1),
`attachment` ref (an attachment of kind `path`). Every target of every `path_follow` entry has
exactly one record, in target order, and the target's node is the path's node.

### 18.2 Path attachments and the `path_follow` entry

Attachment kind 6 `path` (section 6.6) is defined by this section; its `data` indexes `CTRL`
table 5. A slot may show it; it draws nothing.

`CNST` entry kind 7 `path_follow`: `flags` hold only the written channels `position_x`,
`position_y` and `rotation`; `axis` as for `aim`; `params` are `progress` (any number),
`align` (0 or 1), `follow_stretch` (0 or 1), then 0; each target names the node of its path
(and its path through table 7) with weight and offsets. For each target of positive weight,
`u` is `progress − floor(progress)` on a closed path and `clamp(progress, 0, 1)` on an open
one. The point and tangent at `u` interpolate linearly between the two path points whose
`length` brackets `u` (the tangent falls back to the lower point's when the interpolation
vanishes), mapped through the path node's current joint frame. With `angle = atan2(tangent)`
in degrees and `from` the owner's channels: aligned, the candidate's position is the point plus
the offset rotated by `angle` and its rotation is `axis_rotation(angle, axis, scale y < 0) +
offset_rotation`; not aligned, its position is the point plus the offset. Candidates blend and
apply by strength as for `aim` (section 14.4).

The **flattening tolerance** of a path attachment is 0.005 character units
(`kPathFlatteningTolerance`): an exporter places points so that the polyline lies within it of
the curve between them, and its **turn tolerance** is 1e-4 radians (`kPathTurnTolerance`): the
interpolated tangent turns within half of it of the curve's. An ordinary curved path then needs
a few hundred points. The conformance check (docs/plans/game-character-runtime.md section 9)
compares the positions a Path Follow entry places (its owner, the nodes below it and their
attachments) within the position tolerance plus the flattening tolerance, and those nodes'
matrix entries within the matrix tolerance plus the turn tolerance, and reports the largest
position difference separately; every other value keeps the general tolerances.

### 18.3 Evaluation of controls and poses

Each pose starts from the control values: rest, then the action's or the mixer's control
tracks, then the game's values (`Instance::set_control(name, x)` or `(name, x, y)`, clamped to
the control's range, kept until `clear_control` or `clear_controls`). A pose's weight is its
rest weight or its track's value; with a control, `t = clamp((value − input_min) / (input_max −
input_min), 0, 1)`, `mapped = output_min + (curve_start + (curve_end − curve_start) · t) ·
(output_max − output_min)`, and the weight becomes `mapped`, `weight + mapped` or
`weight · mapped` by `mode`.

Each pose set of positive strength, in stored order, then blends (Vecto's Poses tag blend):
`w_p = clamp(weight_p, 0, 1)`, `total = Σ w_p`; nothing when `total ≤ 0`; `scale = (total > 1 ?
1 / total : 1) · strength`, each `w_p ← w_p · scale`, `residual = max(0, 1 − total · scale)`.
Only targets that a pose of positive weight stores change. With `incoming` the target's current
value and `n` its neutral, poses in stored order:

- `add`: `incoming + Σ w_p · (v_p − n)`;
- `multiply` with `|n| > 1e-12`: `incoming · Π (v_p / n)^w_p + Σ w_p · (v_p − n)`, the factor
  for `v_p / n > 0` and the sum otherwise; with `|n| ≤ 1e-12` as `add`;
- `step`: starting from `best = residual`, each pose of positive weight wins when `w_p > best`,
  or `w_p ≥ best` while Neutral still holds it; the winner's stored value applies, and a winner
  that does not store the target keeps `incoming`.

A result within `1e-7 · max(1, |result|, |incoming|)` of `incoming` keeps `incoming`.

### 18.4 Tracks

A track with `target_kind` 8 `control` names a control (`target` its index) and channel 40
`value_x` or 41 `value_y`; one with `target_kind` 9 `pose` names a pose and channel 48
`weight` (keys 0 to 1). A track with `target_kind` 2 `constraint` and channel 56 `progress`
names a `path_follow` entry (any key value). In the JSON form they name `"control": <id>`,
`"pose": <id>` or `"constraint": <id>` with `"channel"` `"value_x"`, `"value_y"`, `"weight"`
or `"progress"`. The mixer blends them as numbers.

### 18.5 JSON form

The optional top-level member `controls` follows `constraints` and is written only when `CTRL`
is not empty: `controls` (objects with `id`, `name`, `node` (id or null), `kind`, `value`,
`range_x`, `range_y`, `neutral` ([x, y] each), `step`), `pose_sets` (objects with `id`,
`name`, `strength`, `targets` (objects with `node` or `slot` (id), `channel` (name), `blend`
(name), `neutral`) and `poses` (objects with `id`, `name`, `weight`, `drive` (null, or
`control` (id), `axis` (`"x"` or `"y"`), `mode` (name), `input`, `curve`, `output` ([2
numbers] each)) and `values` ([target index within the set, value] pairs))) and
`path_follows` (objects with `constraint` (entry id), `target` (index among its targets),
`path` (attachment id)). A path attachment in `attachments` has `id`, `name`, `kind`
(`"path"`), `node` (id), `closed` and `points` ([x, y, length, tangent_x, tangent_y] each).

## 19. Game code overrides, flip and level of detail (GAME-052)

This section adds no chunk, feature bit or record. It defines what a runtime does with the
game's own requests, so that every binding behaves alike. The reference runtime implements
19.1 and 19.3 in `vecto_runtime::Instance`, the rest in the Godot binding.

### 19.1 Bone overrides (`set_bone`)

The game may override the local `translate` (x, y), `rotate` (degrees) and `scale` (x, y)
channels of any node except an external target (targets the game sets are section 14.3).
Each channel's override has a value `v` and a weight `ω`, clamped to [0, 1]; a value or weight
that is not finite is refused and changes nothing. An override stays until the game clears it.

- **Stage.** Overrides apply in every pose after the local values are final and before forward
  kinematics: after the single Action of section 9 or the mixer of section 12 (including driven
  mode), the game's controls, the pose weights and the pose sets of section 18. They are the
  last stage that sets local channels.
- **With a pose set on the same node.** "Sampled" below is the value after the pose sets: an
  override blends with what the Action and the pose sets together give. `ω = 1` therefore
  replaces a pose set's offset on that channel too; `ω = 0.5` is halfway between the posed value
  and `v`; channels the game does not override keep the pose set's result.
- **Blend.** Per channel component, `value = (1 − ω) · sampled + ω · v`, in the channel's own
  units (rotation in degrees, linearly, as the mixer blends; no shortest-arc wrap). `ω = 1`
  replaces the sampled value exactly; `ω = 0` leaves the pose bit-identical to no override.
  Channels without an override keep their sampled values; `stretch` and slot channels cannot
  be overridden.
- **After it.** Forward kinematics and the constraint program (section 14.4, including the
  stateful kinds of 14.6) run on the overridden values exactly as on sampled ones: an IK chain
  or a Limit with Strength 1 can therefore replace an override, and secondary motion follows
  the overridden pose as its incoming pose. Bone limits act only where the constraint program
  uses them; an override itself is not clamped to a Bone's limit, as a sampled key is not.
  Overrides do not change what an Action fires (section 13), the controls or the time.
- Posing with overrides allocates nothing per pose.

### 19.2 Flip

A binding may mirror a whole character about its own origin: horizontally (`x → −x`),
vertically (`y → −y`) or both. The core still poses in character space (section 2); the
binding's **node space** is `M · p` with `M = diag(±1, ±1)`, its own inverse.

- Drawing, bounds, hit tests and every query the game makes in node space go through `M`.
- Targets the game sets (section 14.3) are given in node space: a position `p` reaches the
  core as `M · p`; a world rotation `θ` as `180° − θ` (horizontal), `−θ` (vertical) or
  `θ + 180°` (both). A flipped IK arm therefore reaches the same node-space point.
- Secondary motion (section 14.6) is placed in the world through `placement · M`, so it swings
  in the mirrored direction. Gravity in character space mirrors with the character, as it turns
  with it (world gravity stays down). Changing the flip restarts every stateful entry at rest,
  as a reset does: a mirrored placement is a jump.
- Local transforms (a node relative to its parent's frame) are the same flipped and unflipped.

### 19.3 Deformation mode per instance

A runtime MUST offer per instance the modes `automatic` (0), `live_mesh` (1), `corrections`
(2) and `skinning` (3, new here). For each mesh attachment, in order:

1. `skinning` and the mesh has weights (section 6.10): linear skinning by its weights only, as
   section 9 describes for a plain weighted mesh, without its solve or its corrections.
2. Otherwise, a corrected mesh (section 17) that is not solved, or is solved and the mode is
   `corrections`: corrections.
3. Otherwise, a solved mesh (section 15): Live Mesh.
4. Otherwise its weights, if any; otherwise a followed mesh (section 20, GAME-014) follows its
   Curve Follow binding; otherwise the binding space alone.

So a mode whose data a mesh lacks falls back to the data the mesh has; nothing is refused.
The **mode in effect** reported to the game is the requested mode (`automatic` counts as
`live_mesh`) when at least one mesh draws with it; otherwise the first of `live_mesh`,
`corrections`, `skinning` that some mesh draws with; otherwise `automatic`, meaning the
character has no mesh any mode changes. Examples: a Corrections file asked for Live Mesh
reports `corrections`; a Weighted-only file reports `skinning` in every mode. `vchar pose
--deformation skinning` poses with mode 3.

### 19.4 Bounds and culling

- **Pose bounds**: the bounds of every vertex the pose outputs.
- **Rest bounds**: `INFO.bounds_*` (section 6.2), as the exporter wrote them.
- **Culling rectangle** (reference binding): the bounds of the setup pose and of every Action
  sampled at each whole frame, grown by every target position the game set (character space)
  and by the pose bounds of every pose the binding draws; then widened on each side by
  `0.1 · max(width, height) + 1`. It only grows, until the character is reloaded. It is
  bounded (unlike an unbounded box for characters with constraints), and since it is updated
  in the same frame as the vertices it never culls a drawn pose.

### 19.5 Hit tests

A hit test takes a point (node space unless stated) and tests it against the triangles of the
current pose's draw items: region quads as triangles `0 1 2` and `0 2 3`, meshes as their
triangles. A point on an edge or corner is inside. A triangle whose three vertices have
alpha 0 does not hit; texture alpha is not read. The topmost hit is the last draw item in
back-to-front order that contains the point; a full hit list has one entry per slot, topmost
first, each naming the slot and the attachment drawn, with kind `drawn`. Bounds attachments
(GAME-034) will add entries of kind `bounds`; they are not drawn and do not change `drawn`
hits.

### 19.6 Update rate and pause when off screen (reference binding)

The game may set, per instance, an **update interval** `N ≥ 1` (pose on every `N`-th process
frame, starting with the first) or an **update rate** `R > 0` poses per second (a clock adds
each frame's time and the frame poses when it reaches `1/R`, keeping the remainder; at most one
pose per frame, and after a longer frame only the remainder below `1/R` is kept), and may ask
to **pause when off screen**.

- **What still runs every frame.** Play time, the mixer's tracks, queues and crossfades, and
  events (section 13) advance every process frame, posing or not. Events are never lost or
  delayed by the level of detail: they fire on the frame that passes their key.
- **What waits.** Posing and drawing happen only on update frames; anything that changes the
  pose in between (a time, an Action, a target, an override, a driven value) is drawn on the
  next update frame; only an instance's first pose (its spawn) is never deferred. Queries and
  hit tests made between update frames read the drawn pose and
  pose nothing, so they agree with what the player sees; without a level of detail in effect
  they pose first when something changed.
- **Secondary motion** collects the time of the frames between poses and steps it in the next
  pose at its fixed rate (section 14.6), the incoming pose interpolated across that time as in
  any pose; one pose steps at most 0.25 s, so an interval longer than that loses time.
- **Off screen.** While the culling rectangle (19.4), in the node's viewport or in any viewport
  that draws the node, is outside the visible area, no update frame occurs. On the first frame
  it is visible again the binding poses at once (whatever the interval or rate) and restarts
  every stateful entry at rest after its pre-roll, as a teleport does: the time that passed is
  not simulated.
- A debug counter of the poses an instance computed lets tests observe this.

## 20. Curve Follow (GAME-014)

A **followed mesh** is a mesh attachment (section 6.9) without weights, solve mesh or corrections
that bends along one Bone route: the artwork follows the route's centerline, straight pieces along
the Bones joined by quadratic joint curves, and widens or narrows by each Bone's width response and
the binding's start and end widths. The math is the shared solver code (`runtime/solver`,
`vecto/core/rig_curve_follow.hpp`) that Vecto's Rig Binding runs, so the numbers are Vecto's: on the
same machine the solver reproduces Vecto's own mapping bit for bit from the same inputs.

### 20.1 Chunk `CFOL` (4 tables)

Optional; the canonical writer emits it after `CTRL` (section 4.5), only when it holds at least one
binding or followed mesh. Each table's records follow those of the previous owner without gaps (the first owner
starts at 0), and the tables hold no others. All `f64` fields are finite.

Table 0, bindings, 88 bytes:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | ref | node | node; the binding space follows its carried frame |
| 4 | u32 | first_bone | into table 1 |
| 8 | u32 | bone_count | 1 to 64 |
| 12 | u32 | reserved | 0 |
| 16 | f64 | start_width | width factor at the route's start |
| 24 | f64 | end_width | width factor at the route's end |
| 32 | f64 | influence | 0 to 1; 0 leaves the artwork at rest |
| 40 | f64 ×6 | space_a … space_ty | the binding space in the node's carried frame; invertible |

Table 1, route bones, 64 bytes, root to tip:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | ref | node | a bone; each bone at most once per binding |
| 4 | u32 | reserved | 0 |
| 8 | f64 ×2 | rest_x, rest_y | the Bone's pivot at rest in the binding space, as captured at Bind |
| 24 | f64 | rest_angle | its axis angle at rest in the binding space, radians |
| 32 | f64 | rest_length | > 0 |
| 40 | f64 ×2 | pivot_x, pivot_y | where the pivot sits in the node's joint frame |
| 56 | f64 | length | ≥ 0; the posed tip sits at `(pivot_x + length · λ, pivot_y)` in the joint frame |

Table 2, followed meshes, 16 bytes, in increasing `mesh` order, each mesh at most once:
`mesh ref` (`MESH` table 0; the mesh has no skin, no solve mesh and no corrections),
`binding ref` (table 0), `first_point u32` (into table 3: one point per vertex of the mesh, in
vertex order), `reserved u32` (0).

Table 3, points, 16 bytes: `x f64`, `y f64`, the render vertex's rest point in the binding space.

Feature bit 14 `curve_follow` is required when `CFOL` holds a binding or a followed mesh.

### 20.2 Posing

In the pose order a followed mesh is emitted where skinning and the mesh solve run (sections 9
and 15). With `S = Carried(node) · space` the posed binding space of its binding:

1. *Posed route.* For each route bone `k` with joint frame `J(k)` and stretch `λk` (section 9), its
   posed pivot is `S⁻¹ · J(k) · (pivot_x, pivot_y)`; after the last bone the posed tip
   `S⁻¹ · J(last) · (pivot_x + length · λlast, pivot_y)` follows.
2. *Spine.* `build_rig_curve_follow` builds the rest spine from the rest bones (their pivots, then
   the last bone's tip `rest + rest_length · (cos rest_angle, sin rest_angle)`) and the posed
   spine from the posed pivots and tip, with each bone's joint settings from its `NODE` record:
   at the joint at a bone's base the curve extends `max(0.02, 1 − sharpness) · min(rest lengths)`,
   split by `joint_bias`, and capped at 0.49 of an inner bone (0.98 of an end bone); posed extents
   scale with each bone's length factor `λ = |posed segment| / |rest segment|`; each bone's width
   response is `clamp(λ^(−preserve_area), 1 / (1 + max_width_change), 1 + max_width_change)`.
3. *Mapping.* Every vertex's point `p` is projected onto the rest spine (nearest straight piece or
   joint curve: its parameter and signed offset), carried to the same parameter on the posed
   spine, offset along the posed normal by the offset times the width (blended across a joint,
   times the start-to-end width at the point's rest arc length), creased on the inner side of a
   bend at each adjacent joint's mid line, then eased toward `p` by `influence`
   (`map_rig_curve_follow`). The vertex is output at `S · mapped`.

The solver's functions are normative; the text above describes them. A route that cannot be built
(a bone of zero rest length) or a space that cannot be inverted leaves the mesh on its node's
carried frame (`Carried(MESH node) · p` of its stored rest vertex), as at rest. UVs, colors,
triangles and the draw item are unchanged. Posing allocates nothing once the instance's scratch is
sized.

Deformation modes (section 19.3): a followed mesh has no weights, solve mesh or corrections, so
every mode draws it with Curve Follow; it adds nothing to the mode in effect (a character whose
only meshes are followed reports `automatic`). A runtime may locate each point on the rest spine
once (`locate_rig_curve_follow`) and map it per pose (`map_located_rig_curve_follow`); the
result is bit for bit that of `map_rig_curve_follow`.

### 20.3 JSON form and conformance

The JSON form carries the chunk as the top-level member `curve_follow`, written last (after `corrections`
and `controls`) and only with a binding: an array of `{"node", "space": [6], "start_width", "end_width",
"influence", "bones": [{"node", "rest": [x, y, angle, length], "pivot": [x, y], "length"}],
"attachments": [{"attachment", "points": [[x, y], …]}]}`; numbers are binary64 written as the
shortest text that reads back to the same double. The conformance comparison treats a followed
mesh's render vertices as positions (section 9 of the plan, same-machine tolerance); the
reference format gains no member.

## 21. Atlas Sizes, pages and alpha (GAME-044)

An exporter may write the atlas at several **Sizes** (scale variants), on several pages per
Size, and with straight alpha. A file exported with one Size, one page and premultiplied alpha
is a version 0.1 file without anything of this section.

### 21.1 Pages and Sizes

- Regions (6.5) may refer to any page of the **main Size**. Several pages are written when the
  pictures do not fit on one page of the exporter's largest page size; each page is a power of
  two in width and height.
- With optional feature bit 19 (`atlas_variants`) the `REGN` pages table holds `N × V` pages:
  `N` pages of the main Size, then `N` pages of each further Size. Size `v` is pages
  `[v·N, (v+1)·N)`; `N` is the number of leading pages with page 0's `scale`. All pages of one
  Size have the same `scale`; different Sizes have different scales.
- A Size's **ratio** is its `scale` divided by page 0's `scale` and MUST be 1/4, 1/2, 2 or 4.
  Page `v·N + j` MUST be page `j` with `width` and `height` multiplied by the ratio and the same
  `filter`: the same layout, scaled. Regions MUST refer only to pages below `N`.
- Every region rectangle, offset, original size and pivot is stated in main-Size texels. Because
  each Size holds the same picture at the same place times its ratio, a pose's texture
  coordinates (page texel divided by page size) and page indices are the same at every Size:
  an engine draws page index `j` with the texture of page `v·N + j` of the Size `v` it chose,
  and nothing else changes (quads, mesh coordinates, draw order).
- A loader that does not implement bit 19 sees extra pages that no region uses and draws the
  main Size. A loader that implements it rejects a file that sets the bit and breaks a rule of
  this section.

### 21.2 Choosing a Size

The exporter's main Size is 1× whenever 1× was written (otherwise its largest Size). The
reference binding (Godot) has a node property `atlas_size`, the wanted ratio (default 1). It
draws the Size whose ratio is nearest by factors of two (a tie takes the larger); a Size with a
page that did not load is passed over, nearest first; when no Size loaded fully the main Size
is drawn as far as it loaded. `vecto_runtime::pick_atlas_size` implements the first rule.

### 21.3 Alpha

`INFO.alpha_mode` states how every page stores transparency.

- `premultiplied` (0): sRGB-encoded 8-bit colour multiplied by alpha after encoding (section 2).
  A texel with alpha 0 is `(0, 0, 0, 0)`.
- `straight` (1): sRGB-encoded 8-bit colour not multiplied by alpha, each channel
  `min(255, round(c · 255 / a))` of the premultiplied value `c`. Texels with alpha 0 carry
  **edge bleed**: ring by ring outward from the coloured texels, each transparent texel takes
  the rounded average colour of its coloured 8-neighbours, for as many rings as the padding
  between pictures (at least 1); further texels are `(0, 0, 0, 0)`. Bilinear filtering of
  straight colour then shows no dark fringe. The PNG stores these bytes unchanged.
- Composited over any background, a straight page equals the premultiplied page within one
  8-bit step. An engine either blends straight pages as straight alpha or premultiplies them
  when it imports them (the Godot importer does: `process/premult_alpha`).

## 22. Skins (GAME-032)

A **skin** is a named outfit: for some slots that hold a sequence attachment (6.12), the frame
(the drawing) the slot shows while the skin is on: a knight's helmet and sword, a farmer's cap
and axe. Skins hold no pictures of their own; they point at frames, so a drawing in several
skins is stored once. A file without skins is a version 0.1 file without anything of this
section. The skins of this section are unrelated to the bone weights' skins of `WGHT` (6.10).

### 22.1 Chunk `SKNS` (3 tables)

Optional; the canonical writer emits it after every other chunk except `DORD` (section 24),
and only when it holds at least one skin, so files without skins keep their bytes. Required feature bit 15 (`skins`).

Table 0, skins, 20 bytes, in the order the author made them:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | str | id | not empty, unique among skins |
| 4 | str | name | not empty, unique among skins |
| 8 | u32 | first_entry | entries of skin n directly follow those of skin n − 1 (the first starts at 0); the table holds no others |
| 12 | u32 | entry_count | |
| 16 | bool32 | setup | the skin the character starts with; at most one skin sets it |

Table 1, entries, 8 bytes:

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | ref | slot | a slot whose default attachment is a sequence attachment; at most once per skin |
| 4 | ref | frame | a frame of that sequence, or none: the slot shows nothing |

Table 2, frame names, 4 bytes: empty, or exactly one `str` per `SEQN` frame (table 1 order),
each not empty, the names of one sequence unique. The name is the drawing's name in the
authoring tool; game code shows a drawing by it (22.3).

### 22.2 Tracks

An action may key the skin with one track of target kind 3 (`skin`), target 0 and channel 24
(`active_skin`): keys hold a whole skin index or −1 (no skin; −0 is rejected), step
interpolation only; a file with such a track and no skin is rejected. It is a **step channel**
of section 12.2, like `attachment` and `sequence_frame`: during a crossfade the incoming entry's
value shows from crossfade weight 0.5 on, a track of weight below 0.5 keeps the value under it,
additive layers ignore it. The value under track 0 is *untracked*.

JSON form: `{"channel": "active_skin", "keys": [...]}` in an action's `tracks`, with no target
member; key values are skin indices or −1.

### 22.3 Evaluation

After sampling (the single action or the mixer) and before the controls and pose sets, each
slot's attachment and `sequence_frame` value are set from the skins:

1. When the shown pose sampled an Active Skin value other than *untracked*: that skin's
   entries (none for −1).
2. Otherwise the skins game code chose, in order, a later skin winning a slot that several
   list (a **combined skin**). An instance starts with the setup skin (or none).
3. Each entry sets its slot's attachment to the slot's default attachment and its
   `sequence_frame` to the entry's frame (−1 for none). Slots no applied skin lists keep their
   sampled values (a mouth's exposures play under a hat skin).

Then **game code overrides**: a drawing game code put in a slot (`set_attachment(slot, drawing
name)`, resolved through the frame names; an empty name shows nothing) sets that slot's
`sequence_frame` over the skins and tracks until it is cleared; a **slot tint** multiplies the
slot's colour (opacity included) until it is cleared. Both change the slot values the vertex
output reads (section 9), so pose sleep (GAME-061) sees them.

The reference binding (Godot) names these `set_skin(name)` (an empty name: no skin),
`add_skin(name)`, `clear_skins()`, `reset_skins()` (the setup skin again), `get_skins()`,
`get_skin_names()`, `set_attachment(slot, drawing)`, `clear_attachment(slot)`,
`set_slot_color(slot, color)` and `clear_slot_color(slot)`.

### 22.4 JSON form and conformance

The top-level member `"skins"` (written last, only with a skin) holds `"list"`: `[{"id",
"name", "setup": bool, "slots": [{"slot": slot id, "frame": index or null}, ...]}, ...]` and
optionally `"frame_names"`: `[{"attachment": sequence attachment id, "names": [...]}, ...]`
naming every sequence attachment once, in attachment order.

A conformance pose may carry `"skin"` (a skin name, or null for no skin) after `"frame"` (or
`"mix"`); the runtime shows exactly that skin before posing, and the pose's `"cels"` give that
skin's picture. Without it the pose shows the setup skin.

## 23. Clips, bounds and attach points (GAME-034)

Three kinds of data a game reads beside the drawing, all hung on nodes:

- A **clip** is a closed shape on a node that clips some slots: those slots draw only inside
  it. In Vecto it is an object with Clip children whose content moves on its own (section 23.4).
- A **bounds** shape is a closed shape on a node that answers hit tests and is never drawn. In
  Vecto it is a closed path with the Guide role inside the character.
- An **attach point** is a node a game follows by name (a weapon, a particle emitter). In Vecto
  it is a Null inside the character (D12: with or without children, so a Group too); its node
  has the Null's name (the exporter refuses two Bones or Groups of one name).

Attachment kinds 3 to 5 (section 6.6) stay reserved: clips, bounds and points belong to nodes,
not to slots, so they get their own chunks.

### 23.1 Chunk `CLIP` (4 tables)

Table 0, shapes, 36 bytes. Every clip comes before every bounds shape.

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | str | id | not empty, unique among shapes |
| 4 | str | name | not empty, unique among the shapes of its kind |
| 8 | ref | node | the shape's points are in this node's carried frame (section 9) |
| 12 | u32 | kind | 0 `clip`, 1 `bounds` |
| 16 | u32 | fill_rule | 0 `non_zero`, 1 `even_odd` |
| 20 | u32 | first_contour | the previous shape's `first_contour + contour_count` (0 for the first) |
| 24 | u32 | contour_count | at least 1 |
| 28 | u32 | first_slot | into table 3; the previous shape's `first_slot + slot_count` |
| 32 | u32 | slot_count | a clip: at least 1; bounds: 0 |

Table 1, contours, 8 bytes: `first_point u32` (the previous contour's end, 0 for the first),
`point_count u32` (at least 3). A contour is closed: its last point joins its first.

Table 2, points, 8 bytes: `x f32`, `y f32`, finite.

Table 3, clipped slots, 4 bytes: `slot ref`. A clip's slots ascend; a slot is clipped by at
most one clip. A clip has at most 64 points over all its contours, so an engine can test
every edge per fragment.

The tables hold nothing that no record uses. `CLIP` needs feature 17 (section 5): in
`required_features` when it holds a clip, else in either set.

### 23.2 Chunk `PNTS` (1 table)

Table 0, attach points, 12 bytes: `id str` (not empty, unique), `name str` (not empty,
unique among attach points), `node ref` (not an external target). `PNTS` needs feature 18 in
either set.

### 23.3 Evaluation

All three read the final world transforms of a pose (section 9), after constraints; nothing
is sampled or keyed, and a pose computes nothing for them.

- A shape is placed by its node's **carried** frame `C` (so a Bone's stretch stretches it like
  the cutouts on that Bone). A character-space point `p` is inside a shape when `C⁻¹ p` is
  inside its contours under its fill rule: the winding number of the contours around the point
  is nonzero (`non_zero`) or odd (`even_odd`). A collapsed frame contains nothing. A point
  exactly on an edge may fall on either side.
- A **bounds hit test** of a point returns the first bounds shape, in table order, that
  contains it, or none. Bounds hits do not change drawn hits (section 19.5); a binding's full
  hit list appends one entry of kind `bounds` per bounds shape that contains the point, in
  table order, after the drawn entries.
- An **attach point's frame** is its node's **joint** frame (for a Null, its world frame).
- A **clip**: each fragment a clipped slot draws keeps the coverage of the clip shape at that
  point (`C⁻¹` of the fragment's character-space position, tested under the fill rule); an
  engine may antialias the edge across about one pixel. A clip does not draw by itself and
  clips nothing but its slots.

The reference binding draws a clipped slot with a shader that tests every edge of the clip
per fragment; it adds no draw calls and no render targets (a run of slots splits where the
clip changes). Queries made between level-of-detail update frames read the drawn pose
(section 19.6).

### 23.4 What the Vecto exporter writes

- **Bounds**: each closed path with the Guide role inside the character, flattened to within
  the export tolerance, in the frame of the Bone or node it hangs under. An open Guide path is
  not exported.
- **Clips**: an object with Clip children whose shape is a static vector path (not keyed) and
  whose content holds a Bone, a Group or a Drawing Layer (something that moves or changes on
  its own) becomes a node (the object's own frame), its own artwork a cutout on that node, and
  a clip of every slot inside it. A clip with nothing moving inside it is rendered into one
  cutout with the clip applied (Converted). A keyed clip shape, a keyed Clip children, a clip
  inside another clip or a mask with more than 64 points is Refused.
- **Attach points**: every Null inside the character (D12: with or without children, so every
  Group too; not the character root), by its name.

### 23.5 JSON form

Members, after `curve_follow` when present and before `skins`, each only when it holds a record:

- `clips`: one object per clip, in table order: `id`, `name`, `node` (id), `fill_rule`
  (`"non_zero"` or `"even_odd"`), `slots` ([slot id, …]), `contours` ([[x, y, x, y, …], …], one
  contour per line).
- `bounds`: one object per bounds shape: `id`, `name`, `node` (id), `fill_rule`, `contours`.
- `attach_points`: one object per line: `id`, `name`, `node` (id).

The shape table is the `clips` in order, then the `bounds` in order.

## 24. Draw Order (GAME-035)

Draw Order moves a part of the character in front of or behind other parts over time (a sword
that passes behind the body in the middle of a swing). In Vecto it is the keyable whole number
Draw Order of any part, Group or Bone inside a defined character (Attributes > General).

### 24.1 Chunk `DORD` (1 table, 20 bytes; optional)

One entry per node or slot that has a Draw Order: a non-zero rest value or a `draw_order`
track. The canonical writer emits the chunk last, after every other chunk (`SKNS` included), and
only when it holds an entry, so files without Draw Order keep their bytes. Feature bit 20 is required then.

| Offset | Type | Field | Rule |
|---|---|---|---|
| 0 | u32 | target_kind | 0 `node`, 1 `slot`; no two entries name the same target |
| 4 | ref | target | node or slot |
| 8 | u32 | first_slot | the block's first slot |
| 12 | u32 | slot_count | ≥ 1; a slot's block is the slot itself (`first_slot = target`, 1); a node's block is exactly the slots whose node is the target or lies below it, which are consecutive |
| 16 | i32 | offset | the rest value, −99 to 99 |

Entries apply in table order. They are ordered by `first_slot`, then by `slot_count` from the
largest: an object before the objects inside it, back to front. (The canonical writer lists
them in Vecto's hierarchy order, which satisfies this.)

Tracks: channel 22 `draw_order` on a node or a slot that has an entry (section 6.8), keys hold
whole numbers from −99 to 99 (no −0), step interpolation only.

### 24.2 The slot order of a pose

After sampling (section 8, or the mixer of section 12), every entry has a value: its track's
value, else its rest `offset`. Start from the slot table's order (rest draw order, back to
front). For each entry in table order with a non-zero value `d` (rounded to a whole number and
clamped to [−99, 99]):

1. Its block's slots leave the list, keeping their order among themselves.
2. Let `p` be the number of the remaining slots that were drawn before (behind) the block's
   first slot.
3. The block goes back in at place `clamp(p + d, 0, n − k)` of the remaining `n − k` slots
   (`k` the block's size): positive `d` moves it toward the front, negative toward the back.

The result is the order slots are drawn in. `vecto_runtime_solver`'s `part_draw_order`
computes it; Vecto's canvas uses the same function, so both draw the same order. A pose
allocates nothing, and the order is part of the pose's sleep key (GAME-061): a change of
order alone writes new output.

**In Front (section 16).** Draw Order orders slots against each other; In Front orders the
triangles inside one Live Mesh attachment. They combine without interaction: slots are drawn
in Draw Order, and each slot's mesh lists its triangles in its In Front order.

**Mixer.** `draw_order` is a step channel (section 12.2): a crossfade switches to the incoming
value at half weight; a track switches at weight 0.5; additive layers ignore it.

### 24.3 How Vecto counts parts

The exporter writes one slot per part, in Object Manager order: everything a Group or Bone holds
that draws (a path, a cutout, a Drawing Layer, a Group drawn as one image). Vecto's canvas
counts the same parts of the **outermost** defined character, through its Groups and Bones;
objects inside a part (the drawings of a Drawing Layer) have no Draw Order of their own. Parts
Vecto counts but the file leaves out (hidden at rest, turned off, left out of the export) move
the place a block lands in Vecto only; the export report compares both orders per Action key
and states it when they differ.

### 24.4 JSON form and conformance

JSON member `"draw_order"` (after `"controls"`, only with entries): `[{"node": id, "offset": n}
or {"slot": id, "offset": n}, ...]` in table order; the reader derives each block from the
hierarchy. Conformance: the optional reference pose member `"slot_order"` (last) lists every
slot as an index into `"slots"`, back to front, as Vecto drew the parts; the runtime's
`Instance::slot_order()` must equal it exactly on every tolerance.

## 25. Drawing keys inside an action (DRAWKEYS)

An action may switch which drawing a slot shows at a given time: the hand slot switches from
"open" to "fist" at frame 6 of "punch" (an attachment timeline in other 2D rigging tools). This
section adds no chunk, channel, target kind or feature bit: a drawing switch is a key of the
slot's `sequence_frame` track (channel 23, target kind `slot`, section 6.8), whose frames are
the slot's drawings (6.12). Feature bit 16 (`sequences`) is required, as for any
`sequence_frame` track, and the format stays version 0.1.

- **Semantics.** Step only: a key shows its frame (or nothing, −1) until the next key; no
  interpolation.
- **Mixer.** The step rule of 12.2 and 12.5: during a crossfade the incoming action's frame
  shows from crossfade weight 0.5 on; a track of weight below 0.5 keeps the frame under it;
  an action without the channel crossfades to the value under it; additive layers ignore it.
- **Skins.** A skin that lists the slot sets its frame over the sampled value (22.3), so the
  skin wins over the action's drawing keys; slots no applied skin lists show the keys.
- **Game code.** `set_attachment` wins over both until it is cleared (22.3).

**How Vecto writes it.** In Vecto the drawing switch is the Drawing Layer's keyable Show
drawing (`drawing.show`: a drawing, or Follow Timing) keyed inside an Action. The exporter
merges those keys with the Action's exposures into the layer's one `sequence_frame` track,
sampled at every whole Action frame as Vecto samples them: a key that picks a drawing gives
that drawing's frame; a Follow Timing key gives the Action's exposure at that frame, or the
setup frame when the Action has no exposures for the layer. Vecto also lets the active Skin
override Show drawing, so the skin rule above matches what Vecto shows. A key that picks a
drawing that is not one of the layer's drawings refuses the Action. Vecto's own crossfade of
overlapping clips switches step values from half weight, the mixer rule above.
