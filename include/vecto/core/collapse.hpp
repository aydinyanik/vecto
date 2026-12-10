#pragma once

#include "vecto/core/action_result.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/document_intents.hpp"

namespace vecto::core {
// Command payload, not retained evaluation state. Curves use selected-root local
// coordinates; their static transforms retain individual stroke/paint spaces.
struct CollapsedCurve final {
  PathIntent path;
  std::vector<AppearanceEntry> appearance;
  // Original-edge strokes may be editable children of their filled Knife piece.
  std::optional<std::size_t> parent_curve;
};
struct CollapsedBranch final {
  Uuid root;
  std::vector<CollapsedCurve> curves;
  double opacity{1.0};
  BlendMode blend_mode{BlendMode::normal};
  Visibility visibility{Visibility::inherit};
  // Point Generators retain their point output as authored, editable points.
  std::optional<PointCloudIntent> point_cloud;
};
} // namespace vecto::core
