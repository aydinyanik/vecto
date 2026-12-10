// GAME-052: overrides game code sets on a node's local channels, and the deformation data
// set in effect (runtime/spec/format.md section 19).

#include "vecto_runtime/instance.hpp"

#include <algorithm>
#include <cmath>

namespace vecto_runtime {

namespace {

constexpr std::uint32_t kChannelCount = 3;

std::uint32_t channel_bit(BoneChannel channel) noexcept {
  return 1u << static_cast<std::uint32_t>(channel);
}

// The value blended into the sampled one: (1 - weight) * sampled + weight * override.
double blend(double sampled, double value, double weight) noexcept {
  return (1.0 - weight) * sampled + weight * value;
}

}  // namespace

bool Instance::set_bone_override(std::uint32_t node, BoneChannel channel, double x, double y,
                                 double weight) noexcept {
  const auto index = static_cast<std::uint32_t>(channel);
  if (node >= bone_overrides_.size() || index >= kChannelCount) {
    return false;
  }
  if (character_->node(node).kind == static_cast<std::uint32_t>(NodeKind::external_target)) {
    return false;
  }
  if (channel == BoneChannel::rotate) {
    y = 0.0;
  }
  if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(weight)) {
    return false;
  }
  BoneOverride& entry = bone_overrides_[node];
  if (entry.channels == 0) {
    ++bone_override_count_;
  }
  entry.channels |= channel_bit(channel);
  entry.value[index][0] = x;
  entry.value[index][1] = y;
  entry.weight[index] = std::clamp(weight, 0.0, 1.0);
  return true;
}

bool Instance::clear_bone_override(std::uint32_t node, BoneChannel channel) noexcept {
  if (node >= bone_overrides_.size() || static_cast<std::uint32_t>(channel) >= kChannelCount) {
    return false;
  }
  BoneOverride& entry = bone_overrides_[node];
  if ((entry.channels & channel_bit(channel)) == 0) {
    return false;
  }
  entry.channels &= ~channel_bit(channel);
  if (entry.channels == 0) {
    --bone_override_count_;
  }
  return true;
}

bool Instance::clear_bone_override(std::uint32_t node) noexcept {
  if (node >= bone_overrides_.size() || bone_overrides_[node].channels == 0) {
    return false;
  }
  bone_overrides_[node].channels = 0;
  --bone_override_count_;
  return true;
}

void Instance::clear_bone_overrides() noexcept {
  for (BoneOverride& entry : bone_overrides_) {
    entry.channels = 0;
  }
  bone_override_count_ = 0;
}

bool Instance::bone_overridden(std::uint32_t node) const noexcept {
  return node < bone_overrides_.size() && bone_overrides_[node].channels != 0;
}

void Instance::apply_bone_overrides() noexcept {
  if (bone_override_count_ == 0) {
    return;
  }
  for (std::size_t index = 0; index < bone_overrides_.size(); ++index) {
    const BoneOverride& entry = bone_overrides_[index];
    if (entry.channels == 0) {
      continue;
    }
    NodeState& node = nodes_[index];
    if ((entry.channels & channel_bit(BoneChannel::translate)) != 0) {
      const double weight = entry.weight[0];
      node.translate_x = blend(node.translate_x, entry.value[0][0], weight);
      node.translate_y = blend(node.translate_y, entry.value[0][1], weight);
    }
    if ((entry.channels & channel_bit(BoneChannel::rotate)) != 0) {
      node.rotate = blend(node.rotate, entry.value[1][0], entry.weight[1]);
    }
    if ((entry.channels & channel_bit(BoneChannel::scale)) != 0) {
      const double weight = entry.weight[2];
      node.scale_x = blend(node.scale_x, entry.value[2][0], weight);
      node.scale_y = blend(node.scale_y, entry.value[2][1], weight);
    }
  }
}

// Skinning-only mode skins a mesh by its weights when it has them (spec section 19.3).
bool Instance::skinning_only(std::uint32_t mesh) const noexcept {
  return deformation_ == Deformation::skinning && character_->mesh_skin(mesh) != kNone;
}

Deformation Instance::deformation_in_effect() const noexcept {
  bool live_mesh = false;
  bool corrections = false;
  bool skinning = false;
  for (std::uint32_t mesh = 0; mesh < character_->mesh_count(); ++mesh) {
    const bool solved = character_->mesh_solved(mesh) != kNone;
    const bool corrected = character_->mesh_corrections(mesh) != kNone;
    const bool skinned = character_->mesh_skin(mesh) != kNone;
    if (skinning_only(mesh)) {
      skinning = true;
    } else if (mesh_corrected(mesh)) {
      corrections = true;
    } else if (solved) {
      live_mesh = true;
    } else if (skinned || corrected) {
      skinning = true;
    }
  }
  const Deformation wanted = deformation_ == Deformation::automatic ? Deformation::live_mesh : deformation_;
  const bool has_wanted = (wanted == Deformation::live_mesh && live_mesh) ||
                          (wanted == Deformation::corrections && corrections) ||
                          (wanted == Deformation::skinning && skinning);
  if (has_wanted) {
    return wanted;
  }
  if (live_mesh) {
    return Deformation::live_mesh;
  }
  if (corrections) {
    return Deformation::corrections;
  }
  if (skinning) {
    return Deformation::skinning;
  }
  return Deformation::automatic;
}

}  // namespace vecto_runtime
