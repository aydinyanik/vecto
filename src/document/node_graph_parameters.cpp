#include "vecto/core/node_graph.hpp"
#include "vecto/core/authored_property.hpp"
#include "node_graph_parameter_properties.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include <cmath>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
// Node-graph addresses resolve through their descriptors
// (node_graph_parameter_properties.cpp); empty for any other address.
PropertyBinding graph_binding(std::string_view property) noexcept {
  auto binding = bind_authored_property(property);
  return binding && binding.property->finalize == SampleFinalize::graph ? binding : PropertyBinding{};
}
}
std::string graph_parameter_property(const Uuid& tag, const Uuid& node, std::string_view field) {
  return std::string(kNodeGraphPrefix) + tag.text() + '.' + node.text() + '.' + std::string(field);
}
std::string graph_boolean_property(const Uuid& tag, const Uuid& node, std::size_t port) {
  return graph_parameter_property(tag, node, "boolean." + std::to_string(port));
}
std::optional<AnimationValue> graph_parameter_base(const Document& doc, const Uuid& owner, std::string_view field) {
  const auto binding = graph_binding(field);
  if (!binding || graph_component_binding(binding)) return {};
  return bound_value(binding, doc, owner);
}
bool graph_field_reference_parameter(const Document& doc, const Uuid& owner, std::string_view property) {
  const auto binding = graph_binding(property);
  return binding && bound_graph_field_reference(binding, doc, owner);
}
bool valid_graph_parameter(const Document& doc, const AnimationPropertyAddress& address, const AnimationValue& value) {
  // An FX node's parameter (effect.<member>.<field>, graph_effects.hpp): its FX field's type and bounds.
  if (address.property.starts_with("effect.")) {
    const auto binding = bind_authored_property(address.property);
    const auto base = animation_base_value(doc, address.owner, address.property);
    return binding && base && base->index() == value.index() && binding.property->accepts(value);
  }
  if (const auto binding = graph_binding(address.property)) return valid_bound_graph_parameter(binding, doc, address.owner, value);
  // Other graph addresses, such as components of a graph color, are never valid
  // on socket or native nodes.
  const std::string_view property = address.property;
  constexpr std::size_t id = 36, tail = kNodeGraphPrefix.size() + 2 * (id + 1);
  if (property.starts_with(kNodeGraphPrefix) && property.size() > tail && property[tail - id - 2] == '.' && property[tail - 1] == '.')
    for (const auto& graph : graph_scopes(doc, address.owner))
      for (const auto& node : graph.nodes)
        if (node.settings_source.empty() && graph.id.text() == property.substr(kNodeGraphPrefix.size(), id) &&
            node.id.text() == property.substr(tail - id - 1, id) &&
             (graph_has_socket_controls(node.kind) || graph_is_group(node.kind) || node.kind == PropertyGraphNodeKind::group_value ||
             graph_is_native(node.kind))) return false;
  const auto base = animation_base_value(doc, address.owner, address.property);
  if (!base || base->index() != value.index()) return false;
  if (const auto* n = std::get_if<double>(&value)) return std::isfinite(*n) && *n >= -100000. && *n <= 100000.;
  if (const auto* n = std::get_if<std::int64_t>(&value)) return *n >= -2147483648LL && *n <= 2147483647LL;
  return std::holds_alternative<bool>(value);
}
} // namespace vecto::core
