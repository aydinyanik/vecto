#include "vecto/core/node_graph_modeling.hpp"
#include "vecto/core/graph_elements.hpp"
#include "vecto/core/node_graph_data.hpp"
#include <algorithm>
#include <cmath>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;
using T = GraphSocketType;
GraphSocketDefinition input(unsigned id, T type, std::string name, AnimationValue initial = 0.) {
  GraphSocketDefinition spec;
  spec.id = Uuid{"01910000-0000-7000-8000-000000000" + std::string(id < 10 ? "00" : "0") + std::to_string(id)};
  spec.name = std::move(name); spec.type = type; spec.initial = std::move(initial);
  return spec;
}
GraphSocketDefinition output(std::string id, T type, std::string name) {
  auto spec = input(0, type, std::move(name)); spec.id = Uuid{std::move(id)}; return spec;
}
GraphSocketDefinition domain() {
  auto spec = input(4, T::enumeration, "Domain", std::string{"Point"}); spec.choices = "Point|Curve";
  return spec;
}
GraphSocketDefinition selection() { return input(3, T::boolean, "Selection", true); }
GraphSocketDefinition geometry() { return input(1, T::geometry, "Geometry"); }
GraphSocketDefinition name() { return input(2, T::string, "Name", std::string{"weight"}); }
GraphSocketDefinition choice(unsigned id, std::string name, std::string initial, std::string choices) {
  auto spec = input(id, T::enumeration, std::move(name), std::move(initial)); spec.choices = std::move(choices); return spec;
}
GraphSocketDefinition vector(unsigned id, std::string name, Point initial = {}) {
  auto spec = input(id, T::vector2, std::move(name), initial.x); spec.initial_y = initial.y; return spec;
}
std::vector<GraphSocketDefinition> attribute_outputs() {
  return {output("number", T::number, "Number"), output("integer", T::integer, "Integer"),
      output("boolean", T::boolean, "Boolean"), output("vector", T::vector2, "Vec2D"), output("color", T::color, "Color"), output("exists", T::boolean, "Exists")};
}
GraphSocketDefinition described(GraphSocketDefinition spec, std::string description) {
  spec.description = std::move(description);
  return spec;
}
// Per-anchor curve facts of the receiving geometry, in owner-local coordinates.
std::vector<GraphSocketDefinition> anchor_info_outputs() {
  return {
      described(output("tangent", T::vector2, "Tangent"),
          "Unit direction of travel through the anchor: the average of the incoming and outgoing directions."),
      described(output("normal", T::vector2, "Normal"),
          "The tangent turned 90 degrees, using the same side as Sample Curve's Normal."),
      described(output("curvature", T::number, "Curvature"),
          "Signed curvature (1 / radius) at the anchor, averaged over both sides. Zero on straight segments."),
      described(output("turn_angle", T::number, "Turn Angle"),
          "Signed change of direction at the anchor in degrees. Zero on smooth anchors and open ends."),
      described(output("in_handle", T::vector2, "In Handle"),
          "Position of the incoming handle. Equals the anchor position when the handle is retracted."),
      described(output("out_handle", T::vector2, "Out Handle"),
          "Position of the outgoing handle. Equals the anchor position when the handle is retracted."),
  };
}
// Per-contour facts, shared by every anchor of that contour.
std::vector<GraphSocketDefinition> shape_info_outputs() {
  return {
      described(output("area", T::number, "Area"),
          "Area enclosed by the contour. An open contour is measured as if closed by a straight line."),
      described(output("centroid", T::vector2, "Centroid"),
          "Center of the enclosed area. A contour without area uses the center of its bounds."),
      described(output("clockwise", T::boolean, "Clockwise"),
          "True when the contour runs clockwise as drawn on the canvas."),
      described(output("closed", T::boolean, "Closed"), "True when the contour is closed."),
      described(output("point_count", T::integer, "Point Count"), "Number of anchors in the contour."),
      described(output("bounds_min", T::vector2, "Bounds Min"), "Top-left corner of the contour's exact curve bounds."),
      described(output("bounds_max", T::vector2, "Bounds Max"), "Bottom-right corner of the contour's exact curve bounds."),
  };
}
// Nearest point on the source curves for each query position, in owner-local coordinates.
std::vector<GraphSocketDefinition> geometry_proximity_outputs() {
  return {
      described(output("position", T::vector2, "Position"),
          "Nearest point on the source curves, anywhere along a segment, not only at anchors."),
      described(output("distance", T::number, "Distance"), "Distance from the query position to that nearest point."),
      described(output("signed_distance", T::number, "Signed Distance"),
          "Distance, negative when the query position is inside the source's filled area."),
      described(output("inside", T::boolean, "Inside"),
          "True inside the source's filled area, using each shape's fill rule. Open contours close with a straight line."),
      described(output("tangent", T::vector2, "Tangent"), "Unit direction of the nearest curve at the nearest point."),
      described(output("curve_index", T::integer, "Curve Index"),
          "Index of the nearest curve, as Sample Curve and Curve Length count curves. -1 when the source has no segments."),
      described(output("factor", T::number, "Factor"),
          "Arc-length position of the nearest point along that curve, from 0 at its start to 1 at its end."),
      described(output("valid", T::boolean, "Valid"), "False when the source geometry has no curve segments."),
  };
}
// Source points within Radius of each query position, in owner-local coordinates.
std::vector<GraphSocketDefinition> points_in_radius_outputs() {
  return {
      described(output("count", T::integer, "Count"),
          "Number of source points within Radius of the query position, not counting Ignore Index."),
      described(output("index", T::integer, "Nearest Index"),
          "Index of the nearest source point within Radius. -1 when there is none."),
      described(output("position", T::vector2, "Nearest Position"), "Position of that nearest source point."),
      described(output("distance", T::number, "Nearest Distance"), "Distance from the query position to that nearest source point."),
      described(output("valid", T::boolean, "Valid"), "True when at least one source point lies within Radius."),
  };
}
// Where each ray meets the source curves, in owner-local coordinates.
std::vector<GraphSocketDefinition> geometry_raycast_outputs() {
  return {
      described(output("hit", T::boolean, "Hit"),
          "True when the ray, after all its Bounces, meets the source curves within Max Distance."),
      described(output("position", T::vector2, "Position"),
          "Where the ray hits. Without a hit, the point where the ray runs out of Max Distance."),
      described(output("distance", T::number, "Distance"),
          "Length of the ray's whole path from Origin to Position, bounces included."),
      described(output("normal", T::vector2, "Normal"),
          "Unit direction straight out of the curve at the hit, on the side the ray arrives from."),
      described(output("tangent", T::vector2, "Tangent"), "Unit direction of the curve at the hit."),
      described(output("reflection", T::vector2, "Reflection"),
          "Unit direction the ray leaves in when it bounces off the hit. Without a hit, the direction it was travelling."),
      described(output("curve_index", T::integer, "Curve Index"),
          "Index of the curve that was hit, as Sample Curve and Curve Length count curves. -1 without a hit."),
      described(output("factor", T::number, "Factor"),
          "Arc-length position of the hit along that curve, from 0 at its start to 1 at its end."),
      described(output("hit_count", T::integer, "Hit Count"),
          "Number of places the ray's last stretch crosses the source curves within the remaining distance."),
      described(output("bounce_count", T::integer, "Bounces Done"),
          "Number of bounces the ray completed. Lower than Bounces when the ray ran into open space first."),
  };
}
// Repeatable random numbers, one independent draw per output.
std::vector<GraphSocketDefinition> random_value_outputs() {
  return {
      described(output("value", T::number, "Value"), "A Number between Minimum and Maximum."),
      described(output("integer", T::integer, "Integer"),
          "A whole number between Minimum and Maximum; both ends can come up."),
      described(output("vector", T::vector2, "Vec2D"),
          "Two separate numbers between Minimum and Maximum, as X and Y."),
      described(output("boolean", T::boolean, "Boolean"), "True with the chance set by Probability."),
  };
}
// How the graph owner's keyed motion carries a position, in owner-local axes.
std::vector<GraphSocketDefinition> velocity_outputs() {
  return {
      described(output("velocity", T::vector2, "Velocity"),
          "How far the position travels per second, along the owner's own X and Y axes."),
      described(output("speed", T::number, "Speed"), "Length of Velocity, in units per second."),
      described(output("direction", T::vector2, "Direction"),
          "Unit direction of travel. Zero while the position stands still."),
      described(output("valid", T::boolean, "Valid"),
          "False on a frame where the owner jumps (a Step key or a cut); Velocity is then zero."),
  };
}
bool field_input(K kind, std::size_t port) {
  return (kind == K::create_points && port == 1) || (kind == K::set_positions && (port == 1 || port == 2)) ||
      (kind == K::points_to_curve && port > 0) || (kind == K::store_named_attribute && port >= 3) ||
      (kind == K::set_handle_position && (port == 1 || port == 2)) || (kind == K::set_handle_type && port == 1) ||
      (kind == K::set_curve_closed && port > 0) ||
      ((kind == K::delete_elements || kind == K::separate_geometry || kind == K::duplicate_elements || kind == K::sort_elements) && port == 2) ||
      (kind == K::sample_at_index && port == 3) || ((kind == K::sample_nearest || kind == K::curve_length || kind == K::geometry_proximity) && port == 1) ||
      ((kind == K::points_in_radius || kind == K::geometry_raycast) && port >= 1) ||
      kind == K::random_value || kind == K::velocity ||
      (kind == K::sample_curve && (port == 1 || port == 2)) || (kind == K::instance_on_points && port >= 2) ||
      (kind == K::transform_instances && port > 0);
}
}
std::vector<GraphSocketDefinition> graph_modeling_sockets(const PropertyGraphNode& node, bool outputs) {
  if (graph_is_data(node.kind)) return graph_data_sockets(node, outputs);
  if (outputs) {
    if (node.kind == K::point_context) return {output("index", T::integer, "Index"), output("count", T::integer, "Count"),
        output("position", T::vector2, "Position"), output("id", T::string, "ID")};
    if (node.kind == K::read_named_attribute || node.kind == K::sample_at_index) return attribute_outputs();
    if (node.kind == K::separate_geometry) return {output("selection", T::geometry, "Selection"), output("inverted", T::geometry, "Inverted")};
    if (node.kind == K::curve_parameter) return {output("factor", T::number, "Factor"), output("length", T::number, "Length")};
    if (node.kind == K::curve_length) return {output("length", T::number, "Length"), output("valid", T::boolean, "Valid")};
    if (node.kind == K::anchor_info) return anchor_info_outputs();
    if (node.kind == K::shape_info) return shape_info_outputs();
    if (node.kind == K::geometry_proximity) return geometry_proximity_outputs();
    if (node.kind == K::points_in_radius) return points_in_radius_outputs();
    if (node.kind == K::geometry_raycast) return geometry_raycast_outputs();
    if (node.kind == K::random_value) return random_value_outputs();
    if (node.kind == K::velocity) return velocity_outputs();
    if (node.kind == K::sample_nearest) return {output("index", T::integer, "Index"), output("position", T::vector2, "Position"),
        output("distance", T::number, "Distance"), output("valid", T::boolean, "Valid")};
    if (node.kind == K::sample_curve) {
      auto result = std::vector<GraphSocketDefinition>{output("position", T::vector2, "Position"), output("tangent", T::vector2, "Tangent"),
          output("normal", T::vector2, "Normal"), output("length", T::number, "Length"), output("valid", T::boolean, "Valid")};
      const auto attributes = attribute_outputs(); result.insert(result.end(), attributes.begin(), attributes.end()); return result;
    }
    return {output("geometry", T::geometry, "Geometry")};
  }
  switch (node.kind) {
    case K::create_points: {
      auto count = input(5, T::integer, "Count", std::int64_t{10}); count.minimum = 0; count.maximum = kGraphLoopIterations;
      auto spacing = input(7, T::vector2, "Spacing", 20.);
      auto position = input(6, T::vector2, "Position"); position.description = "Owner-local origin, or a per-point expression. Spacing is added per index.";
      return {count, position, spacing};
    }
    case K::append_points: return {geometry(), input(8, T::geometry, "Append")};
    case K::points_to_curve: return {geometry(), input(9, T::integer, "Curve Group", std::int64_t{}),
        input(10, T::number, "Order"), input(11, T::boolean, "Closed", false)};
    case K::set_positions: {
      auto mode = input(12, T::enumeration, "Mode", std::string{"Offset"}); mode.choices = "Offset|Position";
      auto position = input(6, T::vector2, "Position / Offset"); position.description = "Owner-local position or displacement, evaluated simultaneously on selected points.";
      return {geometry(), selection(), position, mode};
    }
    case K::store_named_attribute: return {geometry(), name(), domain(), selection(), input(13, T::number, "Value")};
    case K::read_named_attribute: return {name(), domain()};
    case K::remove_named_attribute: return {geometry(), name(), domain()};
    case K::bezier_segment: return {vector(14, "Start"), vector(15, "Start Handle", {0, 100}), vector(16, "End Handle", {100, 100}), vector(17, "End", {100, 0})};
    case K::set_handle_position: return {geometry(), selection(), vector(6, "Position / Offset"),
        choice(18, "Side", "Both", "Left|Right|Both"), choice(12, "Mode", "Offset", "Offset|Position")};
    case K::set_handle_type: return {geometry(), selection(), choice(18, "Side", "Both", "Left|Right|Both"),
        choice(19, "Type", "Auto", "Free|Aligned|Mirrored|Vector|Auto")};
    case K::set_curve_closed: return {geometry(), selection(), input(11, T::boolean, "Closed", true)};
    case K::delete_elements: case K::separate_geometry: return {geometry(), domain(), selection()};
    case K::duplicate_elements: {
      auto copies = input(23, T::integer, "Copies", std::int64_t{2}); copies.minimum = 0; copies.maximum = kGraphLoopIterations;
      return {geometry(), domain(), selection(), copies};
    }
    case K::sort_elements: return {geometry(), domain(), input(10, T::number, "Order")};
    case K::sample_at_index: return {geometry(), name(), domain(), input(22, T::integer, "Index", std::int64_t{})};
    case K::sample_nearest: return {geometry(), vector(6, "Position")};
    case K::geometry_proximity: {
      auto position = vector(6, "Position");
      position.description = "Owner-local query position. Connect Point Context's Position to query from each receiving point.";
      return {geometry(), position};
    }
    case K::points_in_radius: {
      auto position = vector(6, "Position");
      position.description = "Owner-local query position. Connect Point Context's Position to query from each receiving point.";
      auto radius = input(27, T::number, "Radius", 100.);
      radius.minimum = 0;
      radius.description = "Search distance around the query position. Points exactly at this distance count.";
      auto ignored = input(28, T::integer, "Ignore Index", std::int64_t{-1});
      ignored.description = "Source point to leave out. Connect Point Context's Index when the queries are the source points "
          "themselves, so a point does not find itself. -1 leaves nothing out.";
      return {geometry(), position, radius, ignored};
    }
    case K::geometry_raycast: {
      auto origin = vector(30, "Origin");
      origin.description = "Owner-local start of the ray. Connect Point Context's Position to cast one ray from each receiving point.";
      auto direction = vector(31, "Direction", {1., 0.});
      direction.description = "Direction the ray travels in; its length does not matter. Connect Anchor Info's Normal to "
          "cast straight out of a curve. A zero direction hits nothing.";
      auto reach = input(32, T::number, "Max Distance", 1000.);
      reach.minimum = 0;
      reach.description = "Longest path the ray may travel in total, bounces included.";
      auto hit_index = input(33, T::integer, "Hit Index", std::int64_t{});
      hit_index.minimum = 0;
      hit_index.description = "Which crossing to report, counted along the ray: 0 is the nearest, 1 the next one behind it. "
          "Use it with Hit Count to step through every hit.";
      auto bounces = input(34, T::integer, "Bounces", std::int64_t{});
      bounces.minimum = 0;
      bounces.maximum = 32;
      bounces.description = "Number of times the ray reflects off the nearest curve before the reported hit. "
          "0 reports the first thing the ray meets.";
      return {geometry(), origin, direction, reach, hit_index, bounces};
    }
    case K::random_value: {
      auto minimum = input(35, T::number, "Minimum", 0.);
      minimum.description = "Lowest value the node returns.";
      auto maximum = input(36, T::number, "Maximum", 1.);
      maximum.description = "Highest value the node returns. Value and Vec2D stay just below it.";
      auto probability = input(37, T::number, "Probability", .5);
      probability.minimum = 0;
      probability.maximum = 1;
      probability.description = "Chance that the Boolean output is true: 0 never, 1 always.";
      auto id = input(38, T::integer, "ID", std::int64_t{});
      id.description = "Which random number to return: the same ID always gives the same result. "
          "Connect Point Context's Index for a different value on every point.";
      auto seed = input(39, T::integer, "Seed", std::int64_t{});
      seed.description = "Changes every result at once. Key it or connect Time to reshuffle over time.";
      return {minimum, maximum, probability, id, seed};
    }
    case K::velocity: {
      auto position = vector(6, "Position");
      position.description = "Owner-local position to measure. Connect Point Context's Position to measure every point: "
          "points far from the pivot of a rotating object move faster.";
      return {position};
    }
    case K::connect_neighbors: {
      auto radius = input(27, T::number, "Radius", 100.);
      radius.minimum = 0;
      radius.description = "Points closer than this are joined by a straight line.";
      auto connections = input(29, T::integer, "Max Connections", std::int64_t{4});
      connections.minimum = 0;
      connections.maximum = 64;
      connections.description = "How many of its nearest neighbors each point reaches for. "
          "A point can carry more lines when other points reach for it.";
      return {geometry(), radius, connections};
    }
    case K::sample_curve: {
      auto factor = input(20, T::number, "Factor"); factor.minimum = 0; factor.maximum = 1;
      return {geometry(), input(21, T::integer, "Curve Index", std::int64_t{}), factor, name(), domain()};
    }
    case K::curve_length: return {geometry(), input(21, T::integer, "Curve Index", std::int64_t{})};
    case K::instance_on_points: return {geometry(), input(8, T::geometry, "Prototype"), selection(), input(24, T::number, "Rotation"), vector(25, "Scale", {1, 1})};
    case K::transform_instances: return {geometry(), selection(), vector(26, "Translation"), input(24, T::number, "Rotation"), vector(25, "Scale", {1, 1})};
    case K::realize_instances: return {geometry()};
    default: return {};
  }
}
void configure_graph_modeling(PropertyGraphNode& node) {
  if (graph_is_modeling(node.kind)) configure_graph_socket_node(node, graph_modeling_sockets(node, false));
}
bool valid_graph_modeling(const PropertyGraphNode& node) {
  if (!node.settings_source.empty()) return false;
  const auto specs = graph_modeling_sockets(node, false);
  if (specs.size() != node.input_properties.size() || specs.size() != node.group_values.size()) return false;
  const Document unused;
  for (std::size_t i = 0; i < specs.size(); ++i) {
    const auto& spec = specs[i]; const auto& value = node.group_values[i];
    if (!valid_graph_socket(spec) || value.socket != spec.id || node.input_properties[i] != spec.id.text() ||
        value.value.index() != spec.initial.index() || !std::isfinite(value.y) || !std::isfinite(value.z)) return false;
    if (spec.type == T::geometry) continue;
    const auto axis = spec.type == T::vector2 ? GraphSocketAxis::x : GraphSocketAxis::none;
    if (!valid_graph_socket_value(unused, node, spec.id, axis, value.value) ||
        (axis == GraphSocketAxis::x && !valid_graph_socket_value(unused, node, spec.id, GraphSocketAxis::y, value.y))) return false;
  }
  return true;
}
std::optional<GraphValue> graph_modeling_input(const PropertyGraphNode& node, std::size_t port,
    std::optional<GraphValue> connected, std::string& error) {
  const auto specs = graph_modeling_sockets(node, false);
  if (port >= specs.size() || port >= node.group_values.size()) { error = "Modeling input is unavailable."; return {}; }
  const auto& spec = specs[port];
  auto value = connected.value_or(graph_socket_value(spec, &node.group_values[port]));
  const auto type = graph_element_type(value);
  if (std::holds_alternative<GraphElementFieldPtr>(value) && !field_input(node.kind, port)) {
    error = "This setting requires a single value, not an element expression."; return {};
  }
  if (node.kind == K::store_named_attribute && port == 4) {
    if (type == T::number || type == T::integer || type == T::boolean || type == T::vector2 || type == T::color) return value;
    error = "Attributes support Number, Integer, Boolean, Vec2D or Color."; return {};
  }
  value = graph_convert_element(std::move(value), spec.type);
  if (graph_element_type(value) != (spec.type == T::enumeration ? T::string : spec.type)) {
    error = spec.name + " has an incompatible connection type."; return {};
  }
  if (spec.type == T::enumeration && ("|" + spec.choices + "|").find("|" + std::get<std::string>(value) + "|") == std::string::npos) {
    error = "Modeling mode is unavailable."; return {};
  }
  return value;
}
} // namespace vecto::core
