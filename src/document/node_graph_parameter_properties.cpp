#include "node_graph_parameter_properties.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/geometry_output_intent.hpp"
#include "vecto/core/graph_profiles.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/node_graph_lists.hpp"
#include "vecto/core/node_graph_native.hpp"
#include "vecto/core/noise_animation.hpp"
#include "vecto/core/reference_animation.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <limits>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>
#include "vecto/core/property_graph_node_kind.hpp"

// Ids bind the graph tag, the node and then a socket or profile point. Lookups
// compare interned ids, except native properties, which are found by name in the
// node's own property list (its native type is itself a name).
namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;

enum class GraphParameterField : std::uint8_t {
  enabled, value, input, vector_x, vector_y,                       // owner components
  mode, boolean, string, integer, enumeration, noise_output, noise_normalize, noise,  // plain node settings
  noise_transform,                                                   // Material graph Noise 3D Mapping
  source_look,                                                       // Object Properties · Geometry
  profile, socket, native, item, stop
};
struct GraphProfile final {
  std::string_view name;
  K kind;
  int slot;  // -1: shape profile; otherwise the field or trim profile index
  double minimum, maximum, handle_extent;
};
struct GraphSpec final {
  GraphParameterField field;
  GraphSocketAxis axis{GraphSocketAxis::none};
  const GraphProfile* profile{};
  // Typed checks of noise members (valid_noise_animation_value plus bounds).
  bool (*check)(const PropertyBinding&, const AnimationValue&) noexcept {};
  // Noise transform vectors: 0 Offset, 1 Rotation, 2 Scale (with `axis` naming the component).
  std::uint8_t vector{};
};
const GraphSpec& spec_of(const PropertyBinding& binding) noexcept {
  return *static_cast<const GraphSpec*>(binding.property->context);
}

constexpr double kGraphLimit = 100000.0;

// Loop, group and group-value nodes, and an FX Graph's Input node (its controls), expose
// sockets only.
[[nodiscard]] bool socket_kind(K kind) noexcept {
  return graph_has_socket_controls(kind) || graph_is_group(kind) || kind == K::group_value || kind == K::fx_input;
}
[[nodiscard]] AnimationValueType value_type(const AnimationValue& value) noexcept {
  if (std::holds_alternative<Color>(value)) return AnimationValueType::color;
  if (std::holds_alternative<bool>(value)) return AnimationValueType::boolean;
  if (std::holds_alternative<std::int64_t>(value)) return AnimationValueType::integer;
  if (std::holds_alternative<std::string>(value)) return AnimationValueType::text;
  return AnimationValueType::number;
}
[[nodiscard]] bool field_reference_name(std::string_view name) noexcept {
  return name == kFieldImageReference || name == kFieldPathReference || name == kFieldPointReference;
}

// The node of the owner's graph with the bound tag and node ids, when it keeps its own
// settings and satisfies `accept`. The owner's graphs are its attached graphs, a Node Group
// definition, or the FX Graphs of a Style definition.
template <class D, class Accept>
match_const_t<D, PropertyGraphNode>* bound_node(D& document, const Uuid& owner, const PropertyBinding& binding,
                                                Accept&& accept) {
  const NodeGraphRef ref{owner, binding.ids[0]};
  match_const_t<D, NodeGraphTag>* graph{};
  if constexpr (std::is_const_v<D>) graph = node_graph(document, ref);
  else graph = mutable_node_graph(document, ref);
  if (!graph) return nullptr;
  for (auto& node : graph->nodes)
    if (node.id == binding.ids[1] && node.settings_source.empty() && accept(node)) return &node;
  return nullptr;
}
template <class D>
match_const_t<D, PropertyGraphNode>* graph_node(D& document, const Uuid& owner, const PropertyBinding& binding) {
  return bound_node(document, owner, binding, [](const PropertyGraphNode&) { return true; });
}
// A socket value of `node`: an FX Graph Input node's sockets are its graph's controls.
[[nodiscard]] bool valid_socket_value(const Document& document, const Uuid& owner, const PropertyBinding& binding,
                                      const PropertyGraphNode& node, GraphSocketAxis axis, const AnimationValue& value) {
  if (node.kind != K::fx_input) return valid_graph_socket_value(document, node, binding.ids[2], axis, value);
  const auto* graph = node_graph(document, NodeGraphRef{owner, binding.ids[0]});
  return graph && valid_graph_socket_value(graph->group_inputs, binding.ids[2], axis, value);
}
// Settings of nodes that are neither socket nor native nodes.
template <class D>
match_const_t<D, PropertyGraphNode>* plain_node(D& document, const Uuid& owner, const PropertyBinding& binding) {
  auto* node = graph_node(document, owner, binding);
  return node && !socket_kind(node->kind) && !graph_is_native(node->kind) ? node : nullptr;
}

// Owner components: the graph's enabled flag and the numbers of Number, input and
// Vector Math nodes.
template <class D>
match_const_t<D, bool>* enabled_target(D& document, const Uuid& owner, const PropertyBinding& binding) {
  if (document.find_node_group(owner)) return nullptr;
  for (auto& graph : graph_scopes_in(document, owner))
    if (graph.id == binding.ids[0]) return &graph.enabled;
  return nullptr;
}
[[nodiscard]] bool input_number(const PropertyGraphNode& node, std::uint32_t port) noexcept {
  return graph_has_input_values(node.kind) && port < graph_storage_input_count(node.kind) &&
      port < node.input_values.size() && graph_number_parameter(node.kind, port);
}
template <class D>
match_const_t<D, double>* number_target(D& document, const Uuid& owner, const PropertyBinding& binding) {
  const auto port = binding.index;
  switch (spec_of(binding).field) {
    case GraphParameterField::value:
      if (auto* node = bound_node(document, owner, binding, [](const auto& n) { return n.kind == K::number; }))
        return &node->number;
      return nullptr;
    case GraphParameterField::input:
      if (auto* node = bound_node(document, owner, binding, [&](const auto& n) { return input_number(n, port); }))
        return &node->input_values[port];
      return nullptr;
    default: {
      auto* node = bound_node(document, owner, binding,
                              [&](const auto& n) { return graph_is_vector_math(n.kind) && port < n.vector_values.size(); });
      if (!node) return nullptr;
      return spec_of(binding).field == GraphParameterField::vector_x ? &node->vector_values[port].x : &node->vector_values[port].y;
    }
  }
}
[[nodiscard]] bool valid_component_number(const PropertyGraphNode* node, const GraphSpec& spec, std::uint32_t port, double value) {
  if (!std::isfinite(value) || value > kGraphLimit) return false;
  const bool input = spec.field == GraphParameterField::input;
  if (node && node->kind == K::sample_field && input && port >= 2 && port <= 4) return value >= (port == 3 ? 1.0 : 0.0);
  return value >= (node && graph_is_raycast(node->kind) && input && (port == 3 || port == 4) ? 0.0 : -kGraphLimit);
}

// Plain node settings.
[[nodiscard]] bool boolean_port(const PropertyGraphNode& node, std::uint32_t port) noexcept {
  return port < node.boolean_values.size() &&
      ((node.kind == K::boolean && port == 0) || graph_boolean_parameter(node.kind, port));
}
[[nodiscard]] bool string_port(const PropertyGraphNode& node, std::uint32_t port) noexcept {
  return port < node.string_values.size() && graph_string_parameter(node.kind, port);
}
std::optional<AnimationValue> setting_value(const PropertyGraphNode& node, const PropertyBinding& binding) {
  const auto port = binding.index;
  switch (spec_of(binding).field) {
    case GraphParameterField::mode:
      if (graph_has_modes(node.kind)) return std::string(graph_node_type(node.kind)->id);
      break;
    case GraphParameterField::boolean:
      if (boolean_port(node, port)) return node.boolean_values[port];
      break;
    case GraphParameterField::string:
      if (string_port(node, port)) return node.string_values[port];
      break;
    case GraphParameterField::integer:
      if (node.kind == K::integer) return node.integer;
      break;
    case GraphParameterField::enumeration:
      if (node.kind == K::geometry_output) return std::string(geometry_output_name(node.enum_value));
      break;
    case GraphParameterField::noise_output:
      if (node.kind == K::noise) return std::string(graph_noise_output_name(node.noise_output));
      break;
    case GraphParameterField::noise_normalize:
      if (node.kind == K::noise) return node.noise_normalize;
      break;
    case GraphParameterField::source_look:
      // Dormant on a Write node, like its connections: the value survives a direction change.
      if (graph_has_reference(node.kind) && node.kind != K::read_at_time) return node.source_look;
      break;
    default: break;
  }
  return std::nullopt;
}
[[nodiscard]] bool valid_setting(const PropertyGraphNode& node, GraphParameterField field, const AnimationValue& value) {
  if (const auto* number = std::get_if<std::int64_t>(&value)) return *number >= INT32_MIN && *number <= INT32_MAX;
  const auto* text = std::get_if<std::string>(&value);
  if (!text) return std::holds_alternative<bool>(value);
  switch (field) {
    case GraphParameterField::noise_output: return parse_graph_noise_output(*text).has_value();
    case GraphParameterField::string: return valid_graph_string(*text);
    case GraphParameterField::mode:
      return std::ranges::any_of(kGraphNodeTypes, [&](const auto& type) {
        return type.id == *text && graph_node_family(type.kind) == graph_node_family(node.kind);
      });
    default: return parse_geometry_output(*text).has_value();
  }
}
void assign_setting(PropertyGraphNode& node, const PropertyBinding& binding, const AnimationValue& value) {
  const auto port = binding.index;
  switch (spec_of(binding).field) {
    case GraphParameterField::mode:
      for (const auto& type : kGraphNodeTypes)
        if (type.id == std::get<std::string>(value)) node.kind = type.kind;
      break;
    case GraphParameterField::boolean: node.boolean_values[port] = std::get<bool>(value); break;
    case GraphParameterField::source_look: node.source_look = std::get<bool>(value); break;
    case GraphParameterField::noise_normalize: node.noise_normalize = std::get<bool>(value); break;
    case GraphParameterField::string: node.string_values[port] = std::get<std::string>(value); break;
    case GraphParameterField::integer: node.integer = std::get<std::int64_t>(value); break;
    case GraphParameterField::enumeration: node.enum_value = *parse_geometry_output(std::get<std::string>(value)); break;
    default: node.noise_output = *parse_graph_noise_output(std::get<std::string>(value)); break;
  }
}

// Profile points: graph.<tag>.<node>.profile.<name>.point.<point>.<field>.
template <class Node>
auto* profile_points(Node& node, const GraphProfile& profile) noexcept {
  using Points = decltype(&node.shape_profile);
  if (node.kind != profile.kind) return Points{};
  if (profile.slot < 0) return &node.shape_profile;
  const auto slot = static_cast<std::size_t>(profile.slot);
  return node.kind == K::field ? &node.field_profiles[slot] : &node.trim_profiles[slot];
}
template <class Points>
auto* profile_point(Points* points, const Uuid& id) noexcept {
  using Point = decltype(&points->front());
  if (!points) return Point{};
  const auto found = std::ranges::find(*points, id, &SplineProfilePoint::id);
  return found == points->end() ? Point{} : &*found;
}
template <auto Field, class D>
auto* profile_target(D& document, const Uuid& owner, const PropertyBinding& binding) {
  const auto& profile = *spec_of(binding).profile;
  auto* node = bound_node(document, owner, binding, [&](auto& n) { return profile_points(n, profile) != nullptr; });
  using Pointer = decltype(&Field(node->shape_profile.front()));
  if (!node) return Pointer{};
  auto* point = profile_point(profile_points(*node, profile), binding.ids[2]);
  return point ? &Field(*point) : Pointer{};
}
// Gradient Ramp stops (Material graphs): graph.<tag>.<node>.stop.<stop>.<field>.
template <class D>
auto* stop_target(D& document, const Uuid& owner, const PropertyBinding& binding) {
  auto* node = bound_node(document, owner, binding, [](auto& n) { return n.kind == K::shader_gradient_ramp; });
  using Pointer = decltype(&node->gradient_stops.front());
  if (!node) return Pointer{};
  const auto found = std::ranges::find(node->gradient_stops, binding.ids[2], &GradientStop::id);
  return found == node->gradient_stops.end() ? Pointer{} : &*found;
}
// A Material graph Noise's 3D Mapping component: graph.<tag>.<node>.noise_offset|noise_rotation|
// noise_scale.x|y|z. Unbound outside Material graphs, where the node keeps its 2D mapping.
template <class D>
match_const_t<D, double>* noise_transform_target(D& document, const Uuid& owner, const PropertyBinding& binding) {
  if (!document.surface_materials.graph(owner)) return nullptr;
  auto* node = plain_node(document, owner, binding);
  if (!node || node->kind != K::noise) return nullptr;
  const auto& spec = spec_of(binding);
  auto& transform = node->noise_transform;
  auto& axes = spec.vector == 0 ? transform.offset : spec.vector == 1 ? transform.rotation : transform.scale;
  return &axes[static_cast<std::size_t>(spec.axis) - 1];
}
// Noise remap points: graph.<tag>.<node>.noise.remap.point.<point>.<field>.
template <auto Field, class D>
auto* remap_target(D& document, const Uuid& owner, const PropertyBinding& binding) {
  auto* node = plain_node(document, owner, binding);
  using Pointer = decltype(&Field(node->noise.remap.front()));
  if (!node || node->kind != K::noise) return Pointer{};
  auto* point = profile_point(&node->noise.remap, binding.ids[2]);
  return point ? &Field(*point) : Pointer{};
}

[[nodiscard]] bool number_in_bounds(const PropertyBinding& binding, const AnimationValue& value) noexcept {
  const auto* number = std::get_if<double>(&value);
  return number && std::isfinite(*number) && *number >= binding.property->minimum &&
      *number <= binding.property->maximum;
}

template <class T>
constexpr AnimationValueType member_type() noexcept {
  if constexpr (std::is_enum_v<T>) return AnimationValueType::text;
  else if constexpr (std::is_same_v<T, bool>) return AnimationValueType::boolean;
  else if constexpr (std::is_integral_v<T>) return AnimationValueType::integer;
  else return AnimationValueType::number;
}

AuthoredProperty graph_property(std::string_view id, AnimationValueType type, const GraphSpec& spec) {
  AuthoredProperty property{id, type};
  property.context = &spec;
  property.finalize = SampleFinalize::graph;
  return property;
}

AuthoredProperty enabled_property(const GraphSpec& spec) {
  auto property = graph_property("graph.*.enabled", AnimationValueType::boolean, spec);
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    if (const auto* target = enabled_target(document, owner, binding)) return *target;
    return std::nullopt;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    auto* target = enabled_target(document, owner, binding);
    if (!target) return false;
    *target = std::get<bool>(value);
    return true;
  };
  return property;
}
// Sampled numbers clamp to the component's bounds, as the legacy component path did.
AuthoredProperty number_property(std::string_view id, const GraphSpec& spec) {
  auto property = graph_property(id, AnimationValueType::number, spec);
  property.minimum = -kGraphLimit;
  property.maximum = kGraphLimit;
  property.clamp = true;
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    if (const auto* target = number_target(document, owner, binding)) return *target;
    return std::nullopt;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    auto* target = number_target(document, owner, binding);
    if (!target) return false;
    const auto* node = graph_node(std::as_const(document), owner, binding);
    const bool distance = spec_of(binding).field == GraphParameterField::input && binding.index >= 3 && node &&
        graph_is_raycast(node->kind);
    *target = std::clamp(std::get<double>(value), distance ? 0.0 : -kGraphLimit, kGraphLimit);
    return true;
  };
  return property;
}
AuthoredProperty setting_property(std::string_view id, AnimationValueType type, const GraphSpec& spec) {
  auto property = graph_property(id, type, spec);
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* node = plain_node(document, owner, binding);
    return node ? setting_value(*node, binding) : std::nullopt;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    if (!valid_bound_graph_parameter(binding, document, owner, value)) return false;
    assign_setting(*plain_node(document, owner, binding), binding, value);
    return true;
  };
  return property;
}
// Noise members write like apply_noise_animation_value: numbers clamp, integers
// and choices must be valid.
template <auto Member>
AuthoredProperty noise_property(std::string_view id, double low, double high) {
  using T = std::remove_cvref_t<decltype(Member(std::declval<ScalarNoiseSettings&>()))>;
  static constexpr GraphSpec spec{GraphParameterField::noise, GraphSocketAxis::none, nullptr,
      []([[maybe_unused]] const PropertyBinding& binding, [[maybe_unused]] const AnimationValue& value) noexcept {
        if constexpr (std::is_enum_v<T>) return noise_animation_enum_value<T>(std::get<std::string>(value)).has_value();
        else if constexpr (std::is_same_v<T, bool>) return true;
        else if constexpr (std::is_integral_v<T>) return binding.property->accepts(value);
        else return number_in_bounds(binding, value);
      }};
  auto property = graph_property(id, member_type<T>(), spec);
  if constexpr (std::is_arithmetic_v<T> && !std::is_same_v<T, bool>) {
    property.minimum = low;
    property.maximum = high;
    property.clamp = std::is_floating_point_v<T>;
  }
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* node = plain_node(document, owner, binding);
    if (!node || node->kind != K::noise) return std::nullopt;
    return noise_animation_value(Member(node->noise));
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    auto* node = plain_node(document, owner, binding);
    if (!node || node->kind != K::noise) return false;
    auto& member = Member(node->noise);
    if constexpr (std::is_enum_v<T>) {
      const auto parsed = noise_animation_enum_value<T>(std::get<std::string>(value));
      if (!parsed) return false;
      member = *parsed;
    } else if constexpr (std::is_same_v<T, bool>) member = std::get<bool>(value);
    else if constexpr (std::is_integral_v<T>) member = static_cast<T>(std::get<std::int64_t>(value));
    else member = std::get<double>(value);
    return true;
  };
  return property;
}
// Material Noise transform components clamp like the noise settings they replace.
AuthoredProperty noise_transform_property(std::string_view id, const GraphSpec& spec, double low, double high) {
  auto property = graph_property(id, AnimationValueType::number, spec);
  property.minimum = low;
  property.maximum = high;
  property.clamp = true;
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    if (const auto* target = noise_transform_target(document, owner, binding)) return *target;
    return std::nullopt;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    auto* target = noise_transform_target(document, owner, binding);
    const auto* number = std::get_if<double>(&value);
    if (!target || !number || !std::isfinite(*number)) return false;
    *target = std::clamp(*number, binding.property->minimum, binding.property->maximum);
    return true;
  };
  return property;
}
// Profile points reject out-of-range values; noise remap points clamp them.
template <auto Field, bool Remap>
AuthoredProperty point_property(std::string_view id, const GraphSpec& spec, double low, double high) {
  auto property = graph_property(id, AnimationValueType::number, spec);
  property.minimum = low;
  property.maximum = high;
  property.clamp = Remap;
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const double* target;
    if constexpr (Remap) target = remap_target<Field>(document, owner, binding);
    else target = profile_target<Field>(document, owner, binding);
    if (!target) return std::nullopt;
    return *target;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    double* target;
    if constexpr (Remap) target = remap_target<Field>(document, owner, binding);
    else target = profile_target<Field>(document, owner, binding);
    if (!target) return false;
    *target = std::get<double>(value);
    return true;
  };
  return property;
}
// A stop's offset or midpoint (numbers) or color: continuous, keyed by the stop's stable id.
template <auto Field, AnimationValueType Type>
AuthoredProperty stop_property(std::string_view id, const GraphSpec& spec, double low, double high) {
  auto property = graph_property(id, Type, spec);
  property.minimum = low;
  property.maximum = high;
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* stop = stop_target(document, owner, binding);
    if (!stop) return std::nullopt;
    return AnimationValue{Field(*stop)};
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    auto* stop = stop_target(document, owner, binding);
    using Member = std::remove_cvref_t<decltype(Field(*stop))>;
    const auto* typed = std::get_if<Member>(&value);
    if (!stop || !typed) return false;
    Field(*stop) = *typed;
    return true;
  };
  return property;
}
AuthoredProperty socket_property(std::string_view id, const GraphSpec& spec) {
  auto property = graph_property(id, AnimationValueType::number, spec);
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* node = graph_node(document, owner, binding);
    if (!node || !socket_kind(node->kind)) return std::nullopt;
    const auto axis = spec_of(binding).axis;
    auto value = graph_socket_value(*node, binding.ids[2], axis);
    return value && valid_socket_value(document, owner, binding, *node, axis, *value) ? value : std::nullopt;
  };
  property.type_of = [](const PropertyBinding& binding, const Document& document,
                        const Uuid& owner) noexcept -> std::optional<AnimationValueType> {
    const auto value = bound_value(binding, document, owner);
    return value ? std::optional{value_type(*value)} : std::nullopt;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    return valid_bound_graph_parameter(binding, document, owner, value) &&
        apply_graph_socket_value(*graph_node(document, owner, binding), binding.ids[2], spec_of(binding).axis, value);
  };
  return property;
}
// Native node properties, by their position in the list of native property names.
AuthoredProperty native_property(const GraphSpec& spec) {
  auto property = graph_property("graph.*.*.$", AnimationValueType::number, spec);
  property.name_index = graph_native_property_name_index;
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* node = graph_node(document, owner, binding);
    if (!node || socket_kind(node->kind) || !graph_is_native(node->kind)) return std::nullopt;
    const auto index = graph_native_property_index(*node, graph_native_property_name(binding.index));
    if (index < node->native_values.size()) return node->native_values[index];
    return std::nullopt;
  };
  property.type_of = [](const PropertyBinding& binding, const Document& document,
                        const Uuid& owner) noexcept -> std::optional<AnimationValueType> {
    if (bound_graph_field_reference(binding, document, owner)) return AnimationValueType::optional_reference;
    const auto value = bound_value(binding, document, owner);
    return value ? std::optional{value_type(*value)} : std::nullopt;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    if (!valid_bound_graph_parameter(binding, document, owner, value)) return false;
    auto& node = *graph_node(document, owner, binding);
    node.native_values[graph_native_property_index(node, graph_native_property_name(binding.index))] = value;
    return true;
  };
  return property;
}

// List node item settings, by item id and their position in the list of item setting names;
// tracks follow their item when the list is reordered.
std::optional<std::size_t> item_value_index(const PropertyGraphNode& node, const PropertyBinding& binding) {
  if (!graph_is_list(node.kind)) return std::nullopt;
  const auto index = graph_native_property_index(node, graph_list_item_setting(binding.ids[2], graph_list_setting_name(binding.index)));
  return index < node.native_values.size() ? std::optional{index} : std::nullopt;
}
AuthoredProperty item_property(const GraphSpec& spec) {
  auto property = graph_property("graph.*.*.item.*.$", AnimationValueType::number, spec);
  property.name_index = graph_list_setting_name_index;
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* node = graph_node(document, owner, binding);
    const auto index = node ? item_value_index(*node, binding) : std::nullopt;
    return index ? std::optional{node->native_values[*index]} : std::nullopt;
  };
  property.type_of = [](const PropertyBinding& binding, const Document& document,
                        const Uuid& owner) noexcept -> std::optional<AnimationValueType> {
    const auto value = bound_value(binding, document, owner);
    if (value && graph_list_reference_setting(graph_list_setting_name(binding.index)))
      return AnimationValueType::optional_reference;
    return value ? std::optional{value_type(*value)} : std::nullopt;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    if (!valid_bound_graph_parameter(binding, document, owner, value)) return false;
    auto& node = *graph_node(document, owner, binding);
    node.native_values[*item_value_index(node, binding)] = value;
    return true;
  };
  return property;
}

constexpr std::array kGraphProfileKinds{
    GraphProfile{"blend-shape", K::blend_geometry, -1, 0.0, 1.0, 1.0},
    GraphProfile{"curve-map", K::curve_map, -1, 0.0, 1.0, 1.0},
    GraphProfile{kGraphFieldProfiles[0], K::field, 0, 0.0, 1.0, 2.0},
    GraphProfile{kGraphFieldProfiles[1], K::field, 1, 0.0, 1.0, 2.0},
    GraphProfile{kGraphFieldProfiles[2], K::field, 2, 0.0, 1.0, 2.0},
    GraphProfile{kGraphFieldProfiles[3], K::field, 3, 0.0, 1.0, 2.0},
    GraphProfile{kGraphFieldProfiles[4], K::field, 4, -1.0, 1.0, 2.0},
    GraphProfile{kGraphTrimProfiles[0], K::trim_curve, 0, 0.0, kMaximumTrimsPerIteration, kMaximumTrimsPerIteration},
    GraphProfile{kGraphTrimProfiles[1], K::trim_curve, 1, 0.0, 1.0, 1.0},
    GraphProfile{kGraphTrimProfiles[2], K::trim_curve, 2, 0.0, 1.0, 1.0},
};

struct GraphProperties final {
  std::deque<std::string> ids;
  std::deque<GraphSpec> specs;
  std::vector<AuthoredProperty> properties;

  const GraphSpec& spec(GraphSpec value) { return specs.emplace_back(value); }
  std::string_view id(std::string value) { return ids.emplace_back(std::move(value)); }
  // One point field for every profile kind and for noise remap points.
  template <auto Field, class Bounds>
  void point_fields(std::string_view field, Bounds bounds) {
    for (const auto& profile : kGraphProfileKinds) {
      const auto [low, high] = bounds(profile.minimum, profile.maximum, profile.handle_extent);
      properties.push_back(point_property<Field, false>(
          id("graph.*.*.profile." + std::string(profile.name) + ".point.*." + std::string(field)),
          spec({GraphParameterField::profile, GraphSocketAxis::none, &profile}), low, high));
    }
    const auto [low, high] = bounds(-1.0, 1.0, 2.0);
    properties.push_back(point_property<Field, true>(id("graph.*.*.noise.remap.point.*." + std::string(field)),
                                                     spec({GraphParameterField::noise}), low, high));
  }

  GraphProperties() {
    using T = AnimationValueType;
    properties.push_back(enabled_property(spec({GraphParameterField::enabled})));
    properties.push_back(number_property("graph.*.*.value", spec({GraphParameterField::value})));
    properties.push_back(number_property("graph.*.*.input.#", spec({GraphParameterField::input})));
    properties.push_back(number_property("graph.*.*.vector.#.x", spec({GraphParameterField::vector_x})));
    properties.push_back(number_property("graph.*.*.vector.#.y", spec({GraphParameterField::vector_y})));
    properties.push_back(setting_property("graph.*.*.mode", T::text, spec({GraphParameterField::mode})));
    properties.push_back(setting_property("graph.*.*.boolean.#", T::boolean, spec({GraphParameterField::boolean})));
    properties.push_back(setting_property("graph.*.*.source_look", T::boolean, spec({GraphParameterField::source_look})));
    properties.push_back(setting_property("graph.*.*.string.#", T::text, spec({GraphParameterField::string})));
    properties.push_back(setting_property("graph.*.*.integer", T::integer, spec({GraphParameterField::integer})));
    properties.push_back(setting_property("graph.*.*.enum", T::text, spec({GraphParameterField::enumeration})));
    properties.push_back(setting_property("graph.*.*.noise_output", T::text, spec({GraphParameterField::noise_output})));
    properties.push_back(setting_property("graph.*.*.noise_normalize", T::boolean, spec({GraphParameterField::noise_normalize})));
#define NOISE_FIELD(MEMBER, LOW, HIGH)                                                                 \
  properties.push_back(noise_property<[](auto& noise) noexcept -> auto& { return noise.MEMBER; }>( \
      "graph.*.*.noise." #MEMBER, LOW, HIGH));
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
    for (std::uint8_t vector = 0; vector < std::size(kGraphNoiseTransformFields); ++vector) {
      const bool scale = vector == 2;
      for (const auto axis : {GraphSocketAxis::x, GraphSocketAxis::y, GraphSocketAxis::z}) {
        const char component = "xyz"[static_cast<int>(axis) - 1];
        properties.push_back(noise_transform_property(
            id("graph.*.*." + std::string(kGraphNoiseTransformFields[vector]) + "." + component),
            spec({GraphParameterField::noise_transform, axis, nullptr, nullptr, vector}),
            scale ? kGraphNoiseScaleMinimum : -kGraphNoiseTransformLimit,
            scale ? kGraphNoiseScaleMaximum : kGraphNoiseTransformLimit));
      }
    }
#define PROFILE_FIELD(ID, MEMBER, LOW, HIGH)                                                                  \
  point_fields<[](auto& point) noexcept -> auto& { return point.MEMBER; }>(                                  \
      ID, []([[maybe_unused]] double minimum, [[maybe_unused]] double maximum,                               \
             [[maybe_unused]] double handle_extent) { return std::pair{double(LOW), double(HIGH)}; });
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
    properties.push_back(stop_property<[](auto& stop) noexcept -> auto& { return stop.offset; }, T::number>(
        "graph.*.*.stop.*.offset", spec({GraphParameterField::stop}), 0.0, 1.0));
    properties.push_back(stop_property<[](auto& stop) noexcept -> auto& { return stop.midpoint; }, T::number>(
        "graph.*.*.stop.*.midpoint", spec({GraphParameterField::stop}), kGradientMidpointMinimum, kGradientMidpointMaximum));
    properties.push_back(stop_property<[](auto& stop) noexcept -> auto& { return stop.color; }, T::color>(
        "graph.*.*.stop.*.color", spec({GraphParameterField::stop}), 0.0, 0.0));
    properties.push_back(socket_property("graph.*.*.socket.*", spec({GraphParameterField::socket, GraphSocketAxis::none})));
    properties.push_back(socket_property("graph.*.*.socket.*.x", spec({GraphParameterField::socket, GraphSocketAxis::x})));
    properties.push_back(socket_property("graph.*.*.socket.*.y", spec({GraphParameterField::socket, GraphSocketAxis::y})));
    properties.push_back(socket_property("graph.*.*.socket.*.z", spec({GraphParameterField::socket, GraphSocketAxis::z})));
    properties.push_back(native_property(spec({GraphParameterField::native})));
    properties.push_back(item_property(spec({GraphParameterField::item})));
  }
};
}  // namespace

std::span<const AuthoredProperty> node_graph_parameter_properties() {
  static const GraphProperties value;
  return value.properties;
}

bool graph_component_binding(const PropertyBinding& binding) noexcept {
  return spec_of(binding).field <= GraphParameterField::vector_y;
}

bool bound_graph_field_reference(const PropertyBinding& binding, const Document& document, const Uuid& owner) noexcept {
  if (spec_of(binding).field != GraphParameterField::native) return false;
  const auto* node = graph_node(document, owner, binding);
  return node && node->kind == K::field && field_reference_name(graph_native_property_name(binding.index));
}

bool valid_bound_graph_parameter(const PropertyBinding& binding, const Document& document, const Uuid& owner,
                                 const AnimationValue& value) {
  const auto base = bound_value(binding, document, owner);
  if (!base || base->index() != value.index()) return false;
  const auto& spec = spec_of(binding);
  if (spec.field == GraphParameterField::profile) return number_in_bounds(binding, value);
  if (spec.field == GraphParameterField::stop) {
    if (const auto* color = std::get_if<Color>(&value)) return valid_color(*color);
    return number_in_bounds(binding, value);
  }
  if (spec.field == GraphParameterField::enabled) return true;
  const auto* node = graph_node(document, owner, binding);
  if (node && socket_kind(node->kind))
    return spec.field == GraphParameterField::socket && valid_socket_value(document, owner, binding, *node, spec.axis, value);
  if (node && graph_is_list(node->kind)) {
    const auto name = graph_list_setting_name(binding.index);
    if (graph_list_reference_setting(name) &&
        !valid_procedural_reference(document, owner, procedural_reference_rule(name), value)) return false;
    return spec.field == GraphParameterField::item &&
        valid_graph_list_value(*node, graph_list_item_setting(binding.ids[2], name), value);
  }
  if (node && graph_is_native(node->kind)) {
    if (spec.field != GraphParameterField::native) return false;
    const auto name = graph_native_property_name(binding.index);
    if (node->kind == K::field && field_reference_name(name) && !valid_graph_field_reference(document, name, value))
      return false;
    return valid_graph_native_value(*node, name, value);
  }
  switch (spec.field) {
    case GraphParameterField::noise: return spec.check ? spec.check(binding, value) : number_in_bounds(binding, value);
    case GraphParameterField::noise_transform: return number_in_bounds(binding, value);
    case GraphParameterField::value:
    case GraphParameterField::input:
    case GraphParameterField::vector_x:
    case GraphParameterField::vector_y: return valid_component_number(node, spec, binding.index, std::get<double>(value));
    default: return valid_setting(*node, spec.field, value);
  }
}

}  // namespace vecto::core
