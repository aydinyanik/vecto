#include "node_graph_node_addresses.hpp"
#include "node_graph_fx_rows.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/graph_profiles.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/node_graph_native.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"
#include <algorithm>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {

namespace {
// An FX node's setting row (MAT-010b): the FX property effect.<node>.<field> of node `id` and of
// every other selected FX node of the same kind, owned like the FX's tracks (the object whose
// graph holds it, or the FX Graph's Style definition).
std::vector<core::AnimationPropertyAddress> fx_row_addresses(core::EditorServices& editor, const core::NodeGraphRef& current,
                                                             const GraphNodeSelected& selected, const core::Uuid& id,
                                                             std::string_view field) {
  std::vector<core::AnimationPropertyAddress> result;
  const auto& document = editor.session.document();
  const auto* graph = core::node_graph(editor.session.displayed_document(), current);
  if (!graph) return result;
  const auto owner = core::graph_authored_ref(document, current).owner;
  const auto member = [&](const core::Uuid& node) -> const core::EffectEntry* {
    const auto* effects = core::effect_list_of(document, owner, node);
    if (!effects) return nullptr;
    const auto found = std::ranges::find(*effects, node, &core::EffectEntry::id);
    return found == effects->end() ? nullptr : &*found;
  };
  const auto* source = member(id);
  if (!source) return result;
  const bool multi = selected(id);
  for (const auto& node : graph->nodes) {
    if (node.id != id && !(multi && selected(node.id))) continue;
    const auto* effect = member(node.id);
    if (!effect || effect->type != source->type) continue;
    result.push_back({owner, core::effect_animation_property(node.id, field)});
  }
  return result;
}
}  // namespace

std::vector<core::AnimationPropertyAddress> graph_node_card_addresses(core::EditorServices& editor_, const core::NodeGraphRef& current, const GraphNodeSelected& selected, const core::Uuid& id, std::string_view field) {
  if (const auto fx = node_graph_fx_field(field); !fx.empty()) return fx_row_addresses(editor_, current, selected, id, fx);
  const auto* graph = core::node_graph(editor_.session.displayed_document(), current);
  if (const auto* node = graph ? core::graph_node_settings(*graph, id) : nullptr; node && (node->kind == core::PropertyGraphNodeKind::curve_map || core::graph_is_vector_math(node->kind))) return graph_node_parameter_addresses(editor_, current, selected, id, field);
  if (field == "number" || field == "integer") return graph_node_value_addresses(editor_, current, selected, id, 0);
  if (field.size() == 7 && field.starts_with("input.") && field.back() >= '0' && field.back() <= '9')
    return graph_node_value_addresses(editor_, current, selected, id, std::size_t(field.back() - '0'));
  return graph_node_parameter_addresses(editor_, current, selected, id, field);
}
std::vector<core::AnimationPropertyAddress> graph_node_value_addresses(core::EditorServices& editor_, const core::NodeGraphRef& current, const GraphNodeSelected& selected, const core::Uuid& id, std::size_t port) {
  std::vector<core::AnimationPropertyAddress> result;
  const auto* graph = core::node_graph(editor_.session.displayed_document(), current);
  const auto* source = graph ? core::graph_node_settings(*graph, id) : nullptr;
  if (!source) return result;
  const bool multi = selected(id);
  for (const auto& node : graph->nodes) if (node.id == id || (multi && selected(node.id))) {
    const auto* settings = core::graph_node_settings(*graph, node.id); if (!settings) continue;
    std::string property;
    if (source->kind == core::PropertyGraphNodeKind::number && settings->kind == source->kind)
      property = core::graph_number_property(graph->id, settings->id);
    else if (source->kind == core::PropertyGraphNodeKind::integer && settings->kind == source->kind)
      property = core::graph_parameter_property(graph->id, settings->id, "integer");
    else if (core::graph_number_input(source->kind, port) && core::graph_number_input(settings->kind, port) &&
        port < core::graph_node_type(settings->kind)->input_count && !core::graph_input(node, port))
      property = core::graph_input_property(graph->id, settings->id, port);
    const core::AnimationPropertyAddress address{core::graph_authored_ref(editor_.session.document(), current).owner, property};
    if (!property.empty() && std::ranges::find(result, address) == result.end()) result.push_back(address);
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> graph_node_parameter_addresses(core::EditorServices& editor_, const core::NodeGraphRef& current, const GraphNodeSelected& selected, const core::Uuid& id, std::string_view field) {
  std::vector<core::AnimationPropertyAddress> result;
  const auto* graph = core::node_graph(editor_.session.displayed_document(), current);
  const auto* source = graph ? core::graph_node_settings(*graph, id) : nullptr;
  if (!source) return result;
  const auto owner = core::graph_authored_ref(editor_.session.document(), current).owner;
  for (const auto& node : graph->nodes) if (node.id == id || (selected(id) && selected(node.id))) {
    const auto* settings = core::graph_node_settings(*graph, node.id); if (!settings) continue;
    if (field == "mode" && core::graph_node_family(settings->kind) != core::graph_node_family(source->kind)) continue;
    if (field.starts_with("vector.")) {
      const auto port = static_cast<std::size_t>(field[7] - '0');
      if (!core::graph_vector_input(settings->kind, port) || core::graph_input(node, port)) continue;
    }
    if (core::graph_is_native(settings->kind) &&
        core::graph_input(node, core::graph_property_port(node, field))) continue;
    if (field.starts_with("socket.")) {
      const auto sockets = core::graph_group_sockets(editor_.session.document(), *settings, false);
      const auto at = std::ranges::find_if(sockets, [&](const auto& spec) { return field == "socket." + spec.id.text() || field.starts_with("socket." + spec.id.text() + "."); });
      if (at == sockets.end() || core::graph_input(node, at - sockets.begin())) continue;
    }
    if (field.starts_with("boolean.") && !core::graph_is_native(settings->kind) && settings->kind != core::PropertyGraphNodeKind::boolean) {
      const auto port = static_cast<std::size_t>(field.back() - '0');
      if (!core::graph_boolean_input(settings->kind, port) || core::graph_input(node, port)) continue;
    }
    if (field.starts_with("noise.") && settings->kind == core::PropertyGraphNodeKind::noise &&
        core::graph_input(node, core::graph_noise_input_port(field.substr(6)))) continue;
    // A Material Noise's 3D Mapping rows edit only an unwired Offset, Rotation or Scale.
    if (const auto port = core::graph_noise_transform_port(field); port < core::kGraphNoiseInputCount &&
        (settings->kind != core::PropertyGraphNodeKind::noise || core::graph_input(node, port))) continue;
    // Curve Map rows edit only unconnected inputs.
    if (field.starts_with("input.") && settings->kind == core::PropertyGraphNodeKind::curve_map &&
        core::graph_input(node, static_cast<std::size_t>(field.back() - '0'))) continue;
    if (field.starts_with("string.") && settings->kind != core::PropertyGraphNodeKind::string) {
      const auto port = static_cast<std::size_t>(field.back() - '0');
      if (!core::graph_string_input(settings->kind, port) || core::graph_input(node, port)) continue;
    }
    const auto property = core::graph_parameter_property(graph->id, settings->id, field);
    const core::AnimationPropertyAddress address{owner, property};
    if (field.starts_with("profile.") && (settings->kind == core::PropertyGraphNodeKind::trim_curve || settings->kind == core::PropertyGraphNodeKind::blend_geometry || settings->kind == core::PropertyGraphNodeKind::field || settings->kind == core::PropertyGraphNodeKind::curve_map)) {
      const auto name = core::graph_parameter_property(graph->id, settings->id, field.substr(8));
      if (core::graph_profile(editor_.session.document(), owner, name) && std::ranges::find(result, address) == result.end()) result.push_back(address);
      continue;
    }
    if (core::animation_base_value(editor_.session.document(), owner, property) && std::ranges::find(result, address) == result.end()) result.push_back(address);
  }
  return result;
}

std::vector<core::Uuid> graph_edit_targets(core::EditorServices& editor, const std::vector<core::AnimationPropertyAddress>& addresses) {
  std::vector<core::Uuid> owners;
  for (const auto& address : addresses)
    if (std::ranges::find(owners, address.owner) == owners.end()) owners.push_back(address.owner);
  if (owners.empty()) return editor.session.selection().ordered;
  return owners;
}

}  // namespace vecto::ui::windows
