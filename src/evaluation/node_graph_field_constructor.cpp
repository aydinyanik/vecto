#include "vecto/core/node_graph_fields.hpp"
#include "vecto/core/document_intents.hpp"

namespace vecto::core {

Document& graph_construction_workspace(std::shared_ptr<Document>& workspace, const Document& document) {
  // One private workspace per evaluation; published values retain it read-only.
  // Native samplers finish before another constructor can append an object.
  if (!workspace) {
    workspace = std::make_shared<Document>(document);
    // Authoring locks never prevent construction in a disposable evaluation.
    auto ids = graph_objects(document);
    for (const auto& board : document.artboards()) ids.push_back(board.id);
    (void)workspace->set_locks(ids, {});
  }
  return *workspace;
}

GraphFieldPtr evaluate_graph_field(std::shared_ptr<Document>& workspace, const Document& document, const Uuid& owner, const PropertyGraphNode& node,
    std::span<const GraphValue> inputs, std::string& error) {
  const auto* type = graph_field_type(node.native_type);
  if (!type || inputs.size() != type->properties.size() + 1 || !std::holds_alternative<GraphFieldPtr>(inputs[0])) {
    error = "Field constructor requires Field data and native parameter inputs."; return {};
  }
  std::vector<AnimationValue> values;
  for (std::size_t i = 1; i < inputs.size(); ++i) std::visit([&](const auto& value) {
    if constexpr (std::is_constructible_v<AnimationValue, decltype(value)>) values.emplace_back(value);
  }, inputs[i]);
  (void)graph_construction_workspace(workspace, document);
  const auto& doc = workspace;
  const auto* board = document.owning_artboard(owner);
  const auto target = doc->create_field(FieldKind::linear, {board ? board->id : document.artboard().id, owner});
  if (target.empty()) { error = "Field constructor cannot establish its graph-owner coordinate space."; return {}; }
  if (const auto& base = std::get<GraphFieldPtr>(inputs[0]); base && base->document) {
    if (const auto* field = base->document->find_field(base->target)) {
      auto copied = *field; copied.id = target; copied.parent = owner; copied.node_graphs.clear(); copied.children.clear();
      for (std::size_t i = 0; i < type->properties.size() && i < values.size(); ++i) {
        const auto& property = type->properties[i].id;
        if ((property == kFieldImageReference || property == kFieldPathReference || property == kFieldPointReference) &&
            std::get_if<std::string>(&values[i]) && std::get<std::string>(values[i]).empty()) {
          const auto& source = property == kFieldImageReference ? field->image_reference : property == kFieldPointReference ? field->point_reference : field->path_reference;
          if (source) values[i] = source->text();
        }
      }
      if (!doc->replace_field(target, std::move(copied))) { error = "Field data cannot be inherited."; return {}; }
    }
  }
  if (!apply_graph_field_values(*doc, target, *type, values, true)) { error = "Field parameter or resource reference is invalid."; return {}; }
  auto field = *doc->find_field(target);
  field.remap = node.field_profiles[0]; field.path_along_remap = node.field_profiles[1];
  field.sound_envelope = node.field_profiles[2]; field.sound_response = node.field_profiles[3];
  field.noise.remap = node.field_profiles[4];
  if (!doc->replace_field(target, std::move(field))) { error = "Field profiles are invalid."; return {}; }
  return std::make_shared<const GraphField>(GraphField{std::move(doc), target, node.id});
}

}  // namespace vecto::core
