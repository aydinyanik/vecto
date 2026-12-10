#include "vecto/core/custom_property.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_set>
#include <utility>

namespace vecto::core {

bool valid_custom_path_source(const ImageIntent& image) noexcept {
  return !image.gltf && !image.recording_source && !(image.streamed && !image.video) &&
      !(image.video && image.video->editorial && image.video->editorial->sequence);
}

std::string custom_property_address(const CustomProperty& property) {
  return std::string(kCustomPropertyPrefix).append(custom_property_type_name(property.type)).append(".").append(
      property.id.text());
}

std::optional<Uuid> custom_property_id(std::string_view address) noexcept {
  if (!address.starts_with(kCustomPropertyPrefix)) return std::nullopt;
  address.remove_prefix(kCustomPropertyPrefix.size());
  const auto dot = address.find('.');
  if (dot == std::string_view::npos || !parse_custom_property_type(address.substr(0, dot))) return std::nullopt;
  const auto id = address.substr(dot + 1);
  if (!is_uuid_v7(id)) return std::nullopt;
  return Uuid{std::string(id)};
}

CustomProperty make_custom_property(CustomPropertyType type, std::string name) {
  CustomProperty property;
  property.id = make_uuid_v7();
  property.name = std::move(name);
  property.type = type;
  switch (type) {
    case CustomPropertyType::number: property.value = property.neutral = 0.0; break;
    case CustomPropertyType::boolean: property.value = property.neutral = false; break;
    case CustomPropertyType::choice:
      property.options = {"Option 1", "Option 2"};
      property.value = property.neutral = property.options.front();
      break;
    case CustomPropertyType::color: property.value = property.neutral = Color{255, 255, 255, 255}; break;
    case CustomPropertyType::path: property.value = property.neutral = std::string{}; break;
  }
  return property;
}

double custom_property_minimum(const CustomProperty& property) noexcept {
  return property.clamp_min ? std::min(property.minimum, property.maximum) : -(std::numeric_limits<double>::max)();
}

double custom_property_maximum(const CustomProperty& property) noexcept {
  return property.clamp_max ? std::max(property.minimum, property.maximum) : (std::numeric_limits<double>::max)();
}

std::optional<AnimationValue> custom_property_value(const CustomProperty& property, const AnimationValue& value) {
  switch (property.type) {
    case CustomPropertyType::number: {
      const auto* number = std::get_if<double>(&value);
      if (!number || !std::isfinite(*number)) return std::nullopt;
      return std::clamp(*number, custom_property_minimum(property), custom_property_maximum(property));
    }
    case CustomPropertyType::boolean:
      if (!std::holds_alternative<bool>(value)) return std::nullopt;
      return value;
    case CustomPropertyType::choice: {
      const auto* text = std::get_if<std::string>(&value);
      if (!text || std::ranges::find(property.options, *text) == property.options.end()) return std::nullopt;
      return value;
    }
    case CustomPropertyType::color:
      if (!std::holds_alternative<Color>(value)) return std::nullopt;
      return value;
    case CustomPropertyType::path: {
      const auto* text = std::get_if<std::string>(&value);
      if (!text || text->size() > 4096 || text->find('\0') != std::string::npos) return std::nullopt;
      return value;
    }
  }
  return std::nullopt;
}

bool valid_custom_property(const CustomProperty& property) noexcept {
  if (property.id.empty() || property.name.empty() || property.name.size() > 256 ||
      !std::isfinite(property.minimum) || !std::isfinite(property.maximum) || !std::isfinite(property.step) ||
      property.step < 0 || !std::isfinite(property.decimals) || property.decimals < 0 || property.decimals > 6 ||
      property.description.size() > 4096 || (property.row && !is_uuid_v7(property.row->text())))
    return false;
  if (property.type == CustomPropertyType::choice) {
    if (property.options.empty() || property.options.size() > 256) return false;
    std::unordered_set<std::string_view> seen;
    for (const auto& option : property.options)
      if (option.empty() || !seen.insert(option).second) return false;
  } else if (!property.options.empty()) {
    return false;
  }
  // Stored values already agree with their type and range.
  if (property.type != CustomPropertyType::path && !property.media_targets.empty()) return false;
  std::unordered_set<Uuid> media;
  for (const auto& target : property.media_targets)
    if (target.empty() || !media.insert(target).second) return false;
  for (const auto* value : {&property.value, &property.neutral}) {
    const auto coerced = custom_property_value(property, *value);
    if (!coerced || *coerced != *value) return false;
  }
  return true;
}

const std::vector<CustomProperties>& CustomPropertyFamily::all() const noexcept {
  return document_.custom_properties_.values();
}

const CustomProperties* CustomPropertyFamily::of(const Uuid& owner) const noexcept {
  const auto& records = all();
  const auto found = std::ranges::find(records, owner, &CustomProperties::owner);
  return found == records.end() ? nullptr : &*found;
}

const CustomProperty* CustomPropertyFamily::find(const Uuid& owner, const Uuid& property) const noexcept {
  const auto* record = of(owner);
  if (!record) return nullptr;
  const auto found = std::ranges::find(record->properties, property, &CustomProperty::id);
  return found == record->properties.end() ? nullptr : &*found;
}

CustomProperty* CustomPropertyFamily::mutable_find(const Uuid& owner, const Uuid& property) {
  const auto& records = all();
  const auto record = std::ranges::find(records, owner, &CustomProperties::owner);
  if (record == records.end()) return nullptr;
  const auto found = std::ranges::find(record->properties, property, &CustomProperty::id);
  if (found == record->properties.end()) return nullptr;
  auto& writable = document_.custom_properties_[static_cast<std::size_t>(record - records.begin())];
  return &writable.properties[static_cast<std::size_t>(found - record->properties.begin())];
}

bool custom_property_group_visible(const CustomPropertyGroup& group, const std::vector<CustomProperty>& properties) {
  const auto matches = [&](const CustomPropertyCondition& condition) {
    const auto property = std::ranges::find(properties, condition.control, &CustomProperty::id);
    if (property == properties.end() || property->value.index() != condition.value.index()) return false;
    if (condition.comparison == CustomPropertyComparison::equal) return property->value == condition.value;
    if (condition.comparison == CustomPropertyComparison::not_equal) return property->value != condition.value;
    const auto* a = std::get_if<double>(&property->value);
    const auto* b = std::get_if<double>(&condition.value);
    if (!a || !b) return false;
    switch (condition.comparison) {
      case CustomPropertyComparison::less: return *a < *b;
      case CustomPropertyComparison::less_equal: return *a <= *b;
      case CustomPropertyComparison::greater: return *a > *b;
      case CustomPropertyComparison::greater_equal: return *a >= *b;
      default: return false;
    }
  };
  return group.show_when.empty() || (group.show_any ? std::ranges::any_of(group.show_when, matches)
                                                  : std::ranges::all_of(group.show_when, matches));
}

// Valid properties with ids and names unique for one owner, naming only its groups.
bool valid_custom_property_layout(const std::vector<CustomProperty>& properties, const std::vector<CustomPropertyGroup>& groups) {
  std::unordered_set<Uuid> ids, group_ids;
  for (const auto& group : groups)
    if (group.id.empty() || group.title.empty() || group.title.size() > 256 || !group_ids.insert(group.id).second)
      return false;
  for (const auto& group : groups) {
    if (group.show_when.size() > 256) return false;
    for (const auto& condition : group.show_when) {
      const auto source = std::ranges::find(properties, condition.control, &CustomProperty::id);
      if (source == properties.end() || source->asset_interface != group.asset_interface ||
          static_cast<unsigned>(condition.comparison) > static_cast<unsigned>(CustomPropertyComparison::greater_equal)) return false;
      if (source->type != CustomPropertyType::number && source->type != CustomPropertyType::boolean && source->type != CustomPropertyType::choice) return false;
      if (source->type == CustomPropertyType::number) {
        const auto* number = std::get_if<double>(&condition.value);
        if (!number || !std::isfinite(*number)) return false;
      } else if (!custom_property_value(*source, condition.value) ||
                 (condition.comparison != CustomPropertyComparison::equal && condition.comparison != CustomPropertyComparison::not_equal)) return false;
    }
  }
  std::unordered_set<std::string_view> names;
  std::unordered_set<Uuid> completed_rows;
  const CustomProperty* previous = nullptr;
  int row_size = 0;
  for (const auto& property : properties) {
    if (!valid_custom_property(property) || !ids.insert(property.id).second || !names.insert(property.name).second ||
        (property.group && !group_ids.contains(*property.group)))
      return false;
    if (property.group) {
      const auto group = std::ranges::find(groups, *property.group, &CustomPropertyGroup::id);
      if (group->asset_interface != property.asset_interface) return false;
    }
    if (property.row) {
      if (previous && previous->row == property.row) {
        if (++row_size > 2 || previous->group != property.group ||
            previous->asset_interface != property.asset_interface) return false;
      } else {
        if (!completed_rows.insert(*property.row).second) return false;
        row_size = 1;
      }
    } else row_size = 0;
    previous = &property;
  }
  return true;
}

bool CustomPropertyFamily::restore(const Uuid& owner, std::vector<CustomProperty> properties,
                                   std::vector<CustomPropertyGroup> groups, std::vector<PresetPlacement> presets) {
  if (!document_.contains_node(owner) || of(owner) || (properties.empty() && groups.empty() && presets.empty()) || !valid_custom_property_layout(properties, groups))
    return false;
  document_.custom_properties_.push_back({owner, std::move(properties), std::move(groups), std::move(presets)});
  return true;
}

bool CustomPropertyFamily::set(const Uuid& owner, std::vector<CustomProperty> properties) {
  const auto* record = of(owner);
  return set(owner, std::move(properties), record ? record->groups : std::vector<CustomPropertyGroup>{});
}

bool CustomPropertyFamily::set(const Uuid& owner, std::vector<CustomProperty> properties,
                               std::vector<CustomPropertyGroup> groups) {
  auto& document = document_;
  if (!document.contains_node(owner) || document.effective_lock(owner, LockScope::full_branch) ||
      !valid_custom_property_layout(properties, groups))
    return false;
  const auto& records = all();
  const auto found = std::ranges::find(records, owner, &CustomProperties::owner);
  if (found == records.end() && properties.empty() && groups.empty()) return true;
  if (found != records.end() && found->properties == properties && found->groups == groups) return true;
  if (properties.empty() && groups.empty() && (found == records.end() || found->presets.empty()))
    document.custom_properties_.erase_if([&](const auto& record) { return record.owner == owner; });
  else if (found == records.end())
    document.custom_properties_.push_back({owner, std::move(properties), std::move(groups)});
  else {
    auto& record = document.custom_properties_[static_cast<std::size_t>(found - records.begin())];
    record.properties = std::move(properties);
    record.groups = std::move(groups);
  }
  // A removed property, or one whose type changed (another address), loses its tracks.
  std::erase_if(document.mutable_animation_tracks(), [&](const AnimationTrack& track) {
    return track.owner == owner && track.property.starts_with(kCustomPropertyPrefix) &&
           !animatable_property_type(document, owner, track.property);
  });
  document.mark_changed({owner}, false);
  return true;
}

bool CustomPropertyFamily::set_presets(const Uuid& owner, std::vector<PresetPlacement> presets) {
  if (!document_.contains_node(owner) || document_.effective_lock(owner, LockScope::full_branch)) return false;
  const auto& records = all();
  const auto found = std::ranges::find(records, owner, &CustomProperties::owner);
  if (found == records.end()) {
    if (presets.empty()) return true;
    document_.custom_properties_.push_back({owner, {}, {}, std::move(presets)});
  } else {
    document_.custom_properties_[static_cast<std::size_t>(found - records.begin())].presets = std::move(presets);
  }
  document_.mark_changed({owner}, false);
  return true;
}

void CustomPropertyFamily::erase_references(const std::function<bool(const Uuid&)>& erased) {
  document_.custom_properties_.erase_if([&](const auto& record) { return erased(record.owner); });
}

}  // namespace vecto::core
