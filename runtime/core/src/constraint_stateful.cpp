// GAME-021: Spring, Delay and Spring Chain in the game runtime (constraint_stateful.hpp,
// runtime/spec/format.md section 14.6).
//
// Vecto integrates these tags frame by frame from the playback start: each frame's incoming
// pose is the target, moving linearly from the previous frame's, on substeps of at most
// 1/240 s. The runtime steps the same substep functions forward on a fixed rate instead
// (rig::secondary_step_rate), the target moving linearly from the previous pose's incoming
// pose to this one's, and finishes each pose with a partial step on a copy. When the game's
// frames last one Vecto frame and the rates agree (the exporter checks), both take the same
// steps toward the same targets.

#include "vecto_runtime/constraint_stateful.hpp"

#include "vecto_runtime/character.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>

namespace vecto_runtime {

namespace {

constexpr double kDegrees = 180.0 / std::numbers::pi;
constexpr double kRadians = std::numbers::pi / 180.0;
constexpr double kScaleEpsilon = 1e-12;
constexpr double kLongestPose = 0.25;  // seconds one pose steps at most
constexpr double kTickEpsilon = 1e-9;  // steps: a time this close to a step reaches it
constexpr std::uint32_t kMaxChainBones = 64;

double determinant(const rig::Frame& m) noexcept {
  return m.a * m.d - m.b * m.c;
}

rig::Vec2 linear(const rig::Frame& m, rig::Vec2 v) noexcept {
  return {m.a * v.x + m.c * v.y, m.b * v.x + m.d * v.y};
}

bool identity(const rig::Frame& m) noexcept {
  return m.a == 1 && m.b == 0 && m.c == 0 && m.d == 1 && m.tx == 0 && m.ty == 0;
}

// Position (pivot), rotation and scale of a world matrix (as constraint_program.cpp).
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

rig::Channels written_channels(std::uint32_t flags) noexcept {
  return {(flags & kConstraintPositionX) != 0, (flags & kConstraintPositionY) != 0, (flags & kConstraintRotation) != 0,
          (flags & kConstraintScaleX) != 0, (flags & kConstraintScaleY) != 0};
}

void pose_channels(const rig::Pose& pose, double out[5]) noexcept {
  out[0] = pose.position.x;
  out[1] = pose.position.y;
  out[2] = pose.rotation;
  out[3] = pose.scale.x;
  out[4] = pose.scale.y;
}

rig::SpringSettings spring_settings(const ConstraintRecord& record) noexcept {
  rig::SpringSettings settings;
  settings.omega = 2 * std::numbers::pi * static_cast<double>(record.params[stateful_param::frequency]);
  settings.damping = record.params[stateful_param::damping];
  settings.max_distance = record.params[stateful_param::max_distance];
  settings.max_angle = record.params[stateful_param::max_angle];
  settings.mask = written_channels(record.flags);
  return settings;
}

rig::ChainSettings chain_settings(const ConstraintRecord& record) noexcept {
  const float* p = record.params;
  rig::ChainSettings settings;
  settings.frequency_root = p[stateful_param::frequency_root];
  settings.frequency_tip = p[stateful_param::frequency_tip];
  settings.damping_root = p[stateful_param::damping_root];
  settings.damping_tip = p[stateful_param::damping_tip];
  settings.gravity_root = p[stateful_param::gravity_root];
  settings.gravity_tip = p[stateful_param::gravity_tip];
  settings.max_angle_root = p[stateful_param::max_angle_root];
  settings.max_angle_tip = p[stateful_param::max_angle_tip];
  settings.drag = p[stateful_param::drag];
  settings.stretch = p[stateful_param::stretch];
  return settings;
}

// Bones from the end Bone up to the owner, root first; 0 when the end is not below it.
std::uint32_t chain_length(const Character& character, const ConstraintRecord& record) noexcept {
  std::uint32_t bones = 1;
  for (std::uint32_t at = record.end_bone; at != record.owner; at = character.node(at).parent, ++bones) {
    if (at == kNone || bones > kMaxChainBones ||
        character.node(at).kind != static_cast<std::uint32_t>(NodeKind::bone)) {
      return 0;
    }
  }
  return bones;
}

}  // namespace

bool is_stateful_constraint(std::uint32_t kind) noexcept {
  return kind == static_cast<std::uint32_t>(ConstraintKind::spring) ||
         kind == static_cast<std::uint32_t>(ConstraintKind::delay) ||
         kind == static_cast<std::uint32_t>(ConstraintKind::spring_chain);
}

const char* stateful_constraint_problem(const Character& character, const ConstraintRecord& record) noexcept {
  if ((character.required_features() & feature::stateful_constraints) == 0) {
    return "a stateful entry needs feature bit 8 stateful_constraints";
  }
  const auto kind = static_cast<ConstraintKind>(record.kind);
  const bool chain = kind == ConstraintKind::spring_chain;
  const std::uint32_t allowed = chain ? kConstraintLocal
                                      : kConstraintPositionX | kConstraintPositionY | kConstraintRotation |
                                            kConstraintScaleX | kConstraintScaleY;
  if ((record.flags & ~allowed) != 0) {
    return "flags hold bits this kind does not use";
  }
  if (record.target_count != 0 || record.end_target != kNone || record.bend_target != kNone || record.axis != 0) {
    return "a stateful entry takes no targets and no axis";
  }
  if (chain ? (record.end_bone >= character.node_count() || chain_length(character, record) == 0)
            : record.end_bone != kNone) {
    return chain ? "a Spring Chain's end bone must be its owner bone or lie below it through bones, at most 64"
                 : "only a Spring Chain names an end bone";
  }
  if (chain && character.node(record.owner).kind != static_cast<std::uint32_t>(NodeKind::bone)) {
    return "a Spring Chain's owner must be a bone";
  }
  const float* p = record.params;
  std::uint32_t used = 0;
  bool valid = true;
  if (kind == ConstraintKind::spring) {
    used = 4;
    valid = p[0] > 0 && p[0] <= 1000 && p[1] >= 0 && p[1] <= 1000 && p[2] >= 0 && p[3] >= 0;
  } else if (kind == ConstraintKind::delay) {
    used = 1;
    valid = p[0] >= 0 && p[0] <= 60;
  } else {
    used = 12;
    valid = p[0] > 0 && p[0] <= 1000 && p[1] > 0 && p[1] <= 1000 && p[2] >= 0 && p[2] <= 1000 && p[3] >= 0 &&
            p[3] <= 1000 && p[6] >= 0 && p[7] >= 0 && p[9] >= 0 && p[10] >= 0 && p[10] <= 1 && p[11] >= 0 &&
            p[11] <= 60;
  }
  if (!valid) {
    return "params are out of range for this kind";
  }
  for (std::uint32_t index = used; index < kConstraintParamCount; ++index) {
    if (p[index] != 0) {
      return "unused params must be 0";
    }
  }
  return "";
}

// --- Per Instance state ---------------------------------------------------------------

void SecondaryMotion::advance(double seconds) noexcept {
  if (seconds > 0 && std::isfinite(seconds)) {
    pending_ += seconds;
  }
}

void SecondaryMotion::set_placement(double a, double b, double c, double d, double tx, double ty) noexcept {
  if (placed_ && teleport_distance_ > 0 && std::hypot(tx - placement_.tx, ty - placement_.ty) > teleport_distance_) {
    reset_ = true;
  }
  placement_ = {a, b, c, d, tx, ty};
  placed_ = true;
}

void SecondaryMotion::prepare(const Character& character) {
  const std::uint32_t count = character.constraint_count();
  entry_of_.assign(count, kNone);
  std::size_t ring = 0;
  std::size_t joints = 0;
  std::size_t bones = 0;
  for (std::uint32_t index = 0; index < count; ++index) {
    const ConstraintRecord record = character.constraint(index);
    if (!is_stateful_constraint(record.kind)) {
      continue;
    }
    Entry entry;
    entry.kind = record.kind;
    const auto kind = static_cast<ConstraintKind>(record.kind);
    if (kind == ConstraintKind::spring) {
      entry.rate = rig::secondary_step_rate(spring_settings(record).omega);
    } else if (kind == ConstraintKind::delay) {
      entry.first = ring;
      entry.count = static_cast<std::size_t>(
                        std::ceil(static_cast<double>(record.params[stateful_param::delay]) * entry.rate)) +
                    2;
      ring += entry.count;
    } else {
      const std::uint32_t length = chain_length(character, record);
      std::vector<rig::ChainSegment> segments(length);
      entry.rate = rig::secondary_step_rate(rig::chain_segments(chain_settings(record), segments));
      entry.first = joints;
      entry.count = length + 1;
      entry.bones = bones;
      joints += entry.count;
      bones += length;
    }
    entry_of_[index] = static_cast<std::uint32_t>(entries_.size());
    entries_.push_back(entry);
  }
  ring_.assign(ring * 5, 0.0);
  for (auto* list : {&joints_, &velocities_, &start_, &targets_, &from_joints_, &goal_, &scratch_joints_,
                     &scratch_velocities_, &steps_}) {
    list->assign(joints, {});
  }
  bones_.assign(bones, kNone);
  segments_.assign(bones, {});
  for (auto* list : {&low_, &high_, &rotations_, &stretches_, &incoming_}) {
    list->assign(bones, 0.0);
  }
  // The chains' bones, root first.
  for (std::uint32_t index = 0; index < count; ++index) {
    if (entry_of_[index] == kNone) {
      continue;
    }
    const Entry& entry = entries_[entry_of_[index]];
    const ConstraintRecord record = character.constraint(index);
    if (record.kind != static_cast<std::uint32_t>(ConstraintKind::spring_chain)) {
      continue;
    }
    std::uint32_t node = record.end_bone;
    for (std::size_t slot = entry.bones + entry.count - 1; slot-- > entry.bones;) {
      bones_[slot] = node;
      node = character.node(node).parent;
    }
  }
  pending_ = 0;
  reset_ = true;
}

// --- Stepping -------------------------------------------------------------------------

class SecondaryStepper final {
 public:
  SecondaryStepper(SecondaryMotion& motion, const Character& character, ConstraintHost& host,
                   const ConstraintRecord& record, SecondaryMotion::Entry& entry) noexcept
      : motion_(motion), character_(character), host_(host), record_(record), entry_(entry),
        seconds_(std::min(motion.pending_, kLongestPose)), restart_(motion.reset_ || !entry.rested) {}

  void run(double strength) noexcept {
    switch (static_cast<ConstraintKind>(record_.kind)) {
      case ConstraintKind::spring:
        spring(strength);
        break;
      case ConstraintKind::delay:
        delay(strength);
        break;
      default:
        chain(strength);
        break;
    }
  }

 private:
  using Entry = SecondaryMotion::Entry;

  // The fixed steps one pose takes: step i (1 to count) lies at share(i) of the way from the
  // previous pose (0) to this one (1).
  struct Steps {
    int count = 0;
    double phase = 0;
    double span = 1;
    double share(int i) const noexcept {
      return std::min((static_cast<double>(i) - phase) / span, 1.0);
    }
  };

  // This pose's steps; moves the entry's phase on.
  Steps take_steps() noexcept {
    Steps steps;
    if (!(seconds_ > 0)) {
      return steps;
    }
    steps.phase = entry_.phase;
    steps.span = seconds_ * entry_.rate;
    steps.count = static_cast<int>(std::floor(steps.phase + steps.span + kTickEpsilon));
    entry_.phase = std::max(0.0, steps.phase + steps.span - static_cast<double>(steps.count));
    if (entry_.phase < kTickEpsilon) {
      entry_.phase = 0;
    }
    return steps;
  }

  // Where world-space simulation happens: the game world.
  const rig::Frame& placement() const noexcept {
    return motion_.placement_;
  }

  // The owner's incoming world channels in the game world, rotation unwrapped about `near`.
  void incoming(double out[5], const double* near) const noexcept {
    pose_channels(channels_of(rig::compose(placement(), host_.host_joint(record_.owner))), out);
    if (near != nullptr) {
      out[2] = near[2] + std::remainder(out[2] - near[2], 360.0);
    }
  }

  // Moves the owner by the world-space change from channels `from` to `to` (a Spring's or a
  // Delay's result), as the program's other entries do: blended by Strength, the written
  // channels only, rotation by whole turns.
  void apply(const double from_channels[5], const double offset_position[2], double offset_rotation,
             const double offset_scale[2], double strength) noexcept {
    if (strength <= 0) {
      return;
    }
    const rig::Pose from{{from_channels[0], from_channels[1]}, from_channels[2], {from_channels[3], from_channels[4]}};
    rig::Pose to = from;
    to.position = {from.position.x + offset_position[0], from.position.y + offset_position[1]};
    to.rotation = from.rotation + offset_rotation;
    to.scale = {from.scale.x * offset_scale[0], from.scale.y * offset_scale[1]};
    const rig::Candidate candidate{to, 1};
    const rig::Pose constrained = rig::blend({&candidate, 1});
    const rig::Pose blended = rig::apply_strength(from, constrained, written_channels(record_.flags), strength, true);
    auto delta = channel_delta(from, blended);
    if (!delta) {
      return;
    }
    if (!identity(placement())) {
      const auto back = rig::inverse(placement());
      if (!back) {
        return;
      }
      delta = rig::compose(rig::compose(*back, *delta), placement());
    }
    (void)host_.host_prepend_world(record_.owner, *delta);
  }

  // --- Spring -----------------------------------------------------------------------

  void spring(double strength) noexcept {
    const rig::SpringSettings settings = spring_settings(record_);
    double goal[5];
    if (restart_) {
      incoming(goal, nullptr);
      for (int c = 0; c < 5; ++c) {
        entry_.position[c] = entry_.target[c] = entry_.from[c] = goal[c];
        entry_.velocity[c] = entry_.from_velocity[c] = 0;
      }
      entry_.phase = 0;
      entry_.rested = true;
    } else if (seconds_ > 0) {
      incoming(goal, entry_.from);
      for (int c = 0; c < 5; ++c) {
        entry_.from_velocity[c] = (goal[c] - entry_.from[c]) / seconds_;
      }
      const Steps steps = take_steps();
      const double h = 1.0 / entry_.rate;
      for (int i = 1; i <= steps.count; ++i) {
        const double share = steps.share(i);
        for (int c = 0; c < 5; ++c) {
          entry_.target[c] = entry_.from[c] + (goal[c] - entry_.from[c]) * share;
        }
        rig::spring_substep(entry_.position, entry_.velocity, entry_.target, entry_.from_velocity, settings, h);
      }
      for (int c = 0; c < 5; ++c) {
        entry_.from[c] = goal[c];
      }
    }
    // The result at this pose's time: a partial step on a copy when it lies between steps.
    double position[5];
    double velocity[5];
    const double* target = entry_.target;
    std::copy(entry_.position, entry_.position + 5, position);
    std::copy(entry_.velocity, entry_.velocity + 5, velocity);
    if (entry_.phase > 0) {
      rig::spring_substep(position, velocity, entry_.from, entry_.from_velocity, settings,
                          entry_.phase / entry_.rate);
      target = entry_.from;
    }
    double now[5];
    incoming(now, nullptr);
    const double offset_position[2] = {position[0] - target[0], position[1] - target[1]};
    const double offset_scale[2] = {std::abs(target[3]) > kScaleEpsilon ? position[3] / target[3] : 1.0,
                                    std::abs(target[4]) > kScaleEpsilon ? position[4] / target[4] : 1.0};
    apply(now, offset_position, position[2] - target[2], offset_scale, strength);
  }

  // --- Delay ------------------------------------------------------------------------

  double* slot(std::size_t back) noexcept {
    const std::size_t index = (entry_.head + entry_.count - back) % entry_.count;
    return &motion_.ring_[(entry_.first + index) * 5];
  }

  void push(const double channels[5]) noexcept {
    entry_.head = (entry_.head + 1) % entry_.count;
    std::copy(channels, channels + 5, &motion_.ring_[(entry_.first + entry_.head) * 5]);
    entry_.filled = std::min(entry_.filled + 1, entry_.count);
  }

  void delay(double strength) noexcept {
    double goal[5];
    if (restart_) {
      incoming(goal, nullptr);
      entry_.head = 0;
      entry_.filled = 0;
      push(goal);
      std::copy(goal, goal + 5, entry_.from);
      entry_.phase = 0;
      entry_.rested = true;
    } else if (seconds_ > 0) {
      incoming(goal, entry_.from);
      const Steps steps = take_steps();
      for (int i = 1; i <= steps.count; ++i) {
        const double share = steps.share(i);
        double at[5];
        for (int c = 0; c < 5; ++c) {
          at[c] = entry_.from[c] + (goal[c] - entry_.from[c]) * share;
        }
        push(at);
      }
      std::copy(goal, goal + 5, entry_.from);
    }
    // The incoming pose `delay` seconds ago: between recorded steps, or between the newest
    // step and now; never before the first step after a reset.
    const double* now = entry_.from;
    double past[5];
    double back = static_cast<double>(record_.params[stateful_param::delay]) * entry_.rate - entry_.phase;
    if (std::abs(back - std::round(back)) < 1e-6) {
      back = std::round(back);
    }
    if (back < 0) {
      const double share = -back / entry_.phase;  // phase > back's magnitude here
      const double* newest = slot(0);
      for (int c = 0; c < 5; ++c) {
        past[c] = newest[c] + (now[c] - newest[c]) * share;
      }
    } else {
      const auto whole = static_cast<std::size_t>(std::floor(back));
      const double share = back - static_cast<double>(whole);
      if (whole + 1 >= entry_.filled) {
        std::copy(slot(entry_.filled - 1), slot(entry_.filled - 1) + 5, past);
      } else {
        const double* later = slot(whole);
        const double* earlier = slot(whole + 1);
        for (int c = 0; c < 5; ++c) {
          past[c] = later[c] + (earlier[c] - later[c]) * share;
        }
      }
    }
    const rig::Channels mask = written_channels(record_.flags);
    double offset_position[2] = {0, 0};
    double offset_scale[2] = {1, 1};
    double offset_rotation = 0;
    if (mask.position_x) {
      offset_position[0] = past[0] - now[0];
    }
    if (mask.position_y) {
      offset_position[1] = past[1] - now[1];
    }
    if (mask.rotation) {
      offset_rotation = std::remainder(past[2] - now[2], 360.0);
    }
    if (mask.scale_x && std::abs(now[3]) > kScaleEpsilon) {
      offset_scale[0] = past[3] / now[3];
    }
    if (mask.scale_y && std::abs(now[4]) > kScaleEpsilon) {
      offset_scale[1] = past[4] / now[4];
    }
    double from[5];
    incoming(from, nullptr);
    apply(from, offset_position, offset_rotation, offset_scale, strength);
  }

  // --- Spring Chain -----------------------------------------------------------------

  // The bones' animated pose in the simulation space (the game world, or the root's parent
  // frame for a local chain): joints, the bend range each bone's limit allows, gravity.
  bool chain_pose(rig::Vec2* joints, double* low, double* high, rig::Vec2& down, const std::uint32_t* bones,
                  std::size_t count) const noexcept {
    const bool local = (record_.flags & kConstraintLocal) != 0;
    const rig::Frame parent = host_.host_parent_world(record_.owner);
    const auto space = local ? rig::inverse(parent) : std::optional<rig::Frame>{placement()};
    if (!space) {
      return false;
    }
    for (std::size_t i = 0; i < count; ++i) {
      const std::uint32_t bone = bones[i];
      const rig::Frame world = rig::compose(*space, host_.host_joint(bone));
      joints[i] = rig::transform_point(world, {});
      const NodeRecord node = character_.node(bone);
      double lowest = -std::numeric_limits<double>::infinity();
      double highest = std::numeric_limits<double>::infinity();
      if ((node.flags & kNodeFlagLimit) != 0) {
        const double lo = std::min(node.limit_min, node.limit_max);
        const double hi = std::max(node.limit_min, node.limit_max);
        const double centre = (lo + hi) / 2;
        const double rest = character_.bone_rest(bone);
        const double relative =
            std::clamp(centre + std::remainder(host_.host_rotation(bone) - rest - centre, 360.0), lo, hi);
        const rig::Frame oriented = rig::compose(*space, host_.host_parent_world(bone));
        const double sign = determinant(oriented) < 0 ? -1 : 1;
        lowest = sign * (lo - relative) * kRadians;
        highest = sign * (hi - relative) * kRadians;
        if (lowest > highest) {
          std::swap(lowest, highest);
        }
      }
      low[i] = lowest;
      high[i] = highest;
      if (i + 1 == count) {
        joints[count] = rig::transform_point(world, {node.length * host_.host_stretch(bone), 0});
      }
    }
    const double gravity = static_cast<double>(record_.params[stateful_param::gravity_angle]) * kRadians;
    const rig::Vec2 direction{std::cos(gravity), std::sin(gravity)};
    if (!motion_.world_gravity_) {
      down = linear(*space, direction);
    } else {
      // Down in the game world, as strong as character gravity would be there.
      const double size = std::sqrt(std::abs(determinant(placement())));
      const auto from_world = local ? rig::inverse(rig::compose(placement(), parent)) : std::optional<rig::Frame>{};
      const rig::Vec2 world{direction.x * size, direction.y * size};
      down = from_world ? linear(*from_world, world) : world;
    }
    return true;
  }

  void chain(double strength) noexcept {
    const std::size_t n = entry_.count - 1;  // segments
    rig::Vec2* p = &motion_.joints_[entry_.first];
    rig::Vec2* v = &motion_.velocities_[entry_.first];
    rig::Vec2* start = &motion_.start_[entry_.first];
    rig::Vec2* targets = &motion_.targets_[entry_.first];
    rig::Vec2* from = &motion_.from_joints_[entry_.first];
    rig::Vec2* goal = &motion_.goal_[entry_.first];
    rig::Vec2* step = &motion_.steps_[entry_.first];
    double* low = &motion_.low_[entry_.bones];
    double* high = &motion_.high_[entry_.bones];
    rig::ChainSegment* segments = &motion_.segments_[entry_.bones];
    const std::uint32_t* bones = &motion_.bones_[entry_.bones];
    rig::Vec2 down{0, 1};
    if (!chain_pose(goal, low, high, down, bones, n)) {
      return;
    }
    const rig::ChainSettings settings = chain_settings(record_);
    (void)rig::chain_segments(settings, {segments, n});
    const std::span<rig::Vec2> joints{p, n + 1};
    const std::span<rig::Vec2> velocities{v, n + 1};
    const std::span<rig::Vec2> scratch{start, n + 1};
    const double h = 1.0 / entry_.rate;
    if (restart_) {
      std::copy(goal, goal + n + 1, p);
      std::copy(goal, goal + n + 1, targets);
      std::copy(goal, goal + n + 1, from);
      std::fill(v, v + n + 1, rig::Vec2{});
      entry_.phase = 0;
      entry_.rested = true;
      // Pre-roll: hold the first pose so the chain settles under gravity.
      const double preroll =
          motion_.preroll_ >= 0 ? motion_.preroll_ : static_cast<double>(record_.params[stateful_param::pre_roll]);
      const auto held = static_cast<long long>(std::llround(preroll * entry_.rate));
      for (long long k = 0; k < held; ++k) {
        rig::spring_chain_substep(joints, velocities, scratch, {goal, n + 1}, {segments, n}, {low, n}, {high, n},
                                  down, settings, h);
      }
    } else if (seconds_ > 0) {
      const Steps steps = take_steps();
      for (int k = 1; k <= steps.count; ++k) {
        const double share = steps.share(k);
        for (std::size_t j = 0; j <= n; ++j) {
          step[j] = {rig::mix(from[j].x, goal[j].x, share), rig::mix(from[j].y, goal[j].y, share)};
        }
        rig::spring_chain_substep(joints, velocities, scratch, {step, n + 1}, {segments, n}, {low, n}, {high, n},
                                  down, settings, h);
        std::copy(step, step + n + 1, targets);
      }
      std::copy(goal, goal + n + 1, from);
    }
    // The result at this pose's time: a partial step on a copy when it lies between steps.
    const rig::Vec2* result = p;
    const rig::Vec2* animated = targets;
    if (entry_.phase > 0) {
      rig::Vec2* sp = &motion_.scratch_joints_[entry_.first];
      rig::Vec2* sv = &motion_.scratch_velocities_[entry_.first];
      std::copy(p, p + n + 1, sp);
      std::copy(v, v + n + 1, sv);
      rig::spring_chain_substep({sp, n + 1}, {sv, n + 1}, scratch, {from, n + 1}, {segments, n}, {low, n},
                                {high, n}, down, settings, entry_.phase / entry_.rate);
      result = sp;
      animated = from;
    }
    double* rotations = &motion_.rotations_[entry_.bones];
    double* stretches = &motion_.stretches_[entry_.bones];
    for (std::size_t i = 0; i < n; ++i) {
      rig::spring_chain_offset(result[i], result[i + 1], animated[i], animated[i + 1], rotations[i], stretches[i]);
    }
    offset_chain(bones, n, rotations, stretches, strength);
  }

  // Vecto's RigPoseSolver::offset_chain: each bone turns so its segment (to the next bone's
  // pivot, or along the end bone) lies at its incoming angle plus the result, and stretches.
  double segment(const std::uint32_t* bones, std::size_t n, std::size_t i) const noexcept {
    const rig::Frame world = host_.host_joint(bones[i]);
    const rig::Vec2 from{world.tx, world.ty};
    const rig::Vec2 to = i + 1 < n ? rig::Vec2{host_.host_joint(bones[i + 1]).tx, host_.host_joint(bones[i + 1]).ty}
                                   : rig::transform_point(world, {1, 0});
    return std::atan2(to.y - from.y, to.x - from.x);
  }

  void offset_chain(const std::uint32_t* bones, std::size_t n, const double* rotations, const double* stretches,
                    double strength) noexcept {
    if (n == 0 || strength <= 0) {
      return;
    }
    // A turn in the simulation space is the opposite turn in a mirrored one.
    const bool local = (record_.flags & kConstraintLocal) != 0;
    const double space = determinant(local ? host_.host_parent_world(record_.owner) : placement());
    const double orientation = space < 0 ? -1 : 1;
    double* before = &motion_.incoming_[entry_.bones];
    for (std::size_t i = 0; i < n; ++i) {
      before[i] = segment(bones, n, i);
    }
    for (std::size_t i = 0; i < n; ++i) {
      const std::uint32_t bone = bones[i];
      const double current = segment(bones, n, i);
      const double sign = determinant(host_.host_parent_world(bone)) < 0 ? -1 : 1;
      const double delta =
          sign * rig::wrap_radians(before[i] + orientation * strength * rotations[i] / kDegrees - current);
      host_.host_turn(bone, delta);
      host_.host_stretch_by(bone, 1 + strength * (stretches[i] - 1));
    }
  }

  SecondaryMotion& motion_;
  const Character& character_;
  ConstraintHost& host_;
  const ConstraintRecord& record_;
  Entry& entry_;
  double seconds_;
  bool restart_;
};

void run_stateful_constraint(SecondaryMotion& motion, const Character& character, ConstraintHost& host,
                             std::uint32_t index, const ConstraintRecord& record, double strength) noexcept {
  if (index >= motion.entry_of_.size() || motion.entry_of_[index] == kNone) {
    return;
  }
  SecondaryStepper(motion, character, host, record, motion.entries_[motion.entry_of_[index]]).run(strength);
}

}  // namespace vecto_runtime
