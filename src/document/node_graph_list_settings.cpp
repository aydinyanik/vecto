#include "node_graph_list_settings.hpp"
#include "vecto/core/node_graph_effectors.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include <algorithm>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;
template<class Enum, class Name> std::string enum_choices(Name name, int count) {
  std::string result;
  for (int i = 0; i < count; ++i) { if (i) result += '|'; result += name(static_cast<Enum>(i)); }
  return result;
}
std::string_view clone_space_name(FieldCloneSpace value) {
  constexpr std::array<std::string_view, 3> names{"document", "nearest_clone", "final_clone"};
  return names[std::size_t(value)];
}
std::string_view point_sampling_name(FieldPointSampling value) {
  constexpr std::array<std::string_view, 4> names{"automatic", "whole_object", "per_point", "per_object"};
  return names[std::size_t(value)];
}
template<class Enum, class Name> std::optional<Enum> parse_choice(Name name, int count, std::string_view value) {
  for (int i = 0; i < count; ++i) if (name(static_cast<Enum>(i)) == value) return static_cast<Enum>(i);
  return {};
}
constexpr int blend_mode_count() { return static_cast<int>(FieldBlendMode::power) + 1; }
std::vector<NativeGraphProperty> layer_settings() {
  const FieldAssignment layer{};
  return {
      {std::string(kGraphLayerEnabled), "Enabled", true},
      // Document::assign_field's default, as when a Field is dropped on an Effector.
      {std::string(kGraphLayerBlend), "Blend", std::string(field_blend_mode_name(FieldBlendMode::multiply)),
          enum_choices<FieldBlendMode>(field_blend_mode_name, blend_mode_count())},
      {std::string(kGraphLayerStrength), "Strength", layer.strength, {}, 0.0, 1.0, 0.01},
      {std::string(kGraphLayerCloneSpace), "Space", std::string(clone_space_name(layer.clone_space)),
          enum_choices<FieldCloneSpace>(clone_space_name, 3)},
      {std::string(kGraphLayerPoints), "Points", std::string(point_sampling_name(layer.point_sampling)),
          enum_choices<FieldPointSampling>(point_sampling_name, 4)},
  };
}
const std::vector<NativeGraphNodeType>& field_item_types() {
  static const auto types = [] {
    std::vector<NativeGraphNodeType> result;
    for (const auto& field : graph_field_types()) {
      NativeGraphNodeType item{field.id, field.label, layer_settings()};
      for (const auto& spec : field.properties) if (spec.id != kFieldKind) item.properties.push_back(spec);
      result.push_back(std::move(item));
    }
    return result;
  }();
  return types;
}
// A Field node with the item's Field settings, for the Field node's own validation.
std::optional<PropertyGraphNode> field_node(const NativeGraphNodeType& item, std::span<const AnimationValue> values) {
  PropertyGraphNode node;
  if (values.size() != item.properties.size() || !configure_graph_field(node, item.id)) return {};
  for (std::size_t i = kGraphFieldItemLayerSettings; i < values.size(); ++i) {
    const auto at = std::ranges::find(node.input_properties, item.properties[i].id) - node.input_properties.begin();
    if (at < 1 || std::size_t(at) > node.native_values.size()) return {};
    node.native_values[std::size_t(at) - 1] = values[i];
  }
  return node;
}
bool valid_layer(std::span<const AnimationValue> values) {
  if (values.size() < kGraphFieldItemLayerSettings) return false;
  const auto* enabled = std::get_if<bool>(&values[0]);
  const auto* blend = std::get_if<std::string>(&values[1]);
  const auto* strength = std::get_if<double>(&values[2]);
  const auto* space = std::get_if<std::string>(&values[3]);
  const auto* points = std::get_if<std::string>(&values[4]);
  return enabled && blend && parse_field_blend_mode(*blend) && strength && *strength >= 0.0 && *strength <= 1.0 &&
      space && parse_choice<FieldCloneSpace>(clone_space_name, 3, *space) &&
      points && parse_choice<FieldPointSampling>(point_sampling_name, 4, *points);
}
const std::vector<std::string>& setting_names() {
  static const auto names = [] {
    std::vector<std::string> result;
    const auto add = [&](std::span<const NativeGraphNodeType> types) {
      for (const auto& type : types) for (const auto& spec : type.properties) result.push_back(spec.id);
    };
    add(field_item_types());
    add(graph_effector_types());
    std::ranges::sort(result);
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
  }();
  return names;
}
}

std::span<const NativeGraphNodeType> graph_list_item_types(PropertyGraphNodeKind kind) {
  if (kind == K::field_list) return field_item_types();
  if (kind == K::effector_list) return graph_effector_types();
  return {};
}
const NativeGraphNodeType* graph_list_item_type(PropertyGraphNodeKind kind, std::string_view type) {
  const auto types = graph_list_item_types(kind);
  const auto at = std::ranges::find(types, type, &NativeGraphNodeType::id);
  return at == types.end() ? nullptr : &*at;
}
bool graph_list_reference_setting(std::string_view setting) noexcept {
  return setting == kEffectorTarget || setting == kEffectorSpline || setting == kFieldImageReference ||
      setting == kFieldPathReference || setting == kFieldPointReference;
}
std::optional<std::uint32_t> graph_list_setting_name_index(std::string_view name) noexcept {
  const auto& names = setting_names();
  const auto at = std::ranges::lower_bound(names, name);
  if (at == names.end() || *at != name) return {};
  return std::uint32_t(at - names.begin());
}
std::string_view graph_list_setting_name(std::uint32_t index) noexcept {
  const auto& names = setting_names();
  return index < names.size() ? std::string_view(names[index]) : std::string_view{};
}
bool valid_graph_list_item_settings(PropertyGraphNodeKind kind, const NativeGraphNodeType& item,
    std::span<const AnimationValue> values) {
  if (values.size() != item.properties.size()) return false;
  for (std::size_t i = 0; i < values.size(); ++i) if (values[i].index() != item.properties[i].initial.index()) return false;
  if (kind == K::effector_list) return valid_graph_effector_settings(item.id, values);
  if (kind != K::field_list || !valid_layer(values)) return false;
  const auto node = field_node(item, values);
  return node && valid_graph_field(*node);
}
std::vector<bool> graph_list_item_visible(PropertyGraphNodeKind kind, const NativeGraphNodeType& item,
    std::span<const AnimationValue> values) {
  if (kind == K::effector_list) return graph_effector_visible_settings(item.id, values);
  const auto node = kind == K::field_list ? field_node(item, values) : std::nullopt;
  if (!node) return {};
  const auto fields = graph_field_visible_properties(*node);
  std::vector<bool> result(item.properties.size(), true);
  for (std::size_t i = kGraphFieldItemLayerSettings; i < item.properties.size(); ++i) {
    const auto at = std::ranges::find(node->input_properties, item.properties[i].id) - node->input_properties.begin();
    if (at >= 1 && std::size_t(at) <= fields.size()) result[i] = fields[std::size_t(at) - 1];
  }
  return result;
}
std::vector<AnimationValue> graph_field_item_settings(const NativeGraphNodeType& item, std::span<const AnimationValue> values) {
  const auto node = field_node(item, values);
  return node ? node->native_values : std::vector<AnimationValue>{};
}
FieldAssignment graph_field_item_layer(const Uuid& field, std::span<const AnimationValue> values) {
  FieldAssignment layer{};
  layer.field_id = field;
  layer.id = field;
  if (!valid_layer(values)) return layer;
  layer.enabled = std::get<bool>(values[0]);
  layer.blend_mode = *parse_field_blend_mode(std::get<std::string>(values[1]));
  layer.strength = std::get<double>(values[2]);
  layer.clone_space = *parse_choice<FieldCloneSpace>(clone_space_name, 3, std::get<std::string>(values[3]));
  layer.point_sampling = *parse_choice<FieldPointSampling>(point_sampling_name, 4, std::get<std::string>(values[4]));
  return layer;
}
} // namespace vecto::core
