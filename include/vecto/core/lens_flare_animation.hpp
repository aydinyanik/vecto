#pragma once
#include "vecto/core/lens_flare.hpp"
#include "vecto/core/profile_animation.hpp"

#include <algorithm>

namespace vecto::core {
// Visits one Lens Flare element channel ("lens_flare.element.<id>.<field>", a ramp
// stop's "…stop.<stop id>.offset|color" or a response curve point's
// "…<curve>.point.<point id>.<coordinate>") or group channel
// ("lens_flare.group.<id>.<field>") with its storage and bounds.
template <class Settings, class Visitor>
bool visit_lens_flare_element_field(Settings& settings, std::string_view field, Visitor&& visit) {
  if (const auto group_address = parse_lens_flare_group_field(field)) {
    const auto group = std::ranges::find(settings.groups, group_address->group, &LensFlareGroup::id);
    if (group == settings.groups.end()) return false;
    for (const auto& property : lens_flare_group_properties())
      if (group_address->field == property.field)
        return visit((*group).*property.member, property.minimum, property.maximum);
    if (group_address->field == "enabled") return visit(group->enabled, 0., 1.);
    if (group_address->field == "tint") return visit(group->tint, 0., 1.);
    return false;
  }
  const auto address = parse_lens_flare_element_field(field);
  if (!address) return false;
  const auto element = std::ranges::find(settings.elements, address->element, &LensFlareElement::id);
  if (element == settings.elements.end()) return false;
  if (address->point) {
    // A response curve point's coordinate (interior positions, inner handles only).
    const auto* curve = find_lens_flare_curve(address->field);
    if (!curve) return false;
    auto& points = (*element).*curve->member;
    const auto point = std::ranges::find(points, *address->point, &SplineProfilePoint::id);
    if (point == points.end()) return false;
    const auto index = std::size_t(point - points.begin());
    return profile_animation_field_used(address->coordinate, index, points.size()) &&
        visit_profile_animation_field(*point, address->coordinate, std::forward<Visitor>(visit), 0., 1.);
  }
  if (address->stop) {
    const auto stop = std::ranges::find(element->ramp, *address->stop, &GradientStop::id);
    if (stop == element->ramp.end()) return false;
    if (address->field == "offset") return visit(stop->offset, 0., 1.);
    return visit(stop->color, 0., 1.);
  }
  for (const auto& property : lens_flare_element_properties())
    if (address->field == property.field) return visit((*element).*property.member, property.minimum, property.maximum);
  for (const auto& property : lens_flare_element_integers())
    if (address->field == property.field)
      return visit((*element).*property.member, double(property.minimum), double(property.maximum));
  if (address->field == "enabled") return visit(element->enabled, 0., 1.);
  if (address->field == "use_aperture") return visit(element->use_aperture, 0., 1.);
  if (address->field == "face_light") return visit(element->face_light, 0., 1.);
  if (address->field == "color") return visit(element->color, 0., 1.);
  return false;
}
} // namespace vecto::core
