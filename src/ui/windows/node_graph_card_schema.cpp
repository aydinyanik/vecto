#include "node_graph_card_schema.hpp"
#include "node_graph_native_controls.hpp"
#include "node_graph_socket_rows.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {
bool painted_card_kind(core::PropertyGraphNodeKind kind) {
  using K = core::PropertyGraphNodeKind;
  if (node_graph_socket_card(kind)) return true;
  if (kind == K::primitive || kind == K::noise || kind == K::field || kind == K::field_list || kind == K::effector_list ||
      core::graph_geometry_input_count(kind) || core::graph_is_vector_math(kind)) return true;
  switch (core::graph_node_family(kind)) {
    case K::number: case K::integer: case K::boolean: case K::string: case K::geometry_output:
    case K::time_frame: case K::add: case K::logical_and: case K::equal: case K::select:
    case K::to_number: case K::vector2: case K::vector3: case K::vector_x:
    case K::vector3_x: case K::vector3_y: case K::vector3_z: case K::color: case K::color_red:
    case K::concatenate: case K::substring: case K::replace: case K::trim:
    case K::uppercase: case K::string_length: case K::to_string: case K::format:
    case K::output_geometry: case K::output_particles: case K::viewer: case K::curve_map: return true;
    case K::emit_particles: case K::collect_emitters: case K::initialize_particles:
    case K::simulate_particles: case K::particle_attribute: case K::instance_particles: return true;
    default: return false;
  }
}
std::string node_graph_card_field_label(const core::PropertyGraphNode& node, const core::NativeGraphProperty& spec) {
  if (core::graph_is_vector_math(node.kind)) {
    if (spec.id.starts_with("vector.") && spec.id.size() == 10)
      return "Vector " + std::to_string(spec.id[7] - '0' + 1) + " " + spec.label;
    if (spec.id == "input.3") return std::string(core::graph_input_label(node.kind, 3));
  }
  return spec.label;
}
std::string_view node_graph_string_help(core::PropertyGraphNodeKind kind, std::size_t port) {
  return kind == core::PropertyGraphNodeKind::format && port == 0 ?
      "Template: {0} through {3}; {0:.2f} for decimal places; {0:04d} for padded integers. Escape braces with {{ and }}." :
      "UTF-8 text. Connected inputs override this animated default without replacing it.";
}
void update_node_graph_card_field_spec(const core::PropertyGraphNode& node,
    core::NativeGraphProperty& spec, std::optional<std::size_t> port) {
  if (core::graph_is_native(node.kind) || core::graph_is_vector_math(node.kind) || node.kind == core::PropertyGraphNodeKind::curve_map || !port) return;
  spec.label = std::string(core::graph_input_label(node.kind, *port));
  if (spec.id.starts_with("input.")) {
    const auto value = core::graph_input_defaults(node.kind)[*port];
    spec.initial = std::holds_alternative<std::int64_t>(spec.initial) ? core::AnimationValue{std::int64_t(value)} : core::AnimationValue{value};
  }
}
std::vector<NodeGraphCardField> node_graph_card_fields(const core::PropertyGraphNode& node) {
  using K = core::PropertyGraphNodeKind;
  std::vector<NodeGraphCardField> result;
  if (node_graph_socket_card(node.kind) && !core::graph_has_target(node.kind)) return result;
  if (node.kind == K::curve_map) {
    for (std::size_t i = 0; i < curve_map_controls().properties.size(); ++i)
      result.push_back({curve_map_controls().properties[i], i == 0 ? std::optional<std::size_t>{0} : std::nullopt});
    return result;
  }
  if (const auto type = core::graph_native_type(node)) {
    for (std::size_t i = 0; i < type->properties.size(); ++i)
      result.push_back({type->properties[i], core::graph_native_input_count(node) + i});
    return result;
  }
  const auto add = [&](std::string id, std::string label, core::AnimationValue value,
      std::optional<std::size_t> port = {}, std::string choices = {}, double low = -100000, double high = 100000) {
    result.push_back({{std::move(id), std::move(label), std::move(value), std::move(choices), low, high, 1}, port});
  };
  if (core::graph_has_reference(node.kind)) add("direction", "Direction", std::string{"read_animated"}, {}, "read_animated|write_property");
  if (core::graph_has_modes(node.kind)) {
    std::string choices;
    for (const auto& type : core::kGraphNodeTypes) if (core::graph_node_family(type.kind) == core::graph_node_family(node.kind)) {
      if (core::graph_has_reference(node.kind) && type.kind == K::write_property) continue;
      if (!choices.empty()) choices += '|';
      choices += type.id;
    }
    add("mode", "Mode", std::string(core::graph_node_type(core::graph_node_family(node.kind))->id), {}, choices);
  }
  // Object Properties · Geometry: draw the read geometry with its source object's look.
  if (core::graph_has_source_look(node.kind)) add("source_look", "Source Look", true);
  if (node.kind == K::number) add("number", "Value", 0.);
  if (node.kind == K::integer) add("integer", "Value", std::int64_t{}, {}, {}, -2147483648., 2147483647.);
  if (node.kind == K::boolean) add("boolean.0", "Value", false);
  if (node.kind == K::string) add("string.0", "Value", std::string{});
  if (node.kind == K::geometry_output) add("enum", "Value", std::string{"curves"}, {}, "curves|points-only");
  if (core::graph_is_vector_math(node.kind)) {
    for (std::size_t port = 0; port < 3; ++port) {
      add("vector." + std::to_string(port) + ".x", "X", 0., port);
      add("vector." + std::to_string(port) + ".y", "Y", 0., port);
    }
    add("input.3", "", 1., 3);
    return result;
  }
  for (std::size_t port = 0; port < core::graph_storage_input_count(node.kind); ++port) {
    const std::string suffix = std::to_string(port), label(core::graph_input_label(node.kind, port));
    if (core::graph_number_parameter(node.kind, port))
      add("input." + suffix, label, node.kind == K::substring || (node.kind == K::sample_field && port >= 2) ? core::AnimationValue{std::int64_t(core::graph_input_defaults(node.kind)[port])} : core::AnimationValue{core::graph_input_defaults(node.kind)[port]},
          port, {}, node.kind == K::sample_field && port == 3 ? 1 : node.kind == K::substring || (node.kind == K::sample_field && port >= 2) || (core::graph_is_raycast(node.kind) && port >= 3) || (node.kind == K::color && port == 3) ? 0 : -100000,
          node.kind == K::substring ? core::kGraphStringLimit : node.kind == K::color && port == 3 ? 1 : 100000);
    if (core::graph_boolean_parameter(node.kind, port)) add("boolean." + suffix, label, false, port);
    if (core::graph_string_parameter(node.kind, port)) add("string." + suffix, label, std::string{}, port);
  }
  return result;
}
bool node_graph_card_field_visible(const core::PropertyGraphNode& node,
    const core::NativeGraphProperty& spec, std::optional<std::size_t> input) {
  if (!input) return true;
  const auto port = *input;
  if (core::graph_is_vector_math(node.kind)) return core::graph_input_active(node.kind, port) && !core::graph_input(node, port);
  if (core::graph_input(node, port)) return false;
  if (spec.id.starts_with("input.")) return core::graph_number_input(node.kind, port);
  if (spec.id.starts_with("boolean.")) return core::graph_boolean_input(node.kind, port);
  if (spec.id.starts_with("string.")) return core::graph_string_input(node.kind, port);
  return false;
}
}
