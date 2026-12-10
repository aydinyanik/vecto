#pragma once
#include "vecto/core/document_primitives.hpp"

#include <string>
#include <vector>

namespace vecto::core {
class Document;

// One IK Chain tag's solve, published by the constraint pass (object_constraint_pass.hpp).
struct RigChainResult final {
  Uuid tag, root, end;
  std::vector<Uuid> bones;  // root .. end (rig_chain_bones); empty when the route is invalid
  // Per bone: final local rotation channel (degrees) after solve, blend and limits.
  std::vector<double> rotations;
  // Per bone: blended solver length factor (Stretch Distribution and compression),
  // on top of the bone's manual stretch.
  std::vector<double> stretches;
  // End-rotation follow (IkChainSettings::end_follow): the end Bone's child Bones the
  // End Target turned, and their final local rotation channels (degrees).
  std::vector<Uuid> followers;
  std::vector<double> follower_rotations;
  double residual{};    // artboard-space distance from the chain tip to the End Target
  Point tip{}, target{}; // artboard space, for overlays and diagnostics
  std::string problem;  // non-empty: chain not solved (Direct pose kept)
  bool direct{};        // disabled or zero Strength: Direct pose, no solve (tip/target unset)
};

[[nodiscard]] bool has_rig(const Document&) noexcept;
}  // namespace vecto::core
