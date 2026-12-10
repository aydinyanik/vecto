#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_image_outputs.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/effect_fields.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/graph_node_fields.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include "vecto/core/node_graph_modifiers.hpp"
#include "vecto/core/node_graph_primitives.hpp"
#include "vecto/core/node_graph_groups.hpp"

#include <algorithm>
#include <unordered_set>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {

namespace {

[[nodiscard]] bool holds(const NodeGraphTag& graph, const Uuid& effect) noexcept {
  const auto effects = graph_effects(graph);
  return std::ranges::find(effects, effect, &EffectEntry::id) != effects.end();
}

[[nodiscard]] EffectType member_type(const NodeGraphTag& graph, const Uuid& node) noexcept {
  const auto effects = graph_effects(graph);
  const auto found = std::ranges::find(effects, node, &EffectEntry::id);
  return found == effects.end() ? EffectType::unknown : found->type;
}

// The FX node that follows `current` in its chain, or null.
[[nodiscard]] const PropertyGraphNode* chain_next(const NodeGraphTag& graph, const Uuid& current) {
  const PropertyGraphNode* next{};
  std::size_t uses{};
  for (const auto& node : graph.nodes) {
    for (std::size_t port = 0; port < node.inputs.size(); ++port) {
      if (node.inputs[port] != current) continue;
      ++uses;
      if (port == 0) next = &node;
    }
  }
  if (uses != 1 || !next || next->kind != PropertyGraphNodeKind::fx_stage) return nullptr;
  const auto type = member_type(graph, next->id);
  if (!fx_graph_node_effect(type) || graph_image_chain_head(graph, *next)) return nullptr;
  return next;
}

}  // namespace

bool graph_image_chain_head(const NodeGraphTag& graph, const PropertyGraphNode& node) noexcept {
  if (node.kind == PropertyGraphNodeKind::fx_rasterize || node.kind == PropertyGraphNodeKind::fx_merge) return true;
  // Set Appearance lists its own fills and strokes; no FX follow a geometry node.
  if (node.kind == PropertyGraphNodeKind::set_appearance) return true;
  if (node.kind != PropertyGraphNodeKind::fx_stage) return false;
  const auto type = member_type(graph, node.id);
  return type == EffectType::object_image || type == EffectType::fx_switch || type == EffectType::combine_channels;
}

std::vector<Uuid> graph_image_chain(const NodeGraphTag& graph, const Uuid& head) {
  std::vector<Uuid> chain;
  auto current = head;
  while (const auto* next = chain_next(graph, current)) {
    // Graphs are acyclic; the guard only keeps a malformed graph from looping.
    if (next->id == head || std::ranges::find(chain, next->id) != chain.end()) break;
    chain.push_back(next->id);
    current = next->id;
  }
  return chain;
}

Uuid graph_image_chain_owner(const NodeGraphTag& graph, const Uuid& node) {
  for (const auto& candidate : graph.nodes) {
    if (!graph_image_chain_head(graph, candidate)) continue;
    if (candidate.id == node) return candidate.id;
    const auto chain = graph_image_chain(graph, candidate.id);
    if (std::ranges::find(chain, node) != chain.end()) return candidate.id;
  }
  return {};
}

bool operator==(const GraphEffectList& left, const GraphEffectList& right) {
  return &left.get() == &right.get() || left.get() == right.get();
}

std::span<const EffectEntry> graph_effects(const NodeGraphTag& graph) noexcept {
  if (graph.effects.unset()) return {};
  return *graph.effects;
}

const NodeGraphTag* graph_effect_tag(const Document& document, const Uuid& owner, const Uuid& effect) noexcept {
  for (const auto& graph : graph_scopes(document, owner))
    if (holds(graph, effect)) return &graph;
  return nullptr;
}

NodeGraphTag* mutable_graph_effect_tag(Document& document, const Uuid& owner, const Uuid& effect) {
  // Find the graph without detaching, then write only that object or Node Group definition.
  const auto scopes = graph_scopes(document, owner);
  const auto found = std::ranges::find_if(scopes, [&](const NodeGraphTag& graph) { return holds(graph, effect); });
  if (found == scopes.end()) return nullptr;
  const auto index = static_cast<std::size_t>(found - scopes.begin());
  const auto writable = mutable_graph_scopes(document, owner);
  return index < writable.size() ? &writable[index] : nullptr;
}

const std::vector<EffectEntry>* effect_list_of(const Document& document, const Uuid& owner,
                                               const Uuid& effect) noexcept {
  if (const auto* definition = document.appearance.find_style_definition(owner)) return &definition->effects;
  const auto* graph = graph_effect_tag(document, owner, effect);
  return graph ? &*graph->effects : nullptr;
}

std::vector<EffectEntry>* mutable_effect_list_of(Document& document, const Uuid& owner, const Uuid& effect) {
  if (document.appearance.find_style_definition(owner)) {
    auto* definition = document.mutable_find<StyleDefinitionIntent>(owner);
    return definition ? &definition->effects : nullptr;
  }
  auto* graph = mutable_graph_effect_tag(document, owner, effect);
  return graph ? &graph->effects.write() : nullptr;
}

void renew_graph_appearance_ids(EffectEntry& member, const std::function<void(Uuid&)>& renew) {
  for (auto& entry : member.rasterize_appearance) {
    renew(entry.id);
    for (auto& stop : entry.material.stops) renew(stop.id);
    for (auto& point : entry.material.freeform_points) renew(point.id);
    for (auto& point : entry.material.noise.remap) renew(point.id);
    for (auto& point : entry.stroke_width_profile) renew(point.id);
    for (auto& part : entry.dash_pattern) renew(part.id);
    if (entry.path_length_material) {
      for (auto& stop : entry.path_length_material->stops) renew(stop.id);
      for (auto& point : entry.path_length_material->noise.remap) renew(point.id);
    }
  }
}

GraphMemberHolder graph_member_holder(const Document& document, const Uuid& owner, const Uuid& node) {
  const std::string_view path = node.text();
  if (path.find('/') == std::string_view::npos) {
    const auto* graph = graph_effect_tag(document, owner, node);
    return {owner, node, NodeGraphRef{owner, graph ? graph->id : Uuid{}, {}}};
  }
  // Walk the placements from the object's graphs into the innermost definition.
  GraphMemberHolder holder{owner, {}, NodeGraphRef{owner, {}, {}}};
  auto scopes = graph_scopes(document, owner);
  std::size_t start = 0;
  for (auto slash = path.find('/'); slash != std::string_view::npos; slash = path.find('/', start)) {
    const Uuid placement{std::string(path.substr(start, slash - start))};
    const NodeGraphTag* definition{};
    for (const auto& graph : scopes) {
      const auto* placed = graph_node(graph, placement);
      if (!placed || placed->kind != PropertyGraphNodeKind::group) continue;
      definition = document.find_node_group(placed->group_definition);
      if (holder.placement.path.empty()) holder.placement.tag = graph.id;
      break;
    }
    if (!definition) return {};
    holder.owner = definition->id;
    holder.placement.path.push_back(placement);
    scopes = {definition, 1};
    start = slash + 1;
  }
  holder.node = Uuid{std::string(path.substr(start))};
  return holder;
}

bool graph_member_holder_shows_on(const Document& document, const Uuid& holder, const Uuid& object) {
  if (holder == object) return true;
  if (!document.find_node_group(holder)) return false;
  const auto users = graph_group_owners(document, holder);
  return std::ranges::find(users, object) != users.end();
}

const EffectEntry* graph_appearance_member(const Document& document, const Uuid& owner, const Uuid& node) noexcept {
  if (node.empty()) return nullptr;
  if (std::string_view(node.text()).find('/') != std::string_view::npos) {
    const auto holder = graph_member_holder(document, owner, node);
    return holder.node.empty() ? nullptr : graph_appearance_member(document, holder.owner, holder.node);
  }
  const auto* graph = graph_effect_tag(document, owner, node);
  if (!graph) return nullptr;
  const auto effects = graph_effects(*graph);
  const auto found = std::ranges::find(effects, node, &EffectEntry::id);
  return found != effects.end() && graph_appearance_effect(found->type) ? &*found : nullptr;
}

std::optional<AppearanceTarget> graph_appearance_target(const Document& document, const Uuid& owner,
                                                        std::string_view node) {
  // Every step is an identity: untrusted text never becomes an id otherwise.
  for (std::size_t start = 0; start <= node.size();) {
    const auto slash = std::min(node.find('/', start), node.size());
    if (!is_uuid_v7(node.substr(start, slash - start))) return std::nullopt;
    start = slash + 1;
  }
  const Uuid named{std::string(node)};
  if (!graph_appearance_member(document, owner, named)) return std::nullopt;
  const auto holder = graph_member_holder(document, owner, named);
  return AppearanceTarget{AppearanceOwnerKind::graph_node, holder.owner, holder.node};
}

AppearanceTarget appearance_target_holding(const Document& document, const Uuid& owner, std::string_view entry) {
  if (document.appearance.find_style_definition(owner)) return {AppearanceOwnerKind::style_definition, owner, {}};
  const auto holds = [&](const std::vector<AppearanceEntry>& entries) {
    return std::ranges::any_of(entries, [&](const AppearanceEntry& value) { return value.id.text() == entry; });
  };
  if (!entry.empty()) {
    const auto* appearance = document.appearance.appearance_of(owner);
    if (!appearance || !holds(appearance->base_entries))
      for (const auto& graph : graph_scopes(document, owner))
        for (const auto& effect : graph_effects(graph))
          if (graph_appearance_effect(effect.type) && holds(effect.rasterize_appearance))
            return {AppearanceOwnerKind::graph_node, owner, effect.id};
  }
  return {AppearanceOwnerKind::base, owner, {}};
}

std::vector<AppearanceTarget> owner_appearance_targets(const Document& document, const Uuid& owner) {
  if (document.appearance.find_style_definition(owner)) return {{AppearanceOwnerKind::style_definition, owner, {}}};
  // A Node Group definition has no fills and strokes of its own, only those of its nodes.
  std::vector<AppearanceTarget> targets;
  if (!document.find_node_group(owner)) targets.push_back({AppearanceOwnerKind::base, owner, {}});
  for (const auto& graph : graph_scopes(document, owner))
    for (const auto& effect : graph_effects(graph))
      if (graph_appearance_effect(effect.type)) targets.push_back({AppearanceOwnerKind::graph_node, owner, effect.id});
  return targets;
}

bool graph_effect_owner(const Document& document, const Uuid& owner) noexcept {
  if (document.appearance.find_style_definition(owner)) return false;
  return std::ranges::any_of(graph_scopes(document, owner), [](const NodeGraphTag& graph) {
    return !graph_effects(graph).empty();
  });
}

bool graph_image_node(PropertyGraphNodeKind kind) noexcept {
  return fx_graph_node_kind(kind);
}

namespace {

// Whether output `socket` of `source` is a Node Group placement's Image output (the image of a
// Rasterize node inside the group). nullopt while the definitions are not at hand.
[[nodiscard]] std::optional<bool> group_image_output(const PropertyGraphNode& source, std::string_view socket,
                                                     const Document* document) {
  if (source.kind != PropertyGraphNodeKind::group) return false;
  if (!document) return std::nullopt;
  const auto* definition = document->find_node_group(source.group_definition);
  if (!definition) return false;
  const auto spec = std::ranges::find_if(definition->group_outputs, [&](const GraphSocketDefinition& output) {
    return output.id.text() == socket;
  });
  return spec != definition->group_outputs.end() && spec->type == GraphSocketType::image;
}

}  // namespace

std::string graph_image_refusal(const NodeGraphTag& graph, const Document* document) {
  const auto effects = graph_effects(graph);
  std::unordered_set<std::string> nodes, outputs;
  for (const auto& node : graph.nodes) {
    const bool image = graph_image_node(node.kind);
    // Several named Image Outputs (procedural-materials.md 5): each needs its own name.
    if (node.kind == PropertyGraphNodeKind::fx_output && !outputs.insert(image_output_name(node)).second)
      return "Another Image Output of this graph is already named \"" + image_output_name(node) + "\".";
    // An object's own image is an Object Image node (an FX-style member) in object graphs.
    if (node.kind == PropertyGraphNodeKind::fx_input) return "Use an Object Image node to read an object's image.";
    if (node.kind == PropertyGraphNodeKind::set_appearance) {
      // Its fills and strokes are a member with the node's id, like a Rasterize node's.
      const auto member = std::ranges::find(effects, node.id, &EffectEntry::id);
      if (member == effects.end() || member->group != graph.id || member->type != EffectType::set_appearance)
        return "A Set Appearance node lost its fills and strokes.";
      nodes.insert(node.id.text());
    }
    if (fx_graph_member_node(node.kind)) {
      // One member per FX, Merge or Rasterize node: the member has the node's id.
      const auto member = std::ranges::find(effects, node.id, &EffectEntry::id);
      if (member == effects.end() || member->group != graph.id) return "An FX node lost its settings.";
      const bool merge = member->type == EffectType::merge;
      const bool rasterize = graph_rasterize_effect(member->type);
      if (merge != (node.kind == PropertyGraphNodeKind::fx_merge) ||
          rasterize != (node.kind == PropertyGraphNodeKind::fx_rasterize) ||
          (!merge && !rasterize && member->type != EffectType::object_image && !fx_graph_node_effect(member->type) &&
           !fx_graph_only_effect(member->type)))
        return "That FX cannot be a graph node.";
      if (!graph_lower_output_name(node).empty() && member->type != EffectType::object_image)
        return "Only an Object Image node reads another graph's output.";
      if (member->type == EffectType::object_image && graph_lower_output_name(node).empty() && !member->object_image_source &&
          member->object_image.stage == ObjectImageStage::rendered)
        return "Object Image cannot read the Rendered result of its own object: it would draw itself.";
      nodes.insert(node.id.text());
    }
    // Rasterize takes geometry: its one input is not an image input.
    if (node.kind == PropertyGraphNodeKind::fx_rasterize) {
      if (const auto& input = graph_input(node, 0))
        if (const auto* source = graph_node(graph, *input); source && graph_image_node(source->kind))
          return "Rasterize takes geometry, not an image.";
      continue;
    }
    for (std::size_t port = 0; port < node.inputs.size(); ++port) {
      const auto& input = node.inputs[port];
      if (!input) continue;
      const auto* source = graph_node(graph, *input);
      if (!source) continue;  // valid_node_graph refuses dangling wires
      // An image comes from an image node, or out of a Node Group through an Image output.
      const auto from_group = group_image_output(*source, graph_input_output(node, port), document);
      if (!from_group) continue;
      const bool from_image = graph_image_node(source->kind) || *from_group;
      // Inside a group: an image leaves through an Image output socket and nothing else does.
      if (node.kind == PropertyGraphNodeKind::group_output) {
        const bool image_socket = port < graph.group_outputs.size() &&
            graph.group_outputs[port].type == GraphSocketType::image;
        if (from_image && !image_socket) return "An image leaves a group through an Image output socket.";
        if (!from_image && image_socket) return "An Image output socket takes an image.";
        continue;
      }
      if (!image) {
        // Image Trace reads an image back into geometry, the one exception (procedural-materials.md 4.3).
        if (graph_modifier_image_input(node, port)) {
          if (!from_image) return "Image Trace's Image input takes an image, not geometry.";
          if (source->kind == PropertyGraphNodeKind::fx_output) return "Image Output has no image output to connect.";
          continue;
        }
        // The Viewer shows an image node on the canvas (procedural-materials.md 6.2).
        if (from_image && node.kind != PropertyGraphNodeKind::viewer)
          return "Images cannot feed geometry or value inputs: data flows from geometry and values to images, "
                 "except into Image Trace.";
        continue;
      }
      if (port >= kFxGraphMaxInputs) {
        // A Field socket takes the Field that drives its parameter (MAT-012).
        const auto field = graph_fx_field_socket(node, port);
        if (field.empty()) {
          // A value wire drives the parameter on every frame (MAT-012).
          if (!fx_graph_value_node(source->kind) || source->kind == PropertyGraphNodeKind::fx_repeat_begin)
            return "Only value outputs (numbers, colors, on/off) drive FX parameters.";
          if (!fx_graph_parameter_field(fx_graph_parameter(node, port))) return "That FX has no parameter a value can drive with this name.";
          continue;
        }
        if (from_image) return "A Field socket takes a Field, not an image.";
        const auto member = std::ranges::find(effects, node.id, &EffectEntry::id);
        const auto targets = member == effects.end() ? std::vector<EffectFieldTarget>{} : effect_field_targets(*member);
        if (std::ranges::none_of(targets, [&](const EffectFieldTarget& target) { return target.property == field; }))
          return "That FX parameter cannot take a Field.";
        continue;
      }
      if (!from_image) return "Image inputs take images only.";
      if (source->kind == PropertyGraphNodeKind::fx_output) return "Image Output has no image output to connect.";
      if (source->kind == PropertyGraphNodeKind::fx_repeat_begin &&
          graph_input_output(node, port) == kFxGraphRepeatIteration)
        return "Repeat Iteration drives FX parameters only inside an FX Graph.";
    }
  }
  // One node per member.
  for (const auto& effect : effects)
    if (!nodes.contains(effect.id.text())) return "An FX node lost its settings.";
  // Repeat zones among the image nodes; geometry loops pair their own nodes.
  if (std::ranges::none_of(graph.nodes, [](const PropertyGraphNode& node) {
        return node.kind == PropertyGraphNodeKind::fx_repeat_begin;
      }) && std::ranges::none_of(effects, [](const EffectEntry& effect) { return effect.type == EffectType::fx_repeat; }))
    return {};
  NodeGraphTag images;
  images.id = graph.id;
  for (const auto& node : graph.nodes)
    if (graph_image_node(node.kind)) images.nodes.push_back(node);
  return fx_graph_zone_refusal(effects, images);
}

std::vector<Uuid> prune_graph_effects(NodeGraphTag& graph) {
  std::vector<Uuid> removed;
  if (graph_effects(graph).empty()) return removed;
  std::unordered_set<std::string> kept;
  for (const auto& node : graph.nodes)
    if (graph_member_node(node.kind)) kept.insert(node.id.text());
  const auto gone = [&](const EffectEntry& effect) { return !kept.contains(effect.id.text()); };
  if (std::ranges::none_of(*graph.effects, gone)) return removed;
  auto& effects = graph.effects.write();
  for (const auto& effect : effects)
    if (gone(effect)) removed.push_back(effect.id);
  std::erase_if(effects, gone);
  return removed;
}

std::string_view graph_fx_field_socket(const PropertyGraphNode& node, std::size_t port) noexcept {
  const auto offset = graph_field_socket_offset(node);
  if (!(fx_graph_member_node(node.kind) || graph_node_takes_fields(node)) || port < offset) return {};
  const auto index = port - offset;
  return index < node.input_properties.size() ? graph_field_socket_parameter(node.input_properties[index])
                                              : std::string_view{};
}

std::optional<std::size_t> graph_fx_field_port(const PropertyGraphNode& node, std::string_view field) noexcept {
  if (!(fx_graph_member_node(node.kind) || graph_node_takes_fields(node)) || field.empty()) return std::nullopt;
  for (std::size_t index = 0; index < node.input_properties.size(); ++index)
    if (graph_field_socket_parameter(node.input_properties[index]) == field) return graph_field_socket_offset(node) + index;
  return std::nullopt;
}

std::optional<Uuid> graph_effect_object(const Document& document, const Uuid& member) {
  if (member.empty()) return std::nullopt;
  for (const auto& owner : graph_objects(document))
    if (graph_effect_tag(document, owner, member)) return owner;
  // A member of a node inside a Node Group belongs to the group's definition.
  for (const auto& group : document.node_groups())
    if (holds(group, member)) return group.id;
  return std::nullopt;
}

bool graph_field_layers_valid(const NodeGraphTag& graph, const Uuid& member, const std::vector<FieldAssignment>& layers) {
  const auto* node = graph_node(graph, member);
  if (!node) return false;
  return std::ranges::all_of(layers, [&](const FieldAssignment& layer) {
    if (layer.kind != FieldLayerKind::source) return true;
    for (std::size_t port = kFxGraphMaxInputs; port < node->inputs.size(); ++port)
      if (!graph_fx_field_socket(*node, port).empty() && node->inputs[port] == layer.field_id) return true;
    return false;
  });
}

std::vector<GraphFxFieldSocket> graph_node_field_sockets(const PropertyGraphNode& node) {
  std::vector<GraphFxFieldSocket> sockets;
  if (!graph_node_takes_fields(node)) return sockets;
  // A geometry node's Field targets, after its settings (MAT-012b).
  auto next = node.input_properties.size();
  for (const auto& target : graph_node_field_targets(node)) {
    const auto port = graph_fx_field_port(node, target.property);
    sockets.push_back({std::string(target.property), std::string(target.label), port.value_or(next), port.has_value()});
    if (!port) ++next;
  }
  return sockets;
}

std::vector<GraphFxFieldSocket> graph_fx_field_sockets(const NodeGraphTag& graph, const PropertyGraphNode& node) {
  if (graph_node_takes_fields(node)) return graph_node_field_sockets(node);
  std::vector<GraphFxFieldSocket> sockets;
  if (!fx_graph_member_node(node.kind)) return sockets;
  const auto effects = graph_effects(graph);
  const auto member = std::ranges::find(effects, node.id, &EffectEntry::id);
  // Object Image and Rasterize make images; they have no FX parameter to vary across one.
  if (member == effects.end() || object_graph_source_effect(member->type)) return sockets;
  auto next = kFxGraphMaxInputs + node.input_properties.size();
  for (const auto& target : effect_field_targets(*member)) {
    const auto port = graph_fx_field_port(node, target.property);
    sockets.push_back({std::string(target.property), std::string(target.label), port.value_or(next), port.has_value()});
    if (!port) ++next;
  }
  return sockets;
}

std::string connect_graph_fx_field(NodeGraphTag& graph, const Uuid& node, std::string_view field,
                                   const Uuid& source, std::string_view output) {
  const auto target = std::ranges::find(graph.nodes, node, &PropertyGraphNode::id);
  const auto* from = graph_node(graph, source);
  if (target == graph.nodes.end() || !from || node == source) return "The node is no longer in this graph.";
  if (!fx_graph_member_node(target->kind) && !graph_node_takes_fields(*target))
    return "Only FX, Primitive, Bend, deformer Modifier and Generate nodes have Field sockets.";
  if (graph_image_node(from->kind)) return "A Field socket takes a Field, not an image.";
  const auto add_socket = [&] {
    auto port = graph_fx_field_port(*target, field);
    if (!port) {
      target->input_properties.push_back(graph_field_socket(field));
      port = graph_field_socket_offset(*target) + target->input_properties.size() - 1;
    }
    if (target->inputs.size() <= *port) target->inputs.resize(*port + 1);
    target->input_outputs.resize(target->inputs.size());
    target->inputs[*port] = source;
    target->input_outputs[*port] = std::string(output);
  };
  if (graph_node_takes_fields(*target)) {
    const auto targets = graph_node_field_targets(*target);
    if (std::ranges::none_of(targets, [&](const PrimitiveFieldTarget& candidate) { return candidate.property == field; }))
      return "That setting cannot take a Field.";
    add_socket();
    return {};
  }
  const auto effects = graph_effects(graph);
  const auto member = std::ranges::find(effects, node, &EffectEntry::id);
  if (member == effects.end()) return "An FX node lost its settings.";
  const auto targets = effect_field_targets(*member);
  if (std::ranges::none_of(targets, [&](const EffectFieldTarget& candidate) { return candidate.property == field; }))
    return "That FX parameter cannot take a Field.";
  add_socket();
  return {};
}

namespace {
// Left of FX node `member`, a little lower per Field already wired into it.
Point field_node_position(const NodeGraphTag& graph, const Uuid& member) {
  const auto* node = graph_node(graph, member);
  if (!node) return {};
  const auto wired = static_cast<double>(std::ranges::count_if(node->input_properties, [](const std::string& entry) {
    return !graph_field_socket_parameter(entry).empty();
  }));
  return {node->position.x - 380, node->position.y + 160 * wired};
}

Uuid wire_new_field_node(NodeGraphTag& graph, PropertyGraphNode node, const Uuid& member, std::string_view field,
                         std::string_view output, std::string& refusal) {
  node.id = make_uuid_v7();
  node.position = field_node_position(graph, member);
  graph.nodes.push_back(node);
  refusal = connect_graph_fx_field(graph, member, field, node.id, output);
  if (!refusal.empty()) {
    graph.nodes.pop_back();
    return {};
  }
  return node.id;
}
}  // namespace

Uuid add_graph_fx_field_node(NodeGraphTag& graph, const Uuid& member, std::string_view field, FieldKind kind,
                             std::string& refusal) {
  PropertyGraphNode node;
  if (!configure_graph_field(node, "field." + std::string(field_kind_name(kind)))) {
    refusal = "That Field type has no graph node.";
    return {};
  }
  return wire_new_field_node(graph, std::move(node), member, field, {}, refusal);
}

Uuid add_graph_fx_field_reader(NodeGraphTag& graph, const Uuid& member, std::string_view field, const Uuid& scene_field,
                               std::string name, std::string& refusal) {
  PropertyGraphNode node;
  node.kind = PropertyGraphNodeKind::read_animated;
  node.reference.absolute = true;
  node.reference.target = scene_field;
  node.name = std::move(name);
  return wire_new_field_node(graph, std::move(node), member, field, kGraphField, refusal);
}

void sync_graph_field_layers(NodeGraphTag& graph) {
  sync_graph_node_field_layers(graph);
  if (graph_effects(graph).empty()) return;
  // Each member's wired Field sources, in socket order, with the sockets they drive.
  using Source = std::pair<Uuid, std::vector<std::string>>;
  std::unordered_map<std::string, std::vector<Source>> wired;
  for (const auto& node : graph.nodes) {
    if (!fx_graph_member_node(node.kind)) continue;
    auto& sources = wired[node.id.text()];
    for (std::size_t port = kFxGraphMaxInputs; port < node.inputs.size(); ++port) {
      const auto field = graph_fx_field_socket(node, port);
      const auto& input = node.inputs[port];
      if (field.empty() || !input) continue;
      auto found = std::ranges::find(sources, *input, &Source::first);
      if (found == sources.end()) found = sources.insert(sources.end(), Source{*input, {}});
      found->second.emplace_back(field);
    }
  }
  // Unwired Field sockets go with their ports; later ports move down.
  for (auto& node : graph.nodes) {
    if (!fx_graph_member_node(node.kind)) continue;
    for (std::size_t index = node.input_properties.size(); index-- > 0;) {
      const auto port = kFxGraphMaxInputs + index;
      if (graph_field_socket_parameter(node.input_properties[index]).empty() ||
          (port < node.inputs.size() && node.inputs[port])) continue;
      node.input_properties.erase(node.input_properties.begin() + static_cast<std::ptrdiff_t>(index));
      if (port < node.inputs.size()) node.inputs.erase(node.inputs.begin() + static_cast<std::ptrdiff_t>(port));
      if (port < node.input_outputs.size())
        node.input_outputs.erase(node.input_outputs.begin() + static_cast<std::ptrdiff_t>(port));
    }
  }
  static const std::vector<Source> none;
  const auto sources_of = [&](const EffectEntry& effect) -> const std::vector<Source>& {
    const auto at = wired.find(effect.id.text());
    return at == wired.end() ? none : at->second;
  };
  const auto current = [&](const EffectEntry& effect) {
    const auto& sources = sources_of(effect);
    std::size_t kept = 0;
    for (const auto& layer : effect.fields) {
      if (layer.kind != FieldLayerKind::source) continue;
      const auto source = std::ranges::find(sources, layer.field_id, &Source::first);
      if (source == sources.end() || layer.target_properties != source->second) return false;
      ++kept;
    }
    return kept == sources.size();
  };
  if (std::ranges::all_of(*graph.effects, current)) return;
  for (auto& effect : graph.effects.write()) {
    if (current(effect)) continue;
    const auto& sources = sources_of(effect);
    std::erase_if(effect.fields, [&](const FieldAssignment& layer) {
      return layer.kind == FieldLayerKind::source && std::ranges::find(sources, layer.field_id, &Source::first) == sources.end();
    });
    for (const auto& [source, targets] : sources) {
      auto layer = std::ranges::find(effect.fields, source, &FieldAssignment::field_id);
      if (layer == effect.fields.end()) {
        // The defaults of a new Style Field layer (FieldCommands::create_field), named after
        // its source node so the Fields list shows where it comes from.
        FieldAssignment added{source};
        if (const auto* from = graph_node(graph, source))
          added.name = from->name.empty() ? std::string(graph_family_label(from->kind)) : from->name;
        effect.fields.push_back(std::move(added));
        layer = std::prev(effect.fields.end());
      }
      layer->target_properties = targets;
    }
  }
}

void remap_graph_effects(NodeGraphTag& graph, const std::unordered_map<std::string, Uuid>& renamed) {
  // A Primitive node's Field layers name the nodes wired into its Field sockets (MAT-012b).
  for (auto& node : graph.nodes) {
    if (node.field_layers.get().empty()) continue;
    for (auto& layer : node.field_layers.write())
      if (const auto at = renamed.find(layer.field_id.text()); layer.kind == FieldLayerKind::source && at != renamed.end())
        layer.field_id = at->second;
  }
  if (graph_effects(graph).empty()) return;
  for (auto& effect : graph.effects.write()) {
    if (const auto at = renamed.find(effect.id.text()); at != renamed.end()) effect.id = at->second;
    effect.group = graph.id;
    // Field layers name the nodes wired into the FX node's Field sockets (MAT-012).
    for (auto& layer : effect.fields)
      if (const auto at = renamed.find(layer.field_id.text()); layer.kind == FieldLayerKind::source && at != renamed.end())
        layer.field_id = at->second;
  }
}

void merge_graph_effects(NodeGraphTag& graph, const NodeGraphTag& fragment) {
  const auto added = graph_effects(fragment);
  if (added.empty()) return;
  auto& effects = graph.effects.write();
  for (auto effect : added) {
    if (std::ranges::find(effects, effect.id, &EffectEntry::id) != effects.end()) continue;
    effect.group = graph.id;
    effects.push_back(std::move(effect));
  }
}

Uuid add_graph_fx_node(NodeGraphTag& graph, EffectEntry member, Point position) {
  const auto type = member.type;
  if (!fx_graph_only_effect(type) && !fx_graph_node_effect(type) && !object_graph_only_effect(type)) return {};
  member.group = graph.id;
  // Rasterize and Set Appearance start with one fill, drawn like a new object's.
  if (graph_appearance_effect(type) && member.rasterize_appearance.empty()) {
    AppearanceEntry fill;
    fill.id = make_uuid_v7();
    fill.kind = AppearanceEntryKind::fill;
    member.rasterize_appearance.push_back(std::move(fill));
  }
  PropertyGraphNode node;
  node.id = member.id;
  node.kind = type == EffectType::merge ? PropertyGraphNodeKind::fx_merge
      : graph_rasterize_effect(type) ? PropertyGraphNodeKind::fx_rasterize
                                      : PropertyGraphNodeKind::fx_stage;
  // Set Appearance is a native geometry node: its sockets and switches come from its schema.
  if (type == EffectType::set_appearance &&
      !configure_graph_native(node, graph_node_type(PropertyGraphNodeKind::set_appearance)->id)) return {};
  node.position = position;
  node.name = std::string(effect_type_display_name(type));
  if (type == EffectType::rasterize_attribute) node.string_values[0] = std::string(kRasterizeAttributeDefaultName);
  const auto id = member.id;
  if (type == EffectType::fx_repeat) {
    // The zone's Begin, with End to its right reading Begin's Previous Image.
    PropertyGraphNode begin;
    begin.id = make_uuid_v7();
    begin.kind = PropertyGraphNodeKind::fx_repeat_begin;
    begin.position = position;
    begin.loop_partner = id;
    node.name = "Repeat End";
    node.position.x += 480;
    node.loop_partner = begin.id;
    node.inputs[0] = begin.id;
    node.input_outputs.resize(std::max<std::size_t>(node.input_outputs.size(), 1));
    node.input_outputs[0] = std::string(kFxGraphRepeatPrevious);
    graph.nodes.push_back(std::move(node));
    graph.nodes.push_back(std::move(begin));
  } else {
    graph.nodes.push_back(std::move(node));
  }
  graph.effects.write().push_back(std::move(member));
  return id;
}

}  // namespace vecto::core
