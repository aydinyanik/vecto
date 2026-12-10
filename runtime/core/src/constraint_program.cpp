// GAME-020: the constraint program interpreter (runtime/spec/format.md, section
// "Constraints"). It mirrors Vecto's constraint pass: every entry changes a per-node
// frame that sits between the node's parent frame and its channels, so a node's world is
// parent · mapping · translate · rotate · scale, and its descendants follow. The kind math
// is the shared library vecto_runtime_rig, the same functions Vecto's pass calls.

#include "vecto_runtime/constraint_program.hpp"

#include "vecto_runtime/constraint_format.hpp"
#include "vecto_runtime/constraint_stateful.hpp"  // GAME-021
#include "vecto_runtime/instance.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace vecto_runtime {

namespace {

constexpr double kDegrees = 180.0 / std::numbers::pi;
constexpr double kRadians = std::numbers::pi / 180.0;
constexpr double kEpsilon = 1e-9;
constexpr double kScaleEpsilon = 1e-12;

// Cosine and sine of an angle in degrees, exact at quarter turns (as in instance.cpp).
void turn(double degrees, double& cosine, double& sine) noexcept {
  double reduced = std::fmod(degrees, 360.0);
  if (reduced < 0.0) {
    reduced += 360.0;
  }
  if (reduced == 0.0) {
    cosine = 1.0;
    sine = 0.0;
  } else if (reduced == 90.0) {
    cosine = 0.0;
    sine = 1.0;
  } else if (reduced == 180.0) {
    cosine = -1.0;
    sine = 0.0;
  } else if (reduced == 270.0) {
    cosine = 0.0;
    sine = -1.0;
  } else {
    const double radians = reduced * (std::numbers::pi / 180.0);
    cosine = std::cos(radians);
    sine = std::sin(radians);
  }
}

double width_response(double stretch, double preserve_area, double max_width_change) noexcept {
  if (!(stretch > 0.0)) {
    return 1.0;
  }
  const double limit = 1.0 + max_width_change;
  return std::clamp(std::pow(stretch, -preserve_area), 1.0 / limit, limit);
}

rig::Vec2 sub(rig::Vec2 a, rig::Vec2 b) noexcept {
  return {a.x - b.x, a.y - b.y};
}

double length(rig::Vec2 v) noexcept {
  return std::hypot(v.x, v.y);
}

double angle_of(rig::Vec2 v) noexcept {
  return std::atan2(v.y, v.x);
}

double degrees_of(const rig::Frame& m) noexcept {
  return std::atan2(m.b, m.a) * kDegrees;
}

rig::Vec2 origin_of(const rig::Frame& m) noexcept {
  return {m.tx, m.ty};
}

double determinant(const rig::Frame& m) noexcept {
  return m.a * m.d - m.b * m.c;
}

// Position (the node's pivot, its local origin), rotation and scale of a world matrix.
rig::Pose channels_of(const rig::Frame& m) noexcept {
  const double sx = std::hypot(m.a, m.b);
  const double det = determinant(m);
  return {{m.tx, m.ty}, std::atan2(m.b, m.a) * 180.0 / std::numbers::pi, {sx, sx > 1e-12 ? det / sx : 0.0}};
}

rig::Frame trs(rig::Vec2 position, double degrees, rig::Vec2 scale) noexcept {
  const double c = std::cos(degrees * kRadians);
  const double s = std::sin(degrees * kRadians);
  return {c * scale.x, s * scale.x, -s * scale.y, c * scale.y, position.x, position.y};
}

// The world-space change taking `from` channels to `to`, preserving the incoming shear.
std::optional<rig::Frame> channel_delta(const rig::Pose& from, const rig::Pose& to) noexcept {
  if (std::abs(from.scale.x) <= kScaleEpsilon || std::abs(from.scale.y) <= kScaleEpsilon) {
    return std::nullopt;
  }
  const auto inverse_from = rig::inverse(trs(from.position, from.rotation, from.scale));
  if (!inverse_from) {
    return std::nullopt;
  }
  return rig::compose(trs(to.position, to.rotation, to.scale), *inverse_from);
}

// A Parent target's offset: the owner's matrix relative to the target.
rig::Frame offset_matrix(const ConstraintTargetRecord& target) noexcept {
  const double radians = static_cast<double>(target.offset_rotation) * std::numbers::pi / 180.0;
  const double cosine = std::cos(radians);
  const double sine = std::sin(radians);
  return {cosine * target.offset_scale_x, sine * target.offset_scale_x, -sine * target.offset_scale_y,
          cosine * target.offset_scale_y, target.offset_x, target.offset_y};
}

rig::Channels written_channels(std::uint32_t flags) noexcept {
  return {(flags & kConstraintPositionX) != 0, (flags & kConstraintPositionY) != 0, (flags & kConstraintRotation) != 0,
          (flags & kConstraintScaleX) != 0, (flags & kConstraintScaleY) != 0};
}

rig::IkSettings ik_settings(const ConstraintRecord& record) noexcept {
  rig::IkSettings settings;
  settings.soft_reach = record.params[constraint_param::soft_reach];
  settings.max_stretch = record.params[constraint_param::max_stretch];
  settings.stretch_distribution = record.params[constraint_param::stretch_distribution];
  settings.min_compression = record.params[constraint_param::min_compression];
  settings.stretch = (record.flags & kConstraintStretch) != 0;
  return settings;
}

}  // namespace

void ConstraintState::prepare(const Character& character) {
  const std::uint32_t nodes = character.node_count();
  strength.assign(character.constraint_count(), 0.0);
  overrides.assign(nodes, TargetOverride{});
  mapping.assign(nodes, rig::Frame{});
  dirty.assign(nodes, 0);
  chain.reserve(nodes);
  manual_stretch.reserve(nodes);
  frames.reserve(nodes);
  joints.reserve(nodes + 1);
  lengths.reserve(nodes);
  rest_turn.reserve(nodes);
  sign.reserve(nodes);
  scale.reserve(nodes);
  direct.reserve(nodes);
  limits.reserve(nodes);
  std::uint32_t most_targets = 0;
  for (std::uint32_t index = 0; index < character.constraint_count(); ++index) {
    most_targets = std::max(most_targets, character.constraint(index).target_count);
  }
  candidates.reserve(most_targets + 1);
  reset(character);
}

void ConstraintState::reset(const Character& character) noexcept {
  for (std::uint32_t index = 0; index < strength.size(); ++index) {
    strength[index] = character.constraint(index).strength;
  }
}

// Runs the program on one Instance (a friend of Instance and Pose).
class ConstraintRunner final : public ConstraintHost {  // GAME-021: ConstraintHost
 public:
  ConstraintRunner(Instance& instance, Pose& out)
      : instance_(instance), character_(*instance.character_), state_(instance.constraint_state_), out_(out) {}

  void run() noexcept {
    const std::uint32_t count = character_.constraint_count();
    if (count == 0 && !state_.any_override) {
      return;
    }
    std::fill(state_.mapping.begin(), state_.mapping.end(), rig::Frame{});
    bool targets_placed = false;
    for (std::uint32_t index = 0; index < count; ++index) {
      const ConstraintRecord record = character_.constraint(index);
      const auto kind = static_cast<ConstraintKind>(record.kind);
      if (kind == ConstraintKind::bone_limit) {
        limit_bone(record.owner);
        continue;
      }
      if (!targets_placed) {
        place_targets();
        targets_placed = true;
      }
      const double strength = state_.strength[index];
      // GAME-021: Spring, Delay and Spring Chain (constraint_stateful.cpp).
      if (is_stateful_constraint(record.kind)) {
        run_stateful_constraint(instance_.secondary_motion_, character_, *this, index, record, strength);
        continue;
      }
      if (kind == ConstraintKind::ik_chain) {
        solve_chain(record, strength);
      } else {
        apply(record, strength);
      }
    }
    if (!targets_placed) {
      place_targets();
    }
  }

  // GAME-021: what the stateful kinds read and change (constraint_stateful.hpp).
  rig::Frame host_joint(std::uint32_t node) const noexcept override {
    return joint(node);
  }
  rig::Frame host_parent_world(std::uint32_t node) const noexcept override {
    return parent_world(node);
  }
  double host_rotation(std::uint32_t node) const noexcept override {
    return instance_.nodes_[node].rotate;
  }
  double host_stretch(std::uint32_t node) const noexcept override {
    return instance_.nodes_[node].stretch;
  }
  bool host_prepend_world(std::uint32_t node, const rig::Frame& delta) noexcept override {
    return prepend_world(node, delta);
  }
  void host_turn(std::uint32_t node, double radians) noexcept override {
    prepend_local(node, rig::rotation_about(rig::transform_point(local(node), {}), radians));
    refresh(node);
  }
  void host_stretch_by(std::uint32_t node, double factor) noexcept override {
    instance_.nodes_[node].stretch *= factor;
    refresh(node);
  }

 private:
  using NodeState = Instance::NodeState;

  // --- Frames --------------------------------------------------------------------------

  static rig::Frame frame_of(const Instance::Matrix& m) noexcept {
    return {m.a, m.b, m.c, m.d, m.tx, m.ty};
  }

  rig::Frame joint(std::uint32_t node) const noexcept {
    return frame_of(instance_.joint_[node]);
  }

  rig::Vec2 pivot(std::uint32_t node) const noexcept {
    return {instance_.joint_[node].tx, instance_.joint_[node].ty};
  }

  bool bone(std::uint32_t node) const noexcept {
    return instance_.nodes_[node].bone;
  }

  // The frame in front of a node's mapping: the parent's joint frame for a bone under a
  // bone, else the parent's carried frame (identity for a root).
  rig::Frame parent_frame(std::uint32_t node) const noexcept {
    const NodeState& state = instance_.nodes_[node];
    if (state.parent == kNone) {
      return {};
    }
    const NodeState& owner = instance_.nodes_[state.parent];
    return frame_of(owner.bone && state.bone ? instance_.joint_[state.parent] : instance_.carried_[state.parent]);
  }

  // The parent's world (joint) frame, as Vecto's parent world.
  rig::Frame parent_world(std::uint32_t node) const noexcept {
    const std::uint32_t parent = instance_.nodes_[node].parent;
    return parent == kNone ? rig::Frame{} : joint(parent);
  }

  // translate · rotate · scale of a node, its translation carried by a parent bone's stretch.
  rig::Frame channel_local(std::uint32_t node) const noexcept {
    const NodeState& state = instance_.nodes_[node];
    double translate_x = state.translate_x;
    double translate_y = state.translate_y;
    if (state.parent != kNone) {
      const NodeState& owner = instance_.nodes_[state.parent];
      if (owner.bone && state.bone) {
        translate_x *= owner.stretch;
        translate_y *= width_response(owner.stretch, owner.preserve_area, owner.max_width_change);
      }
    }
    double cosine = 1;
    double sine = 0;
    turn(state.rotate, cosine, sine);
    return {cosine * state.scale_x, sine * state.scale_x, -sine * state.scale_y, cosine * state.scale_y, translate_x,
            translate_y};
  }

  // A node in its parent frame, with its mapping.
  rig::Frame local(std::uint32_t node) const noexcept {
    return rig::compose(state_.mapping[node], channel_local(node));
  }

  // Recomputes the world frames of `from` and its descendants (parents are stored first).
  void refresh(std::uint32_t from) noexcept {
    const auto count = static_cast<std::uint32_t>(instance_.nodes_.size());
    std::fill(state_.dirty.begin() + from, state_.dirty.end(), std::uint8_t{0});
    state_.dirty[from] = 1;
    for (std::uint32_t index = from; index < count; ++index) {
      const NodeState& node = instance_.nodes_[index];
      if (index != from && (node.parent == kNone || node.parent < from || state_.dirty[node.parent] == 0)) {
        continue;
      }
      state_.dirty[index] = 1;
      const rig::Frame world = rig::compose(parent_frame(index), local(index));
      Instance::Matrix& joint = instance_.joint_[index];
      joint = {world.a, world.b, world.c, world.d, world.tx, world.ty};
      Instance::Matrix& carried = instance_.carried_[index];
      carried = joint;
      if (node.bone) {
        const double across = width_response(node.stretch, node.preserve_area, node.max_width_change);
        carried.a = joint.a * node.stretch;
        carried.b = joint.b * node.stretch;
        carried.c = joint.c * across;
        carried.d = joint.d * across;
      }
      out_.world_[index] = Affine{static_cast<float>(joint.a), static_cast<float>(joint.b),
                                  static_cast<float>(joint.c), static_cast<float>(joint.d),
                                  static_cast<float>(joint.tx), static_cast<float>(joint.ty)};
    }
  }

  // Prepends a mapping in the node's parent frame (a rotation about its pivot, say).
  void prepend_local(std::uint32_t node, const rig::Frame& change) noexcept {
    state_.mapping[node] = rig::compose(change, state_.mapping[node]);
  }

  // The owner's world becomes `delta` · world: mapping' = Q⁻¹ · delta · Q · mapping.
  bool prepend_world(std::uint32_t owner, const rig::Frame& delta) noexcept {
    const rig::Frame q = parent_frame(owner);
    const auto q_inverse = rig::inverse(q);
    if (!q_inverse) {
      return false;
    }
    state_.mapping[owner] = rig::compose(rig::compose(rig::compose(*q_inverse, delta), q), state_.mapping[owner]);
    refresh(owner);
    return true;
  }

  rig::BoneLimit limit_of(std::uint32_t node) const noexcept {
    const NodeRecord record = character_.node(node);
    return {(record.flags & kNodeFlagLimit) != 0, record.limit_min, record.limit_max, character_.bone_rest(node)};
  }

  // --- Bone limits and game targets ----------------------------------------------------

  // A Bone's limit clamps its rotation channel about its pivot (Vecto's limit frame).
  void limit_bone(std::uint32_t node) noexcept {
    NodeState& state = instance_.nodes_[node];
    const double clamped = rig::limited_rotation(limit_of(node), state.rotate);
    if (std::abs(clamped - state.rotate) <= kEpsilon) {
      return;
    }
    state.rotate = clamped;
    refresh(node);
  }

  void place_targets() noexcept {
    if (!state_.any_override) {
      return;
    }
    for (std::uint32_t node = 0; node < state_.overrides.size(); ++node) {
      const TargetOverride& target = state_.overrides[node];
      if (!target.position && !target.rotation) {
        continue;
      }
      const rig::Vec2 at = pivot(node);
      rig::Frame delta;
      if (target.rotation) {
        delta = rig::rotation_about(at, (target.degrees - degrees_of(joint(node))) * kRadians);
      }
      if (target.position) {
        delta.tx += target.x - at.x;
        delta.ty += target.y - at.y;
      }
      (void)prepend_world(node, delta);
    }
  }

  // --- Parent, Transform, Aim, Limit, Distance ----------------------------------------

  void apply(const ConstraintRecord& record, double strength) noexcept {
    const std::uint32_t owner = record.owner;
    const auto kind = static_cast<ConstraintKind>(record.kind);
    const bool targeted = kind != ConstraintKind::limit;
    if (targeted && record.target_count == 0) {
      return;
    }
    const bool local_space =
        (kind == ConstraintKind::transform || kind == ConstraintKind::limit) && (record.flags & kConstraintLocal) != 0;
    const rig::Frame incoming = joint(owner);
    const rig::Frame parent = parent_world(owner);
    const auto parent_inverse = rig::inverse(parent);
    if (!parent_inverse) {
      return;
    }
    const rig::Pose from = channels_of(local_space ? rig::compose(*parent_inverse, incoming) : incoming);
    const bool mirrored = from.scale.y < 0;
    auto& candidates = state_.candidates;
    candidates.clear();
    if (kind == ConstraintKind::limit) {
      // Unwrap about the authored rotation (plus the parent's in world space).
      double reference = instance_.nodes_[owner].rotate;
      if (!local_space) {
        reference += channels_of(parent).rotation;
      }
      const float* p = record.params;
      const rig::LimitRanges ranges{p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8], p[9]};
      candidates.push_back({rig::limit_pose(from, written_channels(record.flags), ranges, reference), 1});
    }
    for (std::uint32_t index = 0; targeted && index < record.target_count; ++index) {
      const ConstraintTargetRecord target = character_.constraint_target(record.first_target + index);
      if (!(target.weight > 0)) {
        continue;
      }
      const rig::Frame target_world = joint(target.node);
      rig::Pose to = from;
      if (kind == ConstraintKind::aim) {
        const auto aimed = rig::aim_rotation(from.position, pivot(target.node),
                                             static_cast<rig::Axis>(record.axis), mirrored);
        if (!aimed) {
          continue;
        }
        to.rotation = *aimed + target.offset_rotation;
      } else if (kind == ConstraintKind::distance) {
        const float* p = record.params;
        const auto placed = rig::distance_position(from.position, pivot(target.node),
                                                   (record.flags & kConstraintDistanceLimit) == 0,
                                                   p[constraint_param::distance], p[constraint_param::distance_min],
                                                   p[constraint_param::distance_max]);
        if (!placed) {
          continue;
        }
        to.position = *placed;
      } else if (record.kind == kConstraintKindPathFollow) {
        // GAME-022: the target's path attachment (path_attachment.cpp).
        const std::uint32_t at = record.first_target + index;
        if (!path_follow_pose(character_, record, instance_.control_state_.follow[at], target_world, from,
                              instance_.control_state_.progress[at], to)) {
          continue;
        }
      } else if (kind == ConstraintKind::parent) {
        to = channels_of(rig::compose(target_world, offset_matrix(target)));
      } else {
        // Local space copies the target's matrix relative to its parent's world.
        rig::Frame copied = target_world;
        if (local_space) {
          if (const auto back = rig::inverse(parent_world(target.node))) {
            copied = rig::compose(*back, target_world);
          }
        }
        to = channels_of(copied);
        to.position.x += target.offset_x;
        to.position.y += target.offset_y;
        to.rotation += target.offset_rotation;
        to.scale.x *= target.offset_scale_x;
        to.scale.y *= target.offset_scale_y;
      }
      candidates.push_back({to, target.weight});
    }
    if (candidates.empty() || strength <= 0) {
      return;
    }
    const rig::Pose constrained = rig::blend(candidates);
    const rig::Pose to = rig::apply_strength(from, constrained, written_channels(record.flags), strength, false);
    auto delta = channel_delta(from, to);
    if (!delta) {
      return;
    }
    if (local_space) {
      delta = rig::compose(rig::compose(parent, *delta), *parent_inverse);
    }
    (void)prepend_world(owner, *delta);
  }

  // --- IK Chain ------------------------------------------------------------------------

  // The chain's Bones from the owner (root) to the end Bone, each the parent of the next.
  void collect_chain(const ConstraintRecord& record) noexcept {
    auto& chain = state_.chain;
    chain.clear();
    for (std::uint32_t node = record.end_bone; node != kNone; node = instance_.nodes_[node].parent) {
      chain.push_back(node);
      if (node == record.owner) {
        break;
      }
    }
    std::reverse(chain.begin(), chain.end());
    state_.manual_stretch.clear();
    for (const std::uint32_t node : chain) {
      state_.manual_stretch.push_back(instance_.nodes_[node].stretch);
    }
  }

  // Bone length times its own stretch: the tip of a chain Bone in its frame.
  double reach_of(std::size_t chain_index) const noexcept {
    const std::uint32_t node = state_.chain[chain_index];
    return character_.node(node).length * state_.manual_stretch[chain_index];
  }

  void solve_chain(const ConstraintRecord& record, double strength) noexcept {
    collect_chain(record);
    if (strength <= 0) {
      // The Direct pose within the chain Bones' limits.
      for (const std::uint32_t node : state_.chain) {
        limit_bone(node);
      }
      return;
    }
    const bool solved = state_.chain.size() == 2 ? solve_pair(record, strength) : solve_even_bend(record, strength);
    refresh(state_.chain.front());
    if (solved) {
      follow_end(record, strength);
    }
  }

  // Two Bones: closed form (Vecto's RigPoseSolver::solve_pair).
  bool solve_pair(const ConstraintRecord& record, double strength) noexcept {
    const std::uint32_t root = state_.chain[0];
    const std::uint32_t end = state_.chain[1];
    const rig::IkSettings ik = ik_settings(record);
    const rig::BoneLimit root_limit = limit_of(root);
    const rig::BoneLimit end_limit = limit_of(end);
    const rig::Frame parent = parent_frame(root);
    const auto parent_inverse = rig::inverse(parent);
    const rig::Frame local_root = local(root);
    double mirror = 1;
    if (!parent_inverse || !rig::similarity(local_root, mirror)) {
      return false;
    }
    const rig::Vec2 p0 = rig::transform_point(local_root, {});
    const rig::Frame local_end = local(end);
    const rig::Vec2 elbow0 = rig::transform_point(local_root, rig::transform_point(local_end, {}));
    const rig::Vec2 tip0 = rig::transform_point(local_root, rig::transform_point(local_end, {reach_of(1), 0}));
    const double a = length(sub(elbow0, p0));
    const double b = length(sub(tip0, elbow0));
    const rig::Vec2 t = rig::transform_point(*parent_inverse, pivot(record.end_target));
    if (a < kEpsilon || b < kEpsilon) {
      return false;
    }
    const rig::Vec2 to_target = sub(t, p0);
    const double d = length(to_target);
    const double gamma = d > kEpsilon ? angle_of(to_target) : angle_of(sub(elbow0, p0));
    auto [reach, lambda] = rig::soft_reach(ik, d, a + b);
    double lambda_root = 1;
    double lambda_end = 1;
    rig::two_bone_stretch(ik, a, b, lambda, lambda_root, lambda_end);
    double la = a * lambda_root;
    double lb = b * lambda_end;
    double side = 1;
    if (record.bend_target != kNone) {
      const rig::Vec2 v = sub(rig::transform_point(*parent_inverse, pivot(record.bend_target)), p0);
      side = rig::bend_target_side(to_target, v, side);
    } else {
      side = rig::two_bone_rest_side(end_limit.rest, instance_.nodes_[end].rotate, mirror);
    }
    if ((record.flags & kConstraintFlipBend) != 0) {
      side = -side;
    }
    if (const auto squash = rig::two_bone_squash(ik, end_limit, p0, elbow0, tip0, instance_.nodes_[end].rotate,
                                                 mirror, side, reach, la, lb)) {
      lambda_root *= *squash;
      lambda_end *= *squash;
      la *= *squash;
      lb *= *squash;
    }
    const double alpha1 = rig::two_bone_root_angle(la, lb, reach, gamma, side);
    const double w = strength;
    // Root: rotation of segment 1, blended along the shortest arc, limited.
    const double root_direct = instance_.nodes_[root].rotate;
    double delta_root = w * rig::wrap_radians(alpha1 - angle_of(sub(elbow0, p0)));
    const double root_final = rig::limited_rotation(root_limit, root_direct + delta_root * kDegrees);
    delta_root = (root_final - root_direct) / kDegrees;
    prepend_local(root, rig::rotation_about(p0, delta_root));
    const double root_blend = 1 + w * (lambda_root - 1);
    const double end_blend = 1 + w * (lambda_end - 1);
    instance_.nodes_[root].stretch *= root_blend;
    // End Bone: aim from the actual (rotated, stretched) elbow at the solve point.
    const rig::Frame root_now = local(root);
    const rig::Frame end_now = local(end);
    const rig::Vec2 elbow = rig::transform_point(root_now, rig::transform_point(end_now, {}));
    const rig::Vec2 tip = rig::transform_point(root_now, rig::transform_point(end_now, {reach_of(1), 0}));
    const rig::Vec2 goal{p0.x + std::cos(gamma) * reach, p0.y + std::sin(gamma) * reach};
    const double aim = length(sub(goal, elbow)) > kEpsilon ? angle_of(sub(goal, elbow)) : angle_of(sub(tip, elbow));
    const double delta_p = w * rig::wrap_radians(aim - angle_of(sub(tip, elbow)));
    const double end_direct = instance_.nodes_[end].rotate;
    const double end_final = rig::limited_rotation(end_limit, end_direct + mirror * delta_p * kDegrees);
    const double delta_end = (end_final - end_direct) / kDegrees * mirror;
    prepend_local(end, rig::rotation_about(rig::transform_point(end_now, {}), mirror * delta_end));
    instance_.nodes_[end].stretch *= end_blend;
    return true;
  }

  // Three or more Bones bend evenly (Vecto's RigPoseSolver::solve_even_bend).
  bool solve_even_bend(const ConstraintRecord& record, double strength) noexcept {
    const auto& ids = state_.chain;
    const std::size_t n = ids.size();
    const std::uint32_t root = ids.front();
    const rig::IkSettings ik = ik_settings(record);
    const rig::Frame parent = parent_frame(root);
    const auto parent_inverse = rig::inverse(parent);
    double mirror = 1;
    if (!parent_inverse || !rig::similarity(local(root), mirror)) {
      return false;
    }
    auto& frames = state_.frames;
    auto& joints = state_.joints;
    auto& lengths = state_.lengths;
    auto& rest_turn = state_.rest_turn;
    auto& sign = state_.sign;
    auto& scale = state_.scale;
    auto& direct = state_.direct;
    auto& limits = state_.limits;
    frames.assign(1, local(root));
    for (std::size_t i = 1; i < n; ++i) {
      frames.push_back(rig::compose(frames.back(), local(ids[i])));
    }
    sign.assign(n, 1.0);
    lengths.assign(n, 0.0);
    rest_turn.assign(n, 0.0);
    scale.assign(n, 1.0);
    direct.assign(n, 0.0);
    limits.clear();
    joints.assign(n + 1, rig::Vec2{});
    for (std::size_t i = 0; i < n; ++i) {
      joints[i] = rig::transform_point(frames[i], {});
      direct[i] = instance_.nodes_[ids[i]].rotate;
      limits.push_back(limit_of(ids[i]));
      if (i > 0) {
        sign[i] = determinant(frames[i - 1]) < 0 ? -1 : 1;
      }
    }
    joints[n] = rig::transform_point(frames.back(), {reach_of(n - 1), 0});
    double rest_total = 0;
    double direct_total = 0;
    for (std::size_t i = 0; i < n; ++i) {
      lengths[i] = length(sub(joints[i + 1], joints[i]));
      if (lengths[i] < kEpsilon) {
        return false;
      }
      if (i == 0) {
        continue;
      }
      const double bend = rig::wrap_radians(angle_of(sub(joints[i + 1], joints[i])) - angle_of(sub(joints[i], joints[i - 1])));
      rest_turn[i] = rig::wrap_radians(bend - sign[i] * (direct[i] - limits[i].rest) / kDegrees);
      rest_total += rest_turn[i];
      direct_total += bend;
    }
    const rig::Vec2 t = rig::transform_point(*parent_inverse, pivot(record.end_target));
    const rig::Vec2 to_target = sub(t, joints[0]);
    const double d = length(to_target);
    const double gamma = d > kEpsilon ? angle_of(to_target) : angle_of(sub(joints[n], joints[0]));
    // Bend side: Bend Target side, else the rest bend, else the Direct bend, else +1.
    double side = 1;
    if (record.bend_target != kNone) {
      const rig::Vec2 v = sub(rig::transform_point(*parent_inverse, pivot(record.bend_target)), joints[0]);
      side = rig::bend_target_side(to_target, v, side);
    } else if (std::abs(rest_total) > 1e-6) {
      side = rest_total > 0 ? -1 : 1;
    } else if (std::abs(direct_total) > 1e-6) {
      side = direct_total > 0 ? -1 : 1;
    }
    if ((record.flags & kConstraintFlipBend) != 0) {
      side = -side;
    }
    const rig::EvenBendChain shape{lengths, rest_turn, sign, limits, scale};
    const rig::EvenBend solved = rig::even_bend(ik, shape, side, d);
    const double w = strength;
    for (std::size_t i = 0; i < n; ++i) {
      double final_rotation = 0;
      if (i == 0) {
        // The root aims the solved shape along the target direction.
        const double delta = w * rig::wrap_radians(gamma - angle_of(solved.tip) - angle_of(sub(joints[1], joints[0])));
        final_rotation = rig::limited_rotation(limits[0], direct[0] + delta * kDegrees);
        prepend_local(root, rig::rotation_about(joints[0], (final_rotation - direct[0]) / kDegrees));
      } else {
        const double channel = rig::even_bend_channel(limits[i], sign[i], side, solved.theta);
        final_rotation = rig::limited_rotation(limits[i], direct[i] + w * std::remainder(channel - direct[i], 360.0));
        // About the pivot the parent's rotation and stretch have already placed.
        const rig::Vec2 at = rig::transform_point(local(ids[i]), {});
        prepend_local(ids[i], rig::rotation_about(at, (final_rotation - direct[i]) / kDegrees));
      }
      instance_.nodes_[ids[i]].stretch *= 1 + w * (scale[i] - 1);
    }
    return true;
  }

  // End follow: the end Bone's child Bones turn toward the End Target's world rotation.
  void follow_end(const ConstraintRecord& record, double strength) noexcept {
    const double share = std::clamp(static_cast<double>(record.params[constraint_param::end_follow]), 0.0, 1.0) * strength;
    if (!(share > 0)) {
      return;
    }
    const std::uint32_t end = record.end_bone;
    const double goal = degrees_of(joint(record.end_target)) + record.params[constraint_param::end_offset];
    const auto count = static_cast<std::uint32_t>(instance_.nodes_.size());
    for (std::uint32_t child = end + 1; child < count; ++child) {
      if (instance_.nodes_[child].parent != end || !bone(child)) {
        continue;
      }
      const rig::Frame world = joint(child);
      const rig::Frame parent = joint(end);
      const auto parent_inverse = rig::inverse(parent);
      if (!parent_inverse) {
        continue;
      }
      const rig::Frame local_frame = rig::compose(*parent_inverse, world);
      const double sign = determinant(parent) < 0 ? -1 : 1;
      const rig::FollowTurn turned = rig::follow_rotation(limit_of(child), instance_.nodes_[child].rotate,
                                                          degrees_of(local_frame), degrees_of(world), goal, sign, share);
      prepend_local(child, rig::rotation_about(origin_of(local_frame), (turned.turned - turned.current) / kDegrees));
      refresh(child);
    }
  }

  Instance& instance_;
  const Character& character_;
  ConstraintState& state_;
  Pose& out_;
};

void run_constraints(Instance& instance, Pose& out) noexcept {
  ConstraintRunner(instance, out).run();
}

// --- Targets the game sets (Instance) ------------------------------------------------

bool Instance::set_target(std::string_view name, double x, double y) noexcept {
  const std::uint32_t node = character_->find_node(name);
  if (node == kNone) {
    return false;
  }
  TargetOverride& target = constraint_state_.overrides[node];
  target.position = true;
  target.x = x;
  target.y = y;
  constraint_state_.any_override = true;
  return true;
}

bool Instance::set_target_rotation(std::string_view name, double degrees) noexcept {
  const std::uint32_t node = character_->find_node(name);
  if (node == kNone) {
    return false;
  }
  TargetOverride& target = constraint_state_.overrides[node];
  target.rotation = true;
  target.degrees = degrees;
  constraint_state_.any_override = true;
  return true;
}

bool Instance::clear_target(std::string_view name) noexcept {
  const std::uint32_t node = character_->find_node(name);
  if (node == kNone) {
    return false;
  }
  constraint_state_.overrides[node] = TargetOverride{};
  constraint_state_.any_override = false;
  for (const TargetOverride& target : constraint_state_.overrides) {
    constraint_state_.any_override = constraint_state_.any_override || target.position || target.rotation;
  }
  return true;
}

void Instance::clear_targets() noexcept {
  std::fill(constraint_state_.overrides.begin(), constraint_state_.overrides.end(), TargetOverride{});
  constraint_state_.any_override = false;
}

}  // namespace vecto_runtime
