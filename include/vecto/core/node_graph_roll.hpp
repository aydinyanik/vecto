#pragma once
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/node_graph.hpp"

namespace vecto::core {
// Roll on Surface: the owner's outline rolls without slipping along the top of
// a ground outline. Rotation is 0 offset at Start X; travelling to Position.x
// pivots on successive contact points and settles onto uneven ground. Both
// outlines are owner-local; `owner` maps them into the owner's parent space,
// where the returned position and rotation (degrees) live.
struct GraphRollResult final { Point position; double rotation{}; };
[[nodiscard]] std::optional<GraphRollResult> graph_roll_on_surface(const GraphGeometry& shape, const GraphGeometry& ground,
    const TransformIntent& owner, Point position, double start_x, double start_rotation, std::string& error);
[[nodiscard]] std::vector<GraphWriteProperty> graph_roll_outputs();
} // namespace vecto::core
