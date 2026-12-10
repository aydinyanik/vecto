#pragma once
#include "vecto/core/node_graph_native.hpp"
#include "vecto/core/primitive_field_targets.hpp"

namespace vecto::core {
// Discovered from native factories and the shared authored-property registry.
// No per-primitive graph registration, settings table, or geometry implementation.
[[nodiscard]] std::span<const NativeGraphNodeType> graph_primitive_types();
[[nodiscard]] const NativeGraphNodeType* graph_primitive_type(std::string_view);
[[nodiscard]] bool configure_graph_primitive(PropertyGraphNode&, std::string_view type);
[[nodiscard]] bool valid_graph_primitive(const PropertyGraphNode&);
// The settings of Primitive node `node` that take a Field (MAT-012b): those a scene primitive
// of its kind and settings takes one on, in inspector order. Empty for other nodes.
[[nodiscard]] std::vector<PrimitiveFieldTarget> graph_primitive_field_targets(const PropertyGraphNode&);
// The scene primitive a Primitive node's settings describe; empty for other nodes.
[[nodiscard]] std::optional<PrimitiveIntent> graph_primitive_intent(const PropertyGraphNode&);
[[nodiscard]] std::vector<bool> graph_primitive_visible_properties(const PropertyGraphNode&);
[[nodiscard]] bool valid_graph_primitive_value(const PropertyGraphNode&, std::string_view, const AnimationValue&);
[[nodiscard]] std::optional<GraphValue> evaluate_graph_primitive(const PropertyGraphNode&,
    const std::vector<GraphValue>& inputs, std::string& error);
// The Primitive node's source object set to the node's settings, in a private
// document; empty when the type is unknown or a setting is invalid.
[[nodiscard]] std::optional<Document> configured_graph_primitive(const PropertyGraphNode&,
    const std::vector<AnimationValue>& settings);
// The primitive object of that private document for Primitive type `type`; empty when unknown.
[[nodiscard]] Uuid graph_primitive_object(std::string_view type);
}
