#include "node_graph_fx_source_rows.hpp"

#include "node_graph_fx_row_table.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/fx_branch_source.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_image_outputs.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <string>

namespace vecto::ui::windows {
namespace {
// The source row entry of `row` ("fx:<field>"); null for other rows.
const NodeGraphFxSetting* source_setting(std::string_view row) {
  const auto field = node_graph_fx_field(row);
  if (field.empty()) return nullptr;
  const auto settings = node_graph_fx_settings();
  const auto found = std::ranges::find_if(settings, [&](const NodeGraphFxSetting& setting) {
    return setting.source && setting.field == field;
  });
  return found == settings.end() ? nullptr : &*found;
}

// An object's name, or an FX branch output's ("Style › Blur"); empty when `id` names neither.
std::string source_name(const core::Document& document, const core::Uuid& id) {
  if (const auto* branch = document.find_fx_branch_source(id)) return core::fx_branch_source_name(document, *branch);
  return std::string(document.name_of(id));
}

// The lower graph output an Object Image node reads instead of its Source; empty for others.
std::string graph_output(const core::Document& document, const core::Uuid& owner, const core::EffectEntry& member) {
  if (member.type != core::EffectType::object_image) return {};
  const auto* graph = core::graph_effect_tag(document, owner, member.id);
  const auto* node = graph ? core::graph_node(*graph, member.id) : nullptr;
  return node ? std::string(core::graph_lower_output_name(*node)) : std::string{};
}
}  // namespace

NodeGraphFxRow node_graph_fx_source_row(const core::Document& document, const core::Uuid& owner,
                                        const core::EffectEntry& member, const NodeGraphFxSetting& setting) {
  NodeGraphFxRow row;
  row.section = std::string(setting.section);
  row.spec.id = std::string(kNodeGraphFxRowPrefix) + std::string(setting.field);
  row.spec.label = std::string(setting.label);
  row.spec.initial = std::string{};
  row.source = true;
  const auto property = core::effect_animation_property(member.id, setting.field);
  if (const auto* value = core::effect_source_reference_target_in(document, owner, property); value && *value) {
    row.source_value = **value;
    row.source_name = source_name(document, **value);
  }
  // The line under the picker names what the FX reads: the picked source, or its fallback.
  std::string resolved;
  if (const auto output = graph_output(document, owner, member); !output.empty()) resolved = "Graph Output " + output;
  else if (row.source_value) resolved = row.source_name.empty() ? "Missing source" : row.source_name;
  else resolved = std::string(setting.fallback);
  row.source_resolved = std::string(setting.label) + ": " + resolved;
  return row;
}

const NodeGraphFxRow* node_graph_fx_source_of(const std::vector<NodeGraphFxRow>& rows, std::string_view row) {
  const auto found = std::ranges::find(rows, row, [](const NodeGraphFxRow& item) -> std::string_view { return item.spec.id; });
  return found != rows.end() && found->source ? &*found : nullptr;
}

core::ActionResult node_graph_fx_set_source(core::EditorServices& editor,
                                            const std::vector<core::AnimationPropertyAddress>& addresses,
                                            std::string_view row, const std::optional<core::Uuid>& value) {
  const auto* setting = source_setting(row);
  if (!setting) return {false, "This row is not an FX source"};
  std::vector<core::EffectSelection> effects;
  for (const auto& address : addresses) {
    std::string_view property = address.property;
    if (const auto* effect = core::effect_animation_target(editor.session.document(), address.owner, property);
        effect && effect->type == setting->type)
      effects.push_back({address.owner, effect->id});
  }
  if (effects.empty()) return {false, "The FX node is no longer in this graph"};
  core::EffectProperties patch;
  (patch.*(setting->source)).emplace(value);
  return editor.effects.set_effect_properties(effects, patch, "Set " + std::string(setting->label));
}
}  // namespace vecto::ui::windows
