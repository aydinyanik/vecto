#include "vecto/core/node_graph.hpp"
#include "vecto/core/graph_particles.hpp"
#include "vecto/core/noise_animation.hpp"
#include "vecto/core/field_layer_evaluation.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>
#include <sstream>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
std::string_view graph_noise_output_name(GraphNoiseOutput output) {
  switch (output) {
    case GraphNoiseOutput::scalar: return "scalar";
    case GraphNoiseOutput::vector2: return "vector2";
    case GraphNoiseOutput::vector3: return "vector3";
  }
  return {};
}
std::optional<GraphNoiseOutput> parse_graph_noise_output(std::string_view name) {
  for (const auto output : {GraphNoiseOutput::scalar, GraphNoiseOutput::vector2, GraphNoiseOutput::vector3})
    if (graph_noise_output_name(output) == name) return output;
  return {};
}
bool valid_graph_noise_transform(const GraphNoiseTransform& value) noexcept {
  for (std::size_t axis = 0; axis < 3; ++axis) {
    const auto offset = value.offset[axis];
    const auto rotation = value.rotation[axis];
    const auto scale = value.scale[axis];
    if (!std::isfinite(offset) || std::abs(offset) > kGraphNoiseTransformLimit) return false;
    if (!std::isfinite(rotation) || std::abs(rotation) > kGraphNoiseTransformLimit) return false;
    if (!std::isfinite(scale) || scale < kGraphNoiseScaleMinimum || scale > kGraphNoiseScaleMaximum) return false;
  }
  return true;
}
bool graph_boolean_input(PropertyGraphNodeKind kind, std::size_t port) {
  using K = PropertyGraphNodeKind;
  if (port >= graph_node_type(kind)->input_count) return false;
  return kind == K::logical_and || kind == K::logical_or || kind == K::logical_not ||
      (kind == K::select && port == 0) || graph_node_family(kind) == K::track_sample ||
      (graph_node_family(kind) == K::surface_sample && port == 0) || (kind == K::surface_stabilize && port <= 2) ||
      (kind == K::solved_camera_sample && port == 0);
}
bool graph_number_input(PropertyGraphNodeKind kind, std::size_t port) {
  using K = PropertyGraphNodeKind;
  if (graph_is_vector_math(kind)) return port == 3 && graph_input_active(kind, port);
  if (!graph_has_input_values(kind) || port >= graph_node_type(kind)->input_count ||
      graph_boolean_input(kind, port) || graph_string_input(kind, port)) return false;
  return kind != K::vector_x && kind != K::vector_y && kind != K::color_red &&
      kind != K::vector3_x && kind != K::vector3_y && kind != K::vector3_z &&
      kind != K::color_green && kind != K::color_blue && kind != K::color_alpha &&
      kind != K::to_number && !(kind == K::noise && port >= 4) && !(kind == K::sample_field && port == 5) &&
      !(kind == K::roll_on_surface && port <= 1) && !(graph_node_family(kind) == K::surface_sample && port >= 1);
}
bool graph_number_parameter(PropertyGraphNodeKind kind, std::size_t port) {
  for (const auto& type : kGraphNodeTypes)
    if (graph_node_family(type.kind) == graph_node_family(kind) && graph_number_input(type.kind, port)) return true;
  return false;
}
bool graph_boolean_parameter(PropertyGraphNodeKind kind, std::size_t port) {
  for (const auto& type : kGraphNodeTypes)
    if (graph_node_family(type.kind) == graph_node_family(kind) && graph_boolean_input(type.kind, port)) return true;
  return false;
}
GraphValue graph_noise_input_value(const PropertyGraphNode& node, std::size_t port) {
  GraphValue result{0.};
  visit_noise_animation_field(node.noise, graph_noise_input_field(port), [&](const auto& member, double, double) {
    const auto value = noise_animation_value(member);
    std::visit([&](const auto& v) { result = v; }, AnimationValue{value});
    return true;
  });
  return result;
}
std::string graph_value_text(const GraphValue& value) {
  std::ostringstream text;
  text.precision(7);
  std::visit([&](const auto& v) {
    using T = std::decay_t<decltype(v)>;
    if constexpr (std::is_same_v<T, Point>) text << "Vector2(" << v.x << ", " << v.y << ')';
    else if constexpr (std::is_same_v<T, SpatialPoint>) text << "Vector3(" << v.x << ", " << v.y << ", " << v.z << ')';
    else if constexpr (std::is_same_v<T, Color>) text << "Color(" << v.red << ", " << v.green << ", " << v.blue << ", " << v.alpha << ')';
    else if constexpr (std::is_same_v<T, bool>) text << (v ? "True" : "False");
    else if constexpr (std::is_same_v<T, GraphGeometryPtr>) text << "Geometry";
    else if constexpr (std::is_same_v<T, GraphElementFieldPtr>) text << "Element expression";
    else if constexpr (std::is_same_v<T, GraphFieldPtr>) text << "Field";
    else if constexpr (std::is_same_v<T, GraphParticleRecipePtr>) text << "Particle recipe";
    else if constexpr (std::is_same_v<T, GraphPrototypeCollectionPtr>) text << "Prototype collection";
    else if constexpr (std::is_same_v<T, GraphParticleFieldPtr>) text << "Particle attribute (" <<
        (v && v->availability == GraphParticleAvailability::birth ? "birth" : v && v->availability == GraphParticleAvailability::pre_step ? "pre-step" : "post-step") << ')';
    else text << v;
  }, value);
  return text.str();
}

} // namespace vecto::core
