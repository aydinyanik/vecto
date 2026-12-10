#pragma once
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/node_graph_native.hpp"

#include <algorithm>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace vecto::core {
// Set Appearance (docs/features/node-graphs.md): marks the members of its input to be drawn
// with the node's fills, its strokes or both. The mark is the node's id, so editing the
// node's fills and strokes changes no geometry.
//
// `sockets` are the node's inputs by port. Selection is a Boolean or a Boolean element
// expression sampled once per curve; only selected curves take the look. The four value
// sockets (Fill Color, Fill Opacity, Stroke Color, Stroke Width) are plain values or element
// expressions sampled once per selected curve; an unwired one is an empty expression. Their
// values are published per member in `GraphGeometry::Member::appearance_values`.
//
// A member whose curves all fall into one part keeps its shared path. Otherwise it becomes one
// member per part: the unselected curves first, then one part per distinct set of values in the
// order their first curve appears, so later parts draw on top.
[[nodiscard]] std::optional<GraphValue> evaluate_graph_set_appearance(const PropertyGraphNode& node,
    const NativeGraphNodeType& type, const std::vector<AnimationValue>& values, const GraphGeometryPtr& input,
    std::span<const GraphValue> sockets, std::string& error);

// Carries the looks of `input` onto `output` when a node kept its members one to one (Bend and
// the deformers build fresh members). Nodes that make new shapes leave the looks behind.
inline void carry_graph_member_appearance(const GraphGeometry& input, GraphGeometry& output) {
  if (input.members.size() != output.members.size()) return;
  for (std::size_t index = 0; index < input.members.size(); ++index) {
    output.members[index].fill_appearance = input.members[index].fill_appearance;
    output.members[index].stroke_appearance = input.members[index].stroke_appearance;
    output.members[index].appearance_values = input.members[index].appearance_values;
  }
}
// Nodes that make a new shape from one source shape hand that shape's look to the result.
inline void carry_graph_member_look(const GraphGeometry::Member& source, GraphGeometry::Member& result) {
  result.fill_appearance = source.fill_appearance;
  result.stroke_appearance = source.stroke_appearance;
  result.appearance_values = source.appearance_values;
}
[[nodiscard]] inline bool graph_member_has_look(const GraphGeometry::Member& member) {
  return !member.fill_appearance.empty() || !member.stroke_appearance.empty();
}
// Nodes that merge several shapes into one result (Boolean, Bounds, aggregating Modifiers) give
// it the first look found among them, in input order: both halves and the per-shape values of
// that one shape. Null when no shape carries a look, which leaves the owner's.
[[nodiscard]] inline const GraphGeometry::Member* first_graph_member_look(
    std::span<const GraphGeometryPtr> inputs) {
  for (const auto& input : inputs) {
    if (!input) continue;
    const auto found = std::ranges::find_if(input->members, graph_member_has_look);
    if (found != input->members.end()) return &*found;
  }
  return nullptr;
}
[[nodiscard]] inline bool graph_geometry_has_appearance(const GraphGeometry& geometry) {
  return std::ranges::any_of(geometry.members, [](const GraphGeometry::Member& member) {
    return !member.fill_appearance.empty() || !member.stroke_appearance.empty();
  });
}
}  // namespace vecto::core
