#pragma once
// The Poses tag blend (vecto/core/rig_poses.hpp; painting-and-animation.md section 11):
// after animation samples and graph writes, each enabled Poses tag adds its weighted
// poses to the incoming values as neutral-relative deltas. Weights above a total of
// one normalize; Neutral holds the rest. Scale and stretch blend as factors; Booleans,
// choices and drawing selection pick the largest weight (Neutral keeps the incoming
// value; ties go to the earlier pose). Tags apply in stack order and compose.
#include "vecto/core/animation.hpp"

#include <cstdint>
#include <vector>

namespace vecto::core {
class Document;

// The values the Poses tags of `sampled` write, each the final value of its address.
[[nodiscard]] std::vector<AnimationSample> rig_pose_samples(const Document& sampled);
// Applies them to the snapshot; returns the written samples.
std::vector<AnimationSample> apply_rig_poses(Document& sampled, std::uint64_t revision);

}  // namespace vecto::core
