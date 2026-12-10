// GAME-022: the pose-set blend (runtime/spec/format.md, section "Controls, poses and paths").
// It follows Vecto's Poses tag blend (src/evaluation/rig_pose_layer.cpp) step for step: weights
// clamped to [0, 1], normalized above a total of one and scaled by the set's Strength; Neutral
// holds the rest. Added channels move by weighted differences from Neutral, scale and stretch
// by weighted factors, and visibility switches to the pose with the largest weight.

#include "pose_sets.hpp"

#include "vecto_runtime/instance.hpp"

#include <algorithm>
#include <cmath>

namespace vecto_runtime {

class PoseSetRunner final {
 public:
  explicit PoseSetRunner(Instance& instance)
      : instance_(instance), character_(*instance.character_), state_(instance.control_state_) {}

  void run() noexcept {
    for (std::uint32_t index = 0; index < character_.pose_set_count(); ++index) {
      blend(character_.pose_set(index));
    }
  }

 private:
  double read(const PoseTargetRecord& target) const noexcept {
    if (target.target_kind == static_cast<std::uint32_t>(TargetKind::slot)) {
      return instance_.slots_[target.target].visible ? 1.0 : 0.0;
    }
    const Instance::NodeState& node = instance_.nodes_[target.target];
    switch (static_cast<Channel>(target.channel)) {
      case Channel::translate_x:
        return node.translate_x;
      case Channel::translate_y:
        return node.translate_y;
      case Channel::rotate:
        return node.rotate;
      case Channel::scale_x:
        return node.scale_x;
      case Channel::scale_y:
        return node.scale_y;
      default:
        return node.stretch;
    }
  }

  void write(const PoseTargetRecord& target, double value) noexcept {
    if (target.target_kind == static_cast<std::uint32_t>(TargetKind::slot)) {
      instance_.slots_[target.target].visible = value >= 0.5;
      return;
    }
    Instance::NodeState& node = instance_.nodes_[target.target];
    switch (static_cast<Channel>(target.channel)) {
      case Channel::translate_x:
        node.translate_x = value;
        break;
      case Channel::translate_y:
        node.translate_y = value;
        break;
      case Channel::rotate:
        node.rotate = value;
        break;
      case Channel::scale_x:
        node.scale_x = value;
        break;
      case Channel::scale_y:
        node.scale_y = value;
        break;
      default:
        node.stretch = value;
        break;
    }
  }

  // Vecto keeps the incoming value when the result does not differ from it noticeably.
  static bool differs(double a, double b) noexcept {
    return std::abs(a - b) > 1e-7 * std::max({1.0, std::abs(a), std::abs(b)});
  }

  static bool factor_blend(const PoseTargetRecord& target) noexcept {
    return target.blend == static_cast<std::uint32_t>(PoseBlend::multiply) && std::abs(target.neutral) > 1e-12;
  }

  void blend(const PoseSetRecord& set) noexcept {
    if (!(set.strength > 0) || set.pose_count == 0) {
      return;
    }
    double total = 0;
    for (std::uint32_t pose = set.first_pose; pose < set.first_pose + set.pose_count; ++pose) {
      total += std::clamp(state_.effective[pose], 0.0, 1.0);
    }
    if (!(total > 0)) {
      return;
    }
    const double scale = (total > 1 ? 1 / total : 1) * std::clamp(static_cast<double>(set.strength), 0.0, 1.0);
    const double residual = std::max(0.0, 1 - total * scale);
    const std::uint32_t first = set.first_target;
    const std::uint32_t end = set.first_target + set.target_count;
    for (std::uint32_t target = first; target < end; ++target) {
      const PoseTargetRecord record = character_.pose_target(target);
      const double incoming = read(record);
      state_.incoming[target] = incoming;
      state_.sum[target] = factor_blend(record) ? 0.0 : incoming;
      state_.factor[target] = 1.0;
      state_.best[target] = residual;
      state_.active[target] = 0;
      state_.chosen[target] = 0;
      state_.neutral[target] = 1;
      state_.stamp[target] = kNone;
    }
    for (std::uint32_t pose = set.first_pose; pose < set.first_pose + set.pose_count; ++pose) {
      const double weight = std::clamp(state_.effective[pose], 0.0, 1.0) * scale;
      if (!(weight > 0)) {
        continue;
      }
      const PoseRecord record = character_.pose(pose);
      // Continuous channels accumulate in pose order, as Vecto's contributions do.
      for (std::uint32_t index = 0; index < record.value_count; ++index) {
        const PoseValueRecord value = character_.pose_value(record.first_value + index);
        const PoseTargetRecord target = character_.pose_target(value.target);
        state_.active[value.target] = 1;
        state_.stamp[value.target] = pose;
        state_.stored[value.target] = value.value;
        if (target.blend == static_cast<std::uint32_t>(PoseBlend::step)) {
          continue;
        }
        const double neutral = target.neutral;
        const double stored = value.value;
        if (factor_blend(target)) {
          const double ratio = stored / neutral;
          if (ratio > 0) {
            state_.factor[value.target] *= std::pow(ratio, weight);
          } else {
            state_.sum[value.target] += weight * (stored - neutral);
          }
        } else {
          state_.sum[value.target] += weight * (stored - neutral);
        }
      }
      // Step channels: every active pose competes, also one that leaves the channel at Neutral.
      for (std::uint32_t target = first; target < end; ++target) {
        if (character_.pose_target(target).blend != static_cast<std::uint32_t>(PoseBlend::step)) {
          continue;
        }
        if (weight > state_.best[target] || (state_.neutral[target] != 0 && weight >= state_.best[target])) {
          state_.best[target] = weight;
          state_.neutral[target] = 0;
          state_.chosen[target] = state_.stamp[target] == pose ? 1 : 0;
          state_.winner[target] = state_.stored[target];
        }
      }
    }
    for (std::uint32_t target = first; target < end; ++target) {
      if (state_.active[target] == 0) {
        continue;
      }
      const PoseTargetRecord record = character_.pose_target(target);
      const double incoming = state_.incoming[target];
      double result = incoming;
      if (record.blend == static_cast<std::uint32_t>(PoseBlend::step)) {
        if (state_.chosen[target] == 0) {
          continue;
        }
        result = state_.winner[target];
      } else if (factor_blend(record)) {
        result = incoming * state_.factor[target] + state_.sum[target];
      } else {
        result = state_.sum[target];
      }
      if (differs(result, incoming)) {
        write(record, result);
      }
    }
  }

  Instance& instance_;
  const Character& character_;
  ControlState& state_;
};

void blend_pose_sets(Instance& instance) noexcept {
  PoseSetRunner(instance).run();
}

}  // namespace vecto_runtime
