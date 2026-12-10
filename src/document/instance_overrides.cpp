#include "vecto/core/instance_overrides.hpp"

#include "authored_records.hpp"
#include "instance_override_properties.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_materials.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/material.hpp"

#include <algorithm>
#include <unordered_set>
#include <utility>

namespace vecto::core {
namespace {

// The serialized record holding a node's own authored fields (authored_records.hpp).
AuthoredRecord record_of(const Document& document, const Uuid& id) noexcept {
  if (document.find_generate_modifier(id)) return AuthoredRecord::generate;
  if (document.raster.find_image(id)) return AuthoredRecord::image;
  if (document.find_primitive(id)) return AuthoredRecord::primitive;
  if (document.find_text(id)) return AuthoredRecord::text;
  if (document.find_point_generator(id) || document.find_point_cloud(id)) return AuthoredRecord::point_source;
  if (document.find_bend(id)) return AuthoredRecord::deformer;
  if (document.find_group(id)) return AuthoredRecord::group;
  if (document.find_instance(id)) return AuthoredRecord::instance;
  if (document.find_effector(id)) return AuthoredRecord::effector;
  if (document.find_field(id)) return AuthoredRecord::field;
  if (document.masks.find(id)) return AuthoredRecord::mask_object;
  if (document.physics.find_physics_force(id)) return AuthoredRecord::force;
  if (document.physics.find_physics_constraint(id)) return AuthoredRecord::constraint;
  if (document.find_boolean(id) || document.find_blend(id)) return AuthoredRecord::compound;
  return AuthoredRecord::object;
}

// The record field a fill or stroke property of `target`'s base appearance addresses
// ("appearance.entry.<entry id>.…", nested parts by their ids); nullptr otherwise.
const AuthoredRecordField* appearance_field(const Document& document, const Uuid& target, std::string_view property) {
  constexpr std::string_view prefix = "appearance.entry.";
  const auto* appearance = property.starts_with(prefix) ? document.appearance.appearance_of(target) : nullptr;
  if (!appearance) return nullptr;
  // Splits "<id>.<rest>" off `text`, matching the id against `items`.
  const auto part = [](std::string_view& text, const auto& items) -> bool {
    const auto dot = text.find('.');
    if (dot == std::string_view::npos) return false;
    const auto id = text.substr(0, dot);
    text.remove_prefix(dot + 1);
    return std::ranges::any_of(items, [&](const auto& item) { return item.id.text() == id; });
  };
  auto rest = property.substr(prefix.size());
  const auto dot = rest.find('.');
  if (dot == std::string_view::npos) return nullptr;
  const auto entry = std::ranges::find_if(appearance->base_entries, [&](const AppearanceEntry& value) {
    return value.id.text() == rest.substr(0, dot);
  });
  if (entry == appearance->base_entries.end()) return nullptr;
  rest.remove_prefix(dot + 1);
  const auto nested = [&](std::string_view segment, const auto& items, AuthoredRecord record) -> const AuthoredRecordField* {
    if (!rest.starts_with(segment)) return nullptr;
    auto key = rest.substr(segment.size());
    return part(key, items) ? find_authored_record_field(record, key) : nullptr;
  };
  if (rest.starts_with("dash.")) return nested("dash.", entry->dash_pattern, AuthoredRecord::dash_part);
  if (rest.starts_with("width.point.")) return nested("width.point.", entry->stroke_width_profile, AuthoredRecord::width_point);
  if (rest.starts_with("stop.")) return nested("stop.", entry->material.stops, AuthoredRecord::gradient_stop);
  if (rest.starts_with("freeform.")) return nested("freeform.", entry->material.freeform_points, AuthoredRecord::freeform_point);
  if (rest.starts_with("path_stop."))
    return entry->path_length_material
        ? nested("path_stop.", entry->path_length_material->stops, AuthoredRecord::path_gradient_stop) : nullptr;
  return find_authored_record_field(AuthoredRecord::appearance_entry, rest);
}

AnimationValueType value_type(const AnimationValue& value) noexcept {
  switch (value.index()) {
    case 0: return AnimationValueType::number;
    case 1: return AnimationValueType::integer;
    case 2: return AnimationValueType::boolean;
    case 3: return AnimationValueType::text;
    default: return AnimationValueType::color;
  }
}

bool reference_type(AnimationValueType type) noexcept {
  return type == AnimationValueType::reference || type == AnimationValueType::optional_reference;
}

// The value the target property stores for `value`: clamped where its descriptor clamps.
std::optional<AnimationValue> accepted(const AuthoredProperty& property, const AnimationValue& value) {
  if (!property.accepts(value)) return std::nullopt;
  if (const auto* number = std::get_if<double>(&value); number && property.clamp)
    return std::clamp(*number, property.minimum, property.maximum);
  if (const auto* integer = std::get_if<std::int64_t>(&value); integer && property.clamp)
    return static_cast<std::int64_t>(std::clamp(static_cast<double>(*integer), property.minimum, property.maximum));
  return value;
}

const InstanceOverride* override_of(const Document& document, const PropertyBinding& binding,
                                    const Uuid& owner) noexcept {
  const auto* instance = document.find_instance(owner);
  if (!instance) return nullptr;
  const auto found = std::ranges::find(instance->overrides, binding.ids[0], &InstanceOverride::id);
  return found == instance->overrides.end() ? nullptr : &*found;
}

// instance.override.<id>: the override's value, typed by the value it holds. A key
// must keep that type and be a value the target property accepts.
AuthoredProperty instance_override_property() {
  AuthoredProperty property{"instance.override.*", AnimationValueType::number};
  property.type_of = [](const PropertyBinding& binding, const Document& document,
                        const Uuid& owner) noexcept -> std::optional<AnimationValueType> {
    const auto* found = override_of(document, binding, owner);
    if (!found) return std::nullopt;
    return value_type(found->value);
  };
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* found = override_of(document, binding, owner);
    if (!found) return std::nullopt;
    return found->value;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    const auto* found = override_of(std::as_const(document), binding, owner);
    if (!found || value.index() != found->value.index()) return false;
    const auto target = bind_authored_property(found->property);
    const auto stored = target ? accepted(*target.property, value) : std::nullopt;
    if (!stored) return false;
    auto& overrides = document.mutable_find<InstanceIntent>(owner)->overrides;
    std::ranges::find(overrides, binding.ids[0], &InstanceOverride::id)->value = *stored;
    return true;
  };
  return property;
}

}  // namespace

std::span<const AuthoredProperty> instance_override_authored_properties() noexcept {
  static const AuthoredProperty properties[]{instance_override_property()};
  return properties;
}

std::string instance_override_address(const Uuid& override) {
  return std::string(kInstanceOverridePrefix) + override.text();
}

bool instance_view_node(const Document& document, const InstanceIntent& instance, const Uuid& target) {
  for (std::optional<Uuid> cursor = target; cursor; cursor = document.parent_of(*cursor))
    if (*cursor == instance.source) return true;
  return false;
}

std::optional<Uuid> instance_override_target(const Document& document, const InstanceIntent& instance,
                                             const InstanceOverride& value) {
  // Nested Instance paths (INSTANCE-002 IOV-3) are dormant until supported.
  if (value.path.size() != 1 || !instance_view_node(document, instance, value.path.front())) return std::nullopt;
  return value.path.front();
}

bool instance_property_overridable(const Document& document, const InstanceIntent& instance, const Uuid& target,
                                   std::string_view property) {
  if (!document.contains_node(target) || !instance_view_node(document, instance, target)) return false;
  // The source root's placement and visibility are the Instance's own.
  if (target == instance.source &&
      (property.starts_with("transform.") || property == kNodeEnabled || property == kNodeVisibility))
    return false;
  const auto* field = property.starts_with("appearance.") ? appearance_field(document, target, property)
                                                          : find_authored_record_field(record_of(document, target), property);
  if (!field || !field->property || field->property->alias) return false;
  const auto binding = bind_authored_property(property);
  const auto type = binding ? bound_type(binding, document, target) : std::nullopt;
  return type && !reference_type(*type);
}

std::vector<std::string> instance_overridable_properties(const Document& document, const InstanceIntent& instance,
                                                         const Uuid& target) {
  std::vector<std::string> result;
  if (!document.contains_node(target) || !instance_view_node(document, instance, target)) return result;
  for (const auto& field : authored_record_fields(record_of(document, target)))
    if (instance_property_overridable(document, instance, target, field.key)) result.emplace_back(field.key);
  // Its fills and strokes, with their dash parts, width points and gradient stops.
  const auto add = [&](const std::string& prefix, AuthoredRecord record) {
    for (const auto& field : authored_record_fields(record))
      if (auto property = prefix + std::string(field.key);
          instance_property_overridable(document, instance, target, property))
        result.push_back(std::move(property));
  };
  if (const auto* appearance = document.appearance.appearance_of(target))
    for (const auto& entry : appearance->base_entries) {
      const auto base = "appearance.entry." + entry.id.text() + '.';
      add(base, AuthoredRecord::appearance_entry);
      for (const auto& value : entry.dash_pattern) add(base + "dash." + value.id.text() + '.', AuthoredRecord::dash_part);
      for (const auto& value : entry.stroke_width_profile)
        add(base + "width.point." + value.id.text() + '.', AuthoredRecord::width_point);
      for (const auto& value : entry.material.stops) add(base + "stop." + value.id.text() + '.', AuthoredRecord::gradient_stop);
      for (const auto& value : entry.material.freeform_points)
        add(base + "freeform." + value.id.text() + '.', AuthoredRecord::freeform_point);
      if (entry.path_length_material)
        for (const auto& value : entry.path_length_material->stops)
          add(base + "path_stop." + value.id.text() + '.', AuthoredRecord::path_gradient_stop);
    }
  return result;
}

const InstanceOverride* find_instance_override(const InstanceIntent& instance, const Uuid& target,
                                               std::string_view property) noexcept {
  const auto found = std::ranges::find_if(instance.overrides, [&](const InstanceOverride& value) {
    return value.path.size() == 1 && value.path.front() == target && value.property == property;
  });
  return found == instance.overrides.end() ? nullptr : &*found;
}

bool valid_instance_overrides(const Document& document, const InstanceIntent& instance) {
  if (instance.overrides.size() > kMaximumInstanceOverrides) return false;
  std::unordered_set<Uuid> ids;
  std::unordered_set<std::string> targets;
  for (const auto& value : instance.overrides) {
    if (!is_uuid_v7(value.id.text()) || !ids.insert(value.id).second || value.path.empty()) return false;
    std::string key = value.property;
    for (const auto& node : value.path) {
      if (!is_uuid_v7(node.text())) return false;
      key += '\n' + node.text();
    }
    const auto binding = bind_authored_property(value.property);
    if (!binding || !targets.insert(std::move(key)).second) return false;
    if (const auto target = instance_override_target(document, instance, value)) {
      const auto type = bound_type(binding, document, *target);
      if (type && (reference_type(*type) || *type != value_type(value.value))) return false;
    }
  }
  return true;
}

InstanceOverrideWrites write_instance_overrides(Document& document, const InstanceIntent& instance) {
  InstanceOverrideWrites result;
  for (const auto& value : instance.overrides) {
    const auto target = instance_override_target(document, instance, value);
    if (!target) continue;
    const auto binding = bind_authored_property(value.property);
    const auto type = binding ? bound_type(binding, document, *target) : std::nullopt;
    const auto stored = type && *type == value_type(value.value) ? accepted(*binding.property, value.value)
                                                                 : std::nullopt;
    if (stored && assign_bound(binding, document, *target, *stored)) {
      if (std::ranges::find(result.nodes, *target) == result.nodes.end()) result.nodes.push_back(*target);
    } else {
      result.rejected.push_back(value.id);
    }
  }
  return result;
}

}  // namespace vecto::core
