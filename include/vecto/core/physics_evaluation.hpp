#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/physics_motor.hpp"
#include "vecto/core/physics_constraint_channels.hpp"
#include "vecto/core/physics_fluid.hpp"
#include "vecto/core/particle_evaluation.hpp"
#include "vecto/geometry/soft_body_mesh.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/document_intents.hpp"
#include <array>
#include <memory>
#include <functional>
#include <stop_token>
#include <string_view>
#include <unordered_map>

namespace vecto::core {
inline constexpr std::size_t kPhysicsSessionBudgetBytes=2048ULL*1024*1024;
// Leave room for the solver and bounded proxy LRU alongside immutable input snapshots.
inline constexpr std::size_t kPhysicsDefinitionBudgetBytes=(kPhysicsSessionBudgetBytes-16*1024*1024)/2;
struct PhysicsTransformInput final {
  TransformIntent base;
  std::vector<AnimationTrack> tracks;
  friend bool operator==(const PhysicsTransformInput&, const PhysicsTransformInput&) = default;
};
struct CanonicalPath;
// A Breakable body's vector leaves (paths, primitives and rectangles under its owner)
// in the body's initial artboard-axis frame: artboard document coordinates minus the
// body origin, the frame its collision pieces use. Each leaf's key names the node whose
// evaluated geometry its fragments replace. Shared by the definition and every frame.
struct FractureSource final {
  struct Leaf final {
    std::string key;
    std::shared_ptr<const CanonicalPath> path;
  };
  std::vector<Leaf> leaves;
  // Breakable channel tracks in slot order (physics_fracture.hpp), sampled at break time.
  std::array<std::optional<AnimationTrack>,kFracturePropertyCount> tracks;
  std::size_t retained_bytes{};
};
// Compared by content so an unrelated edit, which recompiles definitions, keeps the world.
struct FractureInput final {
  std::shared_ptr<const FractureSource> source;
  friend bool operator==(const FractureInput&,const FractureInput&);
};
struct CollisionBody final {
  struct LoomPin final {
    Uuid owner;
    std::uint32_t strand{},knot{},knot_count{};
    friend bool operator==(const LoomPin&,const LoomPin&)=default;
  };
  RigidBodyIntent intent;
  AffineTransform initial;
  std::array<Point, 4> corners{};
  double radius{}; // zero means a convex quadrilateral, in document units
  std::vector<std::vector<Point>> pieces; // disjoint convex polygons, <=8 vertices
  std::vector<PhysicsTransformInput> motion; // root-to-owner, no geometry/paint
  // A Kinematic body whose own or ancestors' constraint tags decide its world: it is
  // sampled per tick through PhysicsDefinition::constraint_motion_input, not `motion`.
  bool constraint_motion{};
  std::string constraint_problem; // why constraints cannot drive this Kinematic collider
  std::optional<AnimationTrack> gravity_track;
  std::optional<Uuid> cloner;
  std::uint32_t occurrence{};
  std::string occurrence_path;
  std::optional<Uuid> rope;
  std::optional<LoomPin> loom_pin; // fixtureless support driven by evaluated source geometry
  bool rope_self_collision{};
  double rope_material_begin{},rope_material_end{}; // rest arc distance, artboard document units
  std::optional<std::array<Point,2>> capsule; // body-local endpoints, radius in document units
  std::optional<Uuid> soft_body;
  double particle_mass{}; // kg, incident rest-triangle area; interior nodes have no fixture
  std::optional<Uuid> particle_system; // runtime fixture metadata, never an authored child body
  bool particle_collisions{true};
  FractureInput fracture; // set when the tag is Breakable or animates Breakable
  friend bool operator==(const CollisionBody&, const CollisionBody&) = default;
};
struct PhysicsLoomPinSample final {
  std::vector<Point> positions; // one slot per compiled body; only Loom supports are populated
  std::size_t retained_geometry_bytes{};
};
using PhysicsLoomPinSampler=std::function<PhysicsLoomPinSample(double,std::span<const CollisionBody>,std::stop_token)>;
// Constraint-driven Kinematic poses at a frame (docs/features/constraints.md 4.4). The
// span holds each Dynamic body's artboard matrix from the previous physics step (empty
// for other bodies); the result holds an artboard matrix for each `constraint_motion` body.
using PhysicsConstraintMotionSampler=std::function<std::vector<std::optional<AffineTransform>>(
    double,std::span<const CollisionBody>,std::span<const std::optional<AffineTransform>>,std::stop_token)>;
namespace field_reference { class Reference; }
class PathFieldSpline3D;
struct PhysicsForceField final {
  FieldIntent intent;
  // Path Field: its curve in Field-local coordinates, as the simulation was compiled.
  std::shared_ptr<const field_reference::Reference> path_reference;
  std::optional<SpatialPathFrame> path_frame;
  // Path Field over a 3D Spline off its plane: the curve a 3D reader searches instead.
  std::shared_ptr<const PathFieldSpline3D> path_spline;
  FieldAssignment assignment;
  AffineTransform transform; // Field local -> artboard document coordinates
  std::vector<PhysicsTransformInput> motion;
  ScalarNoiseSettings noise_base;
  std::vector<AnimationTrack> noise_tracks;
  double noise_fps{60};
  AffineTransform canvas_transform; // artboard -> canvas, for Canvas noise mapping
  std::optional<AnimationTrack> strength_track,blend_track;
  std::vector<AnimationTrack> layer_tracks;
  std::optional<SpatialMatrix> spatial_transform; // Field local -> artboard XYZ
  friend bool operator==(const PhysicsForceField&,const PhysicsForceField&)=default;
};
void sample_physics_field_noise(PhysicsForceField&,double frame);
struct PhysicsHinge final {
  Uuid id;
  std::optional<Uuid> a, b;
  Point anchor_a, anchor_b; // artboard document coordinates at initialization
  bool limits_enabled{}, collide_connected{};
  double lower_angle{}, upper_angle{};
  double bend_stiffness{}, bend_damping{}; // N m/rad and ratio; zero = limp
  ConstraintSettings settings{}; // axis converted to initial artboard rigid frame
  MotorSettings motor{};
  std::array<std::optional<AnimationTrack>,6> motor_tracks{};
  TargetSpringSettings target{};
  ConstraintBreakSettings breakage{};
  std::array<std::optional<AnimationTrack>,kConstraintNumbers.size()> number_tracks{};
  std::array<std::optional<AnimationTrack>,kConstraintFlags.size()> flag_tracks{};
  std::vector<PhysicsForceField> drive_fields{},break_fields{};
  bool fields_valid{true};
  std::optional<Uuid> source{}; // Cloner-generated joint's authored rule
  std::optional<std::size_t> rope_material{};
  double rope_axial_coefficient{}; // mass per length / represented material length (kg/m²)
  friend bool operator==(const PhysicsHinge&, const PhysicsHinge&) = default;
};
struct PhysicsForce final {
  PhysicsForceIntent intent; // stable id retained; labels/hierarchy and resolved references stripped
  AffineTransform transform;
  AffineTransform canvas_transform;
  std::vector<PhysicsTransformInput> motion;
  std::vector<PhysicsForceField> fields;
  std::vector<std::vector<PhysicsForceField>> field_history; // graph-sampled Echo inputs, one per preceding frame
  std::array<std::optional<AnimationTrack>,kForceProperties.size()> tracks;
  std::optional<AnimationTrack> kind_track;
  std::vector<AnimationTrack> noise_tracks;
  // Noise remap point tracks, addressed by their noise field (remap.point.<id>.<field>).
  std::vector<AnimationTrack> remap_tracks;
  std::vector<AnimationTrack> setting_tracks;
  struct Site final {
    std::size_t body{};
    Point offset{}; // initial artboard-axis displacement from body origin
    double share{1};
    bool center{true};
    std::uint32_t key{};
    bool distributed{}; // Rope segments / Soft Body particles have no rigid torque site
    double acceleration_share{1}; // per-node multiplier; share normalizes total N
    bool all_bodies{};
    std::optional<std::size_t> target{}; // authored target index in the immutable definition
    ForceApplication application{ForceApplication::center};
    AffineTransform local_frame{}; // owner-local point to initial artboard-axis displacement
    friend bool operator==(const Site&,const Site&)=default;
  };
  std::vector<Site> sites;
  struct ParticleTarget final {
    Uuid owner;
    std::optional<std::size_t> target{}; // absent for automatic artboard scope
    bool all_bodies{};
    friend bool operator==(const ParticleTarget&,const ParticleTarget&)=default;
  };
  std::vector<ParticleTarget> particles;
  std::size_t sample_work{1}; // bounded cost per application, including temporal Field layers
  friend bool operator==(const PhysicsForce&,const PhysicsForce&)=default;
};
struct PhysicsDefinition;
struct PhysicsForceBatch final {
  std::vector<PhysicsForce> forces; // fixed stable-id slots, including disabled Forces
  std::string warning;
  std::size_t retained_bytes{};
};
using PhysicsForceSampler=std::function<PhysicsForceBatch(const PhysicsDefinition&,double,std::stop_token)>;
[[nodiscard]] double sample_force_fields(const std::vector<PhysicsForceField>&,Point,std::uint32_t);
struct PhysicsDefinition final {
  PhysicsWorldIntent world;
  double fps{60};
  std::vector<CollisionBody> bodies;
  std::optional<AnimationTrack> gravity_x_track{}, gravity_y_track{};
  std::array<std::optional<AnimationTrack>,4> wall_tracks{}; // kPhysicsWalls order
  double board_width{}, board_height{}; // artboard document units: where the walls stand
  std::vector<PhysicsHinge> hinges{};
  std::vector<PhysicsForce> forces{};
  std::vector<ParticleSystemDefinition> particles;
  struct ForceGraphInput final {
    // Dedicated world Force/Field/graph closure, independent of particle keys.
    std::shared_ptr<const std::string> source_key;
    std::vector<Uuid> identities;
    std::function<PhysicsForceSampler()> make_sampler;
    std::size_t retained_bytes{};
    friend bool operator==(const ForceGraphInput& a,const ForceGraphInput& b) {
      return a.identities==b.identities&&(a.source_key==b.source_key||
          (a.source_key&&b.source_key&&*a.source_key==*b.source_key));
    }
  } force_graph_input{};
  struct LoomPinInput final {
    std::shared_ptr<const std::string> source_key; // exact immutable input identity
    std::function<PhysicsLoomPinSampler()> make_sampler; // a private evaluator per solver world
    std::vector<double> step_frames;
    std::size_t retained_bytes{};
    friend bool operator==(const LoomPinInput& a,const LoomPinInput& b) {
      return a.step_frames==b.step_frames&&a.retained_bytes==b.retained_bytes&&
          (a.source_key==b.source_key||(a.source_key&&b.source_key&&*a.source_key==*b.source_key));
    }
  } loom_pin_input{};
  struct ConstraintMotionInput final {
    std::shared_ptr<const std::string> source_key; // exact immutable input identity
    std::function<PhysicsConstraintMotionSampler()> make_sampler; // a private snapshot per solver world
    std::vector<double> step_frames;
    std::size_t retained_bytes{};
    friend bool operator==(const ConstraintMotionInput& a,const ConstraintMotionInput& b) {
      return a.step_frames==b.step_frames&&a.retained_bytes==b.retained_bytes&&
          (a.source_key==b.source_key||(a.source_key&&b.source_key&&*a.source_key==*b.source_key));
    }
  } constraint_motion_input{};
  struct Rope final {
    struct Interval final {
      Uuid segment;
      double begin{},end{},length{}; // source cubic parameter and rest arc length in document units
      friend bool operator==(const Interval&,const Interval&)=default;
    };
    Uuid owner;
    std::optional<std::uint32_t> loom_strand;
    [[nodiscard]] std::string geometry_key() const {
      return loom_strand?owner.text()+"/loom/"+std::to_string(*loom_strand):owner.text();
    }
    std::vector<Uuid> bodies;
    std::vector<Point> rest; // ordered artboard sample boundaries
    std::vector<Interval> intervals;
    std::vector<bool> pinned;
    std::vector<bool> supported; // preserve body-attachment material knots in reconstruction
    struct MovingPin final {
      std::size_t sample{};
      Uuid body;
      friend bool operator==(const MovingPin&,const MovingPin&)=default;
    };
    std::vector<MovingPin> moving_pins;
    double smoothing{};
    double stretchiness{};
    std::optional<AnimationTrack> stretchiness_track;
    friend bool operator==(const Rope&,const Rope&)=default;
  };
  std::vector<Rope> ropes{};
  struct SoftBody final {
    struct Part {
      std::size_t first_contour{},contour_end{};
      AffineTransform local_to_artboard;
      bool even_odd{};
      friend bool operator==(const Part&,const Part&)=default;
    };
    Uuid owner;
    std::optional<Uuid> cloner;
    AffineTransform initial;
    std::vector<Part> parts;
    geometry::SoftBodyMesh mesh;
    std::vector<Uuid> bodies;
    std::array<double,3> material{}; // stretch/area Hz, damping ratio
    std::array<std::optional<AnimationTrack>,3> tracks;
    friend bool operator==(const SoftBody&,const SoftBody&)=default;
  };
  std::vector<SoftBody> soft_bodies{};
  // One liquid and one granular domain per artboard world; they couple through solids.
  std::optional<PhysicsFluidDefinition> fluid{};
  std::array<std::optional<AnimationTrack>,9> fluid_tracks{}; // cell size, density, FLIP fraction, friction angle, cohesion, foam speed, foam lifetime, data time smoothing, record data
  std::optional<PhysicsFluidDefinition> granular{};
  std::array<std::optional<AnimationTrack>,9> granular_tracks{};
  [[nodiscard]] const std::optional<PhysicsFluidDefinition>& fluid_domain(PhysicsFluidMaterial material) const noexcept {
    return material==PhysicsFluidMaterial::granular?granular:fluid;
  }
  [[nodiscard]] const std::array<std::optional<AnimationTrack>,9>& fluid_domain_tracks(PhysicsFluidMaterial material) const noexcept {
    return material==PhysicsFluidMaterial::granular?granular_tracks:fluid_tracks;
  }
  [[nodiscard]] bool has_fluid_domain() const noexcept { return fluid||granular; }
  friend bool operator==(const PhysicsDefinition&, const PhysicsDefinition&) = default;
};
struct PhysicsPose final {
  Uuid owner;
  AffineTransform artboard_matrix;
  double mass{};
  bool awake{};
  double rotation_delta_degrees{}; // unwrapped artboard rotation from initial pose
  // Motion of artboard_matrix's translation point (artboard units/s, /s²) and of its
  // rotation (degrees/s, /s²; positive is clockwise in downward Y), interpolated from
  // the solver's tick velocities. Published motion reads these instead of re-stepping.
  Point velocity{}, acceleration{};
  double angular_velocity{}, angular_acceleration{};
};
// One fragment's geometry, a clipped path per FractureSource leaf (null where the
// fragment misses that leaf), in the source body's initial artboard-axis frame.
struct PhysicsFragmentShape final {
  std::vector<std::shared_ptr<const CanonicalPath>> leaves;
};
// A broken body's live fragments. matrices[i] maps shapes[i] from the initial
// artboard-axis frame to artboard document coordinates at the published frame.
struct PhysicsFracture final {
  Uuid owner, artboard;
  bool clone{}; // a Cloner occurrence body; its leaves are the clone's drawn parts
  std::shared_ptr<const FractureSource> source;
  std::vector<std::shared_ptr<const PhysicsFragmentShape>> shapes;
  std::vector<AffineTransform> matrices;
};
// One leaf's fragments mapped into `to_local` (the leaf's current local space from the
// fracture matrices' space); null when no fragment covers it.
[[nodiscard]] std::shared_ptr<const CanonicalPath> fracture_leaf_path(const PhysicsFracture&, std::size_t leaf,
                                                                      const AffineTransform& to_local);
// Transient, non-owning index shared by every occurrence/part in one published frame.
using PhysicsPoseLookup = std::unordered_map<std::string_view, const PhysicsPose*>;
struct PhysicsFrame final {
  double frame{}; // requested timeline frame, shared by every published payload
  std::vector<PhysicsPose> poses;
  std::vector<PhysicsMotorState> motors;
  std::vector<PhysicsConstraintState> constraints;
  std::vector<PhysicsFluidFrame> fluids;
  std::vector<ParticleFrame> particles;
  std::vector<PhysicsFracture> fractures; // broken Breakable bodies, by owner
  bool cancelled{};
  std::uint64_t replay_ticks{}, cache_hits{}, world_rebuilds{}, retained_bytes{};
  double sampling_ms{};
  double stepping_ms{};
  double soft_prepare_ms{},soft_solve_ms{},soft_boundary_ms{},soft_integration_ms{};
  std::uint64_t soft_substeps{},soft_constraint_visits{},soft_parallel_material_sweeps{};
  std::uint64_t soft_motion_substeps{},soft_contact_refinement_ticks{};
  std::uint64_t solver_bodies{},solver_joints{},contacts{};
  std::uint64_t fluid_substeps{},fluid_pressure_iterations{},fluid_scratch_bytes{};
  double fluid_pressure_residual{};
  double fluid_linear_response_error{},fluid_angular_response_error{},fluid_pose_error{};
  std::string warning; // Nonfatal disabled assignments; poses/particles remain usable.
};
// One worker owns a simulation; the adapter is the sole Box2D type boundary.
struct CanonicalPath;
class CollisionProxyCache final {
 public:
  CollisionProxyCache();
  ~CollisionProxyCache();
  [[nodiscard]] bool build(CollisionBody&, const std::vector<CanonicalPath>&,
                          double units, std::string& diagnostic, std::stop_token = {});
  [[nodiscard]] std::uint64_t builds() const noexcept;
  [[nodiscard]] std::size_t retained_bytes() const noexcept;
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
class PhysicsSimulation final {
 public:
  PhysicsSimulation();
  ~PhysicsSimulation();
  PhysicsSimulation(const PhysicsSimulation&) = delete;
  PhysicsSimulation& operator=(const PhysicsSimulation&) = delete;
  // stop may interrupt a tick and discards that world. seek is honoured only
  // between ticks, so a superseded time request keeps the world and its history.
  [[nodiscard]] PhysicsFrame sample(const PhysicsDefinition&, double frame,
                                     std::stop_token stop = {}, std::stop_token seek = {},
                                     std::size_t retained_budget = kPhysicsSessionBudgetBytes-16*1024*1024);
  void reset();
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
void apply_physics_poses(Document&, const Document&, const std::vector<PhysicsPose>&, std::vector<Uuid>&);
[[nodiscard]] std::string physics_eligibility(const Document&, const Uuid&);
[[nodiscard]] std::string soft_body_eligibility(const Document&,const Uuid&);
// Primitive kinds whose default geometry cannot form a bounded Soft Body mesh
// (fragmented line art or over-budget topology). Soft Body commands skip them.
inline constexpr std::array kSoftBodyUnavailablePrimitives{
    PrimitiveKind::maurer_rose,PrimitiveKind::pattern_grid,PrimitiveKind::qr_code,PrimitiveKind::barcode};
[[nodiscard]] constexpr bool soft_body_available(PrimitiveKind kind) noexcept {
  for(const auto unavailable:kSoftBodyUnavailablePrimitives)if(unavailable==kind)return false;
  return true;
}
void append_soft_body_physics(const Document&,const Document&,PhysicsDefinition&,std::string&,std::stop_token={});
[[nodiscard]] CanonicalPath reconstruct_soft_body(const PhysicsDefinition::SoftBody&,
    const PhysicsPoseLookup&,const AffineTransform& board_to_local,
    std::optional<std::size_t> part=std::nullopt);
[[nodiscard]] std::string rope_eligibility(const Document&,const RopeIntent&);
[[nodiscard]] std::optional<double> rope_stroke_diameter(const Document&,const Uuid&);
void append_rope_physics(const Document&,PhysicsDefinition&,std::string&,std::stop_token={});
[[nodiscard]] CanonicalPath reconstruct_rope(const PhysicsDefinition::Rope&,
    const std::vector<PhysicsPose>&,const AffineTransform& board_to_local);
// Source attachment position, independent of body enable/bake state.
[[nodiscard]] std::optional<Point> attachment_position(const Document&, const Uuid& artboard,
    const AttachmentReference&, std::string& diagnostic);
[[nodiscard]] std::optional<Point> resolve_attachment(const Document&, const Uuid& artboard,
    const AttachmentReference&, std::string& diagnostic);
// A Breakable tag's enabled channel tracks, and its compiled leaves (each region keyed by
// the geometry it replaces, in the body's initial artboard-axis frame).
[[nodiscard]] std::array<std::optional<AnimationTrack>,kFracturePropertyCount> fracture_tracks(const Document& authored,const Uuid& owner);
[[nodiscard]] FractureInput fracture_input(const std::vector<CanonicalPath>& regions,const std::vector<std::string>& keys,
    std::array<std::optional<AnimationTrack>,kFracturePropertyCount> tracks);
void append_physics_hinges(const Document&, PhysicsDefinition&, std::string& warning);
void append_physics_forces(const Document&, PhysicsDefinition&, std::string& warning);
[[nodiscard]] bool compile_physics_fields(const Document&,const Uuid& artboard,
    const std::vector<FieldAssignment>&,std::string_view channel,std::vector<PhysicsForceField>&,bool allow_spatial=false);
void append_cloner_physics(const Document&,PhysicsDefinition&,std::string&,CollisionProxyCache*,std::stop_token);
[[nodiscard]] inline Uuid clone_physics_id(const Uuid& cloner,std::uint32_t index) {
  return Uuid{cloner.text()+"/clone/"+std::to_string(index)};
}
[[nodiscard]] std::string hinge_diagnostic(const Document&, const PhysicsConstraintIntent&);
[[nodiscard]] PhysicsDefinition physics_definition(const Document&, const PhysicsWorldIntent&,
    std::string& warning, CollisionProxyCache* cache = nullptr, std::stop_token stop = {},
    ParticleDefinitionCache* particles = nullptr);
} // namespace vecto::core
