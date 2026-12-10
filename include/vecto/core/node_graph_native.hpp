#pragma once
#include "vecto/core/node_graph.hpp"
#include <memory>

namespace vecto::core {
inline constexpr std::string_view kGraphBoundsLinkedMargins = "bounds.linked_margins";
inline constexpr std::string_view kGraphBoundsTop = "bounds.top";
inline constexpr std::string_view kGraphBoundsLeft = "bounds.left";
inline constexpr std::string_view kGraphBoundsRight = "bounds.right";
inline constexpr std::string_view kGraphBoundsBottom = "bounds.bottom";
// Set Appearance: which halves of the incoming look the node replaces with its own.
inline constexpr std::string_view kGraphSetAppearanceFill = "set_appearance.set_fill";
inline constexpr std::string_view kGraphSetAppearanceStroke = "set_appearance.set_stroke";

// Shared native property schema; geometry sockets are ordered before settings.
struct NativeGraphProperty {
  std::string id, label;
  AnimationValue initial;
  std::string choices{};
  double minimum{}, maximum{}, step{1};
  // Shown names of `choices`, '|'-separated in the same order; empty when the UI names them
  // itself. Lets one field show different mode names per node kind.
  std::string choice_labels{};
};
struct NativeGraphNodeType {
  std::string id, label;
  std::vector<NativeGraphProperty> properties;
};
// Retain this handle while using a schema or any of its property references.
[[nodiscard]] std::shared_ptr<const NativeGraphNodeType> graph_native_type(const PropertyGraphNode&);
[[nodiscard]] bool configure_graph_native(PropertyGraphNode&, std::string_view type);
[[nodiscard]] bool valid_graph_native(const PropertyGraphNode&);
[[nodiscard]] std::vector<bool> graph_native_visible_properties(const PropertyGraphNode&);
[[nodiscard]] bool valid_graph_native_value(const PropertyGraphNode&, std::string_view, const AnimationValue&);
// `fields`: the Fields wired into a Bend or deformer Modifier node's sockets (MAT-012), which
// its deformation reads (node_graph_bend.hpp); a node's Field inputs are otherwise ignored.
class GraphDeformerFields;
[[nodiscard]] std::optional<GraphValue> evaluate_graph_native(const PropertyGraphNode&,
    const std::vector<GraphValue>& inputs, std::string& error, double time_seconds = 0,
    const GeometryEvaluationContext& context = {}, GraphDeformerFields* fields = nullptr);
// A native node's source object set to the node's settings, in a private
// document that evaluation reads. Empty when the node has no native source or
// a setting is invalid.
struct GraphNativeSource final {
  Document document;
  Uuid owner, stroke;
  const NativeGraphNodeType* type{};
};
[[nodiscard]] std::optional<GraphNativeSource> configured_graph_native_source(
    const PropertyGraphNode&, const std::vector<AnimationValue>& settings);
// Every native property name of the built-in node types, as one sorted list;
// node-graph addresses bind a native property by its position in it.
[[nodiscard]] std::optional<std::uint32_t> graph_native_property_name_index(std::string_view) noexcept;
[[nodiscard]] std::string_view graph_native_property_name(std::uint32_t index) noexcept;
[[nodiscard]] inline std::size_t graph_native_property_index(const PropertyGraphNode& node, std::string_view field) {
  return graph_property_port(node, field) - graph_native_input_count(node);
}
}
