#include "../document/node_graph_list_settings.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/graph_effector.hpp"
#include "vecto/core/node_graph_effectors.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;
std::vector<AnimationValue> settings(std::span<const GraphValue> inputs) {
  std::vector<AnimationValue> values;
  for (const auto& input : inputs) std::visit([&](const auto& value) {
    if constexpr (std::is_constructible_v<AnimationValue, decltype(value)>) values.emplace_back(value);
  }, input);
  return values;
}
Uuid owner_board(const Document& document, const Uuid& owner) {
  const auto* board = document.owning_artboard(owner);
  return board ? board->id : document.artboard().id;
}
std::optional<Uuid> reference(const AnimationValue& value) {
  const auto* text = std::get_if<std::string>(&value);
  if (!text || text->empty()) return {};
  return Uuid{*text};
}
}

GraphFieldPtr evaluate_graph_field_list(std::shared_ptr<Document>& workspace, const Document& document,
    const Uuid& owner, const PropertyGraphNode& node, std::span<const GraphValue> inputs, std::string& error) {
  const auto values = settings(inputs);
  const auto items = graph_list_items(node);
  if (node.kind != K::field_list || values.size() != node.native_values.size()) {
    error = "Field List requires its item settings."; return {};
  }
  auto& doc = graph_construction_workspace(workspace, document);
  GraphField result{workspace, {}, node.id};
  std::size_t offset = 0;
  for (const auto& item : items) {
    const auto& type = *graph_list_item_type(node.kind, item.type);
    const auto slice = std::span(values).subspan(offset, type.properties.size());
    offset += type.properties.size();
    const auto field_settings = graph_field_item_settings(type, slice);
    const auto target = doc.create_field(FieldKind::linear, {owner_board(document, owner), owner});
    if (target.empty() || field_settings.empty() ||
        !apply_graph_field_values(doc, target, *graph_field_type(item.type), field_settings, true)) {
      error = "Field List item setting or resource reference is invalid."; return {};
    }
    result.layers.push_back(graph_field_item_layer(target, slice));
  }
  if (!valid_field_layers(result.layers)) { error = "Field List layers are invalid."; return {}; }
  return std::make_shared<const GraphField>(std::move(result));
}

GraphEffectorPtr evaluate_graph_effector_list(std::shared_ptr<Document>& workspace, const Document& document,
    const Uuid& owner, const PropertyGraphNode& node, std::span<const GraphValue> inputs, std::string& error) {
  const auto items = graph_list_items(node);
  const auto count = graph_native_input_count(node);
  if (node.kind != K::effector_list || count != items.size() || inputs.size() < count) {
    error = "Effector List requires a Field input per item."; return {};
  }
  const auto values = settings(inputs.subspan(count));
  if (values.size() != node.native_values.size()) { error = "Effector List requires its item settings."; return {}; }
  auto& doc = graph_construction_workspace(workspace, document);
  GraphEffector result{workspace, {}, node.id};
  std::size_t offset = 0;
  for (std::size_t i = 0; i < items.size(); ++i) {
    const auto& type = *graph_list_item_type(node.kind, items[i].type);
    const auto slice = std::span(values).subspan(offset, type.properties.size());
    offset += type.properties.size();
    const auto configured = configured_graph_effector(items[i].type, slice);
    if (!configured) { error = "Effector List item setting is invalid."; return {}; }
    auto effector = *configured->document.find_effector(configured->owner);
    const auto target = doc.create_effector(effector.kind, {owner_board(document, owner), owner});
    const auto* created = doc.find_effector(target);
    if (!created) { error = "Effector List cannot establish its graph-owner coordinate space."; return {}; }
    effector.id = target; effector.parent = created->parent; effector.children.clear();
    effector.node_graphs.clear(); effector.fields.clear();
    for (std::size_t s = 0; s < type.properties.size(); ++s) {
      const auto& id = type.properties[s].id;
      if (id != kEffectorTarget && id != kEffectorSpline) continue;
      const auto object = reference(slice[s]);
      if (object && !valid_procedural_reference(document, owner, procedural_reference_rule(id), slice[s])) {
        error = id == kEffectorSpline ? "Spline Effector requires a path." : "Target Effector target is missing.";
        return {};
      }
      (id == kEffectorSpline ? effector.spline_path_id : effector.target_node_id) = object;
    }
    if (const auto* field = std::get_if<GraphFieldPtr>(&inputs[i]); field && *field) {
      if ((*field)->document != workspace) { error = "Effector List Field must come from this graph."; return {}; }
      if (!(*field)->layers.empty()) effector.fields = (*field)->layers;
      else effector.fields.push_back(FieldAssignment{(*field)->target, FieldBlendMode::multiply, 1.0});
    }
    if (!doc.replace_effector(target, std::move(effector))) {
      error = "Effector List item cannot be constructed."; return {};
    }
    EffectorAssignment assignment;
    assignment.effector_id = target;
    result.effectors.push_back(std::move(assignment));
  }
  return std::make_shared<const GraphEffector>(std::move(result));
}

}  // namespace vecto::core
