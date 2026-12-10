#include "../evaluation/shader_graph_compiler.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/surface_material.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/fx_graph_groups.hpp"
#include "vecto/core/node_graph_loops.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_group_edit.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"
#include "vecto/core/node_presets.hpp"
#include "vecto/core/noise_animation.hpp"
#include "vecto/core/graph_image_outputs.hpp"
#include <algorithm>
#include <cmath>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
// The Style definition whose stack holds the FX Graph `graph`, or empty.
Uuid fx_graph_definition(const Document& document, const Uuid& graph) {
  for (const auto& definition : document.appearance.style_definitions())
    for (const auto& effect : definition.effects)
      if (effect.id == graph && effect.type == EffectType::fx_graph) return definition.id;
  return {};
}
#include "noise_animation_edit.inc"
// Whether `address` is a parameter of an FX Graph node: effect.<member>.<field> on the Style
// definition whose FX Graph holds the member (a node card row edits it, MAT-010b).
bool fx_graph_node_parameter(const Document& document, const AnimationPropertyAddress& address) {
  constexpr std::size_t kId = 36;
  constexpr std::string_view prefix = "effect.";
  if (!address.property.starts_with(prefix) || address.property.size() <= prefix.size() + kId) return false;
  const Uuid member{address.property.substr(prefix.size(), kId)};
  const auto* definition = document.appearance.find_style_definition(address.owner);
  if (!definition) return false;
  const auto found = std::ranges::find(definition->effects, member, &EffectEntry::id);
  return found != definition->effects.end() && fx_graph_container_of(definition->effects, *found) != nullptr;
}
bool graph_cycle(const Document& document, double frame) {
  auto sampled = document;
  apply_animation_samples(sampled, sample_animation_frame(document, frame), document.mutation_revision(), {});
  const auto result = evaluate_node_graphs(sampled, frame, &document);
  return std::ranges::any_of(result.diagnostics, [](const auto& item) {
    return item.message.starts_with("Cycle detected") || item.message.starts_with("Competing Particle/Geometry") ||
        item.message.starts_with("Particle stage violation") || item.message.starts_with("Loop zone violation");
  });
}
}
ActionResult NodeGraphCommands::add_node_graphs() {
  auto candidate = editor_.session_.document;
  std::size_t count{};
  for (const auto& owner : editor_.session_.selection.ordered) {
    const auto* object = candidate.object_of(owner);
    if (!object || candidate.effective_lock(owner, LockScope::full_branch) ||
        candidate.effective_lock(owner, LockScope::transform)) continue;
    NodeGraphTag graph; graph.id = make_uuid_v7();
    graph.name = "Node Graph " + std::to_string(object->node_graphs.size() + 1);
    PropertyGraphNode number; number.id = make_uuid_v7(); number.position = {40, 50};
    number.kind = PropertyGraphNodeKind::vector2;
    if (const auto* transform = editor_.session.evaluated_document().transform_of(owner))
      number.input_values = {transform->position.x, transform->position.y, 1, 0, 1};
    PropertyGraphNode writer; writer.id = make_uuid_v7(); writer.kind = PropertyGraphNodeKind::write_property;
    configure_graph_properties(candidate, owner, writer);
    writer.position = {340, 50}; writer.inputs[0] = number.id;
    graph.nodes = {number, writer};
    auto graphs = object->node_graphs; graphs.push_back(std::move(graph));
    if (!candidate.replace_node_graphs(owner, std::move(graphs))) return {false, "Cannot attach Node Graph"};
    ++count;
  }
  if (!count) return {false, "Select an unlocked object to attach a Node Graph"};
  return editor_.structural_action("Add Node Graph", [&] { editor_.session_.document = std::move(candidate); return true; });
}
ActionResult NodeGraphCommands::replace_node_graph(const NodeGraphRef& ref, NodeGraphTag replacement, bool presentation_only) {
  const auto* old = node_graph(editor_.session_.document, ref);
  if (!old || replacement.id != old->id) return {false, "Node Graph no longer exists"};
  // An FX Graph (owner = its Style definition): deleted nodes delete their member FX.
  if (editor_.session_.document.appearance.find_style_definition(ref.owner)) {
    auto candidate = editor_.session_.document;
    if (!candidate.effects.set_fx_graph(ref.owner, ref.tag, std::move(replacement)))
      return {false, "FX Graph edit rejected: image inputs take image outputs only, without loops"};
    if (candidate == editor_.session_.document) return {true, {}};
    const auto before = editor_.snapshot();
    editor_.session_.document = std::move(candidate);
    editor_.evaluate();
    if (!editor_.session_.transaction) editor_.push_history(presentation_only ? "Arrange FX Graph" : "Edit FX Graph", before);
    return {true, {}};
  }
  // A Material graph (shader-graph.md 4.1): kinds and the single Surface Output are checked by
  // the Material; a wire that closes a loop is refused, every other compile problem shows on
  // the node at fault and the Material falls back.
  if (editor_.session_.document.surface_materials.graph(ref.owner)) {
    auto candidate = editor_.session_.document;
    if (!candidate.replace_graph(ref, std::move(replacement), presentation_only))
      return {false, "Material graph edit rejected: a Material graph takes Material graph nodes and keeps one Surface Output"};
    // Deleting a texture node drops its file when no Material reads it any more.
    if (!presentation_only) (void)remove_unused_texture_images(candidate);
    if (!presentation_only) {
      const auto compiled = compile_shader_graph(*node_graph(candidate, ref), {double(editor_.timeline_.current_frame), 0.0});
      if (compiled.diagnostic.starts_with("Cycle detected")) return {false, "Connection rejected: dependency cycle"};
    }
    if (candidate == editor_.session_.document) return {true, {}};
    const auto before = editor_.snapshot();
    editor_.session_.document = std::move(candidate);
    if (!presentation_only) editor_.evaluate();
    if (!editor_.session_.transaction) editor_.push_history(presentation_only ? "Arrange Material Graph" : "Edit Material Graph", before);
    return {true, {}};
  }
  // An Image Output's name is its output's identity (procedural-materials.md 5): renaming one
  // changes what draws, so it is a full edit, checked and evaluated.
  if (presentation_only)
    for (const auto& node : replacement.nodes)
      if (const auto* before = graph_node(*old, node.id); before && node.kind == PropertyGraphNodeKind::fx_output &&
          image_output_name(*before) != image_output_name(node))
        presentation_only = false;
  if (!presentation_only) for (auto& node : replacement.nodes) configure_graph_properties(editor_.session_.document, ref.owner, node);
  // An object graph's image wiring (graph_effects.hpp) is refused with its reason.
  if (!presentation_only) {
    auto pruned = replacement;
    (void)prune_graph_effects(pruned);
    sync_graph_field_layers(pruned);
    if (auto reason = graph_image_refusal(pruned, &editor_.session_.document); !reason.empty()) return {false, std::move(reason)};
  }
  auto candidate = editor_.session_.document;
  if (!candidate.replace_graph(ref, std::move(replacement), presentation_only)) return {false, "Node Graph edit rejected (invalid connection, recursive group, or locked owner)"};
  if (!presentation_only && graph_cycle(candidate, editor_.timeline_.current_frame)) return {false, "Connection rejected: dependency cycle, competing output, or particle stage feedback"};
  if (candidate == editor_.session_.document) return {true, {}};
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  if (!presentation_only) editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history(presentation_only ? "Arrange Node Graph" : "Edit Node Graph", before);
  return {true, {}};
}
ActionResult NodeGraphCommands::remove_node_graph(const NodeGraphRef& ref) {
  if (!ref.path.empty()) return {false, "Exit the group before deleting the attached graph"};
  if (!node_graph(editor_.session_.document, ref)) return {false, "Node Graph no longer exists"};
  auto graphs = editor_.session_.document.object_of(ref.owner)->node_graphs;
  std::erase_if(graphs, [&](const auto& graph) { return graph.id == ref.tag; });
  return editor_.structural_action("Delete Node Graph", [&] { return editor_.session_.document.replace_node_graphs(ref.owner, std::move(graphs)); });
}
ActionResult NodeGraphCommands::view_graph_node(const NodeGraphRef& ref, const Uuid& id, std::string socket) {
  const auto* graph = node_graph(editor_.session_.document, ref);
  const auto* source = graph ? graph_node(*graph, id) : nullptr;
  const auto* type = source ? graph_node_type(source->kind) : nullptr;
  if (!type || !type->has_output) return {false, "Choose a node with an output to view"};
  if (graph_is_loop(source->kind) || source->kind == PropertyGraphNodeKind::geometry_property || source->kind == PropertyGraphNodeKind::group || source->kind == PropertyGraphNodeKind::group_input) {
    const auto sockets = graph_group_sockets(editor_.session_.document, *source, true);
    if (socket.empty() && !sockets.empty()) socket = sockets.front().id.text();
    if (std::ranges::none_of(sockets, [&](const auto& spec) { return spec.id.text() == socket; })) return {false, "Group has no selected output"};
  } else if (graph_has_target(source->kind)) {
    auto properties = graph_query_outputs(source->kind);
    if (graph_has_reference(source->kind)) {
      const auto target = resolve_graph_reference(editor_.session_.document, ref.owner, source->reference);
      if (!target) return {false, "Viewer source reference is unavailable"};
      properties = graph_node_properties(editor_.session_.document, *target, *source);
    }
    if (socket.empty() && !properties.empty()) {
      const auto color = std::ranges::find(properties, AnimationValueType::color, &GraphWriteProperty::type);
      socket = (color != properties.end() ? *color : properties.front()).id;
    }
    if (std::ranges::find(properties, socket, &GraphWriteProperty::id) == properties.end())
      return {false, "Viewer source output is unavailable"};
  } else if (!socket.empty()) return {false, "This node has a single unnamed output"};
  auto replacement = *graph;
  auto viewer = std::ranges::find(replacement.nodes, PropertyGraphNodeKind::viewer, &PropertyGraphNode::kind);
  if (viewer == replacement.nodes.end()) {
    PropertyGraphNode node; node.id = make_uuid_v7(); node.kind = PropertyGraphNodeKind::viewer;
    node.position = {source->position.x + 300, source->position.y};
    replacement.nodes.push_back(std::move(node)); viewer = std::prev(replacement.nodes.end());
  }
  viewer->inputs[0] = id;
  viewer->input_outputs.resize(1); viewer->input_outputs[0] = std::move(socket);
  return replace_node_graph(ref, std::move(replacement));
}
ActionResult NodeGraphCommands::transfer_node_graph(const NodeGraphRef& ref, const Uuid& destination, bool copy) {
  auto candidate = editor_.session_.document;
  if (!candidate.transfer_node_graph(ref, destination, copy)) return {false, "Cannot transfer Node Graph to this object"};
  if (graph_cycle(candidate, editor_.timeline_.current_frame)) return {false, "Transfer rejected: it creates a Result dependency cycle"};
  return editor_.structural_action(copy ? "Copy Node Graph" : "Move Node Graph", [&] { editor_.session_.document = std::move(candidate); return true; });
}
ActionResult NodeGraphCommands::move_node_graph(const NodeGraphRef& ref, std::size_t index) {
  const auto* object = editor_.session_.document.object_of(ref.owner);
  if (!object) return {false, "Node Graph no longer exists"};
  auto graphs = object->node_graphs;
  const auto at = std::ranges::find(graphs, ref.tag, &NodeGraphTag::id);
  if (at == graphs.end()) return {false, "Node Graph no longer exists"};
  index = std::min(index, graphs.size() - 1);
  const auto from = static_cast<std::size_t>(at - graphs.begin());
  if (from == index) return {true, {}};
  auto moved = std::move(*at); graphs.erase(at);
  graphs.insert(graphs.begin() + static_cast<std::ptrdiff_t>(index), std::move(moved));
  auto candidate = editor_.session_.document;
  if (!candidate.replace_node_graphs(ref.owner, std::move(graphs))) return {false, "Cannot reorder Node Graphs on a locked object"};
  if (graph_cycle(candidate, editor_.timeline_.current_frame)) return {false, "Reorder rejected: it creates a dependency cycle"};
  return editor_.structural_action("Move Node Graph", [&] { editor_.session_.document = std::move(candidate); return true; });
}
ActionResult NodeGraphCommands::instance_node_graph(const NodeGraphRef& ref, const Uuid& destination) {
  const auto* graph = node_graph(editor_.session_.document, ref);
  const auto* target = editor_.session_.document.object_of(destination);
  if (!graph || !target) return {false, "Cannot instance Node Graph to this object"};
  // Instances of an instance link to its original source.
  NodeGraphTag instance; instance.id = make_uuid_v7(); instance.preset = graph->preset;
  instance.instance_owner = graph->instance_tag.empty() ? ref.owner : graph->instance_owner;
  instance.instance_tag = graph->instance_tag.empty() ? ref.tag : graph->instance_tag;
  instance.name = graph->name.ends_with(" Instance") ? graph->name : graph->name + " Instance";
  auto graphs = target->node_graphs; graphs.push_back(std::move(instance));
  auto candidate = editor_.session_.document;
  if (!candidate.replace_node_graphs(destination, std::move(graphs))) return {false, "Cannot instance Node Graph to this object"};
  if (graph_cycle(candidate, editor_.timeline_.current_frame)) return {false, "Instance rejected: it creates a dependency cycle"};
  return editor_.structural_action("Instance Node Graph", [&] { editor_.session_.document = std::move(candidate); return true; });
}
ActionResult NodeGraphCommands::make_node_graph_unique(const NodeGraphRef& ref) {
  const auto* object = editor_.session_.document.object_of(ref.owner);
  const auto* graph = node_graph(editor_.session_.document, ref);
  if (!object || !graph || graph->instance_tag.empty()) return {false, "Only a Node Graph instance can be made unique"};
  auto candidate = editor_.session_.document;
  const auto copy = candidate.transfer_node_graph({graph->instance_owner, graph->instance_tag}, ref.owner, true);
  if (!copy) return {false, "Instance source graph is missing"};
  auto graphs = candidate.object_of(ref.owner)->node_graphs;
  auto unique = std::move(graphs.back()); graphs.pop_back();
  unique.name = graph->name.ends_with(" Instance") ? graph->name.substr(0, graph->name.size() - 9) : graph->name;
  unique.enabled = graph->enabled;
  const auto at = std::ranges::find(graphs, ref.tag, &NodeGraphTag::id);
  *at = std::move(unique);
  // The instance's own Enabled keys win over the copied source's: the instance never
  // evaluated with the source's Enabled state.
  const auto instance_enabled = graph_enabled_property(ref.tag);
  const auto unique_enabled = graph_enabled_property(copy->tag);
  auto& tracks = candidate.mutable_animation_tracks();
  std::erase_if(tracks, [&](const AnimationTrack& track) {
    return track.owner == ref.owner && track.property == unique_enabled;
  });
  for (auto& track : tracks)
    if (track.owner == ref.owner && track.property == instance_enabled) track.property = unique_enabled;
  if (!candidate.replace_node_graphs(ref.owner, std::move(graphs))) return {false, "Cannot make Node Graph unique on a locked object"};
  return editor_.structural_action("Make Node Graph Unique", [&] { editor_.session_.document = std::move(candidate); return true; });
}
ActionResult NodeGraphCommands::apply_node_preset(const std::vector<AnimationPropertyAddress>& targets, std::string_view preset, bool component_only) {
  auto candidate = editor_.session_.document;
  std::vector<std::string> applied;
  for (const auto& target : targets) {
    const auto spec = node_preset_target(candidate, target.owner, target.property);
    if (!spec || candidate.effective_lock(target.owner, LockScope::full_branch)) continue;
    // One graph per owner and property, even when both vector components are addressed.
    const auto key = target.owner.text() + ':' + (component_only ? target.property : spec->id);
    if (std::ranges::find(applied, key) != applied.end()) continue;
    if (!core::apply_node_preset(candidate, target.owner, target.property, preset, component_only)) return {false, "Cannot add this Node FX preset"};
    applied.push_back(key);
  }
  if (applied.empty()) return {false, "Node FX preset is unavailable for this property"};
  if (graph_cycle(candidate, editor_.timeline_.current_frame)) return {false, "Node FX rejected: it creates a dependency cycle"};
  const auto* found = find_node_preset(preset);
  return editor_.structural_action("Add " + std::string(found ? found->name : "Node FX"), [&] { editor_.session_.document = std::move(candidate); return true; });
}
ActionResult NodeGraphCommands::paste_graph_nodes(const NodeGraphRef& context, NodeGraphTag fragment, std::vector<AnimationTrack> tracks,
                                                std::vector<NodeGraphTag> definitions, std::vector<AnimationTrack> definition_tracks,
                                                const Document* origin) {
  const auto ref = graph_authored_ref(editor_.session_.document, context);
  const auto* target = node_graph(editor_.session_.document, ref);
  if (!target || fragment.nodes.empty()) return {false, "No copied graph nodes"};
  if (editor_.session_.document.appearance.find_style_definition(ref.owner)) {
    const auto& from = origin ? *origin : editor_.session_.document;
    const auto source = fx_graph_definition(from, fragment.id);
    if (source.empty()) return {false, "Only nodes copied from an FX Graph paste into an FX Graph"};
    return copy_fx_graph_nodes(from, source, fragment.id, ref, fragment.nodes, {}, "Paste FX Nodes");
  }
  const auto old_tag = fragment.id;
  renew_graph_identities(fragment, tracks, ref.owner, false);
  for (auto& track : tracks) if (const auto at = track.property.find(old_tag.text()); at != std::string::npos)
    track.property.replace(at, old_tag.text().size(), ref.tag.text());
  auto candidate = editor_.session_.document;
  auto groups = candidate.node_groups();
  for (auto& definition : definitions) if (!candidate.find_node_group(definition.id)) groups.push_back(std::move(definition));
  if (!candidate.replace_node_groups(std::move(groups))) return {false, "Invalid clipboard group definitions"};
  for (const auto& track : definition_tracks) if (!candidate.find_base_animation_track(track.owner, track.property))
    if (!candidate.paste_animation_track(track, {track.owner, track.property})) return {false, "Cannot paste shared group animation"};
  auto replacement = *node_graph(candidate, ref);
  replacement.nodes.insert(replacement.nodes.end(), fragment.nodes.begin(), fragment.nodes.end());
  merge_graph_effects(replacement, fragment);
  if (!candidate.replace_graph(ref, std::move(replacement))) return {false, "Invalid graph clipboard"};
  for (const auto& track : tracks)
    if (!candidate.paste_animation_track(track, {ref.owner, track.property})) return {false, "Cannot paste graph parameter animation"};
  if (graph_cycle(candidate, editor_.timeline_.current_frame)) return {false, "Paste rejected: it creates a Result dependency cycle"};
  return editor_.structural_action("Paste Graph Nodes", [&] { editor_.session_.document = std::move(candidate); return true; });
}
ActionResult NodeGraphCommands::copy_fx_graph_nodes(const Document& origin, const Uuid& source,
                                                    const Uuid& source_graph, const NodeGraphRef& target,
                                                    const std::vector<PropertyGraphNode>& nodes, Point offset,
                                                    std::string label) {
  if (editor_.session_.transaction) return {false, "cannot copy FX nodes during another transaction"};
  auto moved = nodes;
  for (auto& node : moved) {
    node.position.x += offset.x;
    node.position.y += offset.y;
  }
  auto candidate = editor_.session_.document;
  const auto created = candidate.effects.copy_fx_graph_nodes(origin, source, target.owner, target.tag, moved, source_graph);
  if (created.empty()) return {false, "Select filter, Merge or value nodes to copy; Input and Output are unique"};
  // Copies made inside a node group stay in it (fx_graph_groups.hpp).
  if (auto* graph = target.path.empty() ? nullptr : mutable_node_graph(candidate, target))
    fx_group_adopt(*graph, target.path, created);
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  // A copied member becomes the selected FX.
  const auto* copied = editor_.session_.document.effects.effect_entries(target.owner);
  for (auto at = created.rbegin(); copied && at != created.rend(); ++at)
    if (std::ranges::find(*copied, *at, &EffectEntry::id) != copied->end()) {
      editor_.session_.selected_effect = EffectSelection{target.owner, *at};
      break;
    }
  editor_.evaluate();
  editor_.push_history(std::move(label), before);
  return {true, {}};
}
ActionResult NodeGraphCommands::duplicate_graph_nodes(const NodeGraphRef& context, const std::vector<Uuid>& ids, Point offset, bool instance) {
  const auto ref = graph_authored_ref(editor_.session_.document, context);
  const auto* graph = node_graph(editor_.session_.document, ref);
  if (!graph || ids.empty()) return {false, "Select graph nodes to duplicate"};
  if (editor_.session_.document.appearance.find_style_definition(ref.owner)) {
    if (instance) return {false, "FX nodes cannot be instanced; use Duplicate"};
    std::vector<PropertyGraphNode> nodes;
    for (const auto& node : graph->nodes) if (std::ranges::find(ids, node.id) != ids.end()) nodes.push_back(node);
    return copy_fx_graph_nodes(editor_.session_.document, ref.owner, ref.tag, ref, nodes, offset, "Duplicate FX Nodes");
  }
  std::vector<AnimationTrack> tracks;
  NodeGraphTag fragment;
  std::vector<Uuid> sources;
  if (instance) {
    fragment.id = graph->id;
    for (const auto& node : graph->nodes) if (std::ranges::find(ids, node.id) != ids.end()) {
      const auto* settings = graph_node_settings(*graph, node.id);
      if (!settings) return {false, "Instance settings source is missing"};
      if (node.kind == PropertyGraphNodeKind::group_input || node.kind == PropertyGraphNodeKind::group_output) return {false, "Group interface nodes are unique"};
      PropertyGraphNode linked = node; linked.kind = settings->kind;
      linked.name = node.name; linked.position = node.position; linked.inputs = node.inputs;
      fragment.nodes.push_back(std::move(linked)); sources.push_back(settings->id);
    }
  } else fragment = copy_graph_nodes(*graph, ids, ref.owner, editor_.session_.document.base_animation_tracks(), tracks);
  if (fragment.nodes.size() != (instance ? ids.size() : graph_loop_selection(*graph, ids, false).size())) return {false, "Cannot copy missing graph nodes or settings"};
  renew_graph_identities(fragment, tracks, ref.owner, false, true);
  for (std::size_t i = 0; i < fragment.nodes.size(); ++i) {
    auto& node = fragment.nodes[i]; node.position.x += offset.x; node.position.y += offset.y;
    if (instance) node.settings_source = sources[i];
  }
  auto candidate = editor_.session_.document;
  auto target = *graph;
  target.nodes.insert(target.nodes.end(), fragment.nodes.begin(), fragment.nodes.end());
  merge_graph_effects(target, fragment);
  // Copied Image Outputs take free names; the graph keeps its Main (procedural-materials.md 5).
  std::vector<Uuid> copied;
  for (const auto& node : fragment.nodes) copied.push_back(node.id);
  rename_copied_image_outputs(target, copied);
  if (!candidate.replace_graph(ref, std::move(target))) return {false, "Node copy rejected: graph is invalid or locked"};
  for (const auto& track : tracks)
    if (!candidate.paste_animation_track(track, {ref.owner, track.property})) return {false, "Cannot copy graph animation"};
  if (graph_cycle(candidate, editor_.timeline_.current_frame)) return {false, "Node copy rejected: it creates a Result dependency cycle"};
  return editor_.structural_action(instance ? "Instance Graph Nodes" : "Copy Graph Nodes", [&] { editor_.session_.document = std::move(candidate); return true; });
}
ActionResult NodeGraphCommands::make_graph_nodes_unique(const NodeGraphRef& context, const std::vector<Uuid>& ids) {
  const auto ref = graph_authored_ref(editor_.session_.document, context);
  const auto* graph = node_graph(editor_.session_.document, ref);
  if (!graph || ids.empty()) return {false, "Select graph instances to make unique"};
  std::vector<Uuid> instances;
  for (const auto& node : graph->nodes)
    if ((!node.settings_source.empty() || node.kind == PropertyGraphNodeKind::group) && std::ranges::find(ids, node.id) != ids.end()) instances.push_back(node.id);
  if (instances.empty()) return {true, {}};
  std::vector<AnimationTrack> tracks;
  auto fragment = copy_graph_nodes(*graph, instances, ref.owner, editor_.session_.document.base_animation_tracks(), tracks);
  if (fragment.nodes.size() != instances.size()) return {false, "Instance settings source is missing"};
  auto candidate = editor_.session_.document;
  auto target = *graph;
  for (auto& node : fragment.nodes) *std::ranges::find(target.nodes, node.id, &PropertyGraphNode::id) = std::move(node);
  if (!candidate.replace_graph(ref, std::move(target))) return {false, "Cannot make graph instances unique"};
  for (const auto& track : tracks)
    if (!candidate.paste_animation_track(track, {ref.owner, track.property})) return {false, "Cannot copy instance animation"};
  for (const auto& id : instances) if (const auto* node = graph_node(*node_graph(candidate, ref), id); node && node->kind == PropertyGraphNodeKind::group)
    if (!make_graph_group_unique(candidate, ref, id)) return {false, "Cannot copy shared group definition"};
  if (graph_cycle(candidate, editor_.timeline_.current_frame)) return {false, "Make Unique rejected: it creates a Result dependency cycle"};
  return editor_.structural_action("Make Graph Nodes Unique", [&] { editor_.session_.document = std::move(candidate); return true; });
}
ActionResult NodeGraphCommands::set_graph_nodes_settings_on_card(const NodeGraphRef& context, const std::vector<Uuid>& ids,
                                                                 bool on_card) {
  const auto ref = graph_authored_ref(editor_.session_.document, context);
  const auto* graph = node_graph(editor_.session_.document, ref);
  if (!graph || ids.empty()) return {false, "Select graph nodes"};
  auto replacement = *graph;
  for (const auto& id : ids) {
    auto* node = graph_node(replacement, id);
    if (!node) return {false, "Graph node no longer exists"};
    node->settings_on_card = on_card;
  }
  // Display state only: nothing re-evaluates, but it is one undo step like a rename.
  return replace_node_graph(ref, std::move(replacement), true);
}
ActionResult NodeGraphCommands::edit_graph_values(const std::vector<AnimationPropertyAddress>& addresses, AnimationValue value) {
  if (addresses.empty()) return {false, "Select a graph parameter"};
  auto candidate = editor_.session_.document;
  std::vector<AnimationSample> base_edits;
  std::vector<Uuid> owners;
  for (const auto& address : addresses) {
    const auto type = animatable_property_type(candidate, address.owner, address.property);
    // A graph node's parameter, or an FX node's (effect.<member>.<field> on the object, graph_effects.hpp).
    const bool graph_fx = address.property.starts_with("effect.") &&
        (graph_effect_owner(candidate, address.owner) || fx_graph_node_parameter(candidate, address));
    if ((!address.property.starts_with(kNodeGraphPrefix) && !graph_fx) || !animation_component_editable(candidate, address) || !type)
      return {false, "Graph parameter is missing or locked"};
    if (!valid_graph_parameter(candidate, address, value)) return {false, "Invalid graph parameter value"};
    const auto* track = candidate.find_container_animation_track(address.owner, address.property);
    if (track ? track->enabled : editor_.timeline_.auto_key) {
      if (!candidate.upsert_animation_key(address.owner, address.property, editor_.timeline_.current_frame, value,
          *type == AnimationValueType::boolean || *type == AnimationValueType::integer || *type == AnimationValueType::text ||
              *type == AnimationValueType::reference || *type == AnimationValueType::optional_reference
              ? AnimationInterpolation::step : editor_.timeline_.default_interpolation)) return {false, "Cannot key graph parameter"};
    } else base_edits.push_back({{}, address.owner, address.property, value});
    owners.push_back(address.owner);
  }
  if (!base_edits.empty()) apply_animation_samples(candidate, base_edits, candidate.mutation_revision(), owners);
  // Object Image (procedural-materials.md 4.1) never reads its own Rendered result, nor an object
  // that reads this one.
  for (const auto& address : addresses) {
    constexpr std::size_t kId = 36;
    if (!address.property.starts_with("effect.") || address.property.find(".object_image.") == std::string::npos ||
        address.property.size() < 7 + kId) continue;
    const auto member = address.property.substr(7, kId);
    if (!is_uuid_v7(member)) continue;
    const auto* effects = effect_list_of(candidate, address.owner, Uuid{member});
    if (!effects) continue;
    const auto found = std::ranges::find(*effects, Uuid{member}, &EffectEntry::id);
    if (found == effects->end() || found->type != EffectType::object_image) continue;
    if (found->object_image.stage == ObjectImageStage::rendered &&
        (!found->object_image_source || *found->object_image_source == address.owner))
      return {false, "Object Image cannot read the Rendered result of its own object"};
    if (!candidate.finite()) return {false, "Edit rejected: the Source reads this object"};
  }
  // Enablement and operation modes can introduce writer/Result dependencies.
  const bool changes_dependencies = std::ranges::any_of(addresses, [&](const auto& address) {
    return std::ranges::any_of(graph_scopes(candidate, address.owner), [&](const auto& graph) {
      return address.property == graph_enabled_property(graph.id) || std::ranges::any_of(graph.nodes, [&](const auto& node) {
        return address.property == graph_parameter_property(graph.id, node.id, "mode");
      });
    });
  });
  if (changes_dependencies && graph_cycle(candidate, editor_.timeline_.current_frame)) return {false, "Edit rejected: it enables a Result dependency cycle"};
  if (candidate == editor_.session_.document) return {true, {}};
  // The active transaction already owns the pre-edit snapshot for commit/cancel.
  auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional{editor_.snapshot()};
  publish_component_edit(editor_.session_.document, std::move(candidate), owners);
  editor_.evaluate();
  if (before) editor_.push_history("Edit Node Graph Parameter", std::move(*before));
  return {true, {}};
}
ActionResult NodeGraphCommands::edit_graph_noise(const NodeGraphRef& context, const std::vector<Uuid>& nodes, const ScalarNoiseProperties& patch) {
  const auto ref = graph_authored_ref(editor_.session_.document, context);
  auto candidate = editor_.session_.document;
  const auto* base_graph = node_graph(candidate, ref);
  const auto* shown_graph = node_graph(editor_.session.evaluated_document(), ref);
  if (!base_graph || !shown_graph || nodes.empty()) return {false, "Noise graph target is missing"};
  std::optional<std::vector<SplineProfilePoint>> primary_remap;
  std::vector<Uuid> edited;
  for (const auto& id : nodes) {
    const auto* target = graph_node_settings(*node_graph(candidate, ref), id);
    const auto* shown = graph_node_settings(*shown_graph, id);
    if (!target || !shown || target->kind != PropertyGraphNodeKind::noise) return {false, "Select compatible Noise nodes"};
    const auto settings_id = target->id;
    if (std::ranges::find(edited, settings_id) != edited.end()) continue;
    edited.push_back(settings_id);
    // Key insertion can replace the candidate document. Keep intent values,
    // never borrowed node pointers, across the shared animation edit helper.
    const auto base_noise = target->noise;
    const auto shown_noise = shown->noise;
    auto local_patch = patch;
    if (local_patch.remap) {
      const bool first = !primary_remap;
      if (first) primary_remap = shown_noise.remap;
      local_patch.remap = corresponding_profile_edit(*primary_remap, shown_noise.remap, *local_patch.remap,
          first, local_patch.remap_replace_values, true);
      if (!local_patch.remap) return {false, "Noise remap point counts are incompatible"};
    }
    ScalarNoiseSettings next;
    if (!prepare_noise_animation_edit(candidate, ref.owner, graph_parameter_property(ref.tag, settings_id, "noise."),
        base_noise, shown_noise, {}, local_patch, editor_.timeline_.auto_key, editor_.timeline_.current_frame, editor_.timeline_.default_interpolation, next))
      return {false, "Noise edit rejected: check locks, parameter bounds and coupled Output/Metric keys"};
    graph_node(*mutable_node_graph(candidate, ref), settings_id)->noise = std::move(next);
  }
  if (candidate == editor_.session_.document) return {true, {}};
  const auto before = editor_.snapshot();
  publish_component_edit(editor_.session_.document, std::move(candidate), {ref.owner}); editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history("Edit Graph Noise", before);
  return {true, {}};
}
ActionResult NodeGraphCommands::group_graph_selection(const NodeGraphRef& ref, const std::vector<Uuid>& ids, std::string name) {
  if (editor_.session_.document.appearance.find_style_definition(ref.owner)) {
    // An FX Graph's groups organize its flat graph (fx_graph_groups.hpp).
    const auto* graph = node_graph(editor_.session_.document, ref);
    if (!graph) return {false, "The FX Graph no longer exists"};
    auto replacement = *graph; Uuid group;
    if (auto refusal = fx_group_nodes(replacement, ref.path, ids, std::move(name), group); !refusal.empty()) return {false, std::move(refusal)};
    auto candidate = editor_.session_.document;
    if (!candidate.effects.set_fx_graph(ref.owner, ref.tag, std::move(replacement))) return {false, "Cannot group this selection"};
    return editor_.structural_action("Group Nodes", [&] { editor_.session_.document = std::move(candidate); return true; });
  }
  auto candidate = editor_.session_.document; Uuid placement;
  if (!group_graph_nodes(candidate, ref, ids, std::move(name), placement) || graph_cycle(candidate, editor_.timeline_.current_frame))
    return {false, "Cannot group this selection: check connections, linked settings, image or Field-driven nodes and owner locks"};
  return editor_.structural_action("Group Nodes", [&] { editor_.session_.document = std::move(candidate); return true; });
}
ActionResult NodeGraphCommands::ungroup_graph_selection(const NodeGraphRef& ref, const std::vector<Uuid>& ids) {
  if (editor_.session_.document.appearance.find_style_definition(ref.owner)) {
    const auto* graph = node_graph(editor_.session_.document, ref);
    if (!graph) return {false, "The FX Graph no longer exists"};
    auto replacement = *graph; std::vector<Uuid> selected;
    if (!fx_ungroup_nodes(replacement, ref.path, ids, selected)) return {false, "Select a node group to ungroup"};
    auto candidate = editor_.session_.document;
    if (!candidate.effects.set_fx_graph(ref.owner, ref.tag, std::move(replacement))) return {false, "Cannot ungroup this selection"};
    return editor_.structural_action("Ungroup Nodes", [&] { editor_.session_.document = std::move(candidate); return true; });
  }
  auto candidate = editor_.session_.document; std::vector<Uuid> selected;
  if (!ungroup_graph_nodes(candidate, ref, ids, selected) || graph_cycle(candidate, editor_.timeline_.current_frame)) return {false, "Cannot ungroup this selection"};
  return editor_.structural_action("Ungroup Nodes", [&] { editor_.session_.document = std::move(candidate); return true; });
}
ActionResult NodeGraphCommands::add_graph_group(const NodeGraphRef& ref, const Uuid& definition, Point position) {
  const auto* graph = node_graph(editor_.session_.document, ref);
  if (!graph || !editor_.session_.document.find_node_group(definition)) return {false, "Node Group no longer exists"};
  if (editor_.session_.document.appearance.find_style_definition(ref.owner)) return {false, "An FX Graph groups its own nodes; reusable groups are for Node Graphs"};
  auto replacement = *graph; PropertyGraphNode node; node.id = make_uuid_v7(); node.kind = PropertyGraphNodeKind::group;
  node.group_definition = definition; node.position = position; configure_graph_group(editor_.session_.document, node); replacement.nodes.push_back(std::move(node));
  return replace_node_graph(ref, std::move(replacement));
}
ActionResult NodeGraphCommands::expose_graph_node_input(const NodeGraphRef& ref, const Uuid& node, std::size_t port) {
  auto candidate = editor_.session_.document;
  if (!expose_graph_input(candidate, ref, node, port) || graph_cycle(candidate, editor_.timeline_.current_frame)) return {false, "Cannot expose this input in the current group"};
  return editor_.structural_action("Expose Group Input", [&] { editor_.session_.document = std::move(candidate); return true; });
}
ActionResult NodeGraphCommands::expose_graph_node_output(const NodeGraphRef& ref, const Uuid& node, std::string socket) {
  auto candidate = editor_.session_.document;
  if (!expose_graph_output(candidate, ref, node, socket) || graph_cycle(candidate, editor_.timeline_.current_frame)) return {false, "Cannot expose this output in the current group"};
  return editor_.structural_action("Expose Group Output", [&] { editor_.session_.document = std::move(candidate); return true; });
}
} // namespace vecto::core
namespace vecto::core {
namespace {
// Values the driven properties show at `frame`: graph writes over the sampled animation.
struct ShownValues final {
  Document sampled;
  GraphEvaluation graphs;
};
ShownValues shown_values(const Document& document, double frame) {
  auto sampled = document;
  apply_animation_samples(sampled, sample_animation_frame(document, frame), document.mutation_revision(), {});
  auto graphs = evaluate_node_graphs(sampled, frame, &document);
  return {std::move(sampled), std::move(graphs)};
}
std::optional<double> shown_number(const ShownValues& shown, const Uuid& owner, std::string_view property) {
  const auto sample_owner = graph_property_owner(shown.sampled, owner, property);
  for (const auto& write : shown.graphs.writes)
    if (write.owner == sample_owner && write.property == property)
      if (const auto* number = std::get_if<double>(&write.value)) return *number;
  const auto base = graph_property_base(shown.sampled, owner, property);
  const auto* number = base ? std::get_if<double>(&*base) : nullptr;
  return number ? std::optional{*number} : std::nullopt;
}
}  // namespace

ActionResult NodeGraphCommands::link_property(const std::vector<AnimationPropertyAddress>& targets) {
  auto candidate = editor_.session_.document;
  std::vector<std::string> linked;
  for (const auto& target : targets) {
    if (candidate.effective_lock(target.owner, LockScope::full_branch)) continue;
    const auto key = target.owner.text() + ':' + target.property;
    if (std::ranges::find(linked, key) != linked.end()) continue;
    auto tag = make_property_link(candidate, target.owner, target.property);
    if (!tag) continue;
    auto graphs = candidate.object_of(target.owner)->node_graphs;
    graphs.push_back(std::move(*tag));
    if (!candidate.replace_node_graphs(target.owner, std::move(graphs))) return {false, "Cannot link a property on a locked object"};
    linked.push_back(key);
  }
  if (linked.empty()) return {false, "This property cannot be linked"};
  return editor_.structural_action("Link Property", [&] { editor_.session_.document = std::move(candidate); return true; });
}

ActionResult NodeGraphCommands::rewire_links(const std::vector<NodeGraphRef>& links, std::string label,
    const std::function<bool(const Document&, const Uuid&, PropertyLink&)>& edit) {
  const auto frame = editor_.timeline_.current_frame;
  const auto before = shown_values(editor_.session_.document, frame);
  auto candidate = editor_.session_.document;
  struct Channel final { PropertyLinkChannel output; std::optional<double> shown; };
  struct Rewired final { NodeGraphRef ref; PropertyLink link; std::vector<Channel> channels; };
  std::vector<Rewired> rewired;
  for (const auto& ref : links) {
    const auto* tag = node_graph(candidate, ref);
    auto link = tag ? property_link(candidate, ref.owner, *tag) : std::nullopt;
    if (!link || !edit(candidate, ref.owner, *link)) continue;
    auto next = *tag;
    if (!build_property_link(candidate, ref.owner, *link, next) || !candidate.replace_graph(ref, std::move(next)))
      return {false, "Cannot rewire this link (locked object or unavailable property)"};
    std::vector<Channel> channels;
    for (auto& output : property_link_channels(candidate, ref.owner, *link)) {
      auto shown = shown_number(before, ref.owner, output.property);
      channels.push_back({std::move(output), shown});
    }
    rewired.push_back({ref, std::move(*link), std::move(channels)});
  }
  if (rewired.empty()) return {true, {}};
  if (graph_cycle(candidate, frame)) return {false, "Link rejected: the source depends on the driven property"};
  // Keep each driven property where it is: shift the Output range by the difference. A whole
  // vector's axes share that range, so each keeps its difference in the link's Offset instead.
  const auto after = shown_values(candidate, frame);
  for (const auto& [ref, link, channels] : rewired) {
    if (!link.source || link.source_property.empty() || link.curve.empty()) continue;
    for (const auto& [output, shown] : channels) {
      if (!shown) continue;
      const auto result = shown_number(after, ref.owner, output.property);
      const auto mapped = std::ranges::find_if(after.graphs.order, [&](const auto& item) {
        return item.graph.owner == ref.owner && item.graph.tag == ref.tag && item.node == link.curve;
      });
      if (!result || mapped == after.graphs.order.end() || !mapped->value) continue;
      const auto* tag = node_graph(candidate, ref);
      const auto* held = tag && !link.offset.empty() ? graph_node(*tag, link.offset) : nullptr;
      const std::size_t axis = output.second ? 1 : 0;
      std::optional<double> m;
      if (const auto* number = std::get_if<double>(&*mapped->value)) {
        m = *number;
      } else if (const auto* point = std::get_if<Point>(&*mapped->value); point && held) {
        m = (output.second ? point->y : point->x) + held->input_values[axis];
      }
      if (!m) continue;
      double offset = *shown - *result;
      if (link.mode == PropertyLinkMode::multiply) {
        if (std::abs(*result) < 1e-12) continue;
        offset = *m * (*shown / *result - 1);
      }
      if (!tag || std::abs(offset) < 1e-12) continue;
      // A keyed Output range already says where the property goes.
      if (candidate.find_container_animation_track(ref.owner, graph_input_property(ref.tag, link.curve, 3)) ||
          candidate.find_container_animation_track(ref.owner, graph_input_property(ref.tag, link.curve, 4))) continue;
      auto next = *tag;
      if (held) {
        graph_node(next, link.offset)->input_values[axis] += offset;
      } else {
        auto& curve = *graph_node(next, link.curve);
        curve.input_values[3] += offset; curve.input_values[4] += offset;
      }
      if (!candidate.replace_graph(ref, std::move(next))) return {false, "The offset exceeds the Output range limit (±100000)"};
    }
  }
  return editor_.structural_action(std::move(label), [&] { editor_.session_.document = std::move(candidate); return true; });
}

ActionResult NodeGraphCommands::set_link_source(const std::vector<NodeGraphRef>& links, std::optional<Uuid> source) {
  const auto& document = editor_.session_.document;
  if (source && !document.object_of(*source)) return {false, "Pick an object as the link source"};
  if (source && std::ranges::none_of(links, [&](const NodeGraphRef& ref) {
        const auto* tag = node_graph(document, ref);
        const auto link = tag ? property_link(document, ref.owner, *tag) : std::nullopt;
        const auto target = link ? property_link_target(document, ref.owner, link->target) : std::nullopt;
        return target && !property_link_sources(document, ref.owner, *target, *source).empty();
      }))
    return {false, "The picked object has no property that can drive this one"};
  return rewire_links(links, "Set Link Source", [&](const Document& document, const Uuid& owner, PropertyLink& link) {
    if (link.source == source) return false;
    link.source = source; link.source_property.clear();
    if (!source) return true;
    const auto target = property_link_target(document, owner, link.target);
    link.source_property = target ? property_link_default_source(document, owner, *target, *source) : std::string{};
    return !link.source_property.empty();
  });
}

ActionResult NodeGraphCommands::set_link_source_property(const std::vector<NodeGraphRef>& links, const std::string& property) {
  return rewire_links(links, "Set Link Property", [&](const Document& document, const Uuid& owner, PropertyLink& link) {
    const auto target = property_link_target(document, owner, link.target);
    if (!target || !link.source || link.source_property == property) return false;
    const auto sources = property_link_sources(document, owner, *target, *link.source);
    if (std::ranges::find(sources, property, &PropertyLinkSource::id) == sources.end()) return false;
    link.source_property = property;
    return true;
  });
}

ActionResult NodeGraphCommands::set_link_mode(const std::vector<NodeGraphRef>& links, PropertyLinkMode mode) {
  return rewire_links(links, "Set Link Mode", [&](const Document&, const Uuid&, PropertyLink& link) {
    if (link.mode == mode || link.curve.empty()) return false;
    link.mode = mode;
    return true;
  });
}

ActionResult NodeGraphCommands::reset_link_offsets(const std::vector<NodeGraphRef>& links) {
  auto candidate = editor_.session_.document;
  std::size_t count{};
  for (const auto& ref : links) {
    const auto* tag = node_graph(candidate, ref);
    const auto link = tag ? property_link(candidate, ref.owner, *tag) : std::nullopt;
    if (!link || link->curve.empty()) continue;
    auto next = *tag;
    bool changed{};
    if (auto* curve = graph_node(next, link->curve);
        curve && (curve->input_values[3] != curve->input_values[1] || curve->input_values[4] != curve->input_values[2])) {
      curve->input_values[3] = curve->input_values[1]; curve->input_values[4] = curve->input_values[2];
      changed = true;
    }
    if (auto* offset = link->offset.empty() ? nullptr : graph_node(next, link->offset);
        offset && (offset->input_values[0] != 0 || offset->input_values[1] != 0)) {
      offset->input_values[0] = offset->input_values[1] = 0;
      changed = true;
    }
    if (!changed) continue;
    if (!candidate.replace_graph(ref, std::move(next))) return {false, "Cannot reset the offset of a locked link"};
    ++count;
  }
  if (!count) return {true, {}};
  return editor_.structural_action("Reset Link Offset", [&] { editor_.session_.document = std::move(candidate); return true; });
}

ActionResult NodeGraphCommands::reverse_property_links(const std::vector<NodeGraphRef>& links) {
  if (links.empty()) return {false, "No link to reverse"};
  auto candidate = editor_.session_.document;
  std::vector<Uuid> reversed;
  for (const auto& ref : links) {
    if (std::ranges::find(reversed, ref.tag) != reversed.end()) continue;
    const auto* tag = node_graph(candidate, ref);
    auto link = tag ? property_link(candidate, ref.owner, *tag) : std::nullopt;
    if (!ref.path.empty() || !link || link->track || !link->source || link->source_property.empty())
      return {false, "Reverse needs a property link with a source property"};
    const auto destination = *link->source;
    const auto target = property_link_target(candidate, destination, link->source_property);
    if (!target) return {false, "The source property is read-only and cannot become the destination"};
    const auto sources = property_link_sources(candidate, destination, *target, ref.owner);
    if (std::ranges::find(sources, link->target, &PropertyLinkSource::id) == sources.end())
      return {false, "These properties cannot be linked in the reverse direction"};
    auto next = *tag;
    const auto values_of = [&](const Uuid& id) {
      const auto* node = graph_node(next, id);
      return node ? std::optional{node->input_values} : std::nullopt;
    };
    const auto curve_values = values_of(link->curve), offset_values = values_of(link->offset);
    std::swap(link->target, link->source_property);
    link->source = ref.owner;
    if (!build_property_link(candidate, destination, *link, next))
      return {false, "Cannot rebuild the reversed link"};
    // Reversal changes the endpoints, not the authored mapping or its animation.
    if (auto* curve = graph_node(next, link->curve); curve && curve_values) curve->input_values = *curve_values;
    if (auto* offset = graph_node(next, link->offset); offset && offset_values) offset->input_values = *offset_values;
    auto target_ref = ref;
    if (destination != ref.owner) {
      const auto moved = candidate.transfer_node_graph(ref, destination, false);
      if (!moved) return {false, "Cannot move the link to its new destination (check object locks)"};
      target_ref = *moved;
    }
    if (!candidate.replace_graph(target_ref, std::move(next)))
      return {false, "Cannot reverse a link on a locked object"};
    reversed.push_back(ref.tag);
  }
  if (graph_cycle(candidate, editor_.timeline_.current_frame))
    return {false, "Link rejected: reversing it creates a dependency cycle"};
  return editor_.structural_action("Reverse Link Direction", [&] {
    editor_.session_.document = std::move(candidate); return true;
  });
}

ActionResult NodeGraphCommands::disconnect_property_links(const std::vector<NodeGraphRef>& links) {
  auto candidate = editor_.session_.document;
  std::size_t count{};
  for (const auto& ref : links) {
    const auto* object = candidate.object_of(ref.owner);
    const auto* tag = object ? node_graph(candidate, ref) : nullptr;
    if (!tag || !property_link(candidate, ref.owner, *tag)) continue;
    auto graphs = object->node_graphs;
    std::erase_if(graphs, [&](const auto& graph) { return graph.id == ref.tag; });
    if (!candidate.replace_node_graphs(ref.owner, std::move(graphs))) return {false, "Cannot disconnect a link on a locked object"};
    ++count;
  }
  if (!count) return {false, "No link to disconnect"};
  return editor_.structural_action(count == 1 ? "Disconnect Link" : "Disconnect Links",
                                   [&] { editor_.session_.document = std::move(candidate); return true; });
}

}  // namespace vecto::core
