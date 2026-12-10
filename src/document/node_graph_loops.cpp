#include "vecto/core/node_graph_loops.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_set>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;
using T = GraphSocketType;
GraphSocketDefinition fixed(unsigned id, T type, std::string name) {
  static const auto defaults = [] {
    std::array<GraphSocketDefinition, 10> values;
    for (std::size_t i = 0; i < values.size(); ++i) values[i] = make_graph_socket(static_cast<T>(i), "Value");
    return values;
  }();
  auto spec = defaults[static_cast<std::size_t>(type)]; spec.name = std::move(name);
  spec.id = Uuid{"01900000-0000-7000-8000-0000000000" + std::string(id < 10 ? "0" : "") + std::to_string(id)};
  return spec;
}
}
std::vector<GraphSocketDefinition> graph_loop_sockets(const PropertyGraphNode& node, bool outputs) {
  const auto output = [](T type, std::string name, std::string id, std::string description = {}) {
    auto spec = fixed(0, type, std::move(name)); spec.id = Uuid{std::move(id)};
    spec.description = std::move(description); return spec;
  };
  if (node.kind == K::set_point_position || node.kind == K::geometry_property) {
    if (outputs) {
      if (node.kind == K::set_point_position || node.integer < 0 || std::size_t(node.integer) >= kGraphGeometryProperties.size()) return {};
      const auto& property = kGraphGeometryProperties[std::size_t(node.integer)];
      return {output(property.type, std::string(property.label), "value", "Read from the input geometry at Point Index. Positions are owner-local.")};
    }
    auto index = fixed(7, T::integer, "Point Index"); index.minimum = 0; index.maximum = kGraphLoopIterations;
    std::vector specs{fixed(4, T::geometry, "Geometry"), index};
    if (node.kind == K::set_point_position) {
      auto position = fixed(6, T::vector2, "Position"); position.description = "Position in the graph owner's local space.";
      specs.push_back(std::move(position));
    }
    return specs;
  }
  if (outputs) {
    std::vector specs{output(T::geometry, "Geometry", "geometry", node.kind == K::loop_begin ?
        "Original input geometry, unchanged each iteration. Use this for independent passes." : "Completed loop geometry.")};
    if (node.kind == K::loop_begin) {
      specs.push_back(output(T::integer, "Iteration", "iteration", "Zero-based iteration. In Points mode, this is the point index in the original geometry."));
      specs.push_back(output(T::geometry, "Previous Geometry", "previous_geometry", "Feedback from the previous Loop End result. Iteration zero uses the original geometry."));
    }
    return specs;
  }
  std::vector<GraphSocketDefinition> specs;
  if (node.kind == K::loop_begin) {
    auto domain = fixed(1, T::enumeration, "Domain"); domain.initial = std::string{"Repeat"}; domain.choices = "Repeat|Points";
    auto count = fixed(2, T::integer, "Iterations"); count.initial = std::int64_t{10}; count.minimum = 0; count.maximum = kGraphLoopIterations;
    specs = {domain, count};
  } else specs = {fixed(5, T::boolean, "Collect Geometry")};
  specs.push_back(fixed(4, T::geometry, "Geometry"));
  return specs;
}
void configure_graph_loop(PropertyGraphNode& node) {
  if (!graph_has_loop_controls(node.kind)) return;
  const auto specs = graph_loop_sockets(node, false);
  const auto old = node;
  node.inputs.assign(std::max(std::size_t{5}, specs.size()), {});
  node.input_outputs.assign(node.inputs.size(), {}); node.input_properties.clear(); node.group_values.clear();
  for (const auto& spec : specs) {
    const auto at = std::ranges::find(old.input_properties, spec.id.text());
    const auto value = std::ranges::find(old.group_values, spec.id, &GraphSocketValue::socket);
    const bool compatible = value != old.group_values.end() && value->value.index() == spec.initial.index();
    const auto i = node.input_properties.size();
    if (at != old.input_properties.end() && compatible) {
      const auto p = static_cast<std::size_t>(at - old.input_properties.begin());
      node.inputs[i] = graph_input(old, p); node.input_outputs[i] = graph_input_output(old, p);
    }
    node.input_properties.push_back(spec.id.text());
    node.group_values.push_back(compatible ? *value : GraphSocketValue{spec.id, spec.initial, spec.initial_y, spec.initial_z});
  }
}
std::pair<PropertyGraphNode, PropertyGraphNode> make_graph_loop(Point position) {
  PropertyGraphNode begin, end;
  begin.id = make_uuid_v7(); end.id = make_uuid_v7(); begin.kind = K::loop_begin; end.kind = K::loop_end;
  begin.loop_partner = end.id; end.loop_partner = begin.id; begin.position = position; end.position = {position.x + 720, position.y};
  configure_graph_loop(begin); configure_graph_loop(end);
  end.inputs[1] = begin.id; end.input_outputs[1] = "geometry";
  return {begin, end};
}
std::optional<GraphValue> graph_loop_input(const PropertyGraphNode& node, std::size_t port,
    std::optional<GraphValue> connected, std::string& error) {
  const auto specs = graph_loop_sockets(node, false);
  if (port >= specs.size() || port >= node.group_values.size()) { error = "Loop input is unavailable."; return {}; }
  const auto& spec = specs[port];
  const auto fallback = graph_socket_value(spec, &node.group_values[port]);
  auto value = connected.value_or(fallback);
  if (spec.type == T::number) {
    if (const auto* p = std::get_if<Point>(&value)) value = p->x;
  } else if (spec.type == T::vector2) {
    if (const auto* n = std::get_if<double>(&value)) value = Point{*n, *n};
  }
  if (value.index() != fallback.index()) { error = "Loop socket type does not match its connection."; return {}; }
  if (const auto* n = std::get_if<double>(&value); n && !std::isfinite(*n)) { error = "Loop value must be finite."; return {}; }
  if (spec.type == T::enumeration && ("|" + spec.choices + "|").find("|" + std::get<std::string>(value) + "|") == std::string::npos) {
    error = "Loop mode is unavailable."; return {};
  }
  return value;
}
std::vector<Uuid> graph_loop_scope(const NodeGraphTag& graph, const Uuid& id, std::string& error) {
  std::unordered_map<std::string, std::vector<Uuid>> memo;
  std::unordered_set<std::string> visiting;
  const auto scope = [&](auto&& self, const Uuid& id) -> std::vector<Uuid> {
    if (const auto at = memo.find(id.text()); at != memo.end()) return at->second;
    if (!visiting.insert(id.text()).second) { error = "Loop boundary has a cyclic dependency."; return {}; }
    std::vector<Uuid> result;
    const auto merge = [&](const std::vector<Uuid>& other) {
      const auto shared = std::min(result.size(), other.size());
      if (!std::equal(result.begin(), result.begin() + shared, other.begin())) error = "Crossing loop zones are not allowed. Connect completed Loop End outputs.";
      if (other.size() > result.size()) result = other;
    };
    if (const auto* node = graph_node(graph, id)) {
      for (std::size_t p = 0; p < graph_input_count(*node); ++p)
        if (graph_input_active(node->kind, p)) if (const auto from = graph_input(*node, p)) merge(self(self, *from));
      if (node->kind == K::loop_begin) result.push_back(id);
      if (node->kind == K::loop_end) {
        merge(self(self, node->loop_partner));
        if (result.empty() || result.back() != node->loop_partner) error = "Loop End must close its matching innermost Begin.";
        else result.pop_back();
      }
      if (result.size() > 16) error = "Loop nesting exceeds the 16-zone budget.";
      if (!result.empty() && (node->kind == K::write_property || node->kind == K::output_geometry || node->kind == K::output_particles))
        error = "Connect a completed Loop End before writing scene outputs.";
    }
    visiting.erase(id.text()); memo[id.text()] = result; return result;
  };
  return scope(scope, id);
}
bool valid_graph_loops(const NodeGraphTag& graph) {
  bool has_loops{};
  if (std::ranges::none_of(graph.nodes, [](const auto& node) { return graph_has_loop_controls(node.kind); })) return true;
  const Document unused;
  for (const auto& node : graph.nodes) if (graph_has_loop_controls(node.kind)) {
    has_loops = true;
    if (!node.settings_source.empty()) return false;
    if (node.kind == K::geometry_property && (node.integer < 0 || std::size_t(node.integer) >= kGraphGeometryProperties.size())) return false;
    if (graph_is_loop(node.kind)) {
      const auto* partner = graph_node(graph, node.loop_partner);
      if (!partner || partner->loop_partner != node.id || !graph_is_loop(partner->kind) || partner->kind == node.kind) return false;
    }
    std::unordered_set<std::string> ids;
    const auto specs = graph_loop_sockets(node, false);
    if (specs.size() != node.group_values.size() || specs.size() != node.input_properties.size()) return false;
    for (std::size_t i = 0; i < specs.size(); ++i) {
      const auto& spec = specs[i]; const auto& value = node.group_values[i];
      if (!valid_graph_socket(spec) || !ids.insert(spec.id.text()).second || spec.type == T::particles || spec.type == T::prototypes ||
          value.socket != spec.id || node.input_properties[i] != spec.id.text() || value.value.index() != spec.initial.index() ||
          !std::isfinite(value.y) || !std::isfinite(value.z)) return false;
      if (spec.type != T::geometry && spec.type != T::field) {
        using A = GraphSocketAxis;
        const bool vector = spec.type == T::vector2 || spec.type == T::vector3;
        if (!valid_graph_socket_value(unused, node, spec.id, vector ? A::x : A::none, value.value) ||
            (vector && !valid_graph_socket_value(unused, node, spec.id, A::y, value.y)) ||
            (spec.type == T::vector3 && !valid_graph_socket_value(unused, node, spec.id, A::z, value.z))) return false;
      }
    }
  }
  if (has_loops) for (const auto& node : graph.nodes) {
    std::string error; (void)graph_loop_scope(graph, node.id, error); if (!error.empty()) return false;
    for (std::size_t p = 0; p < graph_input_count(node); ++p) if (const auto source = graph_input(node, p)) {
      const auto* from = graph_node(graph, *source);
      if (from && (graph_is_loop(from->kind) || from->kind == K::geometry_property)) {
        const auto specs = graph_loop_sockets(*from, true);
        if (std::ranges::none_of(specs, [&](const auto& spec) { return spec.id.text() == graph_input_output(node, p); })) return false;
      }
    }
  }
  return true;
}
std::vector<Uuid> graph_loop_selection(const NodeGraphTag& graph, std::span<const Uuid> selected, bool include_viewers) {
  std::vector<Uuid> ids(selected.begin(), selected.end());
  for (std::size_t i = 0; i < ids.size(); ++i) if (const auto* node = graph_node(graph, ids[i]); node && graph_is_loop(node->kind)) {
    const auto begin = node->kind == K::loop_begin ? node->id : node->loop_partner;
    for (const auto& candidate : graph.nodes) {
      // A graph has one Viewer; copying a zone keeps its existing inspection.
      if (!include_viewers && candidate.kind == K::viewer) continue;
      std::string error; const auto scope = graph_loop_scope(graph, candidate.id, error);
      if (candidate.id == node->loop_partner || std::ranges::find(scope, begin) != scope.end())
        if (std::ranges::find(ids, candidate.id) == ids.end()) ids.push_back(candidate.id);
    }
  }
  return ids;
}
} // namespace vecto::core
