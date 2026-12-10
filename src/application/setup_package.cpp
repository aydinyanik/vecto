#include "vecto/application/setup_package.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include <algorithm>

namespace vecto::application {
std::optional<core::Uuid> setup_package(const core::Document& document, const core::Uuid& owner) {
  if (!document.find_group(owner)) return {};
  if (const auto* record = document.custom_properties.of(owner))
    for (const auto& preset : record->presets) if (!preset.attachment_only) return preset.id;
  return {};
}
}

namespace vecto::core {
ActionResult PropertyCommands::unpack_preset(const Uuid& owner, const Uuid& placement) {
  const auto& source = editor_.session_.document;
  const auto* record = source.custom_properties.of(owner);
  if (!record) return {false, "The object has no setup preset"};
  auto presets = record->presets;
  const auto found = std::ranges::find(presets, placement, &PresetPlacement::id);
  if (found == presets.end()) return {false, "The preset placement no longer exists"};
  if (source.effective_lock(owner, LockScope::full_branch) || source.effective_lock(owner, LockScope::hierarchy))
    return {false, "Unlock the preset before unpacking it"};
  const auto controls = found->controls, groups = found->groups;
  const bool structural = !found->attachment_only;
  presets.erase(found);
  auto properties = record->properties;
  auto sections = record->groups;
  // These are already ordinary, typed, animatable controllers. Retain their IDs,
  // tracks, ranges, conditions and all incoming/outgoing graph links verbatim.
  // Keeping the Group also preserves animated parent spaces and appearance scope.
  // Only the package boundary and its replaceable-input/default ownership go away.
  for (auto& control : properties)
    if ((structural || std::ranges::find(controls, control.id) != controls.end()) &&
        std::ranges::none_of(presets, [&](const auto& preset) {
          return std::ranges::find(preset.controls, control.id) != preset.controls.end();
        })) control.asset_interface = false;
  for (auto& section : sections)
    if ((structural || std::ranges::find(groups, section.id) != groups.end()) &&
        std::ranges::none_of(presets, [&](const auto& preset) {
          return std::ranges::find(preset.groups, section.id) != preset.groups.end();
        })) section.asset_interface = false;
  auto candidate = source;
  if (!candidate.custom_properties.set(owner, std::move(properties), std::move(sections)) ||
      !candidate.custom_properties.set_presets(owner, std::move(presets)))
    return {false, "The preset interface could not be unpacked"};
  return editor_.structural_action("Unpack Setup Preset", [&] {
    editor_.session_.document = std::move(candidate); return true;
  });
}
}
