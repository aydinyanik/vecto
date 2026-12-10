// FX Graph commands (docs/features/fx-graph.md): nodes with their member entries, image
// wiring and graph replacement, each one undo step.
#include "vecto/core/authored_property.hpp"
#include "vecto/core/automation_effects.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/fx_graph_groups.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_group_edit.hpp"
#include "vecto/core/node_graph_groups.hpp"

#include <algorithm>
#include <cctype>
#include <span>
#include <string>
#include <utility>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {

ActionResult failure(std::string message) { return {false, std::move(message)}; }
ActionResult success() { return {true, {}}; }

const NodeGraphTag* fx_graph_of(const Document& document, const Uuid& definition, const Uuid& graph) {
  return node_graph(document, NodeGraphRef{definition, graph});
}

// "gaussian_blur.radius" -> "Radius": a field's last part in words.
std::string field_name(std::string_view field) {
  const auto dot = field.rfind('.');
  std::string name(dot == std::string_view::npos ? field : field.substr(dot + 1));
  bool capital = true;
  for (auto& c : name) {
    if (c == '_') {
      c = ' ';
      capital = true;
    } else if (capital) {
      c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      capital = false;
    }
  }
  return name;
}

}  // namespace

ActionResult EffectCommands::add_fx_graph_node(const Uuid& definition, const Uuid& graph, EffectType type,
                                               Point position, const std::vector<Uuid>& group_path) {
  if (editor_.session_.transaction) return failure("cannot add an FX Graph node during another transaction");
  if (!fx_graph_of(editor_.session_.document, definition, graph)) return failure("The FX Graph no longer exists");
  if (!fx_graph_only_effect(type) && !fx_graph_node_effect(type))
    return failure(std::string(effect_type_display_name(type)) + " cannot be an FX Graph node yet");
  const auto before = editor_.snapshot();
  const auto created = editor_.session_.document.effects.add_fx_graph_node(definition, graph, type, position);
  if (created.empty()) return failure("Nodes belong to an editable FX Graph");
  if (!group_path.empty())
    if (auto* edited = mutable_node_graph(editor_.session_.document, NodeGraphRef{definition, graph, group_path})) {
      // A Repeat zone is made as a pair; both nodes join the group.
      std::vector<Uuid> made{created};
      if (const auto* node = graph_node(std::as_const(*edited), created); node && !node->loop_partner.empty())
        made.push_back(node->loop_partner);
      fx_group_adopt(*edited, group_path, made);
    }
  editor_.session_.selected_effect = EffectSelection{definition, created};
  editor_.evaluate();
  editor_.push_history("Add " + std::string(effect_type_display_name(type)) + " Node", before);
  return success();
}

ActionResult EffectCommands::add_graph_fx_node(const Uuid& owner, const Uuid& graph, EffectType type, Point position) {
  if (editor_.session_.transaction) return failure("cannot add an FX node during another transaction");
  if (!node_graph(editor_.session_.document, NodeGraphRef{owner, graph})) return failure("The Node Graph no longer exists");
  if (!fx_graph_only_effect(type) && !fx_graph_node_effect(type) && !object_graph_only_effect(type))
    return failure(std::string(effect_type_display_name(type)) + " cannot be a graph node yet");
  const auto before = editor_.snapshot();
  const auto created = editor_.session_.document.effects.add_graph_fx_node(owner, graph, type, position);
  if (created.empty()) return failure("FX nodes belong to an editable object's own graph");
  editor_.session_.selected_effect = EffectSelection{owner, created};
  editor_.evaluate();
  editor_.push_history("Add " + std::string(effect_type_display_name(type)) + " Node", before);
  return success();
}

ActionResult EffectCommands::connect_fx_graph(const Uuid& definition, const Uuid& graph, const Uuid& target,
                                              std::size_t port, const std::optional<Uuid>& source,
                                              std::string_view output) {
  const auto* current = fx_graph_of(editor_.session_.document, definition, graph);
  if (!current) return failure("The FX Graph no longer exists");
  auto replacement = *current;
  const auto* effects = editor_.session_.document.effects.effect_entries(definition);
  if (!effects) return failure("The FX Graph no longer exists");
  const auto node = std::ranges::find(replacement.nodes, target, &PropertyGraphNode::id);
  // A value node's inputs take value wires (docs/features/fx-graph.md, section 15).
  if (node != replacement.nodes.end() && fx_graph_value_node(node->kind)) {
    if (source) {
      if (const auto refusal = connect_fx_graph_value(replacement, target, port, *source, output); !refusal.empty())
        return failure(refusal);
    } else {
      if (port >= graph_input_count(*node)) return failure("That value node has no such input");
      if (port < node->inputs.size()) node->inputs[port].reset();
      if (port < node->input_outputs.size()) node->input_outputs[port].clear();
    }
    return set_fx_graph(definition, graph, std::move(replacement));
  }
  if (node == replacement.nodes.end() || port >= fx_graph_input_count(node->kind, fx_graph_member_type(*effects, *node)))
    return failure("That node has no such image input");
  if (source) {
    // From the Input node, its Input output unless Object Original is named.
    const auto* origin = graph_node(replacement, *source);
    if (origin && origin->kind == PropertyGraphNodeKind::fx_input && output.empty()) output = kFxGraphInput;
    // From a Repeat Begin, its Image output unless Previous Image is named.
    if (origin && origin->kind == PropertyGraphNodeKind::fx_repeat_begin && output.empty()) output = kFxGraphRepeatImage;
    if (const auto refusal = fx_graph_connection_refusal(*effects, replacement, target, port, *source, output); !refusal.empty())
      return failure(refusal);
    const auto* from = graph_node(replacement, *source);
    if (node->inputs.size() <= port) node->inputs.resize(port + 1);
    node->inputs[port] = *source;
    if (node->input_outputs.size() <= port) node->input_outputs.resize(port + 1);
    node->input_outputs[port] = graph_named_outputs(from->kind) ? std::string(output) : std::string{};
  } else if (port < node->inputs.size()) {
    node->inputs[port].reset();
    if (port < node->input_outputs.size()) node->input_outputs[port].clear();
  }
  return set_fx_graph(definition, graph, std::move(replacement));
}

ActionResult EffectCommands::drive_fx_graph_parameter(const Uuid& definition, const Uuid& graph, const Uuid& node,
                                                      std::string_view field, const std::optional<Uuid>& source,
                                                      std::string_view output) {
  const auto* current = fx_graph_of(editor_.session_.document, definition, graph);
  if (!current) return failure("The FX Graph no longer exists");
  auto replacement = *current;
  if (source) {
    if (const auto refusal = connect_fx_graph_parameter(replacement, node, field, *source, output); !refusal.empty())
      return failure(refusal);
  } else {
    const auto target = std::ranges::find(replacement.nodes, node, &PropertyGraphNode::id);
    const auto port = target == replacement.nodes.end() ? std::nullopt : fx_graph_parameter_port(*target, field);
    if (!port) return failure("That parameter is not driven");
    // An unconnected parameter socket is removed when the graph is applied.
    target->inputs[*port].reset();
  }
  return set_fx_graph(definition, graph, std::move(replacement));
}

ActionResult EffectCommands::expose_fx_graph_parameter(const Uuid& definition, const Uuid& graph, const Uuid& node,
                                                       std::string_view field, std::string name) {
  const auto& document = editor_.session_.document;
  const auto* current = fx_graph_of(document, definition, graph);
  if (!current) return failure("The FX Graph no longer exists");
  const auto* member = graph_node(*current, node);
  if (!member || !fx_graph_member_node(member->kind)) return failure("Only FX and Merge nodes have parameters to expose");
  if (!fx_graph_parameter_field(field)) return failure("That FX has no parameter with this name");
  const auto property = effect_animation_property(node, field);
  const auto binding = bind_authored_property(property);
  const auto value = binding ? bound_value(binding, document, definition) : std::nullopt;
  if (!value) return failure("That FX has no parameter with this name");
  GraphSocketDefinition socket;
  socket.name = name.empty() ? field_name(field) : std::move(name);
  if (std::holds_alternative<double>(*value)) {
    socket.type = GraphSocketType::number;
    socket.minimum = std::max(binding.property->minimum, -100000.0);
    socket.maximum = std::min(binding.property->maximum, 100000.0);
  } else if (std::holds_alternative<std::int64_t>(*value)) {
    socket.type = GraphSocketType::integer;
    socket.minimum = std::max(binding.property->minimum, -100000.0);
    socket.maximum = std::min(binding.property->maximum, 100000.0);
  } else if (std::holds_alternative<bool>(*value)) {
    socket.type = GraphSocketType::boolean;
  } else if (std::holds_alternative<Color>(*value)) {
    socket.type = GraphSocketType::color;
  } else {
    // A Mode parameter becomes a control choosing among the FX's mode tokens.
    std::span<const std::string> choices;
    if (const auto* effects = document.effects.effect_entries(definition))
      if (const auto entry = std::ranges::find(*effects, node, &EffectEntry::id); entry != effects->end())
        choices = effect_parameter_choices(entry->type, field);
    if (choices.empty()) return failure("Only number, whole number, on/off, color and Mode parameters can be exposed");
    socket.type = GraphSocketType::enumeration;
    for (const auto& choice : choices) socket.choices += (socket.choices.empty() ? "" : "|") + choice;
  }
  socket.initial = *value;
  auto replacement = *current;
  const auto control = add_fx_graph_control(replacement, socket);
  if (control.empty()) return failure("The parameter's value cannot be a control");
  const auto* input = fx_graph_input_node(replacement);
  if (const auto refusal = connect_fx_graph_parameter(replacement, node, field, input->id, control.text()); !refusal.empty())
    return failure(refusal);
  return set_fx_graph(definition, graph, std::move(replacement));
}

ActionResult EffectCommands::expose_fx_graph_value_input(const Uuid& definition, const Uuid& graph, const Uuid& node,
                                                         std::size_t port, std::string name) {
  const auto& document = editor_.session_.document;
  const auto* current = fx_graph_of(document, definition, graph);
  if (!current) return failure("The FX Graph no longer exists");
  const auto* target = graph_node(*current, node);
  if (!target || !fx_graph_value_node(target->kind)) return failure("Only value nodes have inputs to expose here");
  if (port >= graph_input_count(*target) || !graph_input_active(target->kind, port))
    return failure("That value node has no such input");
  // The control takes the input's type, name, range and current value, like a group input.
  auto socket = graph_input_socket(document, definition, *target, port);
  if (socket.name == "Input " + std::to_string(port + 1))
    if (const auto label = graph_input_label(target->kind, port); !label.empty()) socket.name = std::string(label);
  if (!name.empty()) socket.name = std::move(name);
  auto replacement = *current;
  const auto control = add_fx_graph_control(replacement, socket);
  if (control.empty()) return failure("This input's value cannot be a control");
  const auto* input = fx_graph_input_node(replacement);
  if (const auto refusal = connect_fx_graph_value(replacement, node, port, input->id, control.text()); !refusal.empty())
    return failure(refusal);
  return set_fx_graph(definition, graph, std::move(replacement));
}

ActionResult EffectCommands::set_fx_graph(const Uuid& definition, const Uuid& graph, NodeGraphTag replacement,
                                          bool presentation_only) {
  if (!fx_graph_of(editor_.session_.document, definition, graph)) return failure("The FX Graph no longer exists");
  auto candidate = editor_.session_.document;
  if (!candidate.effects.set_fx_graph(definition, graph, std::move(replacement)))
    return failure("FX Graph edit rejected: image inputs take image outputs only, without loops, and every FX node "
                   "keeps its filter");
  if (candidate == editor_.session_.document) return success();
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  if (!editor_.session_.transaction)
    editor_.push_history(presentation_only ? "Arrange FX Graph" : "Edit FX Graph", before);
  return success();
}

}  // namespace vecto::core
