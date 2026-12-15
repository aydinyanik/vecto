#pragma once

#include "vecto/core/audio_fx.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/surface_material.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/effect_fields.hpp"
#include "vecto/core/graph_node_fields.hpp"
#include <algorithm>
#include <concepts>
#include <cmath>
#include <optional>
#include <utility>
#include "vecto/core/physics_constraint.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/object_constraint.hpp"

namespace vecto::core {

// A batch edit carries the primary tag's qualified targets. Rebind only mapping
// targets to each selected tag; unrelated owner-wide targets retain their meaning.
inline std::vector<std::string> material_field_targets(const Document& doc, const Uuid& owner,
                                                      std::vector<std::string> targets) {
  if (!doc.surface_materials.find_tag(owner)) return targets;
  for (auto& target : targets) {
    if (!target.starts_with("surface_material_tag.")) continue;
    const auto suffix = target.find(".mapping.", 21);
    if (suffix != std::string::npos)
      target = "surface_material_tag." + owner.text() + target.substr(suffix);
  }
  return targets;
}

// Effect components are not hierarchy nodes. All Field entry points resolve
// their shared definition and validate its real owners through this adapter.
[[nodiscard]] inline std::optional<Uuid> field_effect_definition(const Document& doc, const Uuid& owner) {
  if (const auto definition = audio_effect_definition(doc, owner)) return definition;
  if (const auto effect = field_effect(doc, owner)) return effect->definition;
  return std::nullopt;
}
[[nodiscard]] inline bool field_owner_editable(const Document& doc, const Uuid& owner) {
  const auto editable = [&](const Uuid& node) {
    return !doc.effective_lock(node, LockScope::full_branch) && !doc.effective_lock(node, LockScope::hierarchy);
  };
  if (const auto definition = field_effect_definition(doc, owner)) {
    // A graph FX node's list belongs to its object.
    if (!doc.appearance.find_style_definition(*definition)) return editable(*definition);
    return std::ranges::all_of(doc.appearance.style_owners(*definition), editable);
  }
  if(const auto* tag=doc.surface_materials.find_tag(owner))return editable(tag->owner);
  // A graph Primitive node's list belongs to the object holding its graph (MAT-012b).
  if (const auto object = graph_field_node_object(doc, owner)) return editable(*object);
  return editable(owner);
}

// Whether anything reads this Field in 3D: it sits in a spatial branch, or a Force or Condition
// of a 3D particle system on its artboard uses it (particles-3d.md 7.5).
[[nodiscard]] bool field_read_in_3d(const Document&, const Uuid& field);

template <class D> [[nodiscard]] match_const_t<D, std::vector<FieldAssignment>>* field_layers_in(D& doc, const Uuid& owner) {
  if constexpr (std::is_const_v<D>) {
    if(const auto* tag=doc.surface_materials.find_tag(owner))return &tag->fields;
  } else if(auto* tag=doc.surface_materials.mutable_tag(owner))return &tag->fields;
  if (auto* value = find_in<GroupIntent>(doc, owner); value && group_owns_fields(*value)) return &value->layout_fields;
  if (auto* value = find_in<EffectorIntent>(doc, owner)) return &value->fields;
  if (auto* value = find_in<FieldIntent>(doc, owner)) return &value->fields;
  if (auto* value = find_in<BendIntent>(doc, owner)) return &value->field_assignments;
  if (auto* value = find_in<GenerateModifierIntent>(doc, owner)) return &value->field_assignments;
  // Text Content, size, tracking and colors (text_field_targets.hpp).
  if (auto* value = find_in<TextIntent>(doc, owner)) return &value->field_assignments;
  if (auto* value = find_in<PhysicsForceIntent>(doc, owner)) return &value->fields;
  if (auto* value = find_in<PhysicsConstraintIntent>(doc, owner)) return &value->fields;
  // Gaussian Splat Opacity, Splat Size and Offset targets (gaussian-splats.md 8).
  // Other images own the Image Source list (image_source_target.hpp).
  if (auto* value = find_in<ImageIntent>(doc, owner))
    return value->splat ? &value->splat->fields : &value->field_assignments;
  // QR Code and Barcode primitives have no Field targets; constraint layers stay with the tags.
  if (auto* value = find_in<PrimitiveIntent>(doc, owner); value && value->kind != PrimitiveKind::qr_code &&
      value->kind != PrimitiveKind::barcode)
    return &value->field_assignments;
  // Constraint tag Strength layers of an owner without its own Field list.
  if constexpr (std::is_const_v<D>) {
    if (auto* value = doc.object_constraints.fields(owner)) return value;
  } else if (auto* value = doc.object_constraints.mutable_fields(owner)) return value;
  if (const auto definition = field_effect_definition(doc, owner)) {
    if (auto* style = find_in<StyleDefinitionIntent>(doc, *definition); style && style->audio_fx)
      for (auto& value : style->audio_fx->effects)
        if (value.id == owner) return &value.fields;
    // A Style's FX list, or an object graph's (graph_effects.hpp).
    if (auto* list = effect_list_in(doc, *definition, owner))
      for (auto& value : *list)
        if (value.id == owner) return &value.fields;
  }
  // A graph Primitive node's Fields list (graph_node_fields.hpp).
  if constexpr (std::is_const_v<D>) return graph_node_field_layers(doc, owner);
  else return mutable_graph_node_field_layers(doc, owner);
}
[[nodiscard]] inline const std::vector<FieldAssignment>* field_layers(const Document& doc, const Uuid& owner) { return field_layers_in(doc, owner); }
[[nodiscard]] inline std::vector<FieldAssignment>* mutable_field_layers(Document& doc, const Uuid& owner) { return field_layers_in(doc, owner); }
inline AnimationPropertyAddress field_layer_address(const Document& doc, const Uuid& owner,
                                                     std::string property) {
  if (const auto definition = field_effect_definition(doc, owner))
    return {*definition, "effect." + owner.text() + "." + property};
  if(const auto* tag=doc.surface_materials.find_tag(owner))
    return {tag->owner,"surface_material_tag."+owner.text()+"."+property};
  // A graph Primitive node's layers animate on the object holding its graph.
  if (const auto object = graph_field_node_object(doc, owner)) return {*object, graph_node_field_property(owner, property)};
  return {owner, std::move(property)};
}
template <class Layers> requires std::same_as<std::remove_const_t<Layers>, std::vector<FieldAssignment>>
match_const_t<Layers, FieldAssignment>* find_field_layer(Layers& layers, const Uuid& id) {
  const auto found = std::ranges::find(layers, id, &FieldAssignment::id);
  return found == layers.end() ? nullptr : &*found;
}
inline std::string field_layer_property(const Uuid& layer, std::string_view member) {
  return "field.layer." + layer.text() + "." + std::string(member);
}
template <class D> [[nodiscard]] match_const_t<D, FieldAssignment>* field_layer_for_property_in(D& doc, const Uuid& owner,
                                                       std::string_view property) {
  constexpr std::string_view prefix = "field.layer.";
  if (property.starts_with("surface_material_tag.")) {
    property.remove_prefix(21);const auto dot=property.find('.');
    if(dot==std::string_view::npos)return nullptr;
    const Uuid id{std::string(property.substr(0,dot))};
    const auto* tag=doc.surface_materials.find_tag(id);
    return tag && tag->owner==owner?field_layer_for_property_in(doc,id,property.substr(dot+1)):nullptr;
  }
  if (property.starts_with("effect.")) {
    property.remove_prefix(7);
    const auto dot = property.find('.');
    if (dot == std::string_view::npos) return nullptr;
    const Uuid effect{std::string(property.substr(0, dot))};
    if (field_effect_definition(doc, effect) != owner) return nullptr;
    return field_layer_for_property_in(doc, effect, property.substr(dot + 1));
  }
  if (property.starts_with(kGraphNodeFieldPrefix)) {
    property.remove_prefix(kGraphNodeFieldPrefix.size());
    const auto dot = property.find('.');
    if (dot == std::string_view::npos) return nullptr;
    const Uuid node{std::string(property.substr(0, dot))};
    if (graph_field_node_object(doc, node) != owner) return nullptr;
    return field_layer_for_property_in(doc, node, property.substr(dot + 1));
  }
  if (!property.starts_with(prefix)) return nullptr;
  property.remove_prefix(prefix.size());
  const auto dot = property.find('.');
  auto* layers = field_layers_in(doc, owner);
  return layers && dot != std::string_view::npos
      ? find_field_layer(*layers, Uuid{std::string(property.substr(0, dot))}) : nullptr;
}
// Layer named by a compiled field-layer binding: ids[0] is the layer or, for an
// effect's layer (effect.*.field.layer.*), ids[0] names the effect of the owning
// style definition and ids[1] the layer.
template <class D> [[nodiscard]] match_const_t<D, FieldAssignment>* bound_field_layer_in(
    D& doc, const Uuid& owner, const PropertyBinding& binding, bool effect) {
  if (!effect) {
    auto* layers = field_layers_in(doc, owner);
    return layers ? find_field_layer(*layers, binding.ids[0]) : nullptr;
  }
  // A graph Primitive node's layer (graph_node.*.field.layer.*): ids[0] names the node.
  if (binding.property->id.starts_with(kGraphNodeFieldPrefix)) {
    if (graph_field_node_object(doc, binding.ids[0]) != owner) return nullptr;
    auto* layers = field_layers_in(doc, binding.ids[0]);
    return layers ? find_field_layer(*layers, binding.ids[1]) : nullptr;
  }
  const auto* tag=doc.surface_materials.find_tag(binding.ids[0]);
  if (tag ? (tag->owner!=owner || !binding.property->id.starts_with("surface_material_tag.")) : field_effect_definition(doc, binding.ids[0]) != owner) return nullptr;
  auto* layers = field_layers_in(doc, binding.ids[0]);
  return layers ? find_field_layer(*layers, binding.ids[1]) : nullptr;
}
[[nodiscard]] inline const FieldAssignment* field_layer_for_property(const Document& doc, const Uuid& owner,
                                                       std::string_view property) { return field_layer_for_property_in(doc, owner, property); }
[[nodiscard]] inline FieldAssignment* mutable_field_layer_for_property(Document& doc, const Uuid& owner,
                                                       std::string_view property) { return field_layer_for_property_in(doc, owner, property); }

// One typed member table serves base reads, sampled application, ordinary edits
// and the production controls. References, names and topology are structural.
template <typename Layer, typename Visitor>
bool visit_field_layer_property(Layer& layer, std::string_view property, Visitor&& visit) {
  if (property.starts_with("effect.") || property.starts_with("surface_material_tag.") ||
      property.starts_with(kGraphNodeFieldPrefix)) {
    const auto at = property.find(".field.layer.");
    if (at == std::string_view::npos) return false;
    property.remove_prefix(at + 1);
  }
  const auto prefix = field_layer_property(layer.id, "");
  if (!property.starts_with(prefix)) return false;
  property.remove_prefix(prefix.size());
#define LAYER_MEMBER(ID, MEMBER) if (property == ID) return visit(layer.MEMBER)
  LAYER_MEMBER("enabled", enabled);
  LAYER_MEMBER("mode", mode);
  LAYER_MEMBER("value_type", value_type);
  LAYER_MEMBER("clone_space", clone_space);
  LAYER_MEMBER("point_sampling", point_sampling);
  LAYER_MEMBER("probe_position", probe_position);
  LAYER_MEMBER("point_detail", point_detail);
  LAYER_MEMBER("growth_output", growth_output);
  LAYER_MEMBER("vector_low.x", vector_low.x);
  LAYER_MEMBER("vector_low.y", vector_low.y);
  LAYER_MEMBER("vector_high.x", vector_high.x);
  LAYER_MEMBER("vector_high.y", vector_high.y);
  LAYER_MEMBER("color_low", color_low);
  LAYER_MEMBER("color_high", color_high);
  LAYER_MEMBER("blend", blend_mode);
  LAYER_MEMBER("strength", strength);
  LAYER_MEMBER("low", low);
  LAYER_MEMBER("high", high);
  LAYER_MEMBER("input_low", input_low);
  LAYER_MEMBER("input_high", input_high);
  LAYER_MEMBER("echo_response", echo_response);
  LAYER_MEMBER("echo_frames", echo_frames);
  LAYER_MEMBER("echo_fade", echo_fade);
  LAYER_MEMBER("echo_spring", echo_spring);
  LAYER_MEMBER("echo_damping", echo_damping);
#undef LAYER_MEMBER
  for (auto& point : layer.remap) {
    const auto point_prefix = "point." + point.id.text() + ".";
    if (!property.starts_with(point_prefix)) continue;
    const auto member = property.substr(point_prefix.size());
#define PROFILE_FIELD(ID, MEMBER, LOW, HIGH) if (member == ID) return visit(point.MEMBER);
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
  }
  return false;
}

inline bool set_field_layer_property(FieldAssignment& layer, std::string_view property, const AnimationValue& sample) {
  return visit_field_layer_property(layer, property, [&](auto& member) {
    using T = std::remove_cvref_t<decltype(member)>;
    if constexpr (std::is_enum_v<T>) {
      const auto* value = std::get_if<std::int64_t>(&sample);
      constexpr int maximum = (std::is_same_v<T, FieldLayerMode> || std::is_same_v<T, FieldPointDetail>) ? 1 :
          std::is_same_v<T, FieldPointSampling> ? 3 :
          std::is_same_v<T, FieldGrowthOutput> ? 6 :
          (std::is_same_v<T, FieldEchoResponse> || std::is_same_v<T, FieldValueType> ||
           std::is_same_v<T, FieldCloneSpace>) ? 2 : 10;
      if (!value || *value < 0 || *value > maximum) return false;
      member = static_cast<T>(*value);
    } else {
      const auto* value = std::get_if<T>(&sample);
      if (!value) return false;
      if constexpr (std::is_same_v<T, Color>) if (!valid_color(*value)) return false;
      if constexpr (std::is_same_v<T, std::int64_t>)
        if (property.ends_with(".probe_position") && (*value < 0 || *value >= std::int64_t(kAudioProbeLimit))) return false;
      if constexpr (std::is_same_v<T, std::int64_t>)
        if (property.ends_with(".echo_frames") && (*value < 1 || *value > kMaxFieldEchoFrames)) return false;
      if constexpr (std::is_same_v<T, double>) {
        if (!std::isfinite(*value) || std::abs(*value) > 1e9 ||
            (property.ends_with(".strength") && (*value < 0 || *value > 1))) return false;
        if ((property.ends_with(".echo_fade") || property.ends_with(".echo_damping")) && (*value < 0 || *value > 1)) return false;
        if (property.ends_with(".echo_spring") && (*value < 1 || *value > 120)) return false;
        if (property.find(".point.") != std::string_view::npos) {
          constexpr double minimum = 0, maximum = 1, handle_extent = 1;
#define PROFILE_FIELD(ID, MEMBER, LOW, HIGH) if (property.ends_with("." ID) && (*value < LOW || *value > HIGH)) return false;
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
        }
      }
      member = *value;
    }
    return true;
  });
}
inline std::vector<std::string> field_layer_properties(const FieldAssignment& layer) {
  std::vector<std::string> result;
  for (const auto* member : {"enabled", "mode", "blend", "strength", "low", "high", "input_low", "input_high",
       "value_type", "vector_low.x", "vector_low.y", "vector_high.x", "vector_high.y", "color_low", "color_high"})
    result.push_back(field_layer_property(layer.id, member));
  if (layer.kind == FieldLayerKind::echo)
    for (const auto* member : {"echo_response", "echo_frames", "echo_fade", "echo_spring", "echo_damping"})
      result.push_back(field_layer_property(layer.id, member));
  if (layer.kind == FieldLayerKind::source)
    for (const auto* member : {"clone_space", "point_sampling", "point_detail", "probe_position", "growth_output"})
      result.push_back(field_layer_property(layer.id, member));
  for (const auto& point : layer.remap) {
#define PROFILE_FIELD(ID, MEMBER, LOW, HIGH) result.push_back(field_layer_property(layer.id, "point." + point.id.text() + "." + ID));
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
  }
  return result;
}
} // namespace vecto::core
