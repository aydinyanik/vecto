#include "vecto/core/node_graph_primitives.hpp"
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/property_definitions.hpp"
#include <algorithm>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
struct Source {
  Document document{Document::make_new()};
  Uuid owner;
  NativeGraphNodeType type;
};
const std::vector<Source>& sources() {
  static const auto value = [] {
    std::vector<Source> result;
    const auto append = [&](std::string_view id, std::string_view label, PrimitiveKind kind) {
      Source source;
      const HierarchyTarget target{source.document.artboards().front().id};
      source.owner = source.document.create_primitive(kind, target);
      source.type.id = id; source.type.label = label;
      for (const auto& property : property_definitions()) {
        if (!property.id.starts_with("primitive.")) continue;
        const auto* primitive = source.document.find_primitive(source.owner);
        if (primitive && !primitive_has_property(*primitive, property.id)) continue;
        if (const auto initial = animation_base_value(source.document, source.owner, property.id))
          source.type.properties.push_back({std::string(property.id), std::string(primitive ? primitive_property_label(*primitive, property.id, property.label) : property.label), *initial,
              property.choices, property.minimum, property.maximum, property.step});
      }
      result.push_back(std::move(source));
    };
    // A Background's or Material's size is its artboard's; a graph node has no artboard to follow.
    for (const auto& type : kPrimitiveTypes)
      if (!artboard_frame_primitive(type.kind)) append(type.id, type.label, type.kind);
    return result;
  }();
  return value;
}
const Source* source_for(std::string_view id) {
  const auto& all = sources();
  const auto at = std::ranges::find_if(all, [&](const auto& source) { return source.type.id == id; });
  return at == all.end() ? nullptr : &*at;
}
bool apply_values(Document& document, const Source& source, const std::vector<AnimationValue>& values) {
  if (values.size() != source.type.properties.size()) return false;
  // Native modes/linking govern how subsequent numeric settings are sampled.
  for (bool discrete : {true, false}) for (std::size_t i = 0; i < values.size(); ++i) {
    const auto& field = source.type.properties[i];
    if (primitive_discrete_property(field.id) != discrete) continue;
    if (field.initial.index() != values[i].index() || !finite_animation_value(values[i])) return false;
    // Unchanged defaults must not overwrite linked/derived companion settings.
    if (values[i] != field.initial && !apply_graph_property_sample(document, {{}, source.owner, field.id, values[i]})) return false;
  }
  return true;
}
}
std::span<const NativeGraphNodeType> graph_primitive_types() {
  static const auto types = [] {
    std::vector<NativeGraphNodeType> result;
    for (const auto& source : sources()) result.push_back(source.type);
    return result;
  }();
  return types;
}
const NativeGraphNodeType* graph_primitive_type(std::string_view id) {
  const auto types = graph_primitive_types();
  const auto at = std::ranges::find(types, id, &NativeGraphNodeType::id);
  return at == types.end() ? nullptr : &*at;
}
bool configure_graph_primitive(PropertyGraphNode& node, std::string_view id) {
  const auto* type = graph_primitive_type(id);
  if (!type) return false;
  node.kind = PropertyGraphNodeKind::primitive; node.native_type = id;
  node.native_values.clear(); node.input_properties.clear();
  for (const auto& property : type->properties) {
    node.input_properties.push_back(property.id); node.native_values.push_back(property.initial);
  }
  node.inputs.assign(std::max(std::size_t{5}, type->properties.size()), {});
  node.input_outputs.clear();
  return true;
}
bool valid_graph_primitive(const PropertyGraphNode& node) {
  const auto* source = source_for(node.native_type);
  const auto settings = source ? source->type.properties.size() : 0;
  if (!source || node.input_properties.size() < settings) return false;
  for (std::size_t i = 0; i < settings; ++i)
    if (node.input_properties[i] != source->type.properties[i].id) return false;
  auto document = source->document;
  if (!apply_values(document, *source, node.native_values)) return false;
  // Field sockets follow the settings, one per Field-aware setting (MAT-012b).
  const auto* primitive = document.find_primitive(source->owner);
  const auto targets = primitive ? primitive_field_targets(*primitive) : std::vector<PrimitiveFieldTarget>{};
  for (std::size_t i = settings; i < node.input_properties.size(); ++i) {
    const auto field = graph_field_socket_parameter(node.input_properties[i]);
    if (field.empty() || std::ranges::none_of(targets, [&](const auto& target) { return target.property == field; }) ||
        std::ranges::count(node.input_properties, node.input_properties[i]) != 1)
      return false;
  }
  return true;
}
std::optional<PrimitiveIntent> graph_primitive_intent(const PropertyGraphNode& node) {
  const auto* source = source_for(node.native_type);
  if (!source || node.kind != PropertyGraphNodeKind::primitive) return std::nullopt;
  auto document = source->document;
  if (!apply_values(document, *source, node.native_values)) return std::nullopt;
  const auto* primitive = document.find_primitive(source->owner);
  return primitive ? std::optional{*primitive} : std::nullopt;
}
std::vector<PrimitiveFieldTarget> graph_primitive_field_targets(const PropertyGraphNode& node) {
  const auto* source = source_for(node.native_type);
  const auto primitive = graph_primitive_intent(node);
  if (!source || !primitive) return {};
  auto targets = primitive_field_targets(*primitive);
  // Only targets the node has as settings.
  std::erase_if(targets, [&](const PrimitiveFieldTarget& target) {
    return std::ranges::none_of(source->type.properties, [&](const auto& property) { return property.id == target.property; });
  });
  return targets;
}
std::vector<bool> graph_primitive_visible_properties(const PropertyGraphNode& node) {
  const auto* source = source_for(node.native_type);
  if (!source) return {};
  auto document = source->document;
  if (!apply_values(document, *source, node.native_values)) return {};
  const auto* primitive = document.find_primitive(source->owner);
  std::vector<bool> result;
  for (const auto& property : source->type.properties)
    result.push_back(!primitive || primitive_property_visible(*primitive, property.id));
  return result;
}
bool valid_graph_primitive_value(const PropertyGraphNode& node, std::string_view field, const AnimationValue& value) {
  const auto* source = source_for(node.native_type);
  if (!source) return false;
  const auto port = graph_property_port(node, field);
  if (port >= node.native_values.size()) return false;
  auto values = node.native_values; values[port] = value;
  auto document = source->document;
  return apply_values(document, *source, values);
}
Uuid graph_primitive_object(std::string_view type) {
  const auto* source = source_for(type);
  return source ? source->owner : Uuid{};
}
std::optional<Document> configured_graph_primitive(const PropertyGraphNode& node,
    const std::vector<AnimationValue>& settings) {
  const auto* source = source_for(node.native_type);
  if (!source) return std::nullopt;
  auto document = source->document;
  if (!apply_values(document, *source, settings)) return std::nullopt;
  return document;
}
}
