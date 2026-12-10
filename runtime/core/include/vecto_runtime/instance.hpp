#pragma once

// One playing copy of a character and the pose it produces.

#include "vecto_runtime/character.hpp"
#include "vecto_runtime/constraint_program.hpp"  // GAME-020
#include "vecto_runtime/constraint_stateful.hpp"  // GAME-021
#include "vecto_runtime/controls.hpp"            // GAME-022
// GAME-030: the mixer
#include "vecto_runtime/mixer.hpp"
// GAME-011: Live Mesh
#include "vecto_runtime/live_mesh.hpp"
#include "vecto_runtime/mesh_order.hpp"  // GAME-012
#include "vecto/core/rig_curve_follow.hpp"  // GAME-014: the shared Curve Follow math (runtime/solver)
#include "vecto_runtime/draw_order.hpp"  // GAME-035

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace vecto_runtime {

// 2D affine map in character space (X right, Y down):
//   x' = a * x + c * y + tx
//   y' = b * x + d * y + ty
struct Affine {
  float a = 1;
  float b = 0;
  float c = 0;
  float d = 1;
  float tx = 0;
  float ty = 0;
};

// One output vertex: character-space position, page UV (origin top-left), straight
// RGBA tint (slot color times attachment color).
struct Vertex {
  float x;
  float y;
  float u;
  float v;
  float r;
  float g;
  float b;
  float a;
};

// One draw in back-to-front order. Indices point into Pose::vertices() and describe
// triangles wound counter-clockwise in the Y-up sense.
struct DrawItem {
  std::uint32_t slot;
  std::uint32_t attachment;
  std::uint32_t page;
  BlendMode blend;
  std::uint32_t first_index;
  std::uint32_t index_count;
};

// Output of Instance::pose(). Its storage grows on the first pose of a character and
// is reused afterwards: posing the same instance again does not allocate.
class Pose final {
 public:
  // World transform of every node, in node order (the bone's joint frame for bones).
  std::span<const Affine> world() const noexcept {
    return world_;
  }
  std::span<const Vertex> vertices() const noexcept {
    return vertices_;
  }
  std::span<const std::uint32_t> indices() const noexcept {
    return indices_;
  }
  std::span<const DrawItem> draws() const noexcept {
    return draws_;
  }
  // GAME-061: identifies the vertices, indices and draw items this Pose holds: a new value
  // each time a pose writes them, unique in the process, 0 before the first. An engine that
  // remembers the value it uploaded can skip the upload while it stays the same.
  std::uint64_t output_stamp() const noexcept {
    return stamp_;
  }

 private:
  friend class Instance;
  friend class ConstraintRunner;  // GAME-020

  std::vector<Affine> world_;
  std::vector<Vertex> vertices_;
  std::vector<std::uint32_t> indices_;
  std::vector<DrawItem> draws_;
  std::uint64_t stamp_ = 0;  // GAME-061
};

// GAME-013: which data set moves a mesh that carries both Live Mesh and corrections (a file
// exported with Deformation Both). `automatic` is Live Mesh; a mesh with one data set uses it.
enum class Deformation : std::uint32_t {
  automatic = 0,
  live_mesh = 1,
  corrections = 2,
  // GAME-052: every mesh with weights is skinned by them alone, without its solve or its
  // corrections (the cheapest mode); a mesh without weights keeps its own data set.
  skinning = 3,
};

// GAME-052 (bone_override.cpp): the local channels game code can override on a node.
enum class BoneChannel : std::uint32_t { translate = 0, rotate = 1, scale = 2 };

// Plays one action at a time on a character. Borrows the Character, which must
// outlive the Instance. Not thread-safe; use one Instance per thread.
class Instance final {
 public:
  explicit Instance(const Character& character);

  const Character& character() const noexcept {
    return *character_;
  }

  // Selects the action by name; returns false (and keeps the setup pose) if unknown.
  bool set_action(std::string_view name) noexcept;
  // Selects an action by index, or kNone for the setup pose. Resets the position to 0.
  void set_action_index(std::uint32_t index) noexcept;
  std::uint32_t action_index() const noexcept {
    return action_;
  }

  // Play position in action frames. It is unbounded; pose() wraps or clamps it.
  void set_frame(double frame) noexcept {
    position_ = frame;
  }
  double frame() const noexcept {
    return position_;
  }
  // Seconds, converted with the current action's frame rate.
  void set_time(double seconds) noexcept;
  void advance(double seconds) noexcept;

  // Evaluates the current action at the current position into `out`.
  void pose(Pose& out);

  // GAME-020: targets the game sets for constraints (runtime/spec/format.md, "Constraints").
  // The node `name` gets a position in character space, or a world rotation in degrees,
  // until it is cleared. False when the character has no node of that name.
  bool set_target(std::string_view name, double x, double y) noexcept;
  bool set_target_rotation(std::string_view name, double degrees) noexcept;
  bool clear_target(std::string_view name) noexcept;
  void clear_targets() noexcept;
  // GAME-022: controls the game sets (runtime/spec/format.md, "Controls, poses and paths").
  // The value replaces what the action put, clamped to the control's range, until it is
  // cleared. set_control(name, x) leaves a region's y as it is. False for an unknown name.
  bool set_control(std::string_view name, double x) noexcept;
  bool set_control(std::string_view name, double x, double y) noexcept;
  bool clear_control(std::string_view name) noexcept;
  void clear_controls() noexcept;
  // The control's value: the game's, else the one the last pose() used (its rest value
  // before the first pose).
  bool control_value(std::string_view name, double& x, double& y) const noexcept;
  // GAME-030: the mixer (mixer.hpp). While it is active, pose() takes the sampled local
  // values from its tracks or driven layers instead of the single action above.
  Mixer& mixer() noexcept {
    return mixer_;
  }
  const Mixer& mixer() const noexcept {
    return mixer_;
  }

  // GAME-033 (sequence_attachment.cpp): the frame of its sequence attachment that `slot`
  // showed in the last pose, or kNone when the slot showed no sequence frame (hidden, no
  // sequence attachment, or a frame that draws nothing).
  std::uint32_t sequence_frame(std::uint32_t slot) const noexcept;
  // GAME-035 (draw_order.cpp, spec section 24): the slots back to front in the last pose, after
  // Draw Order; the slot table's order for a character without Draw Order.
  std::span<const std::uint32_t> slot_order() const noexcept {
    return draw_order_.order();
  }
  // GAME-031: events fired by advance() and by the mixer's advance (events.hpp, spec
  // section 13). The caller drains them with events().clear().
  EventBuffer& events() noexcept {
    return mixer_.events();
  }
  const EventBuffer& events() const noexcept {
    return mixer_.events();
  }
  // GAME-021: secondary motion of the Spring, Delay and Spring Chain constraints
  // (constraint_stateful.hpp, spec section 14.6): the time that passed, where the
  // character stands, reset, pre-roll and world gravity. pose() steps it.
  SecondaryMotion& secondary_motion() noexcept {
    return secondary_motion_;
  }
  const SecondaryMotion& secondary_motion() const noexcept {
    return secondary_motion_;
  }

  // GAME-013 (corrections.cpp): the data set for meshes that carry both; applies from the
  // next pose. A mesh is corrected when it has corrections and, if it is also solved, the
  // mode is `corrections`.
  void set_deformation(Deformation mode) noexcept {
    deformation_ = mode;
  }
  Deformation deformation() const noexcept {
    return deformation_;
  }
  bool mesh_corrected(std::uint32_t mesh) const noexcept;
  // The carried and joint frames (a, b, c, d, tx, ty) of `node` after the last pose, in double
  // precision: what correction drivers read.
  void node_frames(std::uint32_t node, double carried[6], double joint[6]) const noexcept;

  // GAME-061 (pose_sleep.cpp): nothing runs when nothing changed. Everything after the final
  // world transforms (Live Mesh solve, corrections, skinning, In Front order, vertex output)
  // is skipped when the world and carried frames, the slots, the In Front values and the
  // deformation mode are bit for bit those of the output the given Pose already holds from
  // this instance; the output is then left as it is, which is what it would have computed.
  // Whether the last pose() wrote new output:
  bool last_pose_changed() const noexcept {
    return last_pose_changed_;
  }
  // What the poses of this instance did, counted (for tests and profiling).
  struct Work {
    std::uint64_t poses = 0;        // pose() calls
    std::uint64_t outputs = 0;      // poses that wrote vertices, indices and draw items
    std::uint64_t mesh_solves = 0;  // Live Mesh bindings solved
    std::uint64_t meshes = 0;       // mesh attachments skinned, corrected or mapped
    std::uint64_t follow_spines = 0;  // GAME-014: Curve Follow spines built (one per followed mesh drawn)
  };
  const Work& work() const noexcept {
    return work_;
  }

  // --- GAME-052 (bone_override.cpp; runtime/spec/format.md section 19) -----------------
  // Game code overrides a node's local translate (x, y), rotate (x in degrees; y unused) or
  // scale (x, y). pose() blends the override into the value the action or mixer sampled,
  // value = (1 - weight) * sampled + weight * override, after sampling, the controls and the
  // pose sets (GAME-022) and before forward kinematics, so constraints, limits and secondary
  // motion act on the result. The weight is
  // clamped to [0, 1]. An override stays until it is cleared. False (and nothing changes)
  // for a node index out of range, an external target (targets take set_target) or a value
  // that is not finite.
  bool set_bone_override(std::uint32_t node, BoneChannel channel, double x, double y, double weight) noexcept;
  bool clear_bone_override(std::uint32_t node, BoneChannel channel) noexcept;
  bool clear_bone_override(std::uint32_t node) noexcept;
  void clear_bone_overrides() noexcept;
  bool bone_overridden(std::uint32_t node) const noexcept;
  // The data set the character's meshes use under the current deformation mode: live_mesh,
  // corrections or skinning when at least one mesh uses it, in the fallback order of spec
  // section 19.3; automatic when the character has no mesh that any mode changes.
  Deformation deformation_in_effect() const noexcept;

  // --- GAME-032 (skins.cpp; runtime/spec/format.md section 22) -------------------------
  // Skins choose a frame (drawing) of the sequence attachment in some slots: a hat, a weapon.
  // The instance starts with the character's setup skin. pose() applies the skins after the
  // sampled values: the skins game code chose, in order (a later skin wins a slot both list),
  // unless the shown action has an Active Skin track, whose value then decides (one skin or
  // none). Attachments game code set and slot tints apply after the skins. False (and nothing
  // changes) for an unknown name or a slot index out of range.
  // The index of the skin named `name`, or kNone.
  std::uint32_t find_skin(std::string_view name) const noexcept;
  // Shows exactly this skin; an empty name shows none.
  bool set_skin(std::string_view name) noexcept;
  // Adds a skin over the ones shown (a combined skin built at runtime).
  bool add_skin(std::string_view name) noexcept;
  // No skin, or the setup skin again.
  void clear_skins() noexcept;
  void reset_skins() noexcept;
  // The skins game code chose, in order.
  std::span<const std::uint32_t> skins() const noexcept {
    return std::span<const std::uint32_t>(chosen_skins_.data(), chosen_skins_.size());
  }
  // Shows the drawing named `drawing` (a frame of the slot's sequence attachment) in `slot`,
  // over skins and tracks, until cleared; an empty name shows nothing there.
  bool set_attachment(std::uint32_t slot, std::string_view drawing) noexcept;
  bool clear_attachment(std::uint32_t slot) noexcept;
  // Multiplies the slot's color (and so its opacity) by a tint, until cleared.
  bool set_slot_tint(std::uint32_t slot, double r, double g, double b, double a) noexcept;
  bool clear_slot_tint(std::uint32_t slot) noexcept;

 private:
  struct NodeState {
    std::uint32_t parent;
    bool bone;
    double preserve_area;
    double max_width_change;
    double translate_x;
    double translate_y;
    double rotate;
    double scale_x;
    double scale_y;
    double stretch;
  };
  struct SlotState {
    std::uint32_t attachment;
    double color[4];
    bool visible;
    // GAME-033: the sampled sequence_frame value; kSequenceSetup (sequence_attachment.hpp)
    // until a track sets it.
    double sequence_frame;
  };
  struct Matrix {
    double a;
    double b;
    double c;
    double d;
    double tx;
    double ty;
  };

  void reset_to_setup() noexcept;
  void apply_action() noexcept;
  void solve_world(Pose& out) noexcept;
  void emit_regions(Pose& out) noexcept;
  // GAME-010 (skinning.cpp): appends one visible slot's mesh attachment, skinned by its
  // weights, and its draw item.
  void emit_mesh(Pose& out, std::uint32_t slot, const AttachmentRecord& attachment) noexcept;
  // GAME-033 (sequence_attachment.cpp): the shown frame of a slot's sequence attachment,
  // or kNone when it draws nothing.
  std::uint32_t shown_sequence_frame(const SlotState& slot, const AttachmentRecord& attachment) const noexcept;
  // GAME-011 (live_mesh.cpp): Live Mesh in the pose order after the world transforms. A pose
  // starts with no binding solved; the first solved mesh a pose emits solves its binding from
  // the bones' carried frames, and its vertices are then read in character space.
  void init_live_mesh();
  void begin_live_mesh_pose() noexcept;
  std::uint32_t live_mesh_prepare(std::uint32_t mesh) noexcept;  // solved-mesh record or kNone
  void live_mesh_vertex(std::uint32_t solved, std::uint32_t vertex, double& x, double& y) const noexcept;

  const Character* character_;
  std::uint32_t action_ = kNone;
  double position_ = 0;
  std::vector<NodeState> nodes_;
  std::vector<SlotState> slots_;
  std::vector<Matrix> joint_;    // world joint frame per node
  std::vector<Matrix> carried_;  // frame given to non-bone children and attachments
  // GAME-020: the constraint program's state (constraint_program.cpp).
  friend class ConstraintRunner;
  ConstraintState constraint_state_;
  // GAME-021: the stateful constraints' state (constraint_stateful.cpp).
  SecondaryMotion secondary_motion_;
  // GAME-022: controls, pose sets and Path Follow progress (controls.cpp, pose_sets.cpp).
  friend void run_controls(Instance& instance) noexcept;
  friend class PoseSetRunner;
  ControlState control_state_;

  // GAME-030: the mixer writes the sampled local values into nodes_ and slots_.
  friend class Mixer;
  Mixer mixer_;
  // GAME-010: output sizes that hold every slot's largest attachment at once, so that
  // a pose showing other meshes than the previous one does not allocate.
  std::size_t mesh_vertex_reserve_ = 0;
  std::size_t mesh_index_reserve_ = 0;
  // GAME-011: the solver's scratch, the bones' maps of one binding, and per binding whether
  // this pose solved it and its posed binding space.
  LiveMeshSolver live_mesh_;
  std::vector<LiveMeshMap> live_maps_;
  std::vector<std::uint8_t> live_solved_;
  std::vector<Matrix> live_space_;
  // GAME-013 (corrections.cpp): the blended offsets of the mesh being emitted (x, y per vertex,
  // sized once for the largest corrected mesh).
  void init_corrections();
  bool corrections_prepare(std::uint32_t mesh) noexcept;
  Deformation deformation_ = Deformation::automatic;
  std::vector<double> correction_offsets_;
  // GAME-012: In Front order of the Live Mesh attachments (mesh_order.cpp).
  MeshOrder mesh_order_;
  // GAME-014 (curve_follow.cpp): Curve Follow at the skinning stage of the pose. Preparing a
  // followed mesh builds its binding's posed spine into `follow_` (scratch sized once).
  void init_curve_follow();
  std::uint32_t curve_follow_prepare(std::uint32_t mesh) noexcept;  // followed-mesh record or kNone
  void curve_follow_vertex(std::uint32_t followed, std::uint32_t vertex, double& x, double& y) const noexcept;
  vecto::core::RigCurveFollow follow_;
  std::vector<vecto::core::RigCurveBone> follow_bones_;
  std::vector<vecto::core::RigCurveJoint> follow_joints_;
  std::vector<vecto::core::Point> follow_posed_;
  Matrix follow_space_{1, 0, 0, 1, 0, 0};
  std::vector<vecto::core::RigCurvePoint> follow_located_;  // per CFOL point: its place on the rest spine
  // GAME-035: Draw Order of the slots (draw_order.cpp); the mixer writes its values too.
  DrawOrder draw_order_;
  // GAME-061 (pose_sleep.cpp): the key of the output last written and where it went.
  void init_sleep();
  bool output_current(const Pose& out) noexcept;
  void output_written(Pose& out) noexcept;
  std::vector<double> sleep_key_;
  std::vector<double> sleep_next_;
  const Pose* sleep_pose_ = nullptr;
  std::uint64_t sleep_stamp_ = 0;
  std::size_t sleep_sizes_[3] = {};
  bool last_pose_changed_ = false;
  Work work_;
  // GAME-061 (skinning.cpp): one mesh's skin bones, read once per mesh and pose; sized for the
  // largest skin of the character.
  struct SkinBind {
    double a;
    double b;
    double c;
    double d;
    double tx;
    double ty;
    std::uint32_t node;
  };
  std::vector<SkinBind> skin_binds_;
  // GAME-052 (bone_override.cpp): game code's overrides per node, sized once, and how many
  // nodes have one (0 skips the stage).
  struct BoneOverride {
    double value[3][2];
    double weight[3];
    std::uint32_t channels;  // bit per BoneChannel
  };
  void apply_bone_overrides() noexcept;
  bool skinning_only(std::uint32_t mesh) const noexcept;
  std::vector<BoneOverride> bone_overrides_;
  std::uint32_t bone_override_count_ = 0;
  // GAME-032 (skins.cpp): the Active Skin track's sampled value (kSkinUntracked while no
  // track set it), the skins game code chose, and per slot the attachment and tint game code set.
  void init_skins();
  void apply_skins() noexcept;
  double skin_track_ = -2.0;
  std::vector<std::uint32_t> chosen_skins_;
  std::vector<double> attachment_override_;
  std::vector<double> slot_tint_;  // r, g, b, a per slot; 1 when no tint
  std::uint32_t slot_override_count_ = 0;
};

}  // namespace vecto_runtime
