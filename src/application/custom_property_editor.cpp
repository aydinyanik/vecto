#include "vecto/core/property_commands.hpp"

#include "vecto/core/editor_core.hpp"
#include "vecto/core/automation_constraints.hpp"
#include "automation_command_scope.hpp"

#include <algorithm>
#include <string>

namespace vecto::core {
namespace {

constexpr std::string_view label_of(CustomPropertyType type) noexcept {
  switch (type) {
    case CustomPropertyType::number: return "Number";
    case CustomPropertyType::boolean: return "On/Off";
    case CustomPropertyType::choice: return "Choice";
    case CustomPropertyType::color: return "Color";
    case CustomPropertyType::path: return "Path";
  }
  return "Property";
}

bool name_used(const Document& document, const std::vector<Uuid>& owners, std::string_view name) {
  return std::ranges::any_of(owners, [&](const Uuid& owner) {
    const auto* record = document.custom_properties.of(owner);
    return record && std::ranges::any_of(record->properties, [&](const auto& p) { return p.name == name; });
  });
}

// Keys keep their place on the timeline: values clamp into a new range, a choice
// whose option was removed falls back to the neutral option.
void conform_keys(Document& document, const Uuid& owner, const CustomProperty& definition) {
  const auto address = custom_property_address(definition);
  for (auto& track : document.mutable_animation_tracks()) {
    if (track.owner != owner || track.property != address) continue;
    for (auto& key : track.keys)
      key.value = custom_property_value(definition, key.value).value_or(definition.neutral);
  }
}

}  // namespace

std::vector<CustomProperty> PropertyCommands::common_custom_properties() const {
  const auto& document = editor_.session_.document;
  const auto& selection = editor_.session_.selection;
  if (selection.ordered.empty()) return {};
  const auto primary = selection.primary.value_or(selection.ordered.front());
  const auto* record = document.custom_properties.of(primary);
  if (!record) return {};
  std::vector<CustomProperty> result;
  for (const auto& property : record->properties)
    if (std::ranges::all_of(selection.ordered, [&](const Uuid& owner) {
          const auto* other = document.custom_properties.find(owner, property.id);
          return other && other->type == property.type && other->asset_interface == property.asset_interface;
        }))
      result.push_back(property);
  return result;
}

ActionResult PropertyCommands::add_custom_property(CustomPropertyType type) {
  const auto owners = editor_.session_.selection.ordered;
  if (owners.empty()) return {false, "Select objects to add a custom property to"};
  auto candidate = editor_.session_.document;
  std::string name;
  for (int n = 1; name.empty() || name_used(candidate, owners, name); ++n)
    name = std::string(label_of(type)) + " " + std::to_string(n);
  const auto property = make_custom_property(type, name);
  for (const auto& owner : owners) {
    const auto* record = candidate.custom_properties.of(owner);
    auto properties = record ? record->properties : std::vector<CustomProperty>{};
    properties.push_back(property);
    if (!candidate.custom_properties.set(owner, std::move(properties)))
      return {false, "Cannot add a custom property to a locked object"};
  }
  return editor_.structural_action("Add Custom Property", [&] {
    editor_.session_.document = std::move(candidate);
    return true;
  });
}

ActionResult PropertyCommands::update_custom_property(const CustomProperty& definition) {
  if (!valid_custom_property(definition)) return {false, "Invalid custom property settings"};
  auto candidate = editor_.session_.document;
  bool changed{};
  for (const auto& owner : editor_.session_.selection.ordered) {
    const auto* record = candidate.custom_properties.of(owner);
    if (!record) continue;
    auto properties = record->properties;
    const auto found = std::ranges::find(properties, definition.id, &CustomProperty::id);
    if (found == properties.end()) continue;
    if (std::ranges::any_of(properties, [&](const auto& p) { return p.id != definition.id && p.name == definition.name; }))
      return {false, "Another custom property already has this name"};
    // The owner keeps its own value, conformed to the new definition.
    auto updated = definition;
    updated.value = custom_property_value(definition, found->value).value_or(definition.neutral);
    *found = updated;
    // A type change is a new address: the old tracks go (set prunes them).
    if (!candidate.custom_properties.set(owner, std::move(properties)))
      return {false, "Cannot edit a custom property of a locked object"};
    conform_keys(candidate, owner, updated);
    changed = true;
  }
  if (!changed) return {false, "No selected object carries this custom property"};
  return editor_.structural_action("Edit Custom Property", [&] {
    editor_.session_.document = std::move(candidate);
    return true;
  });
}

ActionResult PropertyCommands::remove_custom_property(const Uuid& property) {
  auto candidate = editor_.session_.document;
  bool removed{};
  for (const auto& owner : editor_.session_.selection.ordered) {
    const auto* record = candidate.custom_properties.of(owner);
    if (!record || !candidate.custom_properties.find(owner, property)) continue;
    auto properties = record->properties;
    std::erase_if(properties, [&](const auto& p) { return p.id == property; });
    if (!candidate.custom_properties.set(owner, std::move(properties)))
      return {false, "Cannot remove a custom property of a locked object"};
    removed = true;
  }
  if (!removed) return {false, "No selected object carries this custom property"};
  return editor_.structural_action("Remove Custom Property", [&] {
    editor_.session_.document = std::move(candidate);
    return true;
  });
}

ActionResult PropertyCommands::replace_custom_interface(const std::vector<CustomProperty>& definitions,
    const std::vector<CustomPropertyGroup>& groups, bool asset_interface) {
  const auto owners = editor_.session_.selection.ordered;
  if (owners.empty()) return {false, "Select objects to edit their interface"};
  auto candidate = editor_.session_.document;
  const auto common = common_custom_properties();
  for (const auto& owner : owners) {
    const auto* record = candidate.custom_properties.of(owner);
    auto properties = record ? record->properties : std::vector<CustomProperty>{};
    auto updated_groups = record ? record->groups : std::vector<CustomPropertyGroup>{};
    // Only the shared interface is edited: heterogeneous owners retain private controls.
    std::erase_if(properties, [&](const auto& p) {
      return p.asset_interface == asset_interface &&
          std::ranges::any_of(common, [&](const auto& c) { return c.id == p.id; });
    });
    for (auto definition : definitions) {
      if (definition.asset_interface != asset_interface || !valid_custom_property(definition))
        return {false, "Invalid interface control"};
      if (const auto* existing = candidate.custom_properties.find(owner, definition.id)) {
        if (existing->asset_interface != asset_interface || existing->type != definition.type)
          return {false, "An existing control cannot change its type or interface"};
        // Structural edits never overwrite an owner's base value or animation.
        definition.value = existing->value;
        // Shared controls keep each placement's media references when only the
        // label/layout/default was edited from the primary owner's definition.
        const auto shared = std::ranges::find(common, definition.id, &CustomProperty::id);
        if (definition.type == CustomPropertyType::path && shared != common.end() &&
            definition.media_targets == shared->media_targets)
          definition.media_targets = existing->media_targets;
        if (!valid_custom_property(definition))
          return {false, "The new range or options would discard an existing control value"};
        const auto* track = candidate.find_container_animation_track(owner, custom_property_address(definition));
        if (track)
          for (const auto& key : track->keys)
            if (custom_property_value(definition, key.value) != key.value)
              return {false, "The new range or options would discard existing animation"};
      }
      if (definition.type == CustomPropertyType::path) {
        if (definition.media_targets.empty()) return {false, "A Path control needs a media source"};
        for (const auto& id : definition.media_targets) {
          const auto* image = candidate.raster.find_image(id);
          if (!image || !valid_custom_path_source(*image))
            return {false, "A Path control target must be an image, video or audio source"};
        }
      }
      properties.push_back(std::move(definition));
    }
    std::erase_if(updated_groups, [&](const auto& group) {
      return group.asset_interface == asset_interface &&
          std::ranges::none_of(properties, [&](const auto& p) {
            return p.group == group.id && std::ranges::none_of(definitions, [&](const auto& d) { return d.id == p.id; });
          });
    });
    for (const auto& group : groups) {
      if (group.asset_interface != asset_interface) return {false, "Invalid interface group"};
      const auto found = std::ranges::find(updated_groups, group.id, &CustomPropertyGroup::id);
      if (found != updated_groups.end()) *found = group;
      else updated_groups.push_back(group);
    }
    if (!candidate.custom_properties.set(owner, std::move(properties), std::move(updated_groups)))
      return {false, "Invalid interface layout or locked object"};
  }
  return editor_.structural_action("Edit Custom Interface", [&] {
    editor_.session_.document = std::move(candidate);
    return true;
  });
}

RigEditReceipt AutomationCommands::edit_custom_interface(const AutomationState& expected,
    std::span<const std::string> targets, const std::vector<CustomProperty>& properties,
    const std::vector<CustomPropertyGroup>& groups, bool asset_interface) {
  RigEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = {}) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  if (targets.empty() || targets.size() > 64 || properties.size() > 256 || groups.size() > 256)
    return finish(LifecycleRefusal{"invalid_request", "Name 1–64 targets and at most 256 controls/groups"});
  std::vector<Uuid> ids;
  for (const auto& target : targets) {
    const auto& order = editor_.session_.document.visible_order();
    const auto found = std::ranges::find_if(order, [&](const auto& id) { return id.text() == target; });
    if (found == order.end() || std::ranges::find(ids, *found) != ids.end())
      return finish(LifecycleRefusal{"invalid_target", "Targets must be distinct existing objects"});
    ids.push_back(*found);
  }
  AutomationCommandScope scope(editor_);
  scope.context(ids);
  const auto result = editor_.properties.replace_custom_interface(properties, groups, asset_interface);
  const auto outcome = scope.finish(result.ok);
  if (!result.ok) return finish(LifecycleRefusal{"command_refused", result.message});
  receipt.committed = true;
  receipt.history_recorded = outcome.recorded;
  receipt.label = outcome.label;
  return finish();
}

}  // namespace vecto::core
