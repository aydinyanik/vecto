// FXG-1 automation: an FX Graph's nodes and image wiring (docs/features/fx-graph.md, section 7).
// Edits route through the same EffectCommands as the Node Graph editor.
#include "vecto/core/automation_fx_graph.hpp"
#include "vecto/core/fx_graph_groups.hpp"

#include "vecto/core/automation_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace vecto::core {
namespace {

// A Style tag or definition ID and the FX Graph in it.
std::optional<LifecycleRefusal> locate(const Document& document, const EffectRef& ref,
                                       const StyleDefinitionIntent*& definition, const EffectEntry*& graph) {
  definition = nullptr;
  for (const auto& tag : document.appearance.style_tags())
    if (tag.id.text() == ref.style) definition = document.appearance.find_style_definition(tag.definition);
  if (!definition) definition = document.appearance.find_style_definition(Uuid{ref.style});
  if (!definition) return LifecycleRefusal{"unknown_style", "No Style tag or definition " + ref.style};
  const auto entry = std::ranges::find_if(definition->effects, [&](const EffectEntry& effect) {
    return effect.id.text() == ref.effect;
  });
  if (entry == definition->effects.end()) return LifecycleRefusal{"unknown_effect", "The Style has no FX " + ref.effect};
  if (entry->type != EffectType::fx_graph) return LifecycleRefusal{"wrong_kind", "The FX is not an FX Graph"};
  graph = &*entry;
  return std::nullopt;
}

}  // namespace

FxGraphDescription AutomationCommands::describe_fx_graph(const EffectRef& ref) const {
  FxGraphDescription result;
  const auto& document = editor_.session_.document;
  const StyleDefinitionIntent* definition{};
  const EffectEntry* container{};
  if (auto refusal = locate(document, ref, definition, container)) {
    result.refusal = std::move(refusal);
    return result;
  }
  result.definition = definition->id;
  result.graph = container->id;
  const auto& graph = *container->graph;
  if (const auto* input = fx_graph_input_node(graph)) {
    result.input = input->id;
    for (std::size_t i = 0; i < graph.group_inputs.size() && i < input->group_values.size(); ++i)
      result.controls.push_back({graph.group_inputs[i], input->group_values[i].value});
  }
  result.groups = graph.fx_groups;
  for (const auto& node : graph.nodes) {
    FxGraphNodeDescription item{node.id, node.kind, std::nullopt, node.position, {}, {}, node.settings_on_card};
    if (fx_graph_member_node(node.kind)) {
      const auto member = std::ranges::find(definition->effects, node.id, &EffectEntry::id);
      if (member != definition->effects.end()) item.effect = member->type;
      for (std::size_t i = 0; i < node.input_properties.size(); ++i) {
        const auto port = kFxGraphMaxInputs + i;
        item.parameters.push_back({node.input_properties[i], graph_input(node, port), std::string(graph_input_output(node, port))});
      }
    }
    const auto count = fx_graph_node_kind(node.kind) ? fx_graph_input_count(node.kind, item.effect.value_or(EffectType::unknown))
                                                     : graph_input_count(node);
    for (std::size_t port = 0; port < count; ++port)
      item.inputs.emplace_back(graph_input(node, port), std::string(graph_input_output(node, port)));
    result.nodes.push_back(std::move(item));
  }
  return result;
}

EffectEditReceipt AutomationCommands::edit_fx_graph(const AutomationState& expected, const FxGraphEditRequest& request) {
  auto& session = editor_.session_;
  EffectEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const StyleDefinitionIntent* definition{};
  const EffectEntry* container{};
  if (auto refusal = locate(session.document, request.graph, definition, container)) return finish(std::move(refusal));
  const auto definition_id = definition->id;
  const auto graph_id = container->id;
  for (const auto& owner : session.document.appearance.style_owners(definition_id))
    if (session.document.effective_lock(owner, LockScope::full_branch)) {
      receipt.refused.push_back({request.graph.style, {}, "locked"});
      return finish(LifecycleRefusal{"refused_targets", "One or more targets cannot be edited; nothing changed"});
    }
  const auto history = session.history_revision;
  const auto has_node = [&](const std::string& id) {
    return std::ranges::any_of(container->graph->nodes, [&](const auto& node) { return node.id.text() == id; });
  };
  const bool grouping = request.kind == FxGraphEditKind::group || request.kind == FxGraphEditKind::ungroup;
  if (request.kind != FxGraphEditKind::add_node && request.kind != FxGraphEditKind::add_value_node && !grouping &&
      !has_node(request.node))
    return finish(LifecycleRefusal{"unknown_node", "The FX Graph has no node " + request.node});
  ActionResult result{true, {}};
  switch (request.kind) {
    case FxGraphEditKind::add_node: {
      if (!std::isfinite(request.position.x) || !std::isfinite(request.position.y))
        return finish(LifecycleRefusal{"invalid_value", "Node positions are finite"});
      result = editor_.effects.add_fx_graph_node(definition_id, graph_id, request.type, request.position);
      if (result.ok && session.selected_effect) {
        receipt.created.push_back(session.selected_effect->effect);
        // A Repeat zone: Repeat End, then its Repeat Begin.
        if (const auto* graph = node_graph(session.document, NodeGraphRef{definition_id, graph_id}))
          if (const auto* end = graph_node(*graph, session.selected_effect->effect); end && !end->loop_partner.empty())
            receipt.created.push_back(end->loop_partner);
      }
      break;
    }
    case FxGraphEditKind::connect:
      if (!has_node(request.source)) return finish(LifecycleRefusal{"unknown_node", "The FX Graph has no node " + request.source});
      result = editor_.effects.connect_fx_graph(definition_id, graph_id, Uuid{request.node}, request.port,
                                                Uuid{request.source}, request.output);
      break;
    case FxGraphEditKind::disconnect:
      result = editor_.effects.connect_fx_graph(definition_id, graph_id, Uuid{request.node}, request.port, std::nullopt);
      break;
    case FxGraphEditKind::add_value_node: {
      if (!std::isfinite(request.position.x) || !std::isfinite(request.position.y))
        return finish(LifecycleRefusal{"invalid_value", "Node positions are finite"});
      const auto type = std::ranges::find_if(kGraphNodeTypes, [&](const GraphNodeType& candidate) {
        return candidate.id == request.value_kind && fx_graph_value_node(candidate.kind);
      });
      if (type == kGraphNodeTypes.end())
        return finish(LifecycleRefusal{"invalid_value", "value_kind is a value node type, such as number, noise or sample_field"});
      auto replacement = *container->graph;
      replacement.nodes.push_back(make_fx_graph_value_node(type->kind, request.position));
      const auto created = replacement.nodes.back().id;
      result = editor_.effects.set_fx_graph(definition_id, graph_id, std::move(replacement));
      if (result.ok) receipt.created.push_back(created);
      break;
    }
    case FxGraphEditKind::drive:
      if (!has_node(request.source)) return finish(LifecycleRefusal{"unknown_node", "The FX Graph has no node " + request.source});
      result = editor_.effects.drive_fx_graph_parameter(definition_id, graph_id, Uuid{request.node}, request.field,
                                                        Uuid{request.source}, request.output);
      break;
    case FxGraphEditKind::undrive:
      result = editor_.effects.drive_fx_graph_parameter(definition_id, graph_id, Uuid{request.node}, request.field,
                                                        std::nullopt);
      break;
    case FxGraphEditKind::expose: {
      const auto before = container->graph->group_inputs.size();
      const auto* target = graph_node(*container->graph, Uuid{request.node});
      result = target && fx_graph_value_node(target->kind)
          ? editor_.effects.expose_fx_graph_value_input(definition_id, graph_id, Uuid{request.node}, request.port,
                                                        request.name)
          : editor_.effects.expose_fx_graph_parameter(definition_id, graph_id, Uuid{request.node}, request.field,
                                                      request.name);
      if (result.ok)
        if (const auto* graph = node_graph(session.document, NodeGraphRef{definition_id, graph_id});
            graph && graph->group_inputs.size() > before)
          receipt.created.push_back(graph->group_inputs.back().id);
      break;
    }
    case FxGraphEditKind::set_value: {
      if (!request.value) return finish(LifecycleRefusal{"invalid_value", "set_value needs a value"});
      const AnimationPropertyAddress address{definition_id, graph_parameter_property(graph_id, Uuid{request.node}, request.field)};
      auto value = *request.value;
      // JSON numbers are doubles; a whole number sets an integer setting.
      if (const auto base = animation_base_value(session.document, address.owner, address.property);
          base && std::holds_alternative<std::int64_t>(*base))
        // The upper bound is exclusive: INT64_MAX rounds to 2^63 as a double.
        if (const auto* number = std::get_if<double>(&value); number && std::isfinite(*number) &&
            std::floor(*number) == *number && *number >= -0x1p63 && *number < 0x1p63)
          value = static_cast<std::int64_t>(*number);
      result = editor_.node_graphs.edit_graph_values({address}, std::move(value));
      break;
    }
    case FxGraphEditKind::set_settings_on_card:
      if (!request.value || !std::holds_alternative<bool>(*request.value))
        return finish(LifecycleRefusal{"invalid_value", "value is a Boolean"});
      result = editor_.node_graphs.set_graph_nodes_settings_on_card(NodeGraphRef{definition_id, graph_id},
                                                                    {Uuid{request.node}}, std::get<bool>(*request.value));
      break;
    case FxGraphEditKind::duplicate_node: {
      if (!std::isfinite(request.position.x) || !std::isfinite(request.position.y))
        return finish(LifecycleRefusal{"invalid_value", "Node positions are finite"});
      const auto id = Uuid{request.node};
      const auto& source = *std::ranges::find(container->graph->nodes, id, &PropertyGraphNode::id);
      if (!fx_graph_member_node(source.kind) && !fx_graph_value_node(source.kind))
        return finish(LifecycleRefusal{"refused", "Input and Output are unique in every FX Graph"});
      const Point offset{request.position.x - source.position.x, request.position.y - source.position.y};
      result = editor_.node_graphs.duplicate_graph_nodes({definition_id, graph_id}, {id}, offset, false);
      if (result.ok)
        if (const auto* graph = node_graph(session.document, NodeGraphRef{definition_id, graph_id}))
          receipt.created.push_back(graph->nodes.back().id);
      break;
    }
    case FxGraphEditKind::group:
    case FxGraphEditKind::ungroup: {
      // Section 18: the same commands as the editor's Group Selection and Ungroup, at the
      // level of the named nodes or groups.
      const auto& graph = *container->graph;
      std::vector<Uuid> ids;
      for (const auto& name : request.nodes) {
        const Uuid id{name};
        const bool known = request.kind == FxGraphEditKind::ungroup ? fx_group(graph, id) != nullptr
                                                                    : has_node(name) || fx_group(graph, id);
        if (!known) return finish(LifecycleRefusal{"unknown_node", "The FX Graph has no node or group " + name});
        ids.push_back(id);
      }
      if (ids.empty()) return finish(LifecycleRefusal{"invalid_value", "Name the nodes or groups"});
      if (request.name.size() > 256) return finish(LifecycleRefusal{"limit_exceeded", "Names are limited to 256 bytes"});
      // The level: the group holding the first node, or the parent of the first group.
      Uuid level;
      if (const auto* group = fx_group(graph, ids.front())) level = group->parent;
      else
        for (const auto& fx_group : graph.fx_groups)
          if (std::ranges::find(fx_group.nodes, ids.front()) != fx_group.nodes.end()) level = fx_group.id;
      std::vector<Uuid> path;
      for (auto at = level; !at.empty() && path.size() < 64;) {
        path.insert(path.begin(), at);
        const auto* group = fx_group(graph, at);
        at = group ? group->parent : Uuid{};
      }
      const NodeGraphRef ref{definition_id, graph_id, path};
      result = request.kind == FxGraphEditKind::group
          ? editor_.node_graphs.group_graph_selection(ref, ids, request.name.empty() ? "Node Group" : request.name)
          : editor_.node_graphs.ungroup_graph_selection(ref, ids);
      if (result.ok && request.kind == FxGraphEditKind::group)
        if (const auto* edited = node_graph(session.document, ref); edited && !edited->fx_groups.empty())
          receipt.created.push_back(edited->fx_groups.back().id);
      break;
    }
    case FxGraphEditKind::remove_node:
    case FxGraphEditKind::move_node: {
      auto replacement = *container->graph;
      const auto id = Uuid{request.node};
      if (request.kind == FxGraphEditKind::move_node) {
        if (!std::isfinite(request.position.x) || !std::isfinite(request.position.y))
          return finish(LifecycleRefusal{"invalid_value", "Node positions are finite"});
        std::ranges::find(replacement.nodes, id, &PropertyGraphNode::id)->position = request.position;
      } else {
        const auto node = std::ranges::find(replacement.nodes, id, &PropertyGraphNode::id);
        if (!fx_graph_member_node(node->kind) && !fx_graph_value_node(node->kind))
          return finish(LifecycleRefusal{"refused", "Input and Output stay in every FX Graph"});
        replacement.nodes.erase(node);
        for (auto& other : replacement.nodes)
          for (auto& input : other.inputs)
            if (input == id) input.reset();
      }
      result = editor_.effects.set_fx_graph(definition_id, graph_id, std::move(replacement),
                                            request.kind == FxGraphEditKind::move_node);
      break;
    }
  }
  if (!result.ok) {
    receipt.created.clear();
    return finish(LifecycleRefusal{"operation_failed", result.message});
  }
  receipt.committed = true;
  receipt.history_recorded = session.history_revision != history;
  if (receipt.history_recorded) receipt.label = std::string(editor_.session.undo_label());
  return finish();
}

}  // namespace vecto::core
