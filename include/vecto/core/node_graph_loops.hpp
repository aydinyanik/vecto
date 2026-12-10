#pragma once
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/graph_geometry.hpp"
#include <functional>

namespace vecto::core {
inline constexpr std::size_t kGraphLoopIterations = 100000;
inline constexpr std::size_t kGraphLoopWork = 1000000;
inline constexpr std::size_t kGraphLoopElements = 200000;
struct GraphGeometryProperty final {
  std::string_view id, label;
  GraphSocketType type;
};
inline constexpr std::array<GraphGeometryProperty, 12> kGraphGeometryProperties{{
    {"position", "Position", GraphSocketType::vector2},
    {"count", "Point Count", GraphSocketType::integer},
    {"id", "Stable Point ID", GraphSocketType::string},
    {"rotation", "Rotation", GraphSocketType::number},
    {"scale", "Scale", GraphSocketType::vector2},
    {"value", "Value", GraphSocketType::number},
    {"opacity", "Opacity", GraphSocketType::number},
    {"color", "Color", GraphSocketType::color},
    {"hue", "Hue", GraphSocketType::number},
    {"saturation", "Saturation", GraphSocketType::number},
    {"lightness", "Lightness", GraphSocketType::number},
    {"progress", "Point Progress", GraphSocketType::number}}};
[[nodiscard]] std::vector<GraphSocketDefinition> graph_loop_sockets(const PropertyGraphNode&, bool outputs);
void configure_graph_loop(PropertyGraphNode&);
[[nodiscard]] std::pair<PropertyGraphNode, PropertyGraphNode> make_graph_loop(Point position = {});
// Scope is outermost first; a boundary End publishes in its parent's scope.
[[nodiscard]] std::vector<Uuid> graph_loop_scope(const NodeGraphTag&, const Uuid&, std::string& error);
[[nodiscard]] bool valid_graph_loops(const NodeGraphTag&);
[[nodiscard]] std::vector<Uuid> graph_loop_selection(const NodeGraphTag&, std::span<const Uuid>, bool include_viewers = true);
[[nodiscard]] std::optional<GraphValue> graph_loop_input(const PropertyGraphNode&, std::size_t,
    std::optional<GraphValue>, std::string& error);
struct GraphLoopPoint final {
  PointCloudPoint attributes;
  std::string id;
  std::size_t member{}, element{};
  Uuid anchor{};
};
[[nodiscard]] std::vector<GraphLoopPoint> graph_loop_points(const GraphGeometry&, std::string& error);
[[nodiscard]] std::optional<GraphValue> graph_geometry_property(std::span<const GraphLoopPoint>, std::size_t index,
    std::string_view property, std::string& error);
[[nodiscard]] GraphGeometryPtr graph_set_point_position(const GraphGeometry&, std::size_t, Point, std::string& error);
} // namespace vecto::core
