#pragma once
#include "../document/node_graph_cloner_values.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "../application/generate_property_eligibility.hpp"
#include "cloner_placement_evaluator.hpp"
#include <cmath>
#include <span>

namespace vecto::core {
// Checks the expanded member budget before the native placement allocator.
[[nodiscard]] inline bool graph_cloner_within_budget(const GenerateModifierIntent& intent, const GraphGeometry& source,
    std::size_t& count) {
  count = intent.cloner_distribution == ClonerDistribution::grid
      ? (intent.cloner_grid_count_x == 0 && intent.cloner_grid_count_y == 0 ? 0 :
          std::size_t(std::max(1u, intent.cloner_grid_count_x)) * std::max(1u, intent.cloner_grid_count_y))
      : std::size_t(intent.cloner_radial_count) *
          (intent.cloner_radial_pattern == ClonerRadialPattern::rings ? intent.cloner_rows_count : 1);
  return source.members.empty() || count <= kMaximumClonerCount / source.members.size();
}

// One copy of every source member per placement; `copies[i]` is the clone index of `transforms[i]`.
inline std::optional<GraphValue> graph_cloner_members(const GraphGeometry& source,
    std::span<const AffineTransform> transforms, std::span<const std::uint32_t> copies, std::uint32_t count,
    const Uuid& node, std::string& error) {
  auto result = std::make_shared<GraphGeometry>();
  result->members.reserve(transforms.size() * source.members.size());
  for (std::size_t at = 0; at < transforms.size(); ++at) {
    const auto copy = std::to_string(copies[at]);
    for (const auto& member : source.members) {
      const auto matrix = compose(transforms[at], member.local_matrix);
      if (!std::isfinite(matrix.a) || !std::isfinite(matrix.b) || !std::isfinite(matrix.c) ||
          !std::isfinite(matrix.d) || !std::isfinite(matrix.tx) || !std::isfinite(matrix.ty)) {
        error = "Cloner produced an invalid transform.";
        return {};
      }
      auto instance = member; instance.local_matrix = matrix; instance.index = copies[at];
      instance.count = count;
      instance.point_namespace += "/cloner/" + node.text() + "/" + copy;
      if (member.instance) instance.instance = std::make_shared<const GraphInstancePlacement>(GraphInstancePlacement{
          member.instance->id + "/cloner/" + node.text() + "/" + copy, compose(transforms[at], member.instance->matrix)});
      result->members.push_back(std::move(instance));
    }
  }
  return GraphValue{GraphGeometryPtr{result}};
}

inline std::optional<GraphValue> evaluate_graph_cloner(const Document& document,
    const GenerateModifierIntent& intent, const GraphGeometry& source, const Uuid& node, std::string& error) {
  std::size_t count{};
  if (!graph_cloner_within_budget(intent, source, count)) {
    error = "Cloner exceeds the native member budget.";
    return {};
  }
  if (source.members.empty() || !count) return GraphValue{GraphGeometryPtr{std::make_shared<GraphGeometry>()}};
  const auto placements = evaluate_cloner_placements(document, intent, {});
  if (placements.warning) { error = *placements.warning; return {}; }
  std::vector<std::uint32_t> copies(placements.transforms.size());
  for (std::size_t copy = 0; copy < copies.size(); ++copy) copies[copy] = static_cast<std::uint32_t>(copy);
  return graph_cloner_members(source, placements.transforms, copies,
      static_cast<std::uint32_t>(placements.transforms.size()), node, error);
}
} // namespace vecto::core
