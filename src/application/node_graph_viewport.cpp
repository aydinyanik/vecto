#include "vecto/core/editor_core.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/graph_field.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
void NodeGraphCommands::set_graph_viewport_node(std::optional<GraphNodeRef> ref, std::vector<Uuid> selected) {
  auto& preview = editor_.evaluation_.graph_viewport_preview;
  if (!ref) { preview.reset(); return; }
  if (preview && preview->node == *ref) { preview->selected = std::move(selected); return; }
  preview.emplace(); preview->node = std::move(*ref); preview->selected = std::move(selected);
  refresh_graph_viewport_preview();
}
void NodeGraphCommands::refresh_graph_viewport_preview() {
  if (!editor_.evaluation_.graph_viewport_preview) return;
  auto& preview = *editor_.evaluation_.graph_viewport_preview;
  const auto* graph = node_graph(editor_.session_.document, preview.node.graph);
  if (!graph || !graph->enabled || !graph_node(*graph, preview.node.node)) { editor_.evaluation_.graph_viewport_preview.reset(); return; }
  auto sampled = editor_.session_.document;
  apply_animation_samples(sampled, sample_animation_frame(editor_.session_.document, editor_.timeline_.current_frame, true), editor_.session_.document.mutation_revision(), {});
  const auto result = evaluate_node_graphs(sampled, editor_.timeline_.current_frame, &editor_.session_.document, &preview.cache,
      std::span{&preview.node, 1}, {}, {}, editor_.evaluation_.image_resolver(), editor_.evaluation_.sound_audio_resolver());
  preview.value.reset(); preview.input.reset(); preview.generation = ++editor_.evaluation_.graph_viewport_generation;
  // The node's first input, whose geometry a Transform node's pivot reads.
  const auto* node = graph_node(*graph, preview.node.node);
  Uuid source;
  if (!node->inputs.empty() && node->inputs.front()) source = *node->inputs.front();
  const auto source_socket = !node->input_outputs.empty() ? node->input_outputs.front() : std::string{};
  for (const auto& entry : result.order) {
    if (entry.graph != preview.node.graph) continue;
    if (entry.node == preview.node.node && entry.socket == preview.node.socket) preview.value = entry.value;
    if (!source.text().empty() && entry.node == source && entry.socket == source_socket) preview.input = entry.value;
  }
}
GraphFieldPtr NodeGraphCommands::graph_viewport_field() const noexcept {
  if (editor_.evaluation_.graph_viewport_preview && editor_.evaluation_.graph_viewport_preview->value)
    if (const auto* field = std::get_if<GraphFieldPtr>(&*editor_.evaluation_.graph_viewport_preview->value)) return *field;
  return {};
}
bool NodeGraphCommands::graph_viewport_property_editable(std::string_view property) const {
  const auto address = graph_viewport_property_address(property);
  return address && animation_component_editable(editor_.session_.document, *address);
}
std::optional<AnimationPropertyAddress> NodeGraphCommands::graph_viewport_property_address(std::string_view property) const {
  if (!editor_.evaluation_.graph_viewport_preview) return {};
  const auto& ref = editor_.evaluation_.graph_viewport_preview->node;
  const auto* graph = node_graph(editor_.session_.document, ref.graph);
  const auto* node = graph ? graph_node(*graph, ref.node) : nullptr;
  if (!node) return {};
  if (node->kind == PropertyGraphNodeKind::field) {
    const auto* settings = graph_node_settings(*graph, ref.node);
    if (!settings || graph_input(*node, graph_property_port(*settings, property))) return {};
    const auto authored = graph_authored_ref(editor_.session_.document, ref.graph);
    return AnimationPropertyAddress{authored.owner, graph_parameter_property(authored.tag, settings->id, property)};
  }
  const auto field = graph_viewport_field();
  if (node->kind == PropertyGraphNodeKind::read_animated && field)
    return AnimationPropertyAddress{field->target, std::string(property)};
  return {};
}
ActionResult NodeGraphCommands::stream_graph_viewport_properties(const std::vector<PropertyEdit>& edits) {
  if (!editor_.session_.transaction || !editor_.evaluation_.graph_viewport_preview) return {false, "Select a graph Field and start its handle gesture"};
  const auto ref = editor_.evaluation_.graph_viewport_preview->node;
  const auto* graph = node_graph(editor_.session_.document, ref.graph);
  const auto* node = graph ? graph_node(*graph, ref.node) : nullptr;
  if (!node) return {false, "Graph Field is unavailable"};
  for (const auto& edit : edits) if (!graph_viewport_property_editable(edit.id))
    return {false, "Field handle parameter is connected or locked"};
  if (node->kind != PropertyGraphNodeKind::field) {
    const auto field = graph_viewport_field();
    return field ? editor_.apply_edits(edits, {field->target}) : ActionResult{false, "Field reference is unavailable"};
  }
  const auto* settings = graph_node_settings(*graph, ref.node);
  const auto settings_id = settings->id;
  const auto authored = graph_authored_ref(editor_.session_.document, ref.graph);
  for (const auto& edit : edits) {
    const auto address = AnimationPropertyAddress{authored.owner, graph_parameter_property(authored.tag, settings_id, edit.id)};
    const auto* value = std::get_if<double>(&edit.value);
    if (!value || !valid_graph_parameter(editor_.session_.document, address, *value)) return {false, "Invalid graph Field handle value"};
  }
  for (const auto& edit : edits) {
    const auto value = std::get<double>(edit.value);
    const auto result = edit_graph_values({{authored.owner, graph_parameter_property(authored.tag, settings_id, edit.id)}}, value);
    if (!result.ok) return result;
  }
  return {true, {}};
}

const GraphEvaluation& NodeGraphCommands::graph_evaluation() const noexcept { return editor_.evaluation_.frame().graph_evaluation; }

const std::optional<GraphViewportPreview>& NodeGraphCommands::graph_viewport_preview() const noexcept { return editor_.evaluation_.graph_viewport_preview; }

} // namespace vecto::core
