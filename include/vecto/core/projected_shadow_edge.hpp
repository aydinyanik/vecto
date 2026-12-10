#pragma once
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string_view>

namespace vecto::core {
enum class ProjectedShadowEdge : std::uint8_t { bottom, top, left, right };
[[nodiscard]] constexpr std::string_view projected_shadow_edge_name(ProjectedShadowEdge edge) noexcept {
  switch (edge) {
    case ProjectedShadowEdge::bottom: return "bottom";
    case ProjectedShadowEdge::top: return "top";
    case ProjectedShadowEdge::left: return "left";
    case ProjectedShadowEdge::right: return "right";
  }
  return {};
}
[[nodiscard]] constexpr std::optional<ProjectedShadowEdge> parse_projected_shadow_edge(std::string_view name) noexcept {
  for (auto edge : {ProjectedShadowEdge::bottom, ProjectedShadowEdge::top,
                    ProjectedShadowEdge::left, ProjectedShadowEdge::right})
    if (projected_shadow_edge_name(edge) == name) return edge;
  return std::nullopt;
}
}  // namespace vecto::core
