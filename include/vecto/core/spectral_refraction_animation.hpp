#pragma once
#include "vecto/core/spectral_refraction.hpp"

namespace vecto::core {
template<class Settings, class Visitor>
bool visit_spectral_refraction_field(Settings& settings, std::string_view field, Visitor&& visit) {
  if (field == "spectral_refraction.mode") return visit(settings.mode, 0., 1.);
  for (const auto& property : spectral_refraction_properties())
    if (field == property.id) return visit(settings.*property.member, property.minimum, property.maximum);
  constexpr std::string_view prefix = "spectral_refraction.light.";
  if (!field.starts_with(prefix)) return false;
  field.remove_prefix(prefix.size());
  for (auto& light : settings.lights) {
    const auto& id = light.id.text();
    if (!field.starts_with(id) || field.size() <= id.size() || field[id.size()] != '.') continue;
    const auto member = field.substr(id.size() + 1);
    for (const auto& property : spectral_light_properties())
      if (member == property.field) return visit(light.*property.member, property.minimum, property.maximum);
    if (member == "enabled") return visit(light.enabled, 0., 1.);
    if (member == "show_incoming") return visit(light.show_incoming, 0., 1.);
    if (member == "pulse_enabled") return visit(light.pulse_enabled, 0., 1.);
    if (member == "color") return visit(light.color, 0., 1.);
    return false;
  }
  return false;
}
} // namespace vecto::core
