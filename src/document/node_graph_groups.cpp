#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/node_graph_loops.hpp"
#include "vecto/core/node_graph_modeling.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_set>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
AnimationValue socket_initial(GraphSocketType type) {
  if (type == GraphSocketType::integer) return std::int64_t{};
  if (type == GraphSocketType::boolean) return false;
  if (type == GraphSocketType::string || type == GraphSocketType::enumeration) return std::string{};
  if (type == GraphSocketType::color) return Color{};
  return 0.;
}
bool valid_socket(const GraphSocketDefinition& spec) {
  if (!is_uuid_v7(spec.id.text()) || spec.name.empty() || static_cast<unsigned>(spec.type) > static_cast<unsigned>(GraphSocketType::image) ||
      !std::isfinite(spec.minimum) || !std::isfinite(spec.maximum) || spec.minimum > spec.maximum ||
      spec.initial.index() != socket_initial(spec.type).index() || !std::isfinite(spec.initial_y) || !std::isfinite(spec.initial_z)) return false;
  if (const auto* n = std::get_if<double>(&spec.initial))
    if (!std::isfinite(*n) || *n < spec.minimum || *n > spec.maximum) return false;
  if (const auto* n = std::get_if<std::int64_t>(&spec.initial))
    if (*n < spec.minimum || *n > spec.maximum || *n < INT32_MIN || *n > INT32_MAX) return false;
  if (const auto* text = std::get_if<std::string>(&spec.initial))
    if (!valid_graph_string(*text) || (spec.type == GraphSocketType::enumeration &&
        (text->empty() || text->find('|') != std::string::npos || ("|" + spec.choices + "|").find("|" + *text + "|") == std::string::npos))) return false;
  if (const auto* color = std::get_if<Color>(&spec.initial); color && !valid_color(*color)) return false;
  if (spec.type == GraphSocketType::vector3 && (spec.initial_z < spec.minimum || spec.initial_z > spec.maximum)) return false;
  return (spec.type != GraphSocketType::vector2 && spec.type != GraphSocketType::vector3) || (spec.initial_y >= spec.minimum && spec.initial_y <= spec.maximum);
}
}
bool valid_graph_socket(const GraphSocketDefinition& spec) { return valid_socket(spec); }
const NodeGraphTag* Document::find_node_group(const Uuid& id) const noexcept {
  const auto it = std::ranges::find(node_groups_, id, &NodeGraphTag::id);
  return it == node_groups_.end() ? nullptr : &*it;
}
std::span<const NodeGraphTag> graph_scopes(const Document& doc, const Uuid& owner) {
  if (const auto* group = doc.find_node_group(owner)) return {group, 1};
  if (const auto* object = doc.object_of(owner)) return object->node_graphs;
  // A document Material owns its graph (shader-graph.md 4.1).
  if (const auto* graph = doc.surface_materials.graph(owner)) return {graph, 1};
  return {};
}
std::span<NodeGraphTag> mutable_graph_scopes(Document& doc, const Uuid& owner) {
  if (auto* group = doc.mutable_find<NodeGraphTag>(owner)) return {group, 1};
  if (auto* object = doc.mutable_object_of(owner)) return object->node_graphs;
  if (auto* graph = doc.surface_materials.mutable_graph(owner)) return {graph, 1};
  return {};
}
NodeGraphRef graph_authored_ref(const Document& doc, const NodeGraphRef& ref) {
  const auto* graph = node_graph(doc, ref);
  return graph && doc.find_node_group(graph->id) ? NodeGraphRef{graph->id, graph->id} : ref;
}
std::vector<Uuid> graph_group_owners(const Document& doc, const Uuid& id) {
  std::vector<Uuid> owners;
  std::unordered_map<std::string, bool> memo;
  const auto uses = [&](auto&& self, const NodeGraphTag& graph, std::size_t depth) -> bool {
    if (depth > 32) return false;
    if (const auto at = memo.find(graph.id.text()); at != memo.end()) return at->second;
    memo.emplace(graph.id.text(), false);
    for (const auto& node : graph.nodes) if (node.kind == PropertyGraphNodeKind::group) {
      if (node.group_definition == id) return memo[graph.id.text()] = true;
      const auto* child = doc.find_node_group(node.group_definition);
      if (child && self(self, *child, depth + 1)) return memo[graph.id.text()] = true;
    }
    return false;
  };
  for (const auto& owner : graph_objects(doc))
    if (std::ranges::any_of(doc.object_of(owner)->node_graphs, [&](const auto& graph) { return uses(uses, graph, 0); })) owners.push_back(owner);
  return owners;
}
std::string_view graph_socket_type_name(GraphSocketType type) {
  constexpr std::array names{"Number", "Integer", "Boolean", "String", "Vec2D", "Color", "Geometry", "Field", "Enum", "Vector3", "Particles", "Prototypes", "Image"};
  const auto index = static_cast<std::size_t>(type);
  return index < names.size() ? names[index] : "Number";
}
GraphSocketDefinition make_graph_socket(GraphSocketType type, std::string name) {
  GraphSocketDefinition socket; socket.id = make_uuid_v7(); socket.name = std::move(name); socket.type = type;
  socket.initial = socket_initial(type);
  return socket;
}
GraphValue graph_socket_value(const GraphSocketDefinition& spec, const GraphSocketValue* value) {
  if (spec.type == GraphSocketType::vector2) return Point{std::get<double>(value ? value->value : spec.initial), value ? value->y : spec.initial_y};
  if (spec.type == GraphSocketType::vector3) return SpatialPoint{std::get<double>(value ? value->value : spec.initial), value ? value->y : spec.initial_y, value ? value->z : spec.initial_z};
  if (spec.type == GraphSocketType::particles) return GraphParticleRecipePtr{};
  if (spec.type == GraphSocketType::prototypes) return GraphPrototypeCollectionPtr{};
  // An image is not a graph value: the image schedule follows the wire (graph_image_program.cpp).
  if (spec.type == GraphSocketType::geometry || spec.type == GraphSocketType::image) return GraphGeometryPtr{};
  if (spec.type == GraphSocketType::field) return GraphFieldPtr{};
  return std::visit([](const auto& v) { return GraphValue{v}; }, value ? value->value : spec.initial);
}
void configure_graph_group(const Document& doc, PropertyGraphNode& node) {
  if (graph_is_modeling(node.kind)) { configure_graph_modeling(node); return; }
  if (graph_has_loop_controls(node.kind)) { configure_graph_loop(node); return; }
  if (!graph_is_group(node.kind)) return;
  const auto* group = doc.find_node_group(node.group_definition);
  if (!group) return;
  const auto& specs = node.kind == PropertyGraphNodeKind::group_output ? group->group_outputs : group->group_inputs;
  configure_graph_socket_node(node, specs);
}
void configure_graph_socket_node(PropertyGraphNode& node, std::span<const GraphSocketDefinition> specs) {
  const auto previous = node;
  node.input_properties.clear(); node.inputs.assign(std::max(std::size_t{5}, specs.size()), {});
  node.input_outputs.assign(node.inputs.size(), {}); node.group_values.clear();
  for (std::size_t i = 0; i < specs.size(); ++i) {
    const auto& spec = specs[i];
    const auto old = std::ranges::find(previous.input_properties, spec.id.text());
    const auto value = std::ranges::find(previous.group_values, spec.id, &GraphSocketValue::socket);
    const bool compatible = value == previous.group_values.end() || value->value.index() == spec.initial.index();
    if (old != previous.input_properties.end() && compatible) {
      const auto port = static_cast<std::size_t>(old - previous.input_properties.begin());
      node.inputs[i] = graph_input(previous, port); node.input_outputs[i] = graph_input_output(previous, port);
    }
    node.input_properties.push_back(spec.id.text());
    node.group_values.push_back(compatible && value != previous.group_values.end() ? *value : GraphSocketValue{spec.id, spec.initial, spec.initial_y, spec.initial_z});
  }
}
NativeGraphNodeType graph_group_controls(const Document& doc, const PropertyGraphNode& node) {
  NativeGraphNodeType result{"group", "Node Group", {}};
  const auto* group = doc.find_node_group(node.group_definition);
  result.label = group ? group->name : "Value";
  const auto specs = graph_group_sockets(doc, node, node.kind == PropertyGraphNodeKind::group_input);
  for (const auto& spec : specs) {
    const auto id = "socket." + spec.id.text();
    const bool vector = spec.type == GraphSocketType::vector2 || spec.type == GraphSocketType::vector3;
    // Vector components read "<Name> X", "<Name> Y" (and Z).
    result.properties.push_back({id + (vector ? ".x" : ""), spec.name + (vector ? " X" : ""),
        spec.initial, spec.choices, spec.minimum, spec.maximum, graph_is_modeling(node.kind) || spec.type == GraphSocketType::integer ? 1. : .1});
    if (vector) result.properties.push_back({id + ".y", spec.name + " Y", spec.initial_y, {}, spec.minimum, spec.maximum, graph_is_modeling(node.kind) ? 1. : .1});
    if (spec.type == GraphSocketType::vector3) result.properties.push_back({id + ".z", spec.name + " Z", spec.initial_z, {}, spec.minimum, spec.maximum, .1});
  }
  return result;
}
std::vector<GraphSocketDefinition> graph_group_sockets(const Document& doc, const PropertyGraphNode& node, bool outputs) {
  if (graph_is_modeling(node.kind)) return graph_modeling_sockets(node, outputs);
  if (graph_has_loop_controls(node.kind)) return graph_loop_sockets(node, outputs);
  if (node.kind == PropertyGraphNodeKind::group_value && !node.group_values.empty()) {
    if (node.value_socket) return {*node.value_socket};
    return {};
  }
  const auto* group = doc.find_node_group(node.group_definition);
  if (!group) return {};
  if (node.kind == PropertyGraphNodeKind::group_output) return outputs ? std::vector<GraphSocketDefinition>{} : group->group_outputs;
  if (node.kind == PropertyGraphNodeKind::group_input) return outputs ? group->group_inputs : std::vector<GraphSocketDefinition>{};
  return outputs ? group->group_outputs : group->group_inputs;
}
std::optional<AnimationValue> graph_socket_value(const PropertyGraphNode& node, const Uuid& socket, GraphSocketAxis axis) {
  // An FX Graph's Input node holds its controls' values (fx_graph.hpp).
  if (!graph_has_socket_controls(node.kind) && node.kind != PropertyGraphNodeKind::group && node.kind != PropertyGraphNodeKind::group_output &&
      node.kind != PropertyGraphNodeKind::group_value && node.kind != PropertyGraphNodeKind::fx_input) return {};
  for (const auto& value : node.group_values) {
    if (value.socket != socket) continue;
    if (axis == GraphSocketAxis::y) return value.y;
    if (axis == GraphSocketAxis::z) return value.z;
    return value.value;
  }
  return {};
}
bool valid_graph_socket_value(const Document& doc, const PropertyGraphNode& node, const Uuid& socket, GraphSocketAxis axis, const AnimationValue& value) {
  return valid_graph_socket_value(graph_group_sockets(doc, node, false), socket, axis, value);
}
bool valid_graph_socket_value(std::span<const GraphSocketDefinition> specs, const Uuid& socket, GraphSocketAxis axis, const AnimationValue& value) {
  for (const auto& spec : specs) {
    if (spec.type == GraphSocketType::geometry || spec.type == GraphSocketType::field ||
        spec.type == GraphSocketType::particles || spec.type == GraphSocketType::prototypes ||
        spec.type == GraphSocketType::image) continue;
    if (spec.id != socket || (spec.type == GraphSocketType::vector3 ? axis == GraphSocketAxis::none :
        spec.type == GraphSocketType::vector2 ? axis != GraphSocketAxis::x && axis != GraphSocketAxis::y : axis != GraphSocketAxis::none)) continue;
    if (value.index() != spec.initial.index()) return false;
    if (const auto* n = std::get_if<double>(&value)) return std::isfinite(*n) && *n >= spec.minimum && *n <= spec.maximum;
    if (const auto* n = std::get_if<std::int64_t>(&value)) return *n >= spec.minimum && *n <= spec.maximum && *n >= INT32_MIN && *n <= INT32_MAX;
    if (const auto* text = std::get_if<std::string>(&value)) return valid_graph_string(*text) &&
        (spec.type != GraphSocketType::enumeration || (!text->empty() && text->find('|') == std::string::npos && ("|" + spec.choices + "|").find("|" + *text + "|") != std::string::npos));
    if (const auto* color = std::get_if<Color>(&value)) return valid_color(*color);
    return true;
  }
  return false;
}
bool apply_graph_socket_value(PropertyGraphNode& node, const Uuid& socket, GraphSocketAxis axis, const AnimationValue& value) {
  for (auto& entry : node.group_values) {
    if (entry.socket != socket) continue;
    if (axis == GraphSocketAxis::y) entry.y = std::get<double>(value);
    else if (axis == GraphSocketAxis::z) entry.z = std::get<double>(value);
    else entry.value = value;
    return true;
  }
  return false;
}
bool valid_graph_groups(const Document& doc) {
  std::unordered_set<std::string> identities, stack;
  for (const auto& group : doc.node_groups()) {
    if (!valid_node_graph(group) || !identities.insert(group.id.text()).second) return false;
    std::unordered_set<std::string> sockets;
    for (const auto* specs : {&group.group_inputs, &group.group_outputs}) for (const auto& spec : *specs) {
      if (!valid_socket(spec) || !sockets.insert(spec.id.text()).second) return false;
    }
    // An image leaves a group (a Rasterize node inside it); none enters: FX nodes stay outside.
    if (std::ranges::any_of(group.group_inputs, [](const GraphSocketDefinition& spec) {
          return spec.type == GraphSocketType::image;
        })) return false;
    if (std::ranges::count(group.nodes, PropertyGraphNodeKind::group_input, &PropertyGraphNode::kind) != 1 ||
        std::ranges::count(group.nodes, PropertyGraphNodeKind::group_output, &PropertyGraphNode::kind) != 1) return false;
  }
  std::unordered_map<std::string, std::size_t> heights;
  const auto check = [&](auto&& self, const NodeGraphTag& graph, std::size_t depth) -> bool {
    if (depth > 32 || !stack.insert(graph.id.text()).second) return false;
    if (heights.contains(graph.id.text())) { stack.erase(graph.id.text()); return depth + heights.at(graph.id.text()) <= 32; }
    std::size_t height{};
    for (const auto& node : graph.nodes) {
      if (graph_is_group(node.kind)) {
        const auto* definition = doc.find_node_group(node.group_definition);
        if (!definition || (node.kind != PropertyGraphNodeKind::group && (definition->id != graph.id || !doc.find_node_group(graph.id)))) return false;
        if (node.kind == PropertyGraphNodeKind::group) {
          if (!self(self, *definition, depth + 1)) return false;
          height = std::max(height, heights.at(definition->id.text()) + 1);
        }
        const auto& specs = node.kind == PropertyGraphNodeKind::group_output ? definition->group_outputs : definition->group_inputs;
        if (node.group_values.size() != specs.size() || node.input_properties.size() != specs.size()) return false;
        for (std::size_t i = 0; i < specs.size(); ++i) {
          const auto& value = node.group_values[i]; const auto& spec = specs[i];
          if (value.socket != spec.id || node.input_properties[i] != spec.id.text() || value.value.index() != spec.initial.index() || !std::isfinite(value.y) || !std::isfinite(value.z)) return false;
          if (node.kind != PropertyGraphNodeKind::group_input && spec.type != GraphSocketType::geometry && spec.type != GraphSocketType::field &&
              spec.type != GraphSocketType::particles && spec.type != GraphSocketType::prototypes &&
              spec.type != GraphSocketType::image) {
            using A = GraphSocketAxis;
            const bool vector = spec.type == GraphSocketType::vector2 || spec.type == GraphSocketType::vector3;
            if (!valid_graph_socket_value(doc, node, spec.id, vector ? A::x : A::none, value.value) ||
                (vector && !valid_graph_socket_value(doc, node, spec.id, A::y, value.y)) ||
                (spec.type == GraphSocketType::vector3 && !valid_graph_socket_value(doc, node, spec.id, A::z, value.z))) return false;
          }
        }
      }
      if (node.kind == PropertyGraphNodeKind::group_value && (!node.value_socket || !valid_socket(*node.value_socket))) return false;
      for (std::size_t p = 0; p < node.inputs.size(); ++p) if (const auto from = graph_input(node, p)) {
        const auto* source = graph_node(graph, *from);
        if (!source || (source->kind != PropertyGraphNodeKind::group && source->kind != PropertyGraphNodeKind::group_input)) continue;
        const auto* definition = doc.find_node_group(source->group_definition);
        if (!definition) return false;
        const auto& specs = source->kind == PropertyGraphNodeKind::group ? definition->group_outputs : definition->group_inputs;
        if (std::ranges::none_of(specs, [&](const auto& spec) { return spec.id.text() == graph_input_output(node, p); })) return false;
      }
    }
    heights.emplace(graph.id.text(), height); stack.erase(graph.id.text()); return depth + height <= 32;
  };
  for (const auto& group : doc.node_groups()) if (!check(check, group, 0)) return false;
  for (const auto& owner : graph_objects(doc)) for (const auto& graph : doc.object_of(owner)->node_graphs)
    if (!check(check, graph, 0)) return false;
  return true;
}
bool Document::replace_graph(const NodeGraphRef& ref, NodeGraphTag replacement, bool presentation) {
  const auto canonical = graph_authored_ref(*this, ref);
  if (canonical.tag != replacement.id) return false;
  if (find_node_group(canonical.tag)) {
    auto groups = node_groups_;
    *std::ranges::find(groups, canonical.tag, &NodeGraphTag::id) = std::move(replacement);
    return replace_node_groups(std::move(groups), presentation);
  }
  if (surface_materials.graph(ref.owner)) return surface_materials.set_graph(ref.owner, std::move(replacement));
  const auto* object = object_of(ref.owner);
  if (!object) return false;
  auto graphs = object->node_graphs;
  const auto found = std::ranges::find(graphs, ref.tag, &NodeGraphTag::id);
  if (found == graphs.end()) return false;
  *found = std::move(replacement); return replace_node_graphs(ref.owner, std::move(graphs), presentation);
}
bool Document::replace_node_groups(std::vector<NodeGraphTag> groups, bool presentation) {
  if (groups == node_groups_) return true;
  if (presentation) {
    if (groups.size() != node_groups_.size()) return false;
    for (std::size_t i = 0; i < groups.size(); ++i) if (!same_graph_program(groups[i], node_groups_[i])) return false;
  }
  auto candidate = *this;
  candidate.node_groups_ = std::move(groups);
  std::vector<Uuid> affected;
  for (const auto& group : candidate.node_groups_) {
    const auto* previous = find_node_group(group.id);
    if (previous && same_graph_program(*previous, group)) continue;
    for (const auto& owner : graph_group_owners(*this, group.id))
      if (std::ranges::find(affected, owner) == affected.end()) affected.push_back(owner);
  }
  const auto configure = [&](NodeGraphTag& graph) {
    for (auto& node : graph.nodes) {
      if (!graph_is_group(node.kind)) continue;
      const auto before = graph_group_sockets(*this, node, false);
      if (node.kind == PropertyGraphNodeKind::group && !node.settings_source.empty())
        if (const auto* source = graph_node_settings(graph, node.id)) node.group_definition = source->group_definition;
      const auto after = graph_group_sockets(candidate, node, false);
      for (const auto& spec : before) {
        const auto next = std::ranges::find(after, spec.id, &GraphSocketDefinition::id);
        if (next == after.end() || next->type == spec.type) continue;
        const auto port = static_cast<std::size_t>(std::ranges::find(node.input_properties, spec.id.text()) - node.input_properties.begin());
        if (port < node.inputs.size()) { node.inputs[port].reset(); if (port < node.input_outputs.size()) node.input_outputs[port].clear(); }
        std::erase_if(node.group_values, [&](const auto& value) { return value.socket == spec.id; });
        const auto prefix = graph_parameter_property(graph.id, node.id, "socket." + spec.id.text());
        std::erase_if(candidate.mutable_animation_tracks(), [&](const auto& track) { return track.property.starts_with(prefix); });
      }
      configure_graph_group(candidate, node);
    }
    for (auto& node : graph.nodes) for (std::size_t p = 0; p < node.inputs.size(); ++p) if (node.inputs[p]) {
      const auto* source = graph_node(graph, *node.inputs[p]);
      if (!source || (source->kind != PropertyGraphNodeKind::group && source->kind != PropertyGraphNodeKind::group_input)) continue;
      const auto* definition = candidate.find_node_group(source->group_definition);
      if (!definition) continue;
      const auto& sockets = source->kind == PropertyGraphNodeKind::group ? definition->group_outputs : definition->group_inputs;
      const auto socket = std::ranges::find_if(sockets, [&](const auto& spec) { return spec.id.text() == graph_input_output(node, p); });
      const auto before = graph_group_sockets(*this, *source, true);
      const auto old = std::ranges::find_if(before, [&](const auto& spec) { return spec.id.text() == graph_input_output(node, p); });
      if (socket == sockets.end() || (old != before.end() && socket->type != old->type)) {
        node.inputs[p].reset(); if (p < node.input_outputs.size()) node.input_outputs[p].clear();
      }
    }
  };
  if (!presentation) {
    // The members of the nodes inside a group go with their nodes (graph_effects.hpp).
    for (auto& group : candidate.node_groups_) {
      (void)prune_graph_effects(group);
      sync_graph_field_layers(group);
    }
    for (auto& group : candidate.node_groups_) configure(group);
    for (const auto& owner : graph_objects(candidate)) {
      auto* object = candidate.mutable_object_of(owner);
      for (auto& graph : object->node_graphs) configure(graph);
      if (std::ranges::find(affected, owner) != affected.end()) {
        if (effective_lock(owner, LockScope::full_branch) || effective_lock(owner, LockScope::transform)) return false;
      }
    }
  }
  if (!valid_graph_groups(candidate)) return false;
  for (const auto& group : candidate.node_groups_)
    if (!graph_image_refusal(group, &candidate).empty()) return false;
  if (!presentation) {
    // Tracks of deleted nodes go with them, and so do a definition's effect.* and
    // appearance.entry.* tracks once no member inside it holds them.
    std::erase_if(candidate.mutable_animation_tracks(), [&](const auto& track) {
      const bool member_track = (track.property.starts_with("effect.") || track.property.starts_with("appearance.entry.")) &&
          candidate.find_node_group(track.owner);
      return (track.property.starts_with(kNodeGraphPrefix) || member_track) &&
          !animatable_property_type(candidate, track.owner, track.property);
    });
    for (const auto& track : candidate.base_animation_tracks()) if (track.property.starts_with(kNodeGraphPrefix) && track.property.find(".socket.") != std::string::npos)
      for (const auto& key : track.keys) if (!valid_graph_parameter(candidate, {track.owner, track.property}, key.value)) return false;
    candidate.mark_changed(affected, true);
  }
  *this = std::move(candidate); return true;
}
} // namespace vecto::core
