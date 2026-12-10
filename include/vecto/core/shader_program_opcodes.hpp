// Shader program opcodes, inputs and outputs (docs/features/shader-graph.md 6.3).
//
// The single source of truth for the numbers every interpreter uses. This file holds only
// `#define` lines so that tools/shader_graph/generate_materials.py can copy them into the
// GLSL interpreter; C++ includes it directly. Never reuse or renumber a value without
// regenerating every interpreter: programs are rebuilt on load, never saved.
//
// Instruction words (6.2): word 0 = op | dst << 8 | a << 16 | b << 24,
//                          word 1 = c | d << 8 | imm << 16.
// a..d are registers; imm is a pool row, a mode or an input, by opcode.

#pragma once

#define SG_PROGRAM_MAGIC 0x31504753u
#define SG_PROGRAM_VERSION 6u

#define SG_MAX_REGISTERS 16u
#define SG_MAX_INSTRUCTIONS 512u
#define SG_MAX_POOL_ROWS 256u
// Texture slots per graph (6.7); the Filament viewport binds the first SG_VIEWPORT_TEXTURES (D3).
#define SG_MAX_TEXTURES 16u
#define SG_VIEWPORT_TEXTURES 8u

// Data.
#define SG_OP_NOP 0u
#define SG_OP_LOAD 1u
#define SG_OP_MOVE 2u
#define SG_OP_SWIZZLE 3u
#define SG_OP_COMBINE 4u
#define SG_OP_INPUT 5u
// Arithmetic, per component.
#define SG_OP_ADD 6u
#define SG_OP_SUBTRACT 7u
#define SG_OP_MULTIPLY 8u
#define SG_OP_DIVIDE 9u
#define SG_OP_MULTIPLY_ADD 10u
#define SG_OP_NEGATE 11u
#define SG_OP_ABS 12u
#define SG_OP_MIN 13u
#define SG_OP_MAX 14u
#define SG_OP_FLOOR 15u
#define SG_OP_CEIL 16u
#define SG_OP_ROUND 17u
#define SG_OP_FRACT 18u
#define SG_OP_MODULO 19u
#define SG_OP_POWER 20u
#define SG_OP_SQRT 21u
#define SG_OP_EXP 22u
#define SG_OP_LOG 23u
#define SG_OP_SINE 24u
#define SG_OP_COSINE 25u
#define SG_OP_TANGENT 26u
#define SG_OP_ARCTANGENT2 27u
#define SG_OP_SIGN 28u
#define SG_OP_STEP 29u
#define SG_OP_SMOOTHSTEP 30u
#define SG_OP_CLAMP 31u
#define SG_OP_LERP 32u
#define SG_OP_COMPARE 33u
#define SG_OP_SELECT 34u
// Vector.
#define SG_OP_DOT 35u
#define SG_OP_CROSS 36u
#define SG_OP_LENGTH 37u
#define SG_OP_NORMALIZE 38u
#define SG_OP_DISTANCE 39u
#define SG_OP_REFLECT 40u
// Color.
#define SG_OP_LUMINANCE 41u
#define SG_OP_RGB_TO_HSV 42u
#define SG_OP_HSV_TO_RGB 43u
#define SG_OP_BLEND 44u
// Tables.
#define SG_OP_RAMP 45u
#define SG_OP_CURVE 46u
// Procedural.
#define SG_OP_NOISE 47u
#define SG_OP_HASH 48u
// Texture (8.2): sample slot (imm & 15) at coordinate a.xy; b.x scales the footprint of class
// (imm >> 4) & 3. Returns RGBA; a slot without a bound source reads opaque white.
#define SG_OP_TEXTURE 49u
// Procedural Noise (docs/features/shader-graph.md 5.4): the volume noise families at a.xyz
// (object units), Evolution b.x; the noise record starts at pool row imm
// (shader_noise_volume.hpp); count offsets the seed for a Vector2D/Vector3D output axis.
#define SG_OP_SCALAR_NOISE 50u
// Sample Field (5.6, 6.6): the Field program at word imm of the program's fields part, read at
// World point a.xyz; returns the Weight (0..1). Its Noise sources name a noise record by pool
// row in word op+31, with the record's Evolution in float 11 (shader_field_program.hpp).
#define SG_OP_FIELD 51u
// Reserved 2026-11-25 for the Blender-style Material node batch (one owner each; the owner
// replaces its line with the definition and documentation):
//   52 Brick Texture, 53 Flakes, 54 Bevel, 55 Texture Coordinate / Mapping / Camera Projection.
// Brick Texture (5.5, shader_brick.hpp): Cycles' svm_brick at a.xy (Vector x Scale) with
// Offset Frequency in a.w; b = (Mortar Size, Mortar Smooth, Bias, Brick Width),
// c = (Row Height, Offset, Squash, Squash Frequency). Returns (tint, mortar, 0, 0).
#define SG_OP_BRICK 52u
// Flakes (5.4, shader_flakes.hpp): car-paint platelets at a.xyz (the Vector input), a.w the
// shading footprint in the same units; b = (Size, Coverage, Orientation Randomness in degrees,
// unused); pool row imm = (Layers, Seed). Returns (tilt x, tilt y, Mask, Random): the unit
// tilted normal in the tangent frame (z = sqrt(1 - x^2 - y^2)). Only the GLSL twin prefilters.
#define SG_OP_FLAKES 53u
// Bevel (docs/features/shader-graph.md 5.4): a.xyz the Normal input (World), b.x the Radius
// (World, document units), c.xyz the shading normal (SG_INPUT_NORMAL), imm the probe Samples
// (2..16). Returns normalize(a + (bevelled - c)) as Cycles' svm_node_bevel does, where
// `bevelled` is the rounded-edge normal the host traces with probe rays against the shaded
// object (shader_bevel.hpp). A host without probe rays (Filament viewport, particles, the
// displacement segment, constant folding, the CPU reference without a scene) has
// bevelled = c: the Normal input, normalized.
#define SG_OP_BEVEL 54u
#define SG_OP_RESERVED_55 55u
#define SG_OP_COUNT 56u

// Footprint classes (8.2): the base coordinate a texture coordinate derives from.
#define SG_FOOTPRINT_UV0 0u
#define SG_FOOTPRINT_UV1 1u
#define SG_FOOTPRINT_POSITION 2u

// COMPARE modes (imm).
#define SG_COMPARE_LESS 0u
#define SG_COMPARE_LESS_EQUAL 1u
#define SG_COMPARE_GREATER 2u
#define SG_COMPARE_GREATER_EQUAL 3u
#define SG_COMPARE_EQUAL 4u
#define SG_COMPARE_NOT_EQUAL 5u

// BLEND modes (imm): result = mix(a, blend(a, b), c.x).
#define SG_BLEND_MIX 0u
#define SG_BLEND_ADD 1u
#define SG_BLEND_MULTIPLY 2u
#define SG_BLEND_SCREEN 3u
#define SG_BLEND_OVERLAY 4u
#define SG_BLEND_DARKEN 5u
#define SG_BLEND_LIGHTEN 6u
#define SG_BLEND_DIFFERENCE 7u
#define SG_BLEND_SUBTRACT 8u

// Built-in inputs (SG_OP_INPUT imm). Bit (1 << input) in a segment's inputs mask.
#define SG_INPUT_POSITION_WORLD 0u
#define SG_INPUT_POSITION_OBJECT 1u
#define SG_INPUT_NORMAL 2u
#define SG_INPUT_UV0 3u
#define SG_INPUT_UV1 4u
#define SG_INPUT_VIEW_DIRECTION 5u
#define SG_INPUT_FACING 6u
// Object Info (5.3): one value per shaded object, supplied by the renderer.
#define SG_INPUT_OBJECT_RANDOM 7u
#define SG_INPUT_OBJECT_POSITION 8u
// Texture nodes and Normal Map (5.5): the Object-space shading normal (Triplanar) and the World
// tangent with the bitangent sign in w.
#define SG_INPUT_NORMAL_OBJECT 9u
#define SG_INPUT_TANGENT 10u
// Bump (5.4, SG-007): the two offset points the Bump node evaluates its Height at. Each is the
// shading point moved by one shading footprint along a surface direction X or Y; the backend
// supplies the deltas (path tracer: the ray footprint along the triangle's dP/du and dP/dv
// directions; Filament: dFdx / dFdy of position and UV, in uniform control flow). Zero deltas
// make the Bump node return its Normal input unchanged.
//   *_WORLD:  World position delta (xyz, w 0, document units); Fields and Position read the
//             moved point.
//   *_OBJECT: the same delta in Object space (xyz, w 0).
//   *_UV:     UV0 delta in xy, UV1 delta in zw.
// Only Bump's offset copies of its Height read them: there every POSITION_WORLD,
// POSITION_OBJECT, UV0 and UV1 input becomes input + delta.
#define SG_INPUT_BUMP_DX_WORLD 11u
#define SG_INPUT_BUMP_DY_WORLD 12u
#define SG_INPUT_BUMP_DX_OBJECT 13u
#define SG_INPUT_BUMP_DY_OBJECT 14u
#define SG_INPUT_BUMP_DX_UV 15u
#define SG_INPUT_BUMP_DY_UV 16u
// Particle Info (5.3, SG-005): read only by programs compiled for particles (the particle
// segment and its opacity segment). Age and Life in seconds; Velocity in World (5.2, relative
// to the particle Field pass's stable origin, document pixels per second); ID the particle's
// identity as a number; Random 0..1, stable per particle. A surface program never reads them:
// on anything else Particle Info compiles to its stated defaults.
#define SG_INPUT_PARTICLE_AGE 17u
#define SG_INPUT_PARTICLE_LIFE 18u
#define SG_INPUT_PARTICLE_VELOCITY 19u
#define SG_INPUT_PARTICLE_ID 20u
#define SG_INPUT_PARTICLE_RANDOM 21u
// The particle's centre in World (SG-006): Object-particle copies shade hit points, so Particle Info
// Position reads this instead of the shaded point.
#define SG_INPUT_PARTICLE_POSITION 22u
// Texture Coordinate (5.3), in Vecto's spaces (5.2):
//   GENERATED: the Object position (of the undisplaced surface) normalized to the mesh's
//              local bounding box, 0..1 per document axis (X right, Y down, Z away); an axis
//              without extent reads 0.5. Flat particles read (0.5, 0.5, 0.5).
//   CAMERA:    the World point in the rendering camera's view space (the 3D Layer's camera),
//              document pixels: X right, Y down, Z forward (positive in front of the camera).
//   WINDOW:    that point projected through the camera's ideal (pinhole, undistorted) lens,
//              0..1 across the camera's frame: X right, Y down, Z 0. Points behind a
//              perspective camera project through it, as in Cycles.
// The three are derived per point from per-object and per-camera data (ShaderInputs). SG_OP_INPUT
// carries a count (d field) for them: 0 at the shading point, 1 and 2 at a Bump node's offset
// points X and Y, where the backend moves the point by SG_INPUT_BUMP_D*_OBJECT / _WORLD first
// (the inputs mask then names those offsets too). Camera and Window read zero where no camera
// renders the point (the Displacement segment).
#define SG_INPUT_GENERATED 23u
#define SG_INPUT_CAMERA 24u
#define SG_INPUT_WINDOW 25u
// Light Path / Ray Switch (5.3): the ray that reached the shaded point, Cycles semantics.
//   RAY_TYPE:   the SG_RAY_* bits of that ray as an exact integer in every component. A camera
//               ray (first hit, and its crossings of see-through surfaces) is CAMERA; a ray a
//               BSDF scattered is DIFFUSE, GLOSSY or GLOSSY | SINGULAR (a delta lobe), with
//               REFLECTION or TRANSMISSION; a ray scattered inside a volume is VOLUME_SCATTER; a
//               shadow (light visibility) ray crossing a surface is SHADOW alone.
//   RAY_DEPTH:  bounces so far: x total (volume events included), y diffuse, z glossy
//               reflection, w transmission (Cycles' Ray / Diffuse / Glossy / Transmission Depth).
//   RAY_LENGTH: x the distance from the ray's origin (its last bounce, see-through surface or
//               the camera) to the point in document units; y the see-through surfaces the
//               path (or the shadow ray) crossed so far (Transparent Depth); z, w zero.
// Rasterizers see camera rays only (RAY_TYPE CAMERA, RAY_DEPTH zero, RAY_LENGTH.x the distance
// from the camera).
#define SG_INPUT_RAY_TYPE 26u
#define SG_INPUT_RAY_DEPTH 27u
#define SG_INPUT_RAY_LENGTH 28u
#define SG_RAY_CAMERA 1u
#define SG_RAY_SHADOW 2u
#define SG_RAY_DIFFUSE 4u
#define SG_RAY_GLOSSY 8u
#define SG_RAY_SINGULAR 16u
#define SG_RAY_REFLECTION 32u
#define SG_RAY_TRANSMISSION 64u
#define SG_RAY_VOLUME_SCATTER 128u
// Clone Info (5.3): the shaded Cloner member's values, supplied per object by the renderer.
// SG_OP_INPUT's count (d field) names the channel; an object outside any Cloner reads the
// defaults (white, Opacity 1, no shifts, Value 1, Index 0, Count 1, Scale 1).
//   COLOR:    the Cloner/Effector color, linear, in xyz; Opacity in w.
//   SHIFT:    the Effectors' Hue (degrees), Saturation and Lightness shifts; Value in w.
//   IDENTITY: Index, Count (shown clones), Normalized Index (0..1 over them), Random (0..1).
//   POSITION, ROTATION, SCALE: the placement in the Cloner's space (document pixels,
//             degrees, factors) in xyz.
#define SG_INPUT_CLONE 29u
#define SG_CLONE_COLOR 0u
#define SG_CLONE_SHIFT 1u
#define SG_CLONE_IDENTITY 2u
#define SG_CLONE_POSITION 3u
#define SG_CLONE_ROTATION 4u
#define SG_CLONE_SCALE 5u
#define SG_CLONE_CHANNELS 6u
// Wireframe (5.3): the shaded triangle's edges at the point. SG_OP_INPUT's count (d field) names
// the channel: ALL measures to every triangle edge, POLYGON skips the edges the mesh marks as
// triangulation diagonals inside a polygon (solid::Mesh::hidden_edges). Each channel holds
//   x: distance to the nearest edge, World document units;
//   y: the same distance in pixels of the rendered image;
//   z: World document units per pixel at the point (0: unknown);
//   w: 1 where the point lies on a triangle with edge data, else 0 (every other value 0).
// Hosts without triangles (displacement, particles) read zero.
#define SG_INPUT_WIREFRAME 30u
#define SG_WIREFRAME_ALL 0u
#define SG_WIREFRAME_POLYGON 1u
#define SG_WIREFRAME_CHANNELS 2u
#define SG_INPUT_COUNT 31u
// Particle Info Random: the identity hash of the Random Field (field_program.glsl) with its own
// salt, so it is decorrelated from the look's variations and from Random Fields.
#define SG_PARTICLE_RANDOM_SALT 0x70696e66u

// Surface Output inputs; a segment's output map names one register per output.
#define SG_OUTPUT_BASE_COLOR 0u
#define SG_OUTPUT_METALLIC 1u
#define SG_OUTPUT_ROUGHNESS 2u
#define SG_OUTPUT_COAT 3u
#define SG_OUTPUT_TRANSMISSION 4u
#define SG_OUTPUT_SUBSURFACE 5u
#define SG_OUTPUT_IOR 6u
#define SG_OUTPUT_EMISSION 7u
#define SG_OUTPUT_OPACITY 8u
#define SG_OUTPUT_NORMAL 9u
#define SG_OUTPUT_OCCLUSION 10u
// Displacement (SG-007): written only by the displacement segment. The renderer moves the
// micro-vertex along its normal by (value - Midlevel) * Displacement Scale (SurfaceValues).
#define SG_OUTPUT_DISPLACEMENT 11u
// Coat Normal (World): the coat's own normal, written only when the socket is connected.
#define SG_OUTPUT_COAT_NORMAL 12u
#define SG_OUTPUT_COUNT 13u
#define SG_OUTPUT_NONE 255u

// Segments (6.1).
#define SG_SEGMENT_SURFACE 0u
#define SG_SEGMENT_OPACITY 1u
// Displacement alone (SG-007): run per micro-vertex of a diced mesh (and at two more points
// for the displaced normal). Written only when Displacement varies and Displacement Scale != 0.
#define SG_SEGMENT_DISPLACEMENT 2u
// Flat particles (SG-005, 5.8): Base Color, Emission and Opacity, once per particle. Written only
// by a program compiled for particles; its opacity segment then serves the particle shadow pass.
#define SG_SEGMENT_PARTICLE 3u
#define SG_SEGMENT_COUNT 4u

// Word layout of a program block: a fixed header, then one record per segment, then the
// instructions of every segment.
//   header:  magic, version, pool rows used, inputs mask (all segments), structure hash
//            (two words), values hash (two words), texture slots used, first word of the
//            fields part (the Field programs SG_OP_FIELD reads, after every instruction)
//   segment: first instruction word, instruction count, registers used, inputs mask, then
//            one register per Surface Output input (SG_OUTPUT_NONE when not written)
// RAMP and CURVE carry their stop / knot count in the d field.
#define SG_HEADER_WORDS 10u
#define SG_SEGMENT_WORDS (4u + SG_OUTPUT_COUNT)
#define SG_INSTRUCTION_WORDS 2u
