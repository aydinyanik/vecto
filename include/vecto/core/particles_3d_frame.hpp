#pragma once
#include "vecto/core/spatial.hpp"
#include "vecto/core/particles_3d.hpp"
#include "vecto/core/chunked_history.hpp"
#include "vecto/core/gaussian_splat_intent.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
struct ImageIntent;
struct ShaderProgram;  // shader_program.hpp; only its users include it (keeps this header light).
struct ImageOriginal;
enum class EnvironmentSource : std::uint8_t;
struct Particle3DCacheReplay;
struct ImagePixels;
struct EvaluatedScene;
// Birth-only transform program. Static matrices compose in double before upload;
// animated authored Euler channels retain winding and signed nonuniform scale.
struct Particle3DBirthOperation final {
  std::uint32_t kind{}; // 0 affine matrix, 1 translation, 2 Euler XYZ degrees, 3 scale.
  std::array<double,12> first{}, last{};
  friend bool operator==(const Particle3DBirthOperation&,const Particle3DBirthOperation&) = default;
};
struct Particle3DBirthSegment final {
  double start{},end{};
  std::vector<Particle3DBirthOperation> operations;
  friend bool operator==(const Particle3DBirthSegment&,const Particle3DBirthSegment&) = default;
};
struct Particle3DBirthMotion final {
  std::vector<Particle3DBirthSegment> segments;
  friend bool operator==(const Particle3DBirthMotion&,const Particle3DBirthMotion&) = default;
};
// Shape-mode birth table (4.2): an alias table over the emitter-local triangles (Fill)
// or segments (Stroke) of the emitter's nested shapes, in GPU word layout: count, kind
// (0 Fill, 1 Stroke), Fill centroid xyz, three spare words; then per entry acceptance
// probability, alias index, a.xyz, b.xyz and c.xyz (Stroke: the outward normal), one
// spare word. Runs share it while the sampled geometry is unchanged.
// A material texture Object-mode Inherit Color samples (4.2): its full-resolution pixels as
// sRGB-encoded 8-bit RGBA words (red in the low byte, straight alpha), row-major from the top.
// The renderer uploads each block once and keeps it while a table uses it.
struct Particle3DTexels final {
  std::uint64_t digest{}; // Identity of the decoded source image.
  std::uint32_t width{}, height{};
  std::vector<std::uint32_t> words;
};
// Decodes an encoded PNG/JPEG colour texture into texels: an imported glTF image's encoded sRGB
// values, or with `document_image` a document image by its input space and alpha (image_io
// enums). Installed by the particle renderer, which links the image decoders; nullptr on failure.
using Particle3DTextureDecoder=std::shared_ptr<Particle3DTexels>(*)(std::span<const std::uint8_t> encoded,
    bool document_image, unsigned input_space, unsigned alpha);
void set_particle_3d_texture_decoder(Particle3DTextureDecoder) noexcept;
[[nodiscard]] Particle3DTextureDecoder particle_3d_texture_decoder() noexcept;
struct Particle3DShapeSource final {
  std::uint64_t digest{}; // Identity of the geometry inputs it was built from.
  std::vector<std::uint32_t> words;
  // Textures the table samples, and the words (from the table start) that name one: the
  // renderer writes there the texture's first word in its texel buffer (binding 12).
  std::vector<std::shared_ptr<const Particle3DTexels>> textures;
  std::vector<std::array<std::uint32_t,2>> texture_words; // Table word, texture index.
  friend bool operator==(const Particle3DShapeSource& a,const Particle3DShapeSource& b) {
    return a.digest==b.digest && a.words==b.words;
  }
};
// Shape-mode tables (4.2) are kind 0 (Fill) or 1 (Stroke): count, kind, centroid xyz, 1 for an
// Object-mode 2D source (else 0), the colour section offset (0 without Inherit Color) and
// (Stroke) the total length; per entry acceptance probability, alias index, a, b, c (Stroke: a,
// b and the outward normal) and (Stroke) the entry's start along the total length. The colour section holds per entry the linear paint colour at a, b
// and c (Stroke: a, b and a spare pair), each as halves (red | green << 16, blue). A nested
// parametric 3D primitive adds its own mesh in place of its footprint outline: Fill its faces
// (wound outward), Stroke its sharp edges with their surface normal as c, and bit 16 of an
// entry's first blue word marks such an entry, whose outward side Form keeps.
inline constexpr std::size_t kParticleShapeHeaderWords=8, kParticleShapeEntryWords=12, kParticleShapeColorWords=6;
// Form point tables (7.4) share the Shape layout with kind 5: a, b and c of each entry are the
// point and two directions spanning its shape's plane (a mesh vertex: its tangent plane, flagged
// as above, with the outward normal as their cross product); every entry is equally likely, in path
// order (anchor points) or nested-shape order (centres), with its paint colour in the a slot.
// Image-mode tables (4.2) share the type with kind 2 in a source-local frame: count, kind,
// left, top, cell width and height, columns, weighted centroid xy, one spare word; then per
// cell acceptance probability, alias index, cell index (row * columns + column) and its
// linear colour as halves (red | green << 16, blue). Runs place the source's frame.
inline constexpr std::size_t kParticleImageHeaderWords=10, kParticleImageEntryWords=5, kParticleImageCells=1U<<19;
// Emit From Splats tables (gaussian-splats.md 8) are kind 4 and hold no entries: count (0), kind,
// the capture's splat count, crop mode (0 off, 1 keep inside, 2 keep outside), crop minimum
// and maximum xyz (object space), Min Opacity and the opacity and size multipliers as
// fractions, Max Splat Size in object units (0: off), 1 to linearise sRGB colour, and a spare
// word. particles.comp reads the splat records themselves (Particle3DFrame::splat_births);
// a run's k-th birth takes splat floor(k * count / requested).
inline constexpr std::size_t kParticleSplatHeaderWords=16;
// Object-mode tables (4.2) are kind 3, a glTF model at rest in its source-local frame: count,
// kind, emit (0 Surface, 1 Edges, 2 Vertices), part/vertex/skin offsets (words from the table
// start), palette and morph-weight counts the pose must hold, reference centroid xyz, part
// count, four spare words. Per entry acceptance probability, alias index, part, vertex
// indices (a triangle, an edge's two, or one vertex) and its reference measure (area or
// length; the kernel rejects by the posed measure). Per part vertex base and count, palette
// base, skin base (UINT32_MAX: rigid), morph delta offset, morph count, weight base, one
// spare. Per vertex the rest position and normal (source metres), per skinned vertex four
// 16-bit joints in two words and four weights, then per part each morph's position deltas.
// Emit 3 (Volume) uses header words 12-15 for the volume section offset, the fill (0 Random
// Exact, 1 Random Fast, 2 Grid), how many leading entries lie in cells whose centre is inside,
// and the reference pose offset; entries (equally likely, no alias) hold the part and binding
// vertex, then Grid: the point xyz in the reference pose; cells: the cell (x | y << 10 |
// z << 20), its first surface record and record count (0: wholly inside), two spare words.
// The section holds the cell grid origin xyz and cell size, the record/list/triangle offsets
// from the section start and a spare word; per record whether the cell centre is inside that
// surface, its first list index and count; the list of triangle indices; per triangle its
// three reference corners. The reference pose has the pose-word layout with equal ends; a
// sample is posed by its binding vertex's skin and morphs relative to that pose.
// With Inherit Color the spare part word is the offset of the part's colour block (0: none): the
// linear base colour factor as halves (red | green << 16, blue | alpha << 16), the base-colour
// texture's first texel word (UINT32_MAX: none; Particle3DTexels), its width and height, wrap S
// | wrap T << 16 (GL enums), 1 for linear filtering, the UV transform's two rows; then per
// vertex its UV and linear vertex colour as halves. A birth's colour is factor x vertex colour x
// the texel at its UV, interpolated over its triangle or edge (Volume: its binding vertex's).
inline constexpr std::size_t kParticleObjectHeaderWords=16, kParticleObjectEntryWords=7, kParticleObjectPartWords=8,
    kParticleObjectVertexWords=6, kParticleObjectSkinWords=6, kParticleObjectColorWords=13, kParticleObjectColorVertexWords=4;
// An Object run's pose words: palette count, weight count, start and end seconds, the palette
// at both ends (three rows of a source-to-local matrix each), then the morph weights at both.
inline constexpr std::size_t kParticleObjectPoseHeaderWords=4, kParticleObjectPaletteWords=12;
// Compact simulation inputs; particle positions and velocities stay on the GPU.
// Shape Particles (7.6): births of the previous step from the Source populations (one flag
// per population) that pass the step's spawn Condition, by the emitter's Emission: Rate per
// second (Start to End: inside [start, end] only), or Burst Count when a Source particle
// starts to pass and every Burst Interval of its age while it passes. `edge` is the bit of
// the particle's pass word that remembers the last test (state channel 18).
struct Particle3DEventBirth final {
  Particle3DEmission emission{Particle3DEmission::always};
  float rate{}, burst_count{}, burst_interval{}, start{}, end{};
  std::uint32_t condition{}; // One plus the index in the step's conditions, or zero (always).
  std::uint32_t edge{};
  bool inherit_color{};
  std::vector<std::uint32_t> sources;
  friend bool operator==(const Particle3DEventBirth&,const Particle3DEventBirth&) = default;
};
// Even births and branch fans (4.2) along a Line, an outline (Stroke), Object Edges or a
// Source particle's path (Shape Particles). Even spaces births `spacing` apart (emitter units;
// Shape Particles: document pixels of the parent's travel), each moved by up to `jitter` of
// it; `points` is the Even point count of a Line or outline. Each birth makes `branches`
// particles fanned around the line at `angle` from its direction, turned by `roll`
// (radians; variations are the most either way).
struct Particle3DBranching final {
  bool even{};
  std::uint32_t branches{1}, points{};
  float spacing{}, jitter{}, angle{}, angle_variation{}, roll{}, roll_variation{};
  friend bool operator==(const Particle3DBranching&,const Particle3DBranching&) = default;
};
// Inputs only some emitter modes use, behind one pointer: every run pays for its members
// and long histories sit close to the 64 MiB input limit.
struct Particle3DRunExtras final {
  std::shared_ptr<const Particle3DShapeSource> pose; // Object mode: the model's pose over the step.
  std::shared_ptr<const Particle3DEventBirth> events; // Shape Particles only; shared while unchanged.
  std::optional<Particle3DBranching> branching; // Even Distribution or 2 or more Branches.
};
struct Particle3DRun final {
  SpatialMatrix artboard_from_emitter;
  double start{}, interval{}, lifetime{}, speed{}; // A burst has zero interval.
  // Disc/Sphere radius and Line/Rectangle/Box extents in local document units; float, as the
  // birth kernel reads them.
  float radius{}, width{}, height{}, depth{};
  // Initial velocity: direction mode, cone half-angle (radians), identity-seeded variations
  // and the fraction of the birth point's motion (from `motion`) added at birth. Float,
  // as the birth kernel reads them; long histories keep the record compact.
  Particle3DDirection direction{Particle3DDirection::outward};
  float spread{}, speed_variation{}, lifetime_variation{}, inherit_velocity{};
  float rotation_variation{}; // Starting orientation: 0 front, 1 uniformly random.
  // Q32.64 births per canonical interval: whole, fractional high, fractional low.
  std::array<std::uint32_t,3> increment{};
  std::uint32_t emitter{}, seed{};
  Particle3DEmitterShape shape{Particle3DEmitterShape::sphere};
  Particle3DEmitFrom emit_from{Particle3DEmitFrom::fill};
  bool inherit_color{}; // Image and Object modes: births take their source colour (Shape Particles: `events`).
  std::shared_ptr<const Particle3DBirthMotion> motion;
  std::shared_ptr<const Particle3DShapeSource> source; // Shape, Image and Object modes only.
  std::shared_ptr<const Particle3DRunExtras> extras; // Null for most runs.
  std::uint32_t tick{}; // Requested full canonical interval; GPU admits slots.
  std::uint32_t group{}; // Index into the frame group UUID table; default population is zero.
  [[nodiscard]] const std::shared_ptr<const Particle3DShapeSource>& pose() const noexcept {
    static const std::shared_ptr<const Particle3DShapeSource> none;
    return extras?extras->pose:none;
  }
  [[nodiscard]] const std::shared_ptr<const Particle3DEventBirth>& events() const noexcept {
    static const std::shared_ptr<const Particle3DEventBirth> none;
    return extras?extras->events:none;
  }
  [[nodiscard]] const Particle3DBranching* branching() const noexcept {
    return extras && extras->branching?&*extras->branching:nullptr;
  }
};
struct Particle3DForce final {
  // Document-pixel units, implicit unit mass. Opcode uses ForceKind's values.
  std::array<float,4> vector{}, parameters{}, center{};
  std::array<float,3> radial{};
  std::uint32_t condition{}; // Enclosing test index; occupies the reserved fourth radial word.
  std::array<float,4> noise{};
  std::array<float,3> signal{};
  std::uint32_t noise_seed{}; // Integer identity: every bit pattern has reflexive equality.
  std::array<float,4> evolution{}, domain_x{}, domain_y{}, domain_z{};
  // Rotation and Scale X/Y of the noise's XY plane (scalar_noise_shape): x'=a x+c y, y'=b x+d y.
  std::array<float,4> shape{1,0,0,1};
  std::array<float,8> unused_words{};  // Keeps the GPU record layout (turbulence.glsl offsets).
  // Cellular output/metric/exponent/smoothing, box softness, sparse density/radius/softness,
  // ripple spacing/damping/phase, Gabor, Phasor, Scratches, Stone and Wave settings.
  std::array<float,28> family_settings{}, unused_family_words{};
  // Sampled spline knots: position, value, incoming XY, outgoing XY.
  // Empty means the shared identity profile; history equality includes all handles.
  std::vector<std::array<float,6>> remap;
  std::vector<float> group_weights; // Empty: unfiltered. Otherwise one selected target multiplier per group.
  friend bool operator==(const Particle3DForce&,const Particle3DForce&) = default;
};
// Collide operator (7.4) in stable-origin-relative artboard coordinates: the collider's
// pose at the step start and end and their inverses, so moving colliders push particles.
struct Particle3DCollider final {
  Particle3DColliderShape shape{Particle3DColliderShape::plane};
  Particle3DCollideSide side{Particle3DCollideSide::outside};
  Particle3DCollision response{Particle3DCollision::bounce};
  float bounce{}, friction{}, radius{};
  std::array<float,3> half_extent{}; // Box half sizes; y is a Capsule's axis half length.
  std::array<float,12> start_from_world{}, end_from_world{}, world_from_start{}, world_from_end{};
  std::uint32_t condition{}; // Its nearest Condition: one plus the index in `conditions`, or zero.
  std::vector<float> populations; // Empty: every population; else 1 for each one it affects.
  friend bool operator==(const Particle3DCollider&,const Particle3DCollider&) = default;
};
using Particle3DColliders = std::vector<Particle3DCollider>;
// Speed operator (7.4): Limit keeps the speed in [first, second], Set holds it at first,
// Scale multiplies it by first every second.
struct Particle3DSpeed final {
  Particle3DSpeedMode mode{Particle3DSpeedMode::limit};
  float first{}, second{};
  std::uint32_t condition{}; // Its nearest Condition: one plus the index in `conditions`, or zero.
  std::vector<float> populations; // Empty: every population; else 1 for each one it affects.
  friend bool operator==(const Particle3DSpeed&,const Particle3DSpeed&) = default;
};
// Kill operator (7.4): Age frees particles at least `first` seconds old, Speed those
// slower than `first` or faster than `second`, Region those inside or outside `region`
// (shape, side, size and the step's poses; its response and populations are unused), and
// Field those whose per-tick draw falls under Field value * `first` (deaths per second).
struct Particle3DKill final {
  Particle3DKillMode mode{Particle3DKillMode::age};
  float first{}, second{};
  Particle3DCollider region;
  std::uint32_t condition{}; // Its nearest Condition: one plus the index in `conditions`, or zero.
  std::vector<float> populations; // Empty: every population; else 1 for each one it affects.
  // Mode Field: one plus its index in the step's Field programs, its bit in the Condition lane
  // and the operator's salt for each particle's draw.
  std::uint32_t field_program{}, field_bit{}, seed{};
  friend bool operator==(const Particle3DKill&,const Particle3DKill&) = default;
};
// Spin and Align operators (7.4), applied in hierarchy order after the Kill operators.
// Spin turns by `rate` radians per second (identity-varied by `variation`) about `axis`
// (Spin X/Y/Z, simulation-frame direction) or a per-particle axis (Random); `seed`
// decorrelates Random axes and variations between Spin objects. Align turns particle
// axis `axis_index` towards the velocity, removing `strength` of the turn each second.
struct Particle3DTurn final {
  Particle3DRole role{Particle3DRole::spin};
  Particle3DSpinAxis spin_axis{Particle3DSpinAxis::random};
  Particle3DAlignAxis align_axis{Particle3DAlignAxis::x};
  float rate{}, variation{}, strength{};
  std::array<float,3> axis{};
  std::uint32_t seed{};
  std::uint32_t condition{}; // Its nearest Condition: one plus the index in `conditions`, or zero.
  std::vector<float> populations; // Empty: every population; else 1 for each one it affects.
  friend bool operator==(const Particle3DTurn&,const Particle3DTurn&) = default;
};
// Follow Path table (7.4): the Follow object's nested paths flattened into segments in its
// local frame, with a three-level box hierarchy for the closest-point search. GPU words:
// segment count, group size g, chunk count, top count, four spare words; then per top box
// and per chunk box min xyz, max xyz, first child, child count (a top's children are
// chunks, a chunk's are segments; at most g each); then per segment a xyz, b xyz, the
// smoothed tangents at a and b, flags (bit 0: a starts an open contour, bit 1: b ends one;
// bits 2 and 3: b or a joins the other end of a closed contour) and the segment at the
// contour's other end. Ticks share it while the geometry is unchanged.
struct Particle3DPath final {
  std::uint64_t digest{}; // Identity of the geometry inputs it was built from.
  std::vector<std::uint32_t> words;
  friend bool operator==(const Particle3DPath& a,const Particle3DPath& b) {return a.digest==b.digest && a.words==b.words;}
};
inline constexpr std::size_t kParticlePathHeaderWords=8, kParticlePathBoxWords=8, kParticlePathSegmentWords=14;
// Follow Path operator (7.4): steers particles in the path's moving frame towards `speed`
// along the path with a critically damped return into the tube of `radius`, removing
// `strength` of the difference each second, for particles within `range` (0: all). Poses map the step start
// into the Follow object's frame and its path points back at the step start and end.
struct Particle3DFollow final {
  Particle3DFollowEnd end{Particle3DFollowEnd::release};
  float speed{}, strength{}, radius{}, range{};
  std::array<float,12> start_from_world{}, world_from_start{}, world_from_end{};
  std::shared_ptr<const Particle3DPath> path;
  std::uint32_t condition{}; // Its nearest Condition: one plus the index in `conditions`, or zero.
  std::vector<float> populations; // Empty: every population; else 1 for each one it affects.
  friend bool operator==(const Particle3DFollow& a,const Particle3DFollow& b) {
    return a.condition==b.condition && a.end==b.end && a.speed==b.speed && a.strength==b.strength && a.radius==b.radius && a.range==b.range &&
        a.start_from_world==b.start_from_world && a.world_from_start==b.world_from_start && a.world_from_end==b.world_from_end &&
        a.populations==b.populations && (a.path==b.path || (a.path && b.path && *a.path==*b.path));
  }
};
// Repel and Flock operators (7.4): neighbours within `radius` of a particle, read from the
// step-start state. Repel pushes with `first` (negative pulls); Flock separates with `first`,
// aligns velocities removing `second` of the difference each second, and accelerates with
// `third` towards its mates' centre. Under Scope only the affected populations count as
// neighbours; All Particles counts every particle.
struct Particle3DNeighbour final {
  Particle3DRole role{Particle3DRole::repel};
  Particle3DNeighbourMode mode{Particle3DNeighbourMode::exact};
  Particle3DNeighbours neighbours{Particle3DNeighbours::scope};
  float radius{}, first{}, second{}, third{};
  std::uint32_t condition{}; // Its nearest Condition: one plus the index in `conditions`, or zero.
  std::vector<float> populations; // Empty: every population; else 1 for each one it affects.
  friend bool operator==(const Particle3DNeighbour&,const Particle3DNeighbour&) = default;
};
// Grid Flow operator (7.4): particles travel in straight segments in the Grid Flow object's
// frame and turn at the end of each one by the heading and pitch angles (radians), each with
// its own chance. A segment ends after `distance` artboard units or `time` seconds, varied by
// `variation`; `constrain` pulls directions onto whole angle steps from the object's axes; with
// `snap` turn points lie on a lattice of `cell` in the object's frame. Poses map the step start
// into the object's frame and back.
struct Particle3DGridFlow final {
  Particle3DGridChange change{Particle3DGridChange::distance};
  Particle3DGridPlane plane{Particle3DGridPlane::xy};
  Particle3DGridTurn turn{Particle3DGridTurn::both};
  bool snap{};
  float distance{}, time{}, variation{};
  float heading{}, heading_variation{}, heading_chance{};
  float pitch{}, pitch_variation{}, pitch_chance{};
  float constrain{}, cell{};
  std::uint32_t seed{};
  std::array<float,12> start_from_world{}, world_from_start{};
  std::uint32_t condition{}; // Its nearest Condition: one plus the index in `conditions`, or zero.
  std::vector<float> populations; // Empty: every population; else 1 for each one it affects.
  friend bool operator==(const Particle3DGridFlow&,const Particle3DGridFlow&) = default;
};
// The baked distance grid of one object's surface, in the object's own frame (7.4), shared
// by the operators that read surfaces and by the ticks while the shape is unchanged. Words:
// a header of kParticleSurfaceHeaderWords (points along x, y and z; the spacing between
// points; the first point's xyz; 1 when every piece is a closed surface; the low and high
// corner of the surface's bounds; two spare words), then one float per point, x fastest and
// z slowest: the distance to the nearest surface point, negative inside a closed surface.
// A deforming glTF model is a posable grid instead (particles_3d_surface_rig.hpp): header word
// 14 is the offset of its rig section, and the GPU bakes the distances at every step start from
// the step's Particle3DSurfacePose. Its `gap_words` GPU-only words (the distances and the bake's
// scratch) sit after the first `gap_at` words and are never uploaded.
struct Particle3DSurfaceGrid final {
  std::uint64_t digest{}; // Identity of the geometry inputs and resolution it was built from.
  std::vector<std::uint32_t> words;
  std::uint32_t gap_at{}, gap_words{};
  friend bool operator==(const Particle3DSurfaceGrid& a,const Particle3DSurfaceGrid& b) {
    return a.digest==b.digest && a.gap_at==b.gap_at && a.gap_words==b.gap_words && a.words==b.words;
  }
};
inline constexpr std::size_t kParticleSurfaceHeaderWords=16;
// One step of a posable grid (7.4): the grid header words 0-13 the step's distances are baked
// with (the lattice around the conservative bounds of the start pose), then the model's pose
// words for the step (particle_3d_object_pose). Shared between steps while the model holds still.
struct Particle3DSurfacePose final {
  std::vector<std::uint32_t> words;
  friend bool operator==(const Particle3DSurfacePose&,const Particle3DSurfacePose&) = default;
};
inline constexpr std::size_t kParticleSurfacePoseHeaderWords=14;
[[nodiscard]] inline bool particle_3d_same_pose(const std::shared_ptr<const Particle3DSurfacePose>& a,
    const std::shared_ptr<const Particle3DSurfacePose>& b) {
  return a==b || (a && b && *a==*b);
}
// The most points a distance grid holds: a finer request is baked with larger cells.
inline constexpr std::size_t kParticleSurfacePointLimit=std::size_t(1) << 23;
// One object an Avoid operator avoids during a step: its grid, the poses that map the step
// start and the step end into the object's frame and the object's frame back at the step
// start, and the length of one object unit in artboard units (the cube root of its volume
// scale; exact under rotation and uniform scale).
struct Particle3DAvoidSurface final {
  std::shared_ptr<const Particle3DSurfaceGrid> grid;
  std::shared_ptr<const Particle3DSurfacePose> pose; // A posable grid's step; nullptr for a baked grid.
  std::array<float,12> start_from_world{}, end_from_world{}, world_from_start{};
  float scale{1};
  friend bool operator==(const Particle3DAvoidSurface& a,const Particle3DAvoidSurface& b) {
    return a.scale==b.scale && a.start_from_world==b.start_from_world && a.end_from_world==b.end_from_world &&
        a.world_from_start==b.world_from_start && (a.grid==b.grid || (a.grid && b.grid && *a.grid==*b.grid)) &&
        particle_3d_same_pose(a.pose,b.pose);
  }
};
inline constexpr std::size_t kParticleAvoidSurfaceWords=38;
// Avoid operator (7.4): a particle looks `distance` artboard units ahead along its direction,
// varied per particle by `variation`, for Trail segments `thickness` thick (when `trails`) and
// for the `surfaces` with `margin` artboard units around them, and reacts before it would
// cross a Trail or enter a margin. Change Direction tries up to `tries` directions: a Grid
// Flow particle its operator's turns, any other particle steps of `turn_angle` (radians) to
// either side.
struct Particle3DAvoid final {
  Particle3DAvoidResponse response{Particle3DAvoidResponse::change_direction};
  Particle3DAvoidBlocked blocked{Particle3DAvoidBlocked::stop};
  bool own{true}, trails{true};
  float distance{}, variation{}, thickness{}, turn_angle{}, margin{};
  std::uint32_t tries{}, seed{};
  std::uint32_t condition{}; // Its nearest Condition: one plus the index in `conditions`, or zero.
  std::vector<float> populations; // Empty: every population; else 1 for each one it affects.
  std::vector<Particle3DAvoidSurface> surfaces; // The listed objects with a surface, in list order.
  friend bool operator==(const Particle3DAvoid&,const Particle3DAvoid&) = default;
};
// One surface a Follow Surface operator follows during a step: its grid, the poses that map
// the step start and the step end into the object's frame, the object's frame back at the
// step end (it carries particles with the surface), and the length of one object unit in
// artboard units.
struct Particle3DFollowedSurface final {
  std::shared_ptr<const Particle3DSurfaceGrid> grid;
  std::shared_ptr<const Particle3DSurfacePose> pose; // A posable grid's step; nullptr for a baked grid.
  std::array<float,12> start_from_world{}, end_from_world{}, world_from_end{};
  float scale{1};
  friend bool operator==(const Particle3DFollowedSurface& a,const Particle3DFollowedSurface& b) {
    return a.scale==b.scale && a.start_from_world==b.start_from_world && a.end_from_world==b.end_from_world &&
        a.world_from_end==b.world_from_end && (a.grid==b.grid || (a.grid && b.grid && *a.grid==*b.grid)) &&
        particle_3d_same_pose(a.pose,b.pose);
  }
};
inline constexpr std::size_t kParticleFollowedSurfaceWords=38;
// Follow Surface operator (7.4): a particle within `distance` artboard units of the nearest of
// its `surfaces` is turned along it, keeping its speed, and pulled to `offset` above it.
// `pull` and `friction` are shares per second; the variations vary pull and offset per
// particle from `seed`. With `movement` particles ride along with a moving surface. With
// `separate` the surface holds a particle with at most `adhesion` (artboard units per second
// squared, varied per particle by `adhesion_variation`), so particles can break away.
struct Particle3DSurfaceFollow final {
  bool movement{true}, separate{};
  float distance{}, pull{}, pull_variation{}, offset{}, offset_variation{}, friction{};
  float adhesion{}, adhesion_variation{};
  std::uint32_t seed{};
  std::uint32_t condition{}; // Its nearest Condition: one plus the index in `conditions`, or zero.
  std::vector<float> populations; // Empty: every population; else 1 for each one it affects.
  std::vector<Particle3DFollowedSurface> surfaces; // The listed objects with a surface, in list order.
  friend bool operator==(const Particle3DSurfaceFollow&,const Particle3DSurfaceFollow&) = default;
};
// One target of a Form during a step: a Shape table (kind 0 Fill, 1 Stroke or 5 points, in the
// Form's or a 2D object's frame; kind 3 a Solid's or glTF model's mesh, posed by `pose`), the poses
// mapping its frame to the simulation's world at the step start and end, its share of the
// particles (`weight`: area or length in document pixels, or `entries` for the counting
// Operations) and its table entries.
struct Particle3DFormedTarget final {
  std::shared_ptr<const Particle3DShapeSource> table, pose;
  std::array<float,12> world_from_start{}, world_from_end{};
  float weight{};
  std::uint32_t entries{};
  friend bool operator==(const Particle3DFormedTarget& a,const Particle3DFormedTarget& b) {
    const auto same=[](const auto& x,const auto& y){return x==y || (x && y && *x==*y);};
    return a.weight==b.weight && a.entries==b.entries && a.world_from_start==b.world_from_start &&
        a.world_from_end==b.world_from_end && same(a.table,b.table) && same(a.pose,b.pose);
  }
};
inline constexpr std::size_t kParticleFormTargetWords=30;
// Form operator (7.4): particles in scope steer to destinations on its `targets` (the nested
// shapes, then the listed objects with a table) chosen by `operation`, with paint and material
// colours, and arrive within `tolerance` artboard units. `index` is the Form's place among the
// system's Forms (its owner number and released bit). Time Approach reaches the destination
// `time` seconds after the capture, varied by `time_variation`; Particle Speed travels at the
// capture speed (at least `min_speed`), slowing inside `brake_distance` with `braking`.
// `strength` is a share per second; `offset` and its variation move destinations along the
// target's normal; `color` is Color Amount. With `align` particles turn onto the target's normal
// inside `align_distance`, by `align_strength`.
struct Particle3DForm final {
  Particle3DFormOperation operation{Particle3DFormOperation::surface};
  Particle3DFormDistribution distribution{Particle3DFormDistribution::even};
  Particle3DFormApproach approach{Particle3DFormApproach::time};
  Particle3DFormArrival arrival{Particle3DFormArrival::hold};
  bool braking{true}, align{};
  float time{}, time_variation{}, min_speed{}, brake_distance{}, strength{}, tolerance{}, offset{}, offset_variation{}, color{};
  float align_distance{}, align_strength{};
  std::uint32_t seed{}, index{};
  std::vector<Particle3DFormedTarget> targets;
  std::uint32_t condition{}; // Its nearest Condition: one plus the index in `conditions`, or zero.
  std::vector<float> populations; // Empty: every population; else 1 for each one it affects.
  friend bool operator==(const Particle3DForm&,const Particle3DForm&) = default;
};
// Condition (particles-3d.md 4.3): one test of each particle's step-start state. Age in
// seconds, Life as a share of the lifespan, Speed in artboard pixels per second; Position and
// Velocity in the Condition's frame at the step start (`start_from_world`, its linear part
// for Velocity). `chain` lists the enclosing Conditions outermost first, ending with this
// one; each combines with the result of those before it.
struct Particle3DCondition final {
  Particle3DConditionProperty property{Particle3DConditionProperty::always};
  Particle3DExtract extract{Particle3DExtract::y};
  Particle3DComparison comparison{Particle3DComparison::greater};
  Particle3DCombine combine{Particle3DCombine::and_};
  bool bypass{};
  float value{}, value_2{}, tolerance{}, chance{1};
  std::uint32_t seed{};
  std::array<float,12> start_from_world{};
  std::vector<std::uint32_t> chain; // Indices into the step's conditions.
  // Field property: one plus its index in the step's Field programs, and its bit in the Condition lane.
  std::uint32_t field_program{}, field_bit{};
  friend bool operator==(const Particle3DCondition&,const Particle3DCondition&) = default;
};
// Change Group (4.3): each population's destination population, or UINT32_MAX outside the
// operator's scope. Applied after the Kill operators, in hierarchy order.
struct Particle3DChange final {
  std::vector<std::uint32_t> targets;
  std::uint32_t condition{}; // Its nearest Condition: one plus the index in `conditions`, or zero.
  friend bool operator==(const Particle3DChange&,const Particle3DChange&) = default;
};
// A compiled Field stack (7.5), shared between ticks while its words do not change.
struct Particle3DFieldProgram final {
  std::shared_ptr<const std::vector<std::uint32_t>> words;
  // Path Fields: the program word that holds each table's offset in the simulation table.
  std::vector<std::pair<std::uint32_t,std::shared_ptr<const Particle3DPath>>> paths;
  friend bool operator==(const Particle3DFieldProgram& a,const Particle3DFieldProgram& b) {
    return (a.words==b.words || (a.words && b.words && *a.words==*b.words)) && a.paths==b.paths;
  }
};
inline constexpr std::size_t kParticleFieldConditionLimit=32; // Bits in one Condition lane.
// A step's Field stacks, Grid Flow, Avoid, Follow Surface and Form operators. Null without any, so systems without them
// pay one pointer per step: long histories sit close to the 64 MiB input limit.
class Particle3DStepFields final {
 public:
  struct Data final {
    std::vector<Particle3DFieldProgram> programs;
    // One per Force of the tick (one plus the index in `programs`), or empty when no Force has one.
    std::vector<std::uint32_t> force_programs;
    // Grid Flow operators of the step, in hierarchy order.
    std::vector<Particle3DGridFlow> grid_flows;
    // Avoid operators of the step, in hierarchy order.
    std::vector<Particle3DAvoid> avoids;
    // Follow Surface operators of the step, in hierarchy order.
    std::vector<Particle3DSurfaceFollow> surface_follows;
    // Form operators of the step, in hierarchy order.
    std::vector<Particle3DForm> forms;
    friend bool operator==(const Data&,const Data&) = default;
  };
  [[nodiscard]] const std::vector<Particle3DGridFlow>& grid_flows() const noexcept {return read().grid_flows;}
  [[nodiscard]] const std::vector<Particle3DAvoid>& avoids() const noexcept {return read().avoids;}
  [[nodiscard]] const std::vector<Particle3DSurfaceFollow>& surface_follows() const noexcept {return read().surface_follows;}
  [[nodiscard]] const std::vector<Particle3DForm>& forms() const noexcept {return read().forms;}
  [[nodiscard]] const std::vector<Particle3DFieldProgram>& programs() const noexcept {return read().programs;}
  [[nodiscard]] const std::vector<std::uint32_t>& force_programs() const noexcept {return read().force_programs;}
  [[nodiscard]] Data& edit() {
    if(!data_)data_=std::make_shared<Data>();
    return *data_;
  }
  friend bool operator==(const Particle3DStepFields& a,const Particle3DStepFields& b) {
    return a.read()==b.read();
  }
 private:
  [[nodiscard]] const Data& read() const noexcept {
    static const Data empty;
    return data_?*data_:empty;
  }
  std::shared_ptr<Data> data_;
};
struct Particle3DCoordinateFrame final {
  SpatialMatrix world_from_local, local_from_world; // Stable-origin-relative artboard coordinates.
  // Collide, Speed, Kill, Spin, Align, Follow Path, Repel and Flock operators of the step, in hierarchy order. They share this per-step
  // record so long histories keep one compact tick header (see the 64 MiB input limit).
  Particle3DColliders colliders;
  std::vector<Particle3DSpeed> speeds;
  std::vector<Particle3DKill> kills;
  std::vector<Particle3DTurn> turns;
  std::vector<Particle3DFollow> follows; // Applied after the forces, before the Speed operators.
  std::vector<Particle3DNeighbour> neighbours; // Accelerations added to the forces'.
  std::vector<Particle3DChange> changes;
  std::vector<Particle3DCondition> conditions;
  Particle3DStepFields fields;
  friend bool operator==(const Particle3DCoordinateFrame&,const Particle3DCoordinateFrame&) = default;
};
struct Particle3DForceTick final {
  double start{}, end{}; // Canonical interval, never shortened for an output sample.
  Particle3DSpace space{Particle3DSpace::world};
  std::uint32_t maximum{UINT32_MAX}; // Admission ceiling, not a kill count when it shrinks.
  std::shared_ptr<const Particle3DCoordinateFrame> coordinates; // Reuse unchanged sampled frames and colliders.
  std::vector<Particle3DForce> forces;
  friend bool operator==(const Particle3DForceTick& a,const Particle3DForceTick& b) {
    return a.start==b.start && a.end==b.end && a.space==b.space && a.maximum==b.maximum && a.forces==b.forces &&
        (a.coordinates==b.coordinates || (a.coordinates && b.coordinates && *a.coordinates==*b.coordinates));
  }
};
inline constexpr std::size_t kParticleLookLifeSamples=256;
// Sprite artwork (8.3): one evaluated scene per frame (a direct child of the Sprite object,
// top row first), drawn in artboard coordinates. `bounds` is the square, centred on the
// union of the frames' visual bounds, that a particle's Size spans.
struct Particle3DSprite final {
  std::vector<std::shared_ptr<const EvaluatedScene>> frames;
  Rect bounds;
  std::uint64_t serial{}; // Unique per capture: presentation fingerprints identify the artwork by it.
};
// One Sprite object of an appearance owner: its artwork and frame timing, stepping one
// artwork frame per document frame (`rate`: the document frame rate).
struct Particle3DLookSprite final {
  std::shared_ptr<const Particle3DSprite> sprite{};
  Particle3DSpriteTiming timing{Particle3DSpriteTiming::loop};
  double rate{24};
  friend bool operator==(const Particle3DLookSprite&,const Particle3DLookSprite&) = default;
};
struct Particle3DObject;
struct Particle3DLifeSample final {
  float size{1}, opacity{1};
  std::array<float,4> color{1,1,1,1}; // linear, unpremultiplied RGBA multiplier.
  friend bool operator==(const Particle3DLifeSample&,const Particle3DLifeSample&) = default;
};
// The Material an appearance owner resolves (shader-graph.md 4.3, 5.8; SG-005). It replaces the
// look's Color, Color over Life, Hue Variation and Opacity settings (D8): Base Color is the
// particle's color, lit as the look color is; Emission is added after lighting; Opacity is the
// particle's opacity. The constants hold the outputs the graph does not vary per particle (linear
// sRGB, Emission times its Strength); `program`, when set, computes the varying ones once per
// particle in its particle segment, and its opacity segment in the shadow pass.
struct Particle3DLookMaterial final {
  Uuid material, tag;
  std::array<float,3> base_color{1,1,1};
  std::array<float,3> emission{};
  float opacity{1};
  bool unlit{};
  // Resolved from a nested 3D object of an Object look, not from the appearance owner: only the
  // flat stand-ins (Filament preview, 2.5D canvas) take it; path-traced copies shade with their
  // own Material and keep the look's color and opacity.
  bool from_object{};
  // Shared by the compile cache: an unchanged graph keeps its program, so pointers compare.
  std::shared_ptr<const ShaderProgram> program;
  friend bool operator==(const Particle3DLookMaterial&,const Particle3DLookMaterial&) = default;
};
struct Particle3DLook final {
  double size{4}, intensity{1}, opacity{1};
  Particle3DShape shape{Particle3DShape::glow};
  Color color{255,255,255,255};
  Particle3DBlend blend{Particle3DBlend::add};
  std::array<Particle3DLifeSample,kParticleLookLifeSamples> life{};
  bool visibility{};
  std::array<double,4> visibility_depths{0,100,10000,20000}; // Camera forward depth, document pixels.
  bool motion_blur{};
  double size_variation{}; // Identity-seeded Size multiplier range, fraction of Size.
  double opacity_variation{}; // Identity-seeded Opacity reduction range, fraction of Opacity.
  double hue_variation{}; // Identity-seeded Oklab hue rotation range, fraction of half a turn.
  // Streak: seconds of travel behind the particle, capped at a length in artboard pixels.
  double streak_length{.25}, streak_max_length{100};
  // Sprite and Oriented Sprite: the appearance owner's Sprite objects, top row first (none:
  // they draw a plain square), and how each particle picks one of them.
  std::vector<Particle3DLookSprite> sprites{};
  Particle3DSpritePick sprite_pick{Particle3DSpritePick::iterate};
  std::uint32_t sprite_seed{1};
  // Object (8.7): the appearance owner's nested 3D objects, top row first; Pick and Seed above
  // choose one per particle. Only the path tracer draws them (particles_3d_object.hpp).
  std::vector<std::shared_ptr<const Particle3DObject>> objects{};
  // Lighting (particles-3d.md 8.6): the share of lit color, how round camera-facing
  // particles shade (1: spheres, 0: flat discs) and the light passing through from behind.
  double light_response{}, roundness{1}, translucency{};
  // Shadows (8.6, P3D-006 B): whether Normal-blended particles cast into the 3D Layer's grid
  // (scaled by Shadow Density) and whether lit particles read it.
  bool cast_shadows{true}, receive_shadows{true};
  double shadow_density{1};
  // The resolved Material, when the appearance owner (or a parent) carries an enabled Material tag.
  std::optional<Particle3DLookMaterial> material{};
  friend bool operator==(const Particle3DLook&,const Particle3DLook&) = default;
};
// True when `look` draws Object particles the path tracer can render: the Object Type with at
// least one nested 3D object (8.7).
[[nodiscard]] inline bool particle_3d_object_look(const Particle3DLook& look) noexcept {
  return look.shape==Particle3DShape::object && !look.objects.empty();
}
// Trail object (P3D-004). Each member particle records its position once `interval`
// seconds passed since its last record, in a ring of `ring` positions per slot, and keeps
// its slot `length` seconds after death while the trail shrinks. Recording samples Length
// and Points at each canonical tick start; one entry stands for every tick when neither is
// animated. Recording is part of the state layout and history; the rest is render-only.
struct Particle3DTrailTick final {
  float length{}, interval{};
  std::uint32_t points{};
  friend bool operator==(const Particle3DTrailTick&,const Particle3DTrailTick&) = default;
};
inline constexpr std::size_t kParticleTrailSamples=64;
// Shaping along the trail from the particle (0) to the tail (1): width and opacity
// multipliers and the linear, unpremultiplied gradient colour.
struct Particle3DTrailSample final {
  float width{1}, opacity{1};
  std::array<float,4> color{1,1,1,1};
  friend bool operator==(const Particle3DTrailSample&,const Particle3DTrailSample&) = default;
};
struct Particle3DTrail final {
  Uuid id;
  std::uint32_t ring{}; // Positions per slot: the most Points of any recorded tick.
  std::vector<float> populations; // Empty: every population; else 1 for each member population.
  std::vector<Particle3DTrailTick> ticks;
  [[nodiscard]] const Particle3DTrailTick& at(std::size_t tick) const {return ticks[std::min(tick,ticks.size()-1)];}
  // Current frame: the drawn Length (seconds) and newest Points, then the look.
  double length{}, width{}, opacity{}, intensity{};
  std::uint32_t points{};
  Particle3DBlend blend{Particle3DBlend::add};
  Particle3DTrailColor color{Particle3DTrailColor::particle};
  std::array<Particle3DTrailSample,kParticleTrailSamples> along{};
  friend bool operator==(const Particle3DTrail&,const Particle3DTrail&) = default;
};
// Connect object (particles-3d.md 8.9): render-only lines between particles of its scope
// that pick each other among their nearest `maximum` neighbours between `min_distance` and
// `distance` (document pixels), found on the GPU from the drawn positions each frame.
struct Particle3DConnect final {
  Uuid id;
  std::vector<float> populations; // Empty: every population; else 1 for each member population.
  double distance{}, min_distance{}, width{}, opacity{}, intensity{}, fade_start{};
  std::uint32_t maximum{};
  bool fade{};
  Particle3DBlend blend{Particle3DBlend::add};
  Particle3DConnectColor color_mode{Particle3DConnectColor::particle};
  std::array<float,4> color{1,1,1,1}; // Linear, unpremultiplied: the Custom Color.
  friend bool operator==(const Particle3DConnect&,const Particle3DConnect&) = default;
};
// Kaleidoscope object (particles-3d.md 8.10): render-only symmetry copies of the bodies, Trails
// and Connect lines of its scope. `output_from_object` places its planes and axis in output
// space; enabled Kaleidoscopes stack in hierarchy order, each copying the result above it.
struct Particle3DKaleidoscope final {
  Uuid id;
  std::vector<float> populations; // Empty: every population; else 1 for each member population.
  SpatialMatrix output_from_object;
  std::array<Particle3DKaleidoscopeMirror,3> mirror{};
  Particle3DKaleidoscopeRadial radial{Particle3DKaleidoscopeRadial::off};
  Particle3DKaleidoscopeAxis axis{Particle3DKaleidoscopeAxis::z};
  std::uint32_t sectors{2};
  bool alternate{};
  friend bool operator==(const Particle3DKaleidoscope&,const Particle3DKaleidoscope&) = default;
};
struct GaussianSplatSource;
// A Gaussian Splat capture drawn through the tiled particle renderer (gaussian-splats.md
// 5). It rides on a Particle3DFrame so 3D Layer composition, camera, depth of field and
// the GLTF-P-A depth merge are shared; nothing is simulated.
// Field programs (section 8, GS-003) are compiled for field.comp, one per target in
// kGaussianSplatFieldTargets order; a target without usable layers has null words.
inline constexpr std::array<std::string_view,3> kGaussianSplatFieldTargets{"splat.opacity", "splat.size", "splat.offset"};
struct GaussianSplatFrame final {
  std::shared_ptr<const GaussianSplatSource> source;
  GaussianSplatIntent settings;  // Current-frame (sampled) values.
  std::array<Particle3DFieldProgram,3> fields;
};
// A light of the 3D Layer a frame's body sits in (the light binding of gaussian-splats.md
// section 6, shared with lit particles in P3D-006): an Area Light's sampled settings and its
// world placement. The rectangle is centred on the local origin in local XY and emits along
// local +Z (area_light_intent.hpp); lengths are document units, 100 per metre in the layer.
struct Layer3DFrameLight final {
  Uuid owner;
  SpatialMatrix world_from_local;
  double width{}, height{};
  double spread{180};           // Full emission cone in degrees; zero is collimated.
  std::array<double, 3> flux{};  // Power x colour alpha x the colour in linear Rec.709, watts.
  friend bool operator==(const Layer3DFrameLight&, const Layer3DFrameLight&) = default;
};
// The enabled, visible Area Lights of the 3D Layer enclosing `member` (its nearest 3D Layer
// ancestor), in document order; empty outside a 3D Layer.
[[nodiscard]] std::vector<Layer3DFrameLight> layer_3d_frame_lights(const Document&, const Uuid& member);
// The environment light of that 3D Layer as the path tracer reads it: a bundled preset or an
// Image's file, its radiance gain (2^Exposure) and its rotation about the page's up axis.
struct Layer3DFrameEnvironment final {
  EnvironmentSource kind{};
  std::shared_ptr<const ImageOriginal> image; // An Image source's file; null for a preset.
  std::string image_name;                     // Labels decode errors.
  double gain{1}, rotation{};                 // Rotation in radians.
  friend bool operator==(const Layer3DFrameEnvironment&, const Layer3DFrameEnvironment&) = default;
};
// Nullopt outside a 3D Layer, for environment None and for an Image source without a file.
[[nodiscard]] std::optional<Layer3DFrameEnvironment> layer_3d_frame_environment(const Document&, const Uuid& member);
// The columns per side of the shadow grids of the 3D Layer enclosing `member` (its Shadow
// Quality); 0 outside a 3D Layer.
[[nodiscard]] std::uint32_t layer_3d_frame_shadow_columns(const Document&, const Uuid& member);
// The 3D Layer enclosing `member` (its nearest 3D Layer ancestor, itself included).
[[nodiscard]] std::optional<Uuid> layer_3d_enclosing(const Document&, const Uuid& member);
// A Shadow Catcher of that 3D Layer as Gaussian Splat shadows reach it (gaussian-splats.md 7):
// its rectangle, centred on the local origin in local XY, and its Opacity.
struct Layer3DFrameCatcher final {
  Uuid owner;
  SpatialMatrix world_from_local;
  double width{}, height{}, opacity{1};
  friend bool operator==(const Layer3DFrameCatcher&, const Layer3DFrameCatcher&) = default;
};
// The active Shadow Catchers of the 3D Layer enclosing `member`, in document order.
[[nodiscard]] std::vector<Layer3DFrameCatcher> layer_3d_frame_catchers(const Document&, const Uuid& member);
// Every Area Light and Shadow Catcher inside that 3D Layer, active or not: what a lit body
// depends on.
[[nodiscard]] std::vector<Uuid> layer_3d_light_owners(const Document&, const Uuid& member);
// A Gaussian Splat capture casting into its 3D Layer's shadow grid (gaussian-splats.md 7,
// GS-007): its sampled payload and placement, as its own frame carries them.
struct GaussianSplatCaster final {
  Uuid owner;
  std::shared_ptr<const GaussianSplatFrame> splats;
  SpatialMatrix output_from_local;  // Object space to world.
  SpatialPoint origin;              // Its frame's origin: the placement's translation.
};
// The active, lit Gaussian Splat captures of the 3D Layer enclosing `member` with Cast Shadows
// on, in document order: the casters of the layer's one shadow grid.
[[nodiscard]] std::vector<Uuid> layer_3d_splat_casters(const Document&, const Uuid& member);
// Every other Gaussian Splat capture inside that 3D Layer, casting or not: what a lit capture's
// shadows depend on.
[[nodiscard]] std::vector<Uuid> layer_3d_splat_owners(const Document&, const Uuid& member);

struct Particle3DFrame final {
  Uuid owner, artboard;
  AffineTransform board_to_world;
  CameraView camera;
  double seconds{};
  double simulation_start{}; // Timeline start minus current sampled pre-roll.
  double size{4}, intensity{1};
  std::vector<Particle3DLook> looks; // Current-frame group appearances, excluded from simulation history.
  SpatialPoint origin;
  // Output transforms for state in either frame, including a partial-step mode switch.
  SpatialMatrix output_from_world, output_from_local;
  // Interactive motion blur (particles-3d.md 8.5): exposure in seconds centred on
  // `seconds`; zero unless a Look enables Motion Blur and the shutter is open.
  // Index 0 is shutter open, 1 is close; both are valid only when shutter > 0.
  double shutter{};
  double shutter_offset{}; // Seconds from `seconds` to the exposure centre (Shutter Phase).
  std::array<CameraView,2> shutter_cameras{};
  std::array<SpatialMatrix,2> shutter_output_from_world{}, shutter_output_from_local{};
  // Final-quality lens/shutter samples (8.4/8.5); zero keeps the analytic approximations.
  std::uint32_t output_samples{};
  // Fade toward a 3D Layer surface behind each particle, as a fraction of its radius (0: hard).
  double soft_intersection{};
  // Depth Fog (8.6): amount zero is off. Render-only, sampled for the current frame.
  Color fog_color{};
  double fog_near{}, fog_far{}, fog_amount{};
  std::uint32_t capacity{};
  std::uint32_t completed_ticks{};
  // The simulation history the ticks come from: frames of one history read equal inputs,
  // so equal ticks follow from equal `history` and `completed_ticks`.
  std::uint64_t history{};
  // Particles carry an orientation channel (7.1): the system has a Spin or Align operator,
  // or an emitter varies the starting rotation. Part of the state layout and history.
  bool oriented{};
  // Particles carry event marks and inherited color (7.6): an emitter can birth from events
  // (Shape Particles, or any Shape key). Part of the state layout and history.
  bool events{};
  // Particles carry Grid Flow segment state (7.1): the system has a Grid Flow operator. Part of
  // the state layout and history.
  bool grid_flow{};
  // Particles carry Avoid state (7.1): the system has an Avoid operator. Part of the state
  // layout and history.
  bool avoid{};
  // Particles carry Form state (7.1): the system has a Form operator. Part of the state layout
  // and history.
  bool form{};
  // Particles carry the distance they travelled (7.6): an emitter is or is keyed to Even Shape
  // Particles. Part of the state layout and history.
  bool travel{};
  // Emit From Splats (gaussian-splats.md 8): the capture whose static records the births read
  // (one per system). Its particles also carry events and orientation, plus state channels
  // 19-20 with their inherited log scales and opacity. Part of the state layout and history.
  std::shared_ptr<const GaussianSplatSource> splat_births;
  std::vector<Particle3DTrail> trails; // Enabled Trail objects in hierarchy order.
  std::vector<Particle3DConnect> connects; // Enabled Connect objects in hierarchy order.
  std::vector<Particle3DKaleidoscope> kaleidoscopes; // Enabled Kaleidoscopes in hierarchy order.
  // Each population's group: the system at zero (unused), then one population per emitter
  // (its nearest group), then the (emitter, group) pairs Change Group operators reach.
  std::vector<Uuid> groups;
  std::vector<Uuid> emitters; // Stable hierarchy order, including disabled emitters.
  // Histories from one input prefix share it: frames append only their own ticks.
  ChunkedHistory<Particle3DRun> runs;
  ChunkedHistory<Particle3DForceTick> force_ticks;
  // Set for a Gaussian Splat capture instead of a simulated system: `owner` is the
  // splat image and `output_from_local` maps object space to world.
  std::shared_ptr<const GaussianSplatFrame> splats;
  // The enclosing 3D Layer's lights, gathered only when a body is lit (a Gaussian Splat with
  // Light Response above 0, section 6); empty otherwise.
  std::vector<Layer3DFrameLight> lights;
  // Its environment light, gathered with the lights (lit bodies only).
  std::optional<Layer3DFrameEnvironment> environment;
  // A simulated system with a lit population inside a 3D Layer (particles-3d.md 8.6). Outside
  // one there is no light: Light Response then leaves every particle its own color.
  bool lit{};
  // Shadows (particles-3d.md 8.6 and gaussian-splats.md 7): the columns per side of its 3D
  // Layer's light-space shadow grids (Shadow Quality), set while it casts or reads them; 0 when
  // nothing casts or reads (outside a 3D Layer, no Area Light). A simulated system then has its
  // layer's lights even when no population is lit, for the grid's light frames.
  std::uint32_t shadow_columns{};
  // Filled by the renderer, never by evaluation: the identity of every caster's inputs in its 3D
  // Layer's grids this frame reads, so an image drawn under other shadows is not reused.
  std::uint64_t shadow_key{};
  // Filled by the renderer, never by evaluation: this system darkens its 3D Layer's Shadow
  // Catchers and meshes with the layer's particle shadows (particles-3d.md 8.6). One casting
  // system per layer does, and only when no Gaussian Splat capture of the layer casts.
  bool shadow_surfaces{};
  // Filled by the renderer, never by evaluation: the path tracer renders this frame's Object
  // particles (particles-3d.md 8.7), so the particle renderer leaves them out of its image
  // instead of drawing them as Discs.
  bool objects_traced{};
  // Filled by the renderer, never by evaluation: the environment's irradiance as nine RGB
  // spherical-harmonic coefficients (unrotated, unit gain; particles_3d_environment.hpp).
  // Null while the environment decodes, so an image drawn without it is not reused after.
  std::shared_ptr<const std::array<float, 27>> environment_irradiance;
  // Its 3D Layer's Shadow Catchers, gathered only while a lit capture casts shadows (section
  // 7) or a simulated system casts particle shadows (particles-3d.md 8.6).
  std::vector<Layer3DFrameCatcher> catchers;
  // The casters of its 3D Layer's one shadow grid (layer_3d_splat_casters, this capture
  // included when it casts), gathered only while a capture is lit (section 7, GS-007). Every
  // capture of the layer reads the same grid, so captures shadow each other; the first caster
  // darkens the layer's Shadow Catchers and meshes. Empty for a frame built outside the
  // evaluator, whose capture then casts alone.
  std::vector<GaussianSplatCaster> splat_casters;
  // Disk cache playback (7.7): the baked record this frame shows instead of simulating. Its
  // `seconds` is then the retimed cache time; `runs` and `force_ticks` are empty.
  std::shared_ptr<const Particle3DCacheReplay> cache;
};
// Simulation inputs evaluate from `authored` when it is given, so unchanged inputs
// keep their history across frames. Owners in `derived` carry evaluation-derived
// values (graph, pose or physics writes) this frame; reading any of them keeps the
// current document instead.
struct Particle3DHistorySource final {
  const Document* authored{};
  std::span<const Uuid> derived;
  // Decoded pixels of Image-mode emitter sources (4.2); without them those emitters wait.
  std::function<std::shared_ptr<const ImagePixels>(const ImageIntent&)> images;
};
// The current frame of a Gaussian Splat image, or null when it has no decoded source,
// no artboard camera or no placement.
// A Gaussian Splat object's object space to world at `seconds` (a glTF reference's splat object
// includes its node's sampled pose); nullopt for no splat or an unresolved glTF binding.
[[nodiscard]] std::optional<SpatialMatrix> gaussian_splat_world(const Document&, const Uuid& owner, double seconds);
[[nodiscard]] std::shared_ptr<const Particle3DFrame> gaussian_splat_frame(
    const Document& document, const Uuid& image, double frame);
// Current-frame appearance, camera and board placement read `document`.
[[nodiscard]] std::shared_ptr<const Particle3DFrame> particle_3d_frame(
    const Document& document, const Uuid&, double frame, const Particle3DHistorySource& history = {});
} // namespace vecto::core
