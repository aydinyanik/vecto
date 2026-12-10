#include "lens_flare_editing.hpp"
#include "vecto/core/profile_animation.hpp"
#include "vecto/core/document.hpp"

#include <algorithm>

namespace vecto::core {
namespace {
// An FX by ID: first in the list holding the edited FX (a Style definition or an object's
// Node Graph), then in every Style definition (CORE-054).
const EffectEntry* find_effect(const Document& document, const EffectSelection& target, const Uuid& id) {
  if (const auto* entries = document.effects.effect_entries(target.definition, target.effect)) {
    const auto found = std::ranges::find(*entries, id, &EffectEntry::id);
    if (found != entries->end()) return &*found;
  }
  for (const auto& definition : document.appearance.style_definitions())
    for (const auto& effect : definition.effects)
      if (effect.id == id) return &effect;
  return nullptr;
}
} // namespace

std::vector<std::string> lens_flare_element_edit_fields(
    const Document& document, const EffectSelection& target, const LensFlareElementPatch& patch) {
  const auto* source = find_effect(document, target, patch.source_effect);
  const auto* edited = find_effect(document, target, target.effect);
  if (!source || !edited || source->type != EffectType::lens_flare || edited->type != EffectType::lens_flare) return {};
  const auto& from = source->lens_flare.elements;
  const auto& to = edited->lens_flare.elements;
  const auto found = std::ranges::find(from, patch.element, &LensFlareElement::id);
  if (found == from.end() || from.size() != to.size()) return {};
  const auto& element = to[static_cast<std::size_t>(found - from.begin())];
  std::vector<std::string> fields;
  for (const auto& property : lens_flare_element_properties())
    if (patch.*property.patch) fields.push_back(lens_flare_element_field(element.id, property.field));
  for (const auto& property : lens_flare_element_integers())
    if (patch.*property.patch) fields.push_back(lens_flare_element_field(element.id, property.field));
  if (patch.enabled) fields.push_back(lens_flare_element_field(element.id, "enabled"));
  if (patch.color) fields.push_back(lens_flare_element_field(element.id, "color"));
  if (patch.use_aperture) fields.push_back(lens_flare_element_field(element.id, "use_aperture"));
  if (patch.face_light) fields.push_back(lens_flare_element_field(element.id, "face_light"));
  if (patch.image) fields.push_back(lens_flare_element_field(element.id, "image"));
  // Response curve points that exist before and after keep their coordinate channels
  // (by ordinal across FX); added or removed points are structure.
  for (const auto& curve : lens_flare_curves()) {
    const auto& points = patch.*curve.patch;
    if (!points) continue;
    const auto& source_points = (*found).*curve.member;
    const auto& target_points = element.*curve.member;
    if (source_points.size() != target_points.size() || points->size() != source_points.size()) continue;
    for (std::size_t index = 0; index < points->size(); ++index) {
      const auto& next = (*points)[index];
      const auto& previous = source_points[index];
      if (next.id != previous.id) continue;
      const auto& mapped = target_points[index];
#define PROFILE_FIELD(ID, MEMBER, LOW, HIGH) \
      if (next.MEMBER != previous.MEMBER && profile_animation_field_used(ID, index, points->size())) \
        fields.push_back(lens_flare_curve_point_field(element.id, curve.field, mapped.id, ID));
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
    }
  }
  if (patch.ramp) {
    // Stops that exist before and after keep their channels; added or removed
    // stops are structure. Stop correspondence across FX is by ordinal.
    const auto& source_ramp = found->ramp;
    for (const auto& stop : *patch.ramp) {
      const auto existing = std::ranges::find(source_ramp, stop.id, &GradientStop::id);
      if (existing == source_ramp.end() || source_ramp.size() != element.ramp.size()) continue;
      const auto& mapped = element.ramp[static_cast<std::size_t>(existing - source_ramp.begin())];
      if (stop.offset != existing->offset) fields.push_back(lens_flare_ramp_stop_field(element.id, mapped.id, "offset"));
      if (stop.color != existing->color) fields.push_back(lens_flare_ramp_stop_field(element.id, mapped.id, "color"));
      if (stop.midpoint != existing->midpoint)
        fields.push_back(lens_flare_ramp_stop_field(element.id, mapped.id, "midpoint"));
      if (stop.interpolation != existing->interpolation)
        fields.push_back(lens_flare_ramp_stop_field(element.id, mapped.id, "interpolation"));
    }
  }
  return fields;
}

std::vector<std::string> lens_flare_group_edit_fields(
    const Document& document, const EffectSelection& target, const LensFlareGroupPatch& patch) {
  const auto* source = find_effect(document, target, patch.source_effect);
  const auto* edited = find_effect(document, target, target.effect);
  if (!source || !edited || source->type != EffectType::lens_flare || edited->type != EffectType::lens_flare) return {};
  const auto& from = source->lens_flare.groups;
  const auto& to = edited->lens_flare.groups;
  const auto found = std::ranges::find(from, patch.group, &LensFlareGroup::id);
  if (found == from.end() || from.size() != to.size()) return {};
  const auto& group = to[static_cast<std::size_t>(found - from.begin())];
  std::vector<std::string> fields;
  for (const auto& property : lens_flare_group_properties())
    if (patch.*property.patch) fields.push_back(lens_flare_group_field(group.id, property.field));
  if (patch.enabled) fields.push_back(lens_flare_group_field(group.id, "enabled"));
  if (patch.tint) fields.push_back(lens_flare_group_field(group.id, "tint"));
  return fields;
}
} // namespace vecto::core
