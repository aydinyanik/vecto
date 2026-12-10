#pragma once
#include "vecto/core/blend_evaluation.hpp"
#include "vecto/core/blend_profiles.hpp"
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/node_graph_native.hpp"
#include <algorithm>

namespace vecto::core {
inline bool graph_blend_property(std::string_view id) {
  return id == kBlendIntermediateCount || id == kBlendReverseA ||
      id == kBlendReverseB || id == kBlendReverseStacking;
}
inline void apply_graph_blend_values(BlendIntent& intent, const NativeGraphNodeType& type,
    const std::vector<AnimationValue>& values) {
  // Types and native bounds are validated by apply_values. Graph sources have
  // their own correspondence; native hierarchy anchors are deliberately absent.
  for (std::size_t i = 0; i < values.size(); ++i) {
    const auto& id = type.properties[i].id;
    if (id == kBlendIntermediateCount) intent.intermediate_count = std::uint32_t(std::get<std::int64_t>(values[i]));
    else if (id == kBlendReverseA) intent.reverse_a = std::get<bool>(values[i]);
    else if (id == kBlendReverseB) intent.reverse_b = std::get<bool>(values[i]);
    else if (id == kBlendReverseStacking) intent.reverse_stacking = std::get<bool>(values[i]);
  }
}
} // namespace vecto::core
