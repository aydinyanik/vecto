#pragma once

#include "vecto/core/document_value_types.hpp"

#include <string>
#include <unordered_map>

namespace vecto::core::detail {

// Evaluation-only state of a sampled frame, kept beside its intent stores so no
// authored struct carries it. Never authored, persisted, compared or keyed, so
// Attributes and keying keep reading the authored and sampled values.
struct FrameState final {
  // solve_object_constraints: Bone limits and stretch frames, IK chains and
  // constraint tags, outermost in each node's input space.
  std::unordered_map<Uuid, AffineTransform> rig;
  // solve_object_constraints: every Bone's total length factor (manual stretch times IK stretch).
  std::unordered_map<Uuid, double> rig_stretch;
  // solve_object_constraints: Landmark tags' Z offset of a 3-D node, outermost in its input space
  // (motion-tracking.md 6.2; the XY part lives in `rig`, which is a 2-D mapping).
  std::unordered_map<Uuid, double> rig_depth;
  // sample_alembic_references: held-pose and missing-source status per proxy.
  std::unordered_map<Uuid, std::string> alembic_diagnostics;
};

}  // namespace vecto::core::detail
