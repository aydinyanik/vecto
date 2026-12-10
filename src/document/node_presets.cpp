#include "vecto/core/node_presets.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"
#include "node_preset_definitions.hpp"
#include "vecto/core/graph_profiles.hpp"
#include <algorithm>
#include <array>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;
PropertyGraphNode make_node(K kind, Point position) {
  PropertyGraphNode node; node.id = make_uuid_v7(); node.kind = kind; node.position = position;
  node.input_values = graph_input_defaults(kind);
  node.inputs.resize(std::max(node.inputs.size(), graph_node_type(kind)->input_count));
  return node;
}
void connect(PropertyGraphNode& to, std::size_t port, const PropertyGraphNode& from, std::string socket = {}) {
  if (to.inputs.size() <= port) to.inputs.resize(port + 1);
  to.input_outputs.resize(to.inputs.size());
  to.inputs[port] = from.id; to.input_outputs[port] = std::move(socket);
}
const std::vector<NodePreset>& preset_list() noexcept {
  static const auto list = [] {
    std::vector<NodePreset> result;
    for (const auto& spec : node_preset_specs()) result.push_back(spec.preset);
    return result;
  }();
  return list;
}
} // namespace

std::span<const NodePreset> node_presets() noexcept { return preset_list(); }
const NodePreset* find_node_preset(std::string_view id) noexcept {
  const auto& list = preset_list();
  const auto at = std::ranges::find(list, id, &NodePreset::id);
  return at == list.end() ? nullptr : &*at;
}
std::optional<GraphWriteProperty> node_preset_target(const Document& doc, const Uuid& owner, std::string_view property) {
  for (const auto& spec : graph_properties(doc, owner)) {
    if (spec.resource != GraphResourceType{}) continue;
    if (spec.type == AnimationValueType::text && spec.id == property) return spec;
    if (spec.type != AnimationValueType::number) continue;
    if (spec.id == property || graph_property_first(spec) == property || spec.second == property) return spec;
  }
  return {};
}
bool node_preset_supports(const Document& doc, const Uuid& owner, std::string_view property, std::string_view preset) {
  const auto* spec = find_node_preset_spec(preset);
  const auto target = spec ? node_preset_target(doc, owner, property) : std::nullopt;
  if (!target) return false;
  switch (spec->target) {
    case NodePresetTarget::text: return target->type == AnimationValueType::text;
    case NodePresetTarget::position: return target->id == kGraphPosition;
    case NodePresetTarget::numeric: return target->type == AnimationValueType::number;
  }
  return false;
}
bool node_preset_allows_component(std::string_view preset) {
  const auto* spec = find_node_preset_spec(preset);
  return spec && spec->wiring != NodePresetWiring::roll && spec->target != NodePresetTarget::text;
}
std::vector<std::pair<std::string, std::string>> node_preset_components(const GraphWriteProperty& spec) {
  if (spec.second.empty()) return {};
  return {{graph_property_first(spec), "X"}, {spec.second, "Y"}};
}
std::optional<NodeGraphRef> apply_node_preset(Document& doc, const Uuid& owner, std::string_view property,
                                              std::string_view preset_id, bool component_only) {
  const auto* spec = find_node_preset_spec(preset_id);
  if (!spec || !doc.object_of(owner) || !node_preset_supports(doc, owner, property, preset_id)) return {};
  const auto target = *node_preset_target(doc, owner, property);
  const auto& preset = spec->preset;
  using W = NodePresetWiring;
  const bool vector = !target.second.empty();
  const auto definition_id = node_preset_definition_id(preset.id, vector);
  if (std::ranges::find(doc.node_groups(), definition_id, &NodeGraphTag::preset) == doc.node_groups().end()) {
    auto groups = doc.node_groups();
    auto built = build_node_preset(preset.id, vector);
    if (!built) return {};
    groups.push_back(std::move(*built));
    if (!doc.replace_node_groups(std::move(groups))) return {};
  }
  const auto& definition = *std::ranges::find(doc.node_groups(), definition_id, &NodeGraphTag::preset);
  const auto socket = [&](std::string_view name) -> std::optional<std::size_t> {
    const auto at = std::ranges::find(definition.group_inputs, name, &GraphSocketDefinition::name);
    return at == definition.group_inputs.end() ? std::nullopt : std::optional{static_cast<std::size_t>(at - definition.group_inputs.begin())};
  };
  const auto output = [&](std::size_t index) { return definition.group_outputs[index].id.text(); };
  component_only = component_only && node_preset_allows_component(preset.id);
  const bool second = component_only && vector && property == target.second;
  component_only = component_only && vector;
  NodeGraphTag graph; graph.id = make_uuid_v7(); graph.preset = std::string(preset.id);
  graph.name = std::string(preset.name) + (spec->target == NodePresetTarget::text ? std::string{} : " · " + target.label) +
      (component_only ? (second ? " Y" : " X") : "");
  auto read = make_node(K::read_animated, {0, 0});
  read.scope = graph_property_scope(target.id);
  configure_graph_properties(doc, owner, read);
  auto call = make_node(K::group, {380, 0});
  call.group_definition = definition.id;
  configure_graph_group(doc, call);
  std::vector<PropertyGraphNode> nodes;
  if (spec->target != NodePresetTarget::text) nodes.push_back(read);
  // The effect's source node and socket.
  Uuid effect_id = call.id;
  std::string effect_socket = output(0);
  switch (spec->wiring) {
    case W::time: {
      // Animated + (sampled at the group's Time - Animated) * Strength, outside the group.
      auto sample = make_node(K::read_at_time, {380, 300});
      sample.scope = read.scope;
      configure_graph_properties(doc, owner, sample);
      connect(sample, 0, call, output(0));
      auto delta = make_node(vector ? K::vector_subtract : K::subtract, {600, 200});
      connect(delta, 0, sample, target.id); connect(delta, 1, read, target.id);
      auto scaled = make_node(vector ? K::vector_scale : K::multiply, {760, 200});
      connect(scaled, 0, delta); connect(scaled, vector ? 3 : 1, call, output(1));
      auto blended = make_node(vector ? K::vector_add : K::add, {920, 100});
      connect(blended, 0, read, target.id); connect(blended, 1, scaled);
      effect_id = blended.id; effect_socket.clear();
      nodes.insert(nodes.end(), {call, sample, delta, scaled, blended});
      break;
    }
    case W::curve: {
      connect(call, 0, read, target.id);
      auto curve = make_node(K::curve_map, {160, 260});
      curve.input_values = {0, 0, 100, 0, 200}; curve.shape_profile = default_curve_map_profile();
      connect(curve, 0, read, target.id);
      if (!socket("Mapped")) return {};
      connect(call, *socket("Mapped"), curve);
      nodes.insert(nodes.end(), {curve, call});
      break;
    }
    case W::field: {
      // The Field (picked in the controls) is sampled at the object's position.
      connect(call, 0, read, target.id);
      auto x = make_node(K::vector_x, {160, 260}), y = make_node(K::vector_y, {160, 360});
      connect(x, 0, read, std::string(kGraphPosition)); connect(y, 0, read, std::string(kGraphPosition));
      auto sample = make_node(K::sample_field, {300, 260});
      sample.reference = {true, {}, {}};
      connect(sample, 0, x); connect(sample, 1, y);
      if (!socket("Weight")) return {};
      connect(call, *socket("Weight"), sample, "weight");
      nodes.insert(nodes.end(), {x, y, sample, call});
      break;
    }
    case W::surface: {
      // A ray straight down (+Y) from far above the object onto the picked surface.
      connect(call, 0, read, target.id);
      auto x = make_node(K::vector_x, {160, 260}), y = make_node(K::vector_y, {160, 360});
      connect(x, 0, read, target.id); connect(y, 0, read, target.id);
      auto above = make_node(K::add, {240, 360});
      connect(above, 0, y); above.input_values[1] = -5000;
      auto ray = make_node(K::raycast, {320, 260});
      ray.reference = {true, {}, {}};
      connect(ray, 0, x); connect(ray, 1, above);
      ray.input_values[2] = 90; ray.input_values[3] = 10000; ray.input_values[4] = 0;
      if (!socket("Hit Position") || !socket("Hit")) return {};
      connect(call, *socket("Hit Position"), ray, "position");
      connect(call, *socket("Hit"), ray, "hit");
      nodes.insert(nodes.end(), {x, y, above, ray, call});
      break;
    }
    case W::timecode: {
      auto clip = make_node(K::clip_timing, {0, 0});
      for (const auto& [name, field] : std::array<std::pair<std::string_view, std::string_view>, 6>{{
               {"Record TC", "record_tc"}, {"Source TC", "source_tc"}, {"Shot Name", "clip_name"},
               {"Frame in Shot", "clip_frame"}, {"Shot Length", "clip_length"}, {"Frames to Cut", "frames_remaining"}}})
        if (const auto port = socket(name)) connect(call, *port, clip, std::string(field));
      nodes.insert(nodes.end(), {clip, call});
      break;
    }
    case W::roll: {
      // Rotation 0 offset sits at the authored X; the animated Position is the travel.
      auto rest = make_node(K::read_authored, {0, 300});
      configure_graph_properties(doc, owner, rest);
      auto rest_x = make_node(K::vector_x, {160, 300});
      connect(rest_x, 0, rest, std::string(kGraphPosition));
      auto roll = make_node(K::roll_on_surface, {320, 200});
      roll.reference = {true, {}, {}};
      connect(roll, 0, read, std::string(kGraphGeometry)); connect(roll, 1, read, target.id);
      connect(roll, 2, rest_x); connect(roll, 3, rest, std::string(kTransformRotation));
      connect(call, 0, read, target.id);
      if (!socket("Rolled Position") || !socket("Rotation") || !socket("Rolled Rotation")) return {};
      connect(call, *socket("Rolled Position"), roll, "position");
      connect(call, *socket("Rotation"), read, std::string(kTransformRotation));
      connect(call, *socket("Rolled Rotation"), roll, "rotation");
      nodes.insert(nodes.end(), {rest, rest_x, roll, call});
      component_only = false;
      break;
    }
    case W::counter: nodes.push_back(call); break;
    case W::plain: connect(call, 0, read, target.id); nodes.push_back(call); break;
  }
  auto write = make_node(K::write_property, {1240, 0});
  write.scope = read.scope;
  configure_graph_properties(doc, owner, write);
  const auto port = graph_property_port(write, target.id);
  if (port >= write.input_properties.size()) return {};
  const auto from = [&](PropertyGraphNode& to, std::size_t to_port) {
    to.inputs[to_port] = effect_id; to.input_outputs.resize(to.inputs.size()); to.input_outputs[to_port] = effect_socket;
  };
  if (spec->wiring == W::roll) {
    const auto rotation = graph_property_port(write, kTransformRotation);
    if (rotation >= write.input_properties.size()) return {};
    connect(write, rotation, call, output(1));
  }
  if (spec->wiring == W::timecode) {
    // Strength fades the burn-in through Fill Opacity when the text has a base fill.
    const auto opacity = graph_property_port(write, "appearance.base.fill.color.component.alpha");
    if (opacity < write.input_properties.size()) connect(write, opacity, call, output(1));
  }
  if (component_only) {
    // Keep the untouched component at its incoming value: X from one source, Y from the other.
    auto effect_x = make_node(K::vector_x, {1080, second ? 160. : 0.}), effect_y = make_node(K::vector_y, {1080, second ? 0. : 160.});
    if (second) { connect(effect_x, 0, read, target.id); from(effect_y, 0); }
    else { from(effect_x, 0); connect(effect_y, 0, read, target.id); }
    auto pair = make_node(K::vector2, {1160, 0});
    connect(pair, 0, effect_x); connect(pair, 1, effect_y);
    connect(write, port, pair);
    nodes.insert(nodes.end(), {effect_x, effect_y, pair, write});
  } else {
    from(write, port);
    nodes.push_back(write);
  }
  graph.nodes = std::move(nodes);
  // Adding the definition may have rebuilt document storage; look the owner up again.
  auto graphs = doc.object_of(owner)->node_graphs; graphs.push_back(std::move(graph));
  const auto id = graphs.back().id;
  if (!doc.replace_node_graphs(owner, std::move(graphs))) return {};
  return NodeGraphRef{owner, id};
}
std::vector<NodeGraphRef> graphs_writing_property(const Document& doc, const Uuid& owner, std::string_view property) {
  std::vector<NodeGraphRef> result;
  const auto* object = doc.object_of(owner);
  if (!object) return result;
  // Pair sockets ("transform.position") cover their ".x/.y" or "_x/_y" components.
  // String matching keeps this cheap: every inspector field calls it on refresh.
  const auto covers = [&](std::string_view id) {
    if (graph_properties_overlap(doc, owner, property, id)) return true;
    if (!property.starts_with(id)) return false;
    const auto rest = property.substr(id.size());
    if (rest != ".x" && rest != ".y" && rest != "_x" && rest != "_y") return false;
    // Only a Vec2D socket: Rotation is not the pair of 3D Rotation X/Y.
    const auto spec = graph_property(doc, owner, id);
    return spec && !spec->second.empty();
  };
  for (const auto& attached : object->node_graphs) {
    const auto* graph = graph_instance_source(doc, attached);
    if (!graph) continue;
    const bool writes = std::ranges::any_of(graph->nodes, [&](const PropertyGraphNode& node) {
      if (node.kind != K::write_property) return false;
      for (std::size_t port = 0; port < node.input_properties.size(); ++port)
        if (graph_input(node, port) && covers(node.input_properties[port]))
          return resolve_graph_reference(doc, owner, node.reference) == owner;
      return false;
    });
    if (writes) result.push_back({owner, attached.id});
  }
  return result;
}
} // namespace vecto::core
