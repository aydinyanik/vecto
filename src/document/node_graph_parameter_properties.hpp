#pragma once

#include "vecto/core/authored_property.hpp"

#include <span>

namespace vecto::core {

// Node-graph parameter descriptors (step 23): graph.<tag>.enabled and
// graph.<tag>.<node>.<field>. Their samples finalize as SampleFinalize::graph.
[[nodiscard]] std::span<const AuthoredProperty> node_graph_parameter_properties();
// For a graph descriptor's binding: whether it addresses an owner component
// (graph enabled, Number value, node inputs, vectors) rather than a node parameter.
[[nodiscard]] bool graph_component_binding(const PropertyBinding&) noexcept;
// valid_graph_parameter for a graph descriptor's binding.
[[nodiscard]] bool valid_bound_graph_parameter(const PropertyBinding&, const Document&, const Uuid& owner,
                                               const AnimationValue&);
// A Field node's image, path or point reference.
[[nodiscard]] bool bound_graph_field_reference(const PropertyBinding&, const Document&, const Uuid& owner) noexcept;

}  // namespace vecto::core
