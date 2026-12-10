#pragma once

#include "vecto/core/graph_elements.hpp"

namespace vecto::core {
[[nodiscard]] std::size_t graph_endpoint(const PathElement&);
[[nodiscard]] bool graph_valid_position(Point, std::string& error);
[[nodiscard]] GraphAttributeValue graph_attribute_zero(const GraphAttributeValue&);
[[nodiscard]] bool graph_attribute_budget(const GraphGeometry&, std::string& error);
void graph_reverse_member_metadata(GraphGeometry::Member&);
// Each output element names its source point. Close elements repeat the first
// source point. All paths/point transforms are materialized in owner-local space.
[[nodiscard]] GraphGeometryPtr graph_remap_points(const GraphElementView&, CanonicalPath,
    std::span<const std::size_t> sources, std::string& error, std::span<const std::string> suffixes = {});
[[nodiscard]] GraphGeometryPtr graph_points_only(const GraphElementView&, std::span<const std::size_t>, std::string& error);
} // namespace vecto::core
