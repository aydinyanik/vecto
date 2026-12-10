#pragma once
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/node_graph_native.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "../geometry/point_math.hpp"

namespace vecto::core {
inline std::optional<GraphValue> evaluate_graph_bounds(const NativeGraphNodeType& type,
    const std::vector<AnimationValue>& values, const GraphGeometry& input, std::string& error) {
  const auto value = [&](std::string_view id) -> const AnimationValue& {
    return values[std::size_t(std::ranges::find(type.properties, id, &NativeGraphProperty::id) - type.properties.begin())];
  };
  Rect bounds; bool first = true;
  for (const auto& member : input.members) {
    if (member.path->elements.empty()) continue;
    const auto b = member.path->bounds;
    // Include degenerate bounds too: a line or point can acquire area via margins.
    for (const auto corner : {Point{b.x, b.y}, Point{b.x + b.width, b.y},
        Point{b.x + b.width, b.y + b.height}, Point{b.x, b.y + b.height}}) {
      const auto point = transform_point(member.local_matrix, corner);
      if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
        error = "Bounds input has non-finite geometry bounds."; return {};
      }
      geometry::point_math::include_point(bounds, first, point);
    }
  }
  auto output = std::make_shared<GraphGeometry>();
  if (!first) {
    const bool linked = std::get<bool>(value(kGraphBoundsLinkedMargins));
    const double top = std::get<double>(value(kGraphBoundsTop));
    const double left = linked ? top : std::get<double>(value(kGraphBoundsLeft));
    const double right = linked ? top : std::get<double>(value(kGraphBoundsRight));
    const double bottom = linked ? top : std::get<double>(value(kGraphBoundsBottom));
    bounds = {bounds.x - left, bounds.y - top,
        std::max(0., bounds.width + left + right), std::max(0., bounds.height + top + bottom)};
    const Point center{bounds.x + bounds.width * .5, bounds.y + bounds.height * .5};
    if (!std::isfinite(center.x) || !std::isfinite(center.y) || !std::isfinite(bounds.width) || !std::isfinite(bounds.height)) {
      error = "Bounds rectangle exceeds the finite geometry range."; return {};
    }
    auto path = make_rounded_rectangle_path(bounds.width, bounds.height, 0);
    if (!path.elements.empty()) output->members.push_back({std::make_shared<const CanonicalPath>(std::move(path)),
        {1, 0, 0, 1, center.x, center.y}});
  }
  return GraphValue{GraphGeometryPtr{output}};
}
}
