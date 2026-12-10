// GAME-022: controls the game sets and their mappings onto pose weights (runtime/spec/format.md,
// section "Controls, poses and paths"). The pose-set blend itself is in pose_sets.cpp and
// Path Follow in path_attachment.cpp.

#include "vecto_runtime/controls.hpp"

#include "vecto_runtime/instance.hpp"

#include "pose_sets.hpp"

#include <algorithm>

namespace vecto_runtime {

namespace {

// The control's value clamped to its range on one axis (a reversed range clamps too).
double clamped(const ControlRecord& control, bool y, double value) noexcept {
  const double minimum = y ? control.minimum_y : control.minimum_x;
  const double maximum = y ? control.maximum_y : control.maximum_x;
  return std::clamp(value, std::min(minimum, maximum), std::max(minimum, maximum));
}

// Vecto's Link Property chain onto a pose weight: Curve Map (range, straight curve, range),
// then Replace, Add to or Multiply with the weight below it.
double driven_weight(const PoseRecord& pose, double weight, double value) noexcept {
  const double in_min = pose.input_min;
  const double in_max = pose.input_max;
  const double t = std::clamp((value - in_min) / (in_max - in_min), 0.0, 1.0);
  const double start = pose.curve_start;
  const double y = start + (static_cast<double>(pose.curve_end) - start) * t;
  const double out_min = pose.output_min;
  const double mapped = out_min + y * (static_cast<double>(pose.output_max) - out_min);
  switch (static_cast<PoseDriveMode>(pose.mode)) {
    case PoseDriveMode::add:
      return weight + mapped;
    case PoseDriveMode::multiply:
      return weight * mapped;
    default:
      return mapped;
  }
}

}  // namespace

std::uint32_t find_control(const Character& character, std::string_view name) noexcept {
  for (std::uint32_t index = 0; index < character.control_count(); ++index) {
    if (character.string(character.control(index).name) == name) {
      return index;
    }
  }
  return kNone;
}

std::uint32_t control_slot_count(const Character& character) noexcept {
  return character.control_count() * 2 + character.pose_count() + character.constraint_count();
}

bool control_track_slot(const Character& character, const TrackRecord& track, std::uint32_t& slot) noexcept {
  if (track.target_kind == kControlTargetKind) {
    slot = track.target * 2 + (track.channel == kControlChannelValueY ? 1 : 0);
    return true;
  }
  if (track.target_kind == kPoseTargetKind) {
    slot = character.control_count() * 2 + track.target;
    return true;
  }
  if (track.target_kind == kConstraintTargetKind && track.channel == kConstraintChannelProgress) {
    slot = character.control_count() * 2 + character.pose_count() + track.target;
    return true;
  }
  return false;
}

double read_control_slot(const Character& character, const ControlState& state, std::uint32_t slot) noexcept {
  const std::uint32_t values = character.control_count() * 2;
  if (slot < values) {
    return state.value[slot];
  }
  if (slot < values + character.pose_count()) {
    return state.weight[slot - values];
  }
  const ConstraintRecord entry = character.constraint(slot - values - character.pose_count());
  return entry.target_count > 0 ? state.progress[entry.first_target] : 0.0;
}

void write_control_slot(const Character& character, ControlState& state, std::uint32_t slot, double value) noexcept {
  const std::uint32_t values = character.control_count() * 2;
  if (slot < values) {
    state.value[slot] = value;
    return;
  }
  if (slot < values + character.pose_count()) {
    state.weight[slot - values] = value;
    return;
  }
  const ConstraintRecord entry = character.constraint(slot - values - character.pose_count());
  for (std::uint32_t target = 0; target < entry.target_count; ++target) {
    state.progress[entry.first_target + target] = value;
  }
}

void ControlState::prepare(const Character& character) {
  const std::size_t controls = character.control_count();
  value.assign(controls * 2, 0.0);
  set.assign(controls, 0);
  set_value.assign(controls * 2, 0.0);
  weight.assign(character.pose_count(), 0.0);
  effective.assign(character.pose_count(), 0.0);
  progress.assign(character.constraint_target_count(), 0.0);
  follow.assign(character.constraint_target_count(), kNone);
  for (std::uint32_t index = 0; index < character.path_follow_count(); ++index) {
    follow[character.path_follow(index).constraint_target] = index;
  }
  const std::size_t targets = character.pose_target_count();
  incoming.assign(targets, 0.0);
  sum.assign(targets, 0.0);
  factor.assign(targets, 1.0);
  best.assign(targets, 0.0);
  winner.assign(targets, 0.0);
  active.assign(targets, 0);
  chosen.assign(targets, 0);
  neutral.assign(targets, 0);
  stamp.assign(targets, kNone);
  stored.assign(targets, 0.0);
  reset(character);
}

void ControlState::reset(const Character& character) noexcept {
  for (std::uint32_t index = 0; index < character.control_count(); ++index) {
    const ControlRecord control = character.control(index);
    value[std::size_t(index) * 2] = control.value_x;
    value[std::size_t(index) * 2 + 1] = control.value_y;
  }
  for (std::uint32_t index = 0; index < character.pose_count(); ++index) {
    weight[index] = character.pose(index).weight;
  }
  for (std::uint32_t index = 0; index < character.constraint_count(); ++index) {
    const ConstraintRecord entry = character.constraint(index);
    if (entry.kind != kConstraintKindPathFollow) {
      continue;
    }
    for (std::uint32_t target = 0; target < entry.target_count; ++target) {
      progress[entry.first_target + target] = entry.params[path_follow_param::progress];
    }
  }
}

void run_controls(Instance& instance) noexcept {
  const Character& character = *instance.character_;
  if (character.pose_count() == 0 && character.control_count() == 0) {
    return;
  }
  ControlState& state = instance.control_state_;
  // The game's values replace what the action put.
  for (std::uint32_t index = 0; index < character.control_count(); ++index) {
    if (state.set[index] != 0) {
      state.value[std::size_t(index) * 2] = state.set_value[std::size_t(index) * 2];
      state.value[std::size_t(index) * 2 + 1] = state.set_value[std::size_t(index) * 2 + 1];
    }
  }
  // Graph writes come before the pose blend in Vecto: controls set the weights first.
  for (std::uint32_t index = 0; index < character.pose_count(); ++index) {
    const PoseRecord pose = character.pose(index);
    double weight = state.weight[index];
    if (pose.control != kNone) {
      weight = driven_weight(pose, weight, state.value[std::size_t(pose.control) * 2 + pose.axis]);
    }
    state.effective[index] = weight;
  }
  blend_pose_sets(instance);
}

bool Instance::set_control(std::string_view name, double x) noexcept {
  const std::uint32_t index = find_control(*character_, name);
  if (index == kNone) {
    return false;
  }
  ControlState& state = control_state_;
  const double y = state.set[index] != 0 ? state.set_value[std::size_t(index) * 2 + 1]
                                         : state.value[std::size_t(index) * 2 + 1];
  return set_control(name, x, y);
}

bool Instance::set_control(std::string_view name, double x, double y) noexcept {
  const std::uint32_t index = find_control(*character_, name);
  if (index == kNone) {
    return false;
  }
  const ControlRecord control = character_->control(index);
  ControlState& state = control_state_;
  state.set[index] = 1;
  state.set_value[std::size_t(index) * 2] = clamped(control, false, x);
  state.set_value[std::size_t(index) * 2 + 1] = clamped(control, true, y);
  return true;
}

bool Instance::clear_control(std::string_view name) noexcept {
  const std::uint32_t index = find_control(*character_, name);
  if (index == kNone) {
    return false;
  }
  control_state_.set[index] = 0;
  return true;
}

void Instance::clear_controls() noexcept {
  std::fill(control_state_.set.begin(), control_state_.set.end(), std::uint8_t{0});
}

bool Instance::control_value(std::string_view name, double& x, double& y) const noexcept {
  const std::uint32_t index = find_control(*character_, name);
  if (index == kNone) {
    return false;
  }
  const ControlState& state = control_state_;
  const auto& source = state.set[index] != 0 ? state.set_value : state.value;
  x = source[std::size_t(index) * 2];
  y = source[std::size_t(index) * 2 + 1];
  return true;
}

}  // namespace vecto_runtime
